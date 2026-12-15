#include "directory_monitor.h"
#include "directory_events.h"
#include "file_locations.h"
#include <QThread>
#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <algorithm>

namespace {
QList<QPointer<DirectoryMonitor>> &monitors(){static QList<QPointer<DirectoryMonitor>> value;return value;}
QHash<quint64,QStringList> &mutations(){static QHash<quint64,QStringList> value;return value;}
QString identity(QString path){
    path=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    path=path.toCaseFolded();
#endif
    return path;
}
bool within(const QString &path,const QStringList &roots){
    const auto key=identity(path);
    for(const auto &root:roots){const auto base=identity(root);if(key==base||key.startsWith(base.endsWith('/')?base:base+'/'))return true;}
    return false;
}
bool blocked(const QString &path){for(const auto &paths:mutations())if(within(path,paths))return true;return false;}
bool notificationBlocked(const QString &path){
    if(blocked(path))return true;
    const auto key=identity(path);
    for(const auto &paths:mutations())for(const auto &root:paths)
        if(identity(QDir::fromNativeSeparators(root)+"/..")==key)return true;
    return false;
}

class DirectoryWatchLane final:public QObject {
public:
    explicit DirectoryWatchLane(QObject *parent):QObject(parent){
        connect(&thread,&QThread::finished,this,[this]{if(workers)thread.start();});
    }
    ~DirectoryWatchLane()override{thread.quit();thread.wait();}
    QThread *acquire(){
        ++workers;
        if(!thread.isRunning())thread.start();
        return &thread;
    }
    void release(){
        Q_ASSERT(workers>0);
        if(!--workers)thread.quit();
    }
    int activeThreads()const{return thread.isRunning()?1:0;}
    QThread thread;
    int workers=0;
};
QPointer<DirectoryWatchLane> &laneSlot(bool network){
    static QPointer<DirectoryWatchLane> local,remote;return network?remote:local;
}
DirectoryWatchLane *watchLane(bool network){
    auto &lane=laneSlot(network);if(!lane)lane=new DirectoryWatchLane(QCoreApplication::instance());return lane;
}
}

class DirectoryRetirement final:public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    QStringList paths;
    bool done=false;
    void finish(){if(done)return;done=true;emit completed();deleteLater();}
signals:
    void completed();
};
namespace {
QList<QPointer<DirectoryRetirement>> &retirements(){static QList<QPointer<DirectoryRetirement>> value;return value;}
}

class DirectoryWatchWorker final:public QObject {
    Q_OBJECT
public:
    QHash<QString,quint64> registrations;
    QHash<QString,QStringList> interests;
    QSet<QString> unsupported;
    quint64 nextRegistration=0;
    ~DirectoryWatchWorker()override{closeSubscriptions();}
    void closeSubscriptions(){m_closed=true;delete findChild<DirectoryEvents *>();}
    void initialize(){
        if(m_closed)return;
        auto *watcher=new DirectoryEvents(this);
        connect(watcher,&DirectoryEvents::subscriptionLost,this,[this](const QString &path){registrations.remove(path);emit subscriptionLost(path);});
        connect(watcher,&DirectoryEvents::directoryChanged,this,&DirectoryWatchWorker::changed);
    }
signals:
    void subscriptionLost(const QString &path);
    void changed(const QString &path);
    void settled(quint64 generation,const QHash<QString,quint64> &registrations,const QSet<QString> &unsupported);
private:
    bool m_closed=false;
};

