#include <QtGlobal>
#ifdef Q_OS_WIN
#include "directory_events_windows.h"
#include "file_locations.h"
#include <QDir>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QMetaObject>
#include <QScopeGuard>
#include <qt_windows.h>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>

namespace {
constexpr DWORD notificationFlags=FILE_NOTIFY_CHANGE_DIR_NAME|FILE_NOTIFY_CHANGE_FILE_NAME|
    FILE_NOTIFY_CHANGE_ATTRIBUTES|FILE_NOTIFY_CHANGE_SIZE|FILE_NOTIFY_CHANGE_LAST_WRITE;
QString identity(QString path){
    path.replace('\\','/');
    if(path.startsWith("//?/"))return "//?/"+QDir::cleanPath(path.mid(4)).toCaseFolded();
    return QDir::cleanPath(path).toCaseFolded();
}
std::atomic<quint64> batches{0},records{0},overflows{0},deliveries{0},processing100ns{0};
std::atomic_int nativeSources{0},brokerThreads{0},subscriptions{0};
std::atomic_bool measureCpu{false};
quint64 threadCpu(){FILETIME created{},exited{},kernel{},user{};
    if(!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user))return 0;
    return (quint64(kernel.dwHighDateTime)<<32)+kernel.dwLowDateTime+(quint64(user.dwHighDateTime)<<32)+user.dwLowDateTime;}
struct Subscription {
    QObject *owner=nullptr;
    QString requested,physical,root;
    std::function<void(const QString &)> notify;
    std::function<void(const QString &)> lost;
    QSet<QString> childNames;
    std::atomic_bool active{true},queued{false};
};
struct Source {
    QString root;
    HANDLE handle=INVALID_HANDLE_VALUE,event=nullptr;
    OVERLAPPED operation{};
    alignas(DWORD) std::array<unsigned char,65536> buffer{};
    bool pending=false,reserved=false;
#ifdef FRAME_DIRECTORY_TESTS
    std::atomic_bool rejectRearm{false};
#endif
    ~Source(){
        if(handle!=INVALID_HANDLE_VALUE){
            if(pending){CancelIoEx(handle,&operation);DWORD count=0;GetOverlappedResult(handle,&operation,&count,TRUE);}
            CloseHandle(handle);
        }
        if(event)CloseHandle(event);
        if(reserved)--nativeSources;
    }
    bool arm(){
#ifdef FRAME_DIRECTORY_TESTS
        if(rejectRearm.exchange(false))return false;
#endif
        ResetEvent(event);operation={};operation.hEvent=event;
        pending=ReadDirectoryChangesW(handle,buffer.data(),DWORD(buffer.size()),TRUE,notificationFlags,nullptr,&operation,nullptr);
        return pending;
    }
    static std::shared_ptr<Source> open(const QString &root,bool *unsupported){
        if(nativeSources.fetch_add(1)>=MAXIMUM_WAIT_OBJECTS-1){--nativeSources;return {};}
        auto release=qScopeGuard([]{--nativeSources;});
        auto source=std::make_shared<Source>();source->reserved=true;release.dismiss();source->root=root;
        const auto name=root.startsWith("//?/Volume{",Qt::CaseInsensitive)&&root.endsWith('}')?root+'/':root;
        auto native=name;native.replace('/','\\');
        source->handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_LIST_DIRECTORY,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OVERLAPPED,nullptr);
        if(source->handle==INVALID_HANDLE_VALUE)return {};
        source->event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!source->event)return {};
        if(!source->arm()){const auto error=GetLastError();if(unsupported)*unsupported=error==ERROR_INVALID_FUNCTION||error==ERROR_NOT_SUPPORTED;return {};}
        return source;
    }
};
class Broker final {
    std::mutex mutex;
    QMap<QString,QList<std::shared_ptr<Subscription>>> routes;
    QHash<QString,std::shared_ptr<Source>> sources;
    HANDLE control=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    bool stopping=false;
    std::thread thread;
    void publish(const std::shared_ptr<Subscription> &subscription,const QString &changedPath={}){
        // An empty path represents overflow/unknown and must never be filtered.
        // Native records are relative to this directory; only direct child
        // names are needed by consumers such as MIME provider watchers.
        if(!changedPath.isEmpty()&&!subscription->childNames.isEmpty()&&changedPath!=subscription->physical){
            const auto prefix=subscription->physical+'/';
            if(changedPath.startsWith(prefix)){
                const auto child=changedPath.mid(prefix.size()).section('/',0,0);
                if(!subscription->childNames.contains(child))return;
            }
        }
        if(!subscription->active||subscription->queued.exchange(true))return;
        ++deliveries;
        QMetaObject::invokeMethod(subscription->owner,[subscription]{
            subscription->queued=false;
            if(subscription->active)subscription->notify(subscription->requested);
        },Qt::QueuedConnection);
    }
    void lose(const std::shared_ptr<Subscription> &subscription){
        if(!subscription->active.exchange(false))return;
        QMetaObject::invokeMethod(subscription->owner,[subscription]{subscription->lost(subscription->requested);},Qt::QueuedConnection);
    }
    // The broker mutex fences QObject admission against adapter destruction.
    void invalidate(const QString &path,bool descendants){
        for(const auto &key:{path,identity(path+"/..")}){
            const auto found=routes.constFind(key);
            if(found!=routes.cend())for(const auto &subscription:*found)publish(subscription,path);
        }
        if(descendants){
            const auto prefix=path+'/';
            for(auto it=routes.lowerBound(prefix);it!=routes.end()&&it.key().startsWith(prefix);++it)
                for(const auto &subscription:it.value())publish(subscription);
        }
    }
    void renameRoutes(const QString &before,const QString &after){
        const auto prefix=before+'/';QList<std::shared_ptr<Subscription>> moved;
        auto exact=routes.find(before);if(exact!=routes.end()){moved.append(exact.value());routes.erase(exact);}
        for(auto it=routes.lowerBound(prefix);it!=routes.end()&&it.key().startsWith(prefix);){moved.append(it.value());it=routes.erase(it);}
        for(const auto &subscription:moved){subscription->physical=after+subscription->physical.mid(before.size());routes[subscription->physical].append(subscription);}
    }
    void completed(const std::shared_ptr<Source> &source){
        const bool timing=measureCpu.load();const auto cpu=timing?threadCpu():0;
        const auto measured=qScopeGuard([cpu,timing]{if(timing){const auto after=threadCpu();if(after>=cpu)processing100ns+=after-cpu;}});
        DWORD count=0;const BOOL success=GetOverlappedResult(source->handle,&source->operation,&count,FALSE);
        source->pending=false;
        // Copy only this bounded batch, then immediately rearm before filtering
        // or queuing callbacks. No unrelated filenames survive the batch.
        alignas(DWORD) std::array<unsigned char,65536> batch;
        if(success&&count<=batch.size())std::memcpy(batch.data(),source->buffer.data(),count);
        const bool rearmed=source->arm();++batches;
        std::lock_guard lock(mutex);
        if(sources.value(source->root)!=source)return;
        if(!rearmed){
            ++overflows;
            for(auto it=routes.begin();it!=routes.end();++it)for(const auto &subscription:it.value())
                if(subscription->root==source->root)lose(subscription);
            sources.remove(source->root);return;
        }
        if(!success||!count||count>batch.size()){
            ++overflows;
            for(auto it=routes.begin();it!=routes.end();++it)for(const auto &subscription:it.value())
                if(subscription->root==source->root)publish(subscription);
            return;
        }
        DWORD at=0;QString previousRename;
        while(at+offsetof(FILE_NOTIFY_INFORMATION,FileName)<=count){
            const auto *entry=reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(batch.data()+at);
            const DWORD extent=DWORD(offsetof(FILE_NOTIFY_INFORMATION,FileName))+entry->FileNameLength;
            if(entry->FileNameLength%sizeof(wchar_t)||extent>count-at)break;
            const auto path=identity(source->root+'/'+QString::fromWCharArray(entry->FileName,entry->FileNameLength/sizeof(wchar_t)));
            ++records;invalidate(path,entry->Action==FILE_ACTION_REMOVED||entry->Action==FILE_ACTION_RENAMED_OLD_NAME);
            if(entry->Action==FILE_ACTION_RENAMED_NEW_NAME&&!previousRename.isEmpty())renameRoutes(previousRename,path);
            previousRename=entry->Action==FILE_ACTION_RENAMED_OLD_NAME?path:QString();
            if(!entry->NextEntryOffset)break;
            if(entry->NextEntryOffset<extent||entry->NextEntryOffset>count-at)break;
            at+=entry->NextEntryOffset;
        }
    }
    void run(){
        ++brokerThreads;
        for(;;){
            QList<std::shared_ptr<Source>> snapshot;std::array<HANDLE,MAXIMUM_WAIT_OBJECTS> handles{};handles[0]=control;
            {
                std::lock_guard lock(mutex);if(stopping)break;ResetEvent(control);snapshot=sources.values();
                for(int i=0;i<snapshot.size();++i)handles[i+1]=snapshot[i]->event;
            }
            const DWORD result=WaitForMultipleObjects(DWORD(snapshot.size()+1),handles.data(),FALSE,INFINITE);
            if(result>WAIT_OBJECT_0&&result<WAIT_OBJECT_0+snapshot.size()+1)completed(snapshot[int(result-WAIT_OBJECT_0-1)]);
            else if(result!=WAIT_OBJECT_0)break;
        }
        --brokerThreads;
    }
public:
#ifdef FRAME_DIRECTORY_TESTS
    bool failNativeRoot(const QString &root){
        std::lock_guard lock(mutex);const auto source=sources.value(root);if(!source)return false;
        source->rejectRearm=true;
        return CancelIoEx(source->handle,&source->operation)||GetLastError()==ERROR_NOT_FOUND;
    }
#endif
    Broker(){if(control)thread=std::thread([this]{run();});}
    ~Broker(){
        {std::lock_guard lock(mutex);stopping=true;if(control)SetEvent(control);}
        if(thread.joinable())thread.join();sources.clear();if(control)CloseHandle(control);
    }
    bool add(const std::shared_ptr<Subscription> &subscription,bool *unsupported){
        if(!control)return false;
        std::shared_ptr<Source> candidate;
        {std::lock_guard lock(mutex);candidate=sources.value(subscription->root);}
        if(!candidate)candidate=Source::open(subscription->root,unsupported);
        if(!candidate)return false;
        std::lock_guard lock(mutex);
        if(!sources.contains(subscription->root)){
            if(sources.size()>=MAXIMUM_WAIT_OBJECTS-1)return false;
            sources.insert(subscription->root,candidate);
        }
        routes[subscription->physical].append(subscription);++subscriptions;SetEvent(control);return true;
    }
    void remove(const std::shared_ptr<Subscription> &subscription){
        std::shared_ptr<Source> retired;
        {
            std::lock_guard lock(mutex);subscription->active=false;--subscriptions;
            auto found=routes.find(subscription->physical);
            if(found!=routes.end()){found.value().removeAll(subscription);if(found.value().isEmpty())routes.erase(found);}
            bool retained=false;for(auto it=routes.cbegin();it!=routes.cend()&&!retained;++it)
                for(const auto &entry:it.value())if(entry->root==subscription->root){retained=true;break;}
            if(!retained)retired=sources.take(subscription->root);
            SetEvent(control);
        }
    }
};
std::shared_ptr<Broker> broker(bool network){
    static std::mutex mutex;static std::weak_ptr<Broker> local,remote;
    std::lock_guard lock(mutex);auto &current=network?remote:local;auto value=current.lock();if(!value){value=std::make_shared<Broker>();current=value;}return value;
}
struct Location {QString root,physical;};
Location rootFor(const QString &path){
    auto native=path;native.replace('/','\\');std::array<wchar_t,32768> logical{},canonical{};
    if(!GetVolumePathNameW(reinterpret_cast<LPCWSTR>(native.utf16()),logical.data(),DWORD(logical.size())))return {};
    auto logicalRoot=QString::fromWCharArray(logical.data());logicalRoot.replace('\\','/');
    if(!GetVolumeNameForVolumeMountPointW(logical.data(),canonical.data(),DWORD(canonical.size()))){
        // SUBST and mapped-share roots may be aliases. Resolve only this short-
        // lived root handle; the lasting subscription opens the physical root.
        const auto handle=CreateFileW(logical.data(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        if(handle==INVALID_HANDLE_VALUE)return {};
        DWORD length=GetFinalPathNameByHandleW(handle,canonical.data(),DWORD(canonical.size()),VOLUME_NAME_GUID);
        if(!length||length>=canonical.size())length=GetFinalPathNameByHandleW(handle,canonical.data(),DWORD(canonical.size()),VOLUME_NAME_DOS);
        CloseHandle(handle);if(!length||length>=canonical.size())return {};
    }
    auto physicalRoot=QString::fromWCharArray(canonical.data());physicalRoot.replace('\\','/');
    if(physicalRoot.startsWith("//?/UNC/",Qt::CaseInsensitive))physicalRoot="//"+physicalRoot.mid(8);
    QString root;
    if(physicalRoot.startsWith("//?/Volume{",Qt::CaseInsensitive)){
        const auto end=physicalRoot.indexOf('}');if(end<0)return {};root=physicalRoot.left(end+1);
    }else if(physicalRoot.startsWith("//")){
        const auto serverEnd=physicalRoot.indexOf('/',2);if(serverEnd<0)return {};
        const auto shareEnd=physicalRoot.indexOf('/',serverEnd+1);root=shareEnd<0?physicalRoot:physicalRoot.left(shareEnd);
    }else return {};
    auto relative=QString(path).replace('\\','/').mid(logicalRoot.size());while(relative.startsWith('/'))relative.remove(0,1);
    return {identity(root),identity(physicalRoot+'/'+relative)};
}
}
struct WindowsDirectoryEvents::State {
    QObject *owner;std::function<void(const QString &)> notify;
    std::function<void(const QString &)> lost;
    QHash<QString,std::shared_ptr<Subscription>> paths;
    QHash<QString,std::shared_ptr<Broker>> brokers;
    bool unsupported=false;
};
WindowsDirectoryEvents::WindowsDirectoryEvents(QObject *owner,std::function<void(const QString &)> notify,std::function<void(const QString &)> lost)
    :m_state(std::make_unique<State>()){m_state->owner=owner;m_state->notify=std::move(notify);m_state->lost=std::move(lost);}
WindowsDirectoryEvents::~WindowsDirectoryEvents(){for(const auto &path:directories())removePath(path);}
QStringList WindowsDirectoryEvents::directories()const{return m_state->paths.keys();}
bool WindowsDirectoryEvents::lastAdmissionUnsupported()const{return m_state->unsupported;}
bool WindowsDirectoryEvents::addPath(const QString &path,const QStringList &childNames){
    m_state->unsupported=false;
    if(m_state->paths.contains(path))return true;
    const auto location=rootFor(path);if(location.root.isEmpty())return false;
    auto subscription=std::make_shared<Subscription>();subscription->owner=m_state->owner;subscription->notify=m_state->notify;
    subscription->requested=path;subscription->physical=location.physical;subscription->root=location.root;
    for(const auto &name:childNames)subscription->childNames.insert(name.toCaseFolded());
    const std::weak_ptr<Subscription> token=subscription;
    subscription->lost=[this,token](const QString &path){
        const auto current=token.lock();
        if(!current||m_state->paths.value(path)!=current)return;
        removePath(path);
        if(m_state->lost)m_state->lost(path);else if(m_state->notify)m_state->notify(path);
    };
    auto owner=broker(FileLocations::usesNetworkPathLane(path));if(!owner->add(subscription,&m_state->unsupported))return false;
    m_state->paths.insert(path,subscription);m_state->brokers.insert(path,std::move(owner));return true;
}
void WindowsDirectoryEvents::removePath(const QString &path){
    const auto subscription=m_state->paths.take(path);if(!subscription)return;
    const auto owner=m_state->brokers.take(path);if(owner)owner->remove(subscription);
}
QVariantMap WindowsDirectoryEvents::statistics(){measureCpu=true;return {{"sources",nativeSources.load()},{"threads",brokerThreads.load()},
    {"subscriptions",subscriptions.load()},{"processingCpu100ns",qulonglong(processing100ns.load())},{"bufferBytes",quint64(nativeSources.load())*65536},{"batches",qulonglong(batches.load())},{"records",qulonglong(records.load())},{"overflows",qulonglong(overflows.load())},{"deliveries",qulonglong(deliveries.load())}};}
#ifdef FRAME_DIRECTORY_TESTS
bool DirectoryEventsTest::failNativeRoot(const QString &directory){return broker(FileLocations::usesNetworkPathLane(directory))->failNativeRoot(rootFor(directory).root);}
#endif
#endif