DirectoryMonitor::DirectoryMonitor(QObject *parent):DirectoryMonitor(parent,false){}
DirectoryMonitor::DirectoryMonitor(QObject *parent,bool networkLane):QObject(parent),m_networkLane(networkLane),m_generation(std::make_shared<std::atomic<quint64>>(0)){
    auto &entries=monitors();entries.removeIf([](const auto &entry){return entry.isNull();});entries.append(this);
}
DirectoryMonitor::~DirectoryMonitor(){
    ++*m_generation;
    // Read-only native registration may still be returning. Closing a view must
    // not synchronously join that wait. The finished thread retires both objects.
    if(m_thread&&m_worker){
        auto *retired=new DirectoryRetirement(QCoreApplication::instance());retired->paths=m_candidates;
        auto &pending=retirements();pending.removeIf([](const auto &entry){return !entry||entry->done;});pending.append(retired);
        const QPointer<QObject> worker=m_worker;
        connect(worker,&QObject::destroyed,retired,&DirectoryRetirement::finish,Qt::QueuedConnection);
        auto *lane=watchLane(m_networkLane);
        connect(worker,&QObject::destroyed,lane,[lane=QPointer<DirectoryWatchLane>(lane)]{if(lane)lane->release();},Qt::QueuedConnection);
        QMetaObject::invokeMethod(worker,[worker,retired=QPointer<DirectoryRetirement>(retired)]{
            if(worker)static_cast<DirectoryWatchWorker *>(worker.data())->closeSubscriptions();
            if(retired)QMetaObject::invokeMethod(retired,&DirectoryRetirement::finish,Qt::QueuedConnection);
            if(worker)worker->deleteLater();
        },Qt::QueuedConnection);
    }
}
int DirectoryMonitor::activeWorkerThreads(){return (laneSlot(false)?laneSlot(false)->activeThreads():0)+(laneSlot(true)?laneSlot(true)->activeThreads():0);}
QStringList DirectoryMonitor::registeredPaths()const{
    auto paths=m_registrationTokens.keys();
    if(m_networkMonitor)paths.append(m_networkMonitor->registeredPaths());
    return paths;
}
QStringList DirectoryMonitor::unsupportedPaths()const{
    auto paths=m_unsupported.values();if(m_networkMonitor)paths.append(m_networkMonitor->unsupportedPaths());return paths;
}
void DirectoryMonitor::setChildNameInterests(QHash<QString,QStringList> interests){
    qsizetype units=0;bool bounded=interests.size()<=256;
    for(auto it=interests.cbegin();bounded&&it!=interests.cend();++it){units+=it.key().size();if(it.value().size()>256)bounded=false;
        for(const auto &name:it.value())units+=name.size();if(units>512*1024)bounded=false;}
    if(!bounded)interests.clear(); // Fall back to unfiltered subscriptions.
    if(m_childNameInterests==interests)return;m_childNameInterests=std::move(interests);
    if(m_networkMonitor)m_networkMonitor->setChildNameInterests(m_childNameInterests);
    if(m_worker)applyPaths();
}
bool DirectoryMonitor::isSettled()const{return !m_admissionPending&&(!m_networkMonitor||m_networkMonitor->isSettled());}
void DirectoryMonitor::setPaths(QStringList paths){
    paths.removeAll(QString());paths.removeDuplicates();
    m_requestedPaths=paths;
    if(!m_networkLane){
        QStringList remote;for(auto it=paths.begin();it!=paths.end();)if(FileLocations::usesNetworkPathLane(*it)){remote.append(*it);it=paths.erase(it);}else ++it;
        if(!remote.isEmpty()&&!m_networkMonitor){
            m_networkMonitor=new DirectoryMonitor(this,true);
            m_networkMonitor->setChildNameInterests(m_childNameInterests);
            connect(m_networkMonitor,&DirectoryMonitor::changed,this,&DirectoryMonitor::changed);
            connect(m_networkMonitor,&DirectoryMonitor::subscriptionLost,this,&DirectoryMonitor::subscriptionLost);
            connect(m_networkMonitor,&DirectoryMonitor::settled,this,[this]{
                if(!m_networkMonitor||!isSettled())return;
                for(const auto &path:m_networkMonitor->newlySubscribedPaths())if(!m_newlySubscribed.contains(path))m_newlySubscribed.append(path);
                emit settled();
            });
        }
        if(remote.isEmpty()&&m_networkMonitor){delete m_networkMonitor.data();m_networkMonitor.clear();}
        else if(m_networkMonitor)m_networkMonitor->setPaths(remote);
    }
    for(auto it=m_rearmAttempted.begin();it!=m_rearmAttempted.end();)if(!paths.contains(*it))it=m_rearmAttempted.erase(it);else ++it;
    for(auto it=m_lossChangePending.begin();it!=m_lossChangePending.end();)if(!paths.contains(*it))it=m_lossChangePending.erase(it);else ++it;
    const bool subscribed=std::all_of(paths.cbegin(),paths.cend(),[this](const QString &path){return m_registrationTokens.contains(path)||m_unsupported.contains(path);});
    if(paths==m_paths&&(subscribed||m_admissionPending))return;
    m_paths=paths;applyPaths();
}
void DirectoryMonitor::applyPaths(){
    auto paths=m_paths;paths.removeIf([](const auto &path){return blocked(path);});
    for(const auto &path:m_paths)if(!m_candidates.contains(path))m_candidates.append(path);
    const auto generation=++*m_generation;
    m_admissionPending=true;
    if(!m_thread){
        if(paths.isEmpty()){m_admissionPending=false;return;}
        auto *worker=new DirectoryWatchWorker;auto *thread=watchLane(m_networkLane)->acquire();worker->moveToThread(thread);
        m_thread=thread;m_worker=worker;
        connect(worker,&DirectoryWatchWorker::subscriptionLost,this,[this](const QString &path){
            m_registrationTokens.remove(path);m_newlySubscribed.removeAll(path);m_lossChangePending.insert(path);
            const bool retry=m_paths.contains(path)&&!m_rearmAttempted.contains(path);if(retry)m_rearmAttempted.insert(path);
            const QPointer<DirectoryMonitor> owner=this;emit subscriptionLost(path);if(!owner)return;
            if(retry&&!m_rearmQueued){m_rearmQueued=true;QMetaObject::invokeMethod(this,[this]{m_rearmQueued=false;if(!m_paths.isEmpty())applyPaths();},Qt::QueuedConnection);}
        });
        connect(worker,&DirectoryWatchWorker::changed,this,[this](const QString &path){
            if(!m_paths.contains(path))return;
            // The native adapter emits one conservative change after loss;
            // only a later real notification resets the one-attempt budget.
            if(!m_lossChangePending.remove(path))m_rearmAttempted.remove(path);
            if(notificationBlocked(path))m_deferredChanges.insert(path);
            else emit changed(path);
        });
        connect(worker,&DirectoryWatchWorker::settled,this,[this](quint64 generation,const QHash<QString,quint64> &registrations,const QSet<QString> &unsupported){
            if(m_generation->load()!=generation)return;
            m_admissionPending=false;
            m_newlySubscribed.clear();
            for(auto it=registrations.cbegin();it!=registrations.cend();++it)
                if(m_registrationTokens.value(it.key())!=it.value())m_newlySubscribed.append(it.key());
            m_registrationTokens=registrations;m_unsupported=unsupported;m_candidates=m_paths;
            if(!m_networkLane&&m_networkMonitor){
                for(const auto &path:m_networkMonitor->newlySubscribedPaths())if(!m_newlySubscribed.contains(path))m_newlySubscribed.append(path);
                if(!m_networkMonitor->isSettled())return;
            }
            emit settled();
        });
        QMetaObject::invokeMethod(worker,&DirectoryWatchWorker::initialize,Qt::QueuedConnection);
    }
    const auto token=m_generation;const QPointer<QObject> worker=m_worker;
    QMetaObject::invokeMethod(m_worker,[worker,token,generation,paths=std::move(paths),interests=m_childNameInterests]{
        if(!worker||token->load()!=generation)return;
        auto *watcher=worker->findChild<DirectoryEvents *>();if(!watcher)return;
        auto *owner=static_cast<DirectoryWatchWorker *>(worker.data());
        for(auto it=owner->unsupported.begin();it!=owner->unsupported.end();)if(!paths.contains(*it))it=owner->unsupported.erase(it);else ++it;
        auto previous=watcher->directories();const auto existing=previous;for(const auto &path:existing)if(!paths.contains(path)||owner->interests.value(path)!=interests.value(path)){
            watcher->removePath(path);owner->registrations.remove(path);owner->interests.remove(path);previous.removeAll(path);}
        for(const auto &path:paths){if(token->load()!=generation)return;if(!previous.contains(path)&&!owner->unsupported.contains(path)){
            if(watcher->addPath(path,interests.value(path))){owner->unsupported.remove(path);owner->registrations.insert(path,++owner->nextRegistration);owner->interests.insert(path,interests.value(path));}
            else if(watcher->lastAdmissionUnsupported())owner->unsupported.insert(path);
        }}
        // Tokens survive superseded requests: a native handle created by an
        // older generation still needs its initial revalidation when accepted.
        emit owner->settled(generation,owner->registrations,owner->unsupported);
    },Qt::QueuedConnection);
}
void DirectoryMonitor::prepareMutation(QStringList paths,QObject *receiver,std::function<void(std::shared_ptr<void>)> ready){
    Q_ASSERT(QThread::currentThread()==QCoreApplication::instance()->thread());
    paths.removeAll(QString());paths.removeDuplicates();
    if(paths.isEmpty()){ready({});return;}
    static quint64 next=0;const auto id=++next;mutations().insert(id,paths);
    auto lease=std::shared_ptr<void>(new quint64(id),[](void *pointer){
        const auto id=*static_cast<quint64 *>(pointer);delete static_cast<quint64 *>(pointer);
        if(auto *app=QCoreApplication::instance())QMetaObject::invokeMethod(app,[id]{
            const auto released=mutations().take(id);
            for(const auto &entry:monitors())if(entry){
                for(const auto &path:entry->m_candidates)if(within(path,released)){entry->applyPaths();break;}
                const auto pending=entry->m_deferredChanges;
                for(const auto &path:pending)if(!notificationBlocked(path)){
                    entry->m_deferredChanges.remove(path);
                    if(entry->m_paths.contains(path))emit entry->changed(path);
                }
            }
        },Qt::QueuedConnection);
    });
    QList<QPointer<DirectoryMonitor>> affected;
    for(const auto &entry:monitors())if(entry&&entry->m_worker){
        for(const auto &candidate:entry->m_candidates)if(within(candidate,paths)){affected.append(entry);break;}
    }
    // Watch handles are opened with delete sharing, and mutation notifications
    // are already fenced by the lease inserted above. Native registration or
    // removal may be blocked in a disconnected provider, so it is asynchronous
    // cleanup and never an admission acknowledgement for the file operation.
    for(const auto &entry:affected){
        auto *monitor=entry.data();if(!monitor||!monitor->m_worker)continue;
        ++*monitor->m_generation; // Retire queued registrations with old paths.
        const auto worker=monitor->m_worker;
        QMetaObject::invokeMethod(worker,[worker,paths]{
            if(worker)if(auto *watcher=worker->findChild<DirectoryEvents *>()){
                for(const auto &path:watcher->directories())if(within(path,paths)){
                    watcher->removePath(path);static_cast<DirectoryWatchWorker *>(worker.data())->registrations.remove(path);
                }
            }
        },Qt::QueuedConnection);
    }
    if(receiver)ready(std::move(lease));
}
#include "directory_monitor.moc"
