#include "file_shell_commands.h"
#include "file_manager_takeover.h"
#include "file_shell_registration_catalog.h"
#include "shell_association_observer.h"
#include "ui/theme/localized_text.h"
#include "file_image_preview.h"
#include "file_types.h"
#include "file_path_request.h"
#include "file_directory_snapshot.h"
#include "file_locations.h"
#include "runtime_paths.h"
#include "background_process.h"
#include "generated_application_info.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDateTime>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QDir>
#include <QElapsedTimer>
#include <QPointer>
#include <QThreadPool>
#include <algorithm>
#include <QRunnable>
#include <QSysInfo>
#include <QSet>
#include <QCache>
#include <QRegularExpression>
#include <QThread>
#include <QMutex>
#include <QMutexLocker>
#include <QScopeGuard>
#include <QSemaphore>
#include <QBuffer>
#include <QUrl>
#include <QWidget>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shellapi.h>
#endif

struct FileShellCommands::QuerySlot:std::enable_shared_from_this<QuerySlot>{
    QMutex mutex;
    std::function<void()> pending;
    bool scheduled=false;
    void clear(){QMutexLocker lock(&mutex);pending={};}
    void submit(QThreadPool *pool,std::function<void()> work,int priority=1){
        {QMutexLocker lock(&mutex);pending=std::move(work);if(scheduled)return;scheduled=true;}
        pool->start(QRunnable::create([self=shared_from_this()]{
            std::function<void()> work;
            {QMutexLocker lock(&self->mutex);work=std::move(self->pending);self->scheduled=false;}
            if(work)work();
        }),priority);
    }
};

namespace {
QString storageKey(){return "fileBrowser/systemCommands/"+QSysInfo::kernelType();}
const QString &openWithGroupId(){
    static const auto id=FileShellCommands::commandId("@group",{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")},{});return id;
}
QCache<QString,QVariantMap> &inventory(){static QCache<QString,QVariantMap> cache(1024*1024);return cache;}
QStringList &inventoryOrder(){static QStringList order;return order;}
QVariantMap *cachedContext(const QString &id){
    auto *result=inventory().object(id);auto &order=inventoryOrder();order.removeAll(id);if(result)order.append(id);return result;
}
void rememberContext(const QString &id,const QVariantList &rows,bool root,bool associations,bool complete){
    const QVariantMap record{{"rows",rows},{"rootReady",root},{"associationsReady",associations},{"ready",complete}};
    const int cost=qMax(1,int(QJsonDocument::fromVariant(record).toJson(QJsonDocument::Compact).size()));
    if(cost>inventory().maxCost())return;
    auto &order=inventoryOrder();order.removeIf([](const QString &key){return !inventory().contains(key);});order.removeAll(id);
    while(inventory().size()>=8&&!inventory().contains(id)&&!order.isEmpty())inventory().remove(order.takeFirst());
    if(inventory().insert(id,new QVariantMap(record),cost)){order.removeIf([](const QString &key){return !inventory().contains(key);});order.append(id);}
}
QVariantList &catalogInventory(){static QVariantList rows;return rows;}
struct CatalogDemand {
    std::shared_ptr<std::atomic_bool> cancel;
    quint64 generation=0,completedGeneration=0;
    bool running=false;
    bool complete=false;
    bool metadataReady=false;
    bool failed=false;
};
CatalogDemand &catalogDemand(){static CatalogDemand value;return value;}
FileShellCommands::QueryBackend &catalogBackendForTesting(){static FileShellCommands::QueryBackend backend;return backend;}
FileShellCommands::QueryBackend &submenuBackendForTesting(){static FileShellCommands::QueryBackend backend;return backend;}
QCache<QString,QVariantList> &submenuSnapshots(){static QCache<QString,QVariantList> cache(512*1024);return cache;}
QVariantList retainContextArtwork(QVariantList incoming,const QVariantList &prior){
    QHash<QString,QVariantMap> previous;
    for(const auto &value:prior){const auto row=value.toMap();const auto id=row.value("id").toString();if(!id.isEmpty())previous.insert(id,row);}
    for(auto &value:incoming){auto row=value.toMap();const auto old=previous.value(row.value("id").toString());if(old.isEmpty())continue;
        FileShellCommands::fillMissingArtwork(row,old);
        value=row;
    }
    return incoming;
}
void mergeCatalog(const QVariantList &rows){
    auto &catalog=catalogInventory();QHash<QString,int> positions;for(int i=0;i<catalog.size();++i)positions.insert(catalog[i].toMap().value("id").toString(),i);
    int bytes=int(QJsonDocument::fromVariant(catalog).toJson(QJsonDocument::Compact).size());
    for(const auto &value:rows){const auto id=value.toMap().value("id").toString();if(id.isEmpty())continue;
        if(positions.contains(id)){
            const auto index=positions[id];auto prior=catalog[index].toMap(),enriched=prior;const auto incoming=value.toMap();
            if(incoming.value("commonChoice").toBool())enriched.insert("commonChoice",true);
            const auto sources=ShellRegistrationCatalog::mergeSources(prior.value("sources").toList(),incoming.value("sources").toList());
            if(!sources.isEmpty())enriched.insert("sources",sources);
            // Context rows can arrive before the registered catalogue.
            if(prior.value("registeredType").toString().isEmpty()&&!incoming.value("registeredType").toString().isEmpty())
                enriched.insert("registeredType",incoming.value("registeredType"));
            FileShellCommands::fillMissingArtwork(enriched,incoming);
            if(enriched!=prior){const int oldCost=QJsonDocument::fromVariant(prior).toJson(QJsonDocument::Compact).size(),newCost=QJsonDocument::fromVariant(enriched).toJson(QJsonDocument::Compact).size();
                if(bytes+newCost-oldCost<=1024*1024){catalog[index]=enriched;bytes+=newCost-oldCost;}}
            continue;
        }
        const int cost=int(QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact).size());
        if(catalog.size()>=2048||bytes+cost>1024*1024)break;positions.insert(id,catalog.size());catalog.append(value);bytes+=cost;
    }
}
std::atomic_int invocations{0};
QSet<FileShellCommands *> &commandOwners(){static QSet<FileShellCommands *> values;return values;}
#ifdef Q_OS_WIN
std::unique_ptr<ShellAssociationObserver> &associationObserver(){static std::unique_ptr<ShellAssociationObserver> observer;return observer;}
void associationsChanged(){
    auto &demand=catalogDemand();if(demand.cancel)demand.cancel->store(true);++demand.generation;
    demand.running=false;demand.completedGeneration=0;
    QList<QPointer<FileShellCommands>> owners;for(auto *owner:commandOwners())owners.append(owner);
    for(const auto &owner:owners)if(owner)emit owner->changed();
    for(const auto &owner:owners)if(owner)owner->refreshCatalog();
}
bool sourceNotificationsReady(){return associationObserver()&&associationObserver()->ready();}
#endif
const QVariantList &applicationCommands(){
    static const QVariantList rows{
        QVariantMap{{"id",FileShellCommands::applicationCommandId("copyPaths")},{"title",QString::fromUtf16(u"\u590d\u5236\u8def\u5f84")},{"glyph","link"},{"applicationCommand",true},{"available",true}},
        QVariantMap{{"id",FileShellCommands::applicationCommandId("openInNewWindow")},{"title",UiText::text("Open in new window")},{"glyph","restore"},{"applicationCommand",true},{"available",true}}
    };return rows;
}
constexpr int nativeHelperIdleMs=1000;
QThreadPool *workers(){static auto *pool=[] {auto *p=new QThreadPool(qApp);p->setObjectName("fileShellCommandWorkers");p->setMaxThreadCount(3);p->setExpiryTimeout(nativeHelperIdleMs);return p;}();return pool;}
QThreadPool *rootPrewarmWorkers(){static auto *pool=[] {auto *p=new QThreadPool(qApp);p->setObjectName("fileShellRootPrewarmWorkers");p->setMaxThreadCount(1);p->setExpiryTimeout(nativeHelperIdleMs);return p;}();return pool;}
QThreadPool *submenuSpeculation(){static auto *pool=[] {auto *p=new QThreadPool(qApp);p->setObjectName("fileShellSubmenuSpeculation");p->setMaxThreadCount(1);p->setExpiryTimeout(nativeHelperIdleMs);return p;}();return pool;}
QThreadPool *associationWorkers(){static auto *pool=[] {auto *p=new QThreadPool(qApp);p->setObjectName("fileShellAssociationWorkers");p->setMaxThreadCount(2);p->setExpiryTimeout(nativeHelperIdleMs);return p;}();return pool;}
QThreadPool *revealWorkers(){static auto *pool=[] {auto *p=new QThreadPool(qApp);p->setObjectName("fileRevealWorkers");p->setMaxThreadCount(4);p->setExpiryTimeout(nativeHelperIdleMs);return p;}();return pool;}
std::atomic_int revealOutstanding{0};
std::atomic_int fingerprintOutstanding{0};
std::atomic_int submenuOutstanding{0};
QSet<QObject *> &fingerprintLaneOwners(){static QSet<QObject *> owners;return owners;}
QThreadPool *speculativeNetworkPathWorkers();
QThreadPool *pathWorkers(const QString &path,FileShellCommands::PathRequestClass requestClass=FileShellCommands::PathRequestClass::Foreground){
    const bool remote=FileLocations::usesNetworkPathLane(path);
    static auto *local=[] {auto *pool=new QThreadPool(qApp);pool->setMaxThreadCount(4);pool->setExpiryTimeout(nativeHelperIdleMs);return pool;}();
    static auto *localInteractive=[] {auto *pool=new QThreadPool(qApp);pool->setObjectName("interactiveLocalPathWorkers");pool->setMaxThreadCount(2);pool->setExpiryTimeout(nativeHelperIdleMs);return pool;}();
    static auto *localReconciliation=[] {auto *pool=new QThreadPool(qApp);pool->setObjectName("reconciliationLocalPathWorkers");pool->setMaxThreadCount(2);pool->setExpiryTimeout(nativeHelperIdleMs);return pool;}();
    static auto *network=[] {auto *pool=new QThreadPool(qApp);pool->setObjectName("foregroundNetworkPathWorkers");pool->setMaxThreadCount(4);pool->setExpiryTimeout(nativeHelperIdleMs);return pool;}();
    static auto *interactiveNetwork=[] {auto *pool=new QThreadPool(qApp);pool->setObjectName("interactiveNetworkPathWorkers");pool->setMaxThreadCount(2);pool->setExpiryTimeout(nativeHelperIdleMs);return pool;}();
    static auto *reconciliationNetwork=[] {auto *pool=new QThreadPool(qApp);pool->setObjectName("reconciliationNetworkPathWorkers");pool->setMaxThreadCount(2);pool->setExpiryTimeout(nativeHelperIdleMs);return pool;}();
    if(requestClass==FileShellCommands::PathRequestClass::Interactive)return remote?interactiveNetwork:localInteractive;
    if(requestClass==FileShellCommands::PathRequestClass::Reconciliation)return remote?reconciliationNetwork:localReconciliation;
    return remote?(requestClass==FileShellCommands::PathRequestClass::Speculative?speculativeNetworkPathWorkers():network):local;
}
QThreadPool *speculativeNetworkPathWorkers(){
    static auto *speculativeNetwork=[] {auto *pool=new QThreadPool(qApp);pool->setObjectName("speculativeNetworkPathWorkers");pool->setMaxThreadCount(2);pool->setExpiryTimeout(nativeHelperIdleMs);return pool;}();
    return speculativeNetwork;
}
struct SharedPathSubscriber {
    QPointer<QObject> owner;
    std::shared_ptr<std::atomic_bool> cancel;
    std::function<void(QVariantMap)> receipt;
    QMetaObject::Connection destructionConnection;
};
struct SharedPathRequest {
    QList<SharedPathSubscriber> subscribers;
    std::shared_ptr<std::atomic_bool> workerCancel;
    ~SharedPathRequest(){for(const auto &subscriber:subscribers)QObject::disconnect(subscriber.destructionConnection);}
};
QHash<QString,std::shared_ptr<SharedPathRequest>> &sharedPathRequests(){static QHash<QString,std::shared_ptr<SharedPathRequest>> values;return values;}
QString sharedPathKey(const QString &operation,const QString &path){
    auto normalized=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    normalized=normalized.toCaseFolded();
#endif
    return operation+QChar::Null+normalized;
}
std::shared_ptr<std::atomic_bool> coalescedPathRequest(const QString &operation,const QString &path,QThreadPool *pool,
        QObject *owner,FilePathRequest::Work work,FilePathRequest::Receipt receipt){
    auto cancel=std::make_shared<std::atomic_bool>(false);
    if(!owner||!receipt||QThread::currentThread()!=qApp->thread()||owner->thread()!=qApp->thread()){
        cancel->store(true);if(owner&&receipt)QMetaObject::invokeMethod(owner,[receipt]{receipt({{"ok",false},{"stage","request-owner"}});},Qt::QueuedConnection);return cancel;
    }
    const auto key=sharedPathKey(operation,path);auto request=sharedPathRequests().value(key);
    if(request&&request->workerCancel&&
       std::all_of(request->subscribers.cbegin(),request->subscribers.cend(),[](const auto &subscriber){return !subscriber.owner||subscriber.cancel->load();})){
        request->workerCancel->store(true);
        for(const auto &subscriber:request->subscribers)QObject::disconnect(subscriber.destructionConnection);
        request->subscribers.clear();
        sharedPathRequests().remove(key);request.reset();
    }
    if(request&&request->subscribers.size()>=64)return FilePathRequest::start(pool,owner,std::move(work),std::move(receipt));
    if(!request){request=std::make_shared<SharedPathRequest>();sharedPathRequests().insert(key,request);}
    request->subscribers.append({owner,cancel,std::move(receipt),{}});
    const std::weak_ptr<SharedPathRequest> weakRequest=request;
    request->subscribers.last().destructionConnection=QObject::connect(owner,&QObject::destroyed,qApp,[weakRequest,cancel,key]{
        cancel->store(true);const auto request=weakRequest.lock();if(!request)return;
        const bool abandoned=std::all_of(request->subscribers.cbegin(),request->subscribers.cend(),[](const auto &subscriber){return !subscriber.owner||subscriber.cancel->load();});
        if(abandoned&&request->workerCancel){request->workerCancel->store(true);if(sharedPathRequests().value(key)==request)sharedPathRequests().remove(key);}
    });
    if(request->workerCancel)return cancel;
    request->workerCancel=FilePathRequest::start(pool,qApp,std::move(work),[key,request](QVariantMap result){
        if(sharedPathRequests().value(key)==request)sharedPathRequests().remove(key);
        for(const auto &subscriber:request->subscribers)QObject::disconnect(subscriber.destructionConnection);
        for(auto &subscriber:request->subscribers)if(subscriber.owner&&!subscriber.cancel->load()&&subscriber.receipt)subscriber.receipt(result);
    });
    return cancel;
}
QVariantMap call(QVariantMap request,const std::shared_ptr<std::atomic_bool> &cancel,int timeout,
                std::function<void(QVariantMap)> frame={}){
    if(cancel->load())return {};
    QString name=QString::fromLatin1(ApplicationInfo::product);
#ifdef Q_OS_WIN
    name+=".exe";
#endif
    QProcess child;QElapsedTimer clock;clock.start();
    const auto operation=request.value("operation").toString();
    qint64 launchMs=-1,startedMs=-1;
    const auto retire=qScopeGuard([&]{
        const auto cleanupAt=clock.elapsed();
        BackgroundProcess::retire(child);
        if((operation=="list"||operation=="catalog")&&clock.elapsed()>=250)
            qInfo()<<"shell-helper-finished operation"<<operation<<"request"<<request.value("querySequence")
                <<"elapsed-ms"<<clock.elapsed()<<"launch-ms"<<launchMs<<"started-ms"<<startedMs
                <<"cleanup-ms"<<clock.elapsed()-cleanupAt<<"cancelled"<<cancel->load()<<"process-state"<<child.state();
    });
    if(request.value("systemProperties").toBool()){
        if(!BackgroundProcess::prepareNativeDialog(child))return {};
    }else if(operation=="list"||operation=="invoke"||operation=="invokeStaticSource"||operation=="sourceHandlers"||operation=="listSource"||operation=="invokeSource"||operation=="catalog"||operation=="associations"||operation=="revealSelection"){
        if(!BackgroundProcess::prepareShellExtensions(child,operation=="invoke"||operation=="invokeStaticSource"||operation=="invokeSource"))return {};
    }else BackgroundProcess::prepare(child);
    QStringList helperArguments{QStringLiteral("--file-shell-host")};
#ifdef Q_OS_LINUX
    // Only requests that do not launch user applications or modify state may
    // use the disposable read supervisor. Network resolution can show a mount
    // dialog, and open/invoke/update operations intentionally stay outside.
    static const QSet<QString> supervisedReads{
        "list","catalog","associations","creationTypes","browserLocation",
        "inspectEntry","shortcutInspect","shareInspect","volumeSnapshot",
        "imagePreview","imageMetadata","imageMetadataBatch","thumbnail",
        "thumbnailBatch","artwork","artworkCatalog"
    };
    if(supervisedReads.contains(operation)){
        helperArguments={QStringLiteral("--file-shell-read-supervisor"),QString::number(QCoreApplication::applicationPid())};
        child.setProperty("linuxShellSupervisor",true);
    }
#endif
    child.start(QDir(QCoreApplication::applicationDirPath()).filePath(name),helperArguments);
    launchMs=clock.elapsed();
    if(!child.waitForStarted(qMin(timeout,5000)))return {};
    startedMs=clock.elapsed();if(cancel->load())return {};
    static const bool attributeHelper=qEnvironmentVariableIsSet("FRAME_WORKLOAD_HELPER_ATTRIBUTION");
    if(attributeHelper){
        const auto directory=request.value("directory").toString();
        const auto extension=(operation=="imagePreview"||operation=="thumbnail")
            ?QFileInfo(directory).suffix().left(12).toLower():QString();
        qInfo().noquote()<<"owned-shell-helper"<<child.processId()<<QDateTime::currentMSecsSinceEpoch()<<operation<<extension;
        if(operation=="imagePreview"||operation=="thumbnail")
            qInfo().noquote()<<"owned-shell-image-demand"<<child.processId()<<"side"<<request.value("side").toInt();
        else if(operation=="thumbnailBatch"){
            QHash<QString,int> formats;
            for(const auto &item:request.value("items").toList()){
                const auto suffix=QFileInfo(item.toMap().value("path").toString()).suffix().left(12).toLower();
                ++formats[suffix];
            }
            qInfo().noquote()<<"owned-shell-batch-demand"<<child.processId()<<"parallel"<<request.value("parallel").toInt()<<formats;
        }
    }
    child.write(QJsonDocument::fromVariant(request).toJson(QJsonDocument::Compact));child.closeWriteChannel();
    QByteArray output,errors;QVariantMap streamed;FileImagePreview::Receiver imageReceiver;
    int frames=0;const int frameLimit=(operation=="list"||operation=="catalog")?3:request.value("items").toList().size()+1;
    const auto receive=[&]{
        if(operation=="imagePreview"){
            char chunk[16384];
            while(child.bytesAvailable()>0){const auto count=child.read(chunk,sizeof(chunk));if(count<=0||!imageReceiver.append(chunk,count))return false;}
        }else output+=child.readAllStandardOutput();
        errors+=child.readAllStandardError();
        if(frame){
            qsizetype end=0;
            while((end=output.indexOf('\n'))>=0){
                 const int limit=operation=="list"||(operation=="catalog"&&frames>0)?4*1024*1024:operation=="catalog"?768*1024+256:768*1024;
                 if(end>limit||++frames>frameLimit)return false;
                const auto bytes=output.left(end);output.remove(0,end+1);QJsonParseError error;
                const auto parsed=QJsonDocument::fromJson(bytes,&error);
                if(error.error!=QJsonParseError::NoError||!parsed.isObject())return false;
                auto row=parsed.object().toVariantMap();if(operation!="list")clock.restart();
                if(operation=="list"&&row.value("phase")=="root"&&clock.elapsed()>=250)
                    qInfo()<<"shell-context-root elapsed-ms"<<clock.elapsed()<<"request"<<request.value("querySequence")<<"selection-count"<<request.value("paths").toStringList().size()
                        <<"resolve-ms"<<row.value("resolveMs",-1).toInt()<<"query-ms"<<row.value("queryMs",-1).toInt()
                        <<"project-ms"<<row.value("projectMs",-1).toInt();
                if(operation=="list"&&row.value("phase")=="root")for(const auto &value:row.value("rows").toList()){
                    const auto item=value.toMap();qInfo()<<"shell-root-receipt"<<"request"<<request.value("querySequence")<<"id"<<item.value("id").toString()<<"enabled"<<item.value("enabled").toBool()<<"artwork-source"<<item.value("artworkProbe").toString()<<"icon"<<!item.value("icon").toString().isEmpty();
                }
                if(row.value("done").toBool())streamed=row;else frame(std::move(row));
            }
        }
        const int outputLimit=operation=="imagePreview"?FileImagePreview::MaximumReply:operation=="creationTypes"?8*1024*1024:
            (operation=="inspectEntry"||operation=="revealSelection"||operation=="openDefault")?65536:4*1024*1024;
        return output.size()<=outputLimit&&errors.size()<=1024*1024;
    };
    while(child.state()!=QProcess::NotRunning){
        child.waitForReadyRead(30);
        if(!receive()||cancel->load()||clock.elapsed()>timeout)return {};
    }
    if(!receive()||child.exitStatus()!=QProcess::NormalExit)return {};
    if(frame)return output.trimmed().isEmpty()?streamed:QVariantMap();
    if(operation=="imagePreview"){
        QSize source;auto image=imageReceiver.finish(&source);if(image.isNull())return {};
        return {{"rasterImage",QVariant::fromValue(std::move(image))},{"sourceSize",source}};
    }
    QJsonParseError error;const auto document=QJsonDocument::fromJson(output,&error);
    return error.error==QJsonParseError::NoError&&document.isObject()?document.object().toVariantMap():QVariantMap();
}
QVariantMap readOnlySessionCall(const QVariantMap &payload,const std::shared_ptr<std::atomic_bool> &cancel,int timeout,std::function<bool(QVariantMap)> receiveFrame={}){
    if(cancel->load())return {};
    struct Session {QProcess *child=nullptr;QByteArray output;};
    thread_local Session session;
    const auto retire=[&]{
        if(session.child)BackgroundProcess::retire(*session.child);
        delete session.child;session.child=nullptr;session.output.clear();
    };
    if(!session.child||session.child->state()==QProcess::NotRunning){
        if(session.child)retire();
        QString name=QString::fromLatin1(ApplicationInfo::product);
#ifdef Q_OS_WIN
        name+=".exe";
#endif
        const auto executable=QDir(QCoreApplication::applicationDirPath()).filePath(name);
        const auto startChild=[&](bool guardian){
            session.child=new QProcess;BackgroundProcess::prepare(*session.child);
            QObject::connect(QThread::currentThread(),&QThread::finished,session.child,[child=session.child]{
                BackgroundProcess::retire(*child);delete child;
            },Qt::DirectConnection);
#ifdef Q_OS_LINUX
            if(guardian){
                session.child->setProperty("linuxShellSupervisor",true);
                session.child->start(executable+QStringLiteral("-session"),
                    {QString::number(QCoreApplication::applicationPid()),executable});
            }else session.child->start(executable,{"--file-shell-artwork-host"});
#else
            Q_UNUSED(guardian)
            session.child->start(executable,{"--file-shell-artwork-host"});
#endif
            return session.child->waitForStarted(5000);
        };
#ifdef Q_OS_LINUX
        if(!startChild(true)){
            const bool unavailable=!cancel->load()&&session.child->state()==QProcess::NotRunning&&
                session.child->error()==QProcess::FailedToStart;
            retire();if(!unavailable)return {};
            qWarning()<<"Native session guardian failed to start; using direct helper"<<executable;
            if(!startChild(false)){retire();return {};}
        }
#else
        if(!startChild(false)){retire();return {};}
#endif
    }
    if(qEnvironmentVariableIsSet("FRAME_WORKLOAD_HELPER_ATTRIBUTION"))
        qInfo().noquote()<<"owned-shell-helper"<<session.child->processId()<<QDateTime::currentMSecsSinceEpoch()<<payload.value("operation").toString();
    auto request=QJsonDocument::fromVariant(payload).toJson(QJsonDocument::Compact);
    request.append('\n');if(request.size()>4*1024*1024||session.child->write(request)!=request.size()||!session.child->waitForBytesWritten(5000)){retire();return {};}
    QElapsedTimer clock;clock.start();
    while(!cancel->load()&&clock.elapsed()<timeout){
        session.output+=session.child->readAllStandardOutput();const auto end=session.output.indexOf('\n');
        if(end>=0){
            if(end>4*1024*1024){retire();return {};}
            const auto frame=session.output.left(end);session.output.remove(0,end+1);QJsonParseError error;
            const auto document=QJsonDocument::fromJson(frame,&error);
            if(error.error!=QJsonParseError::NoError||!document.isObject()){retire();return {};}
            auto result=document.object().toVariantMap();result.insert("helperPid",session.child->processId());
            if(receiveFrame&&result.value("phase")=="batch"){
                if(!receiveFrame(std::move(result))){retire();return {};}
                continue;
            }
            return result;
        }
        if(session.output.size()>4*1024*1024||session.child->state()==QProcess::NotRunning){retire();return {};}
        session.child->waitForReadyRead(qMin(25,timeout-int(clock.elapsed())));
    }
    retire();return {};
}
}
void FileShellCommands::selectPaths(QVariantMap request,QObject *owner,std::function<void(QVariantMap)> complete){
    if(!owner)return;
    auto *child=new QProcess(qApp);
    child->setStandardErrorFile(QProcess::nullDevice());
    if(!BackgroundProcess::prepareNativeDialog(*child)){child->deleteLater();if(complete)complete({{"ok",false}});return;}
    request["operation"]="selectPaths";request["parentPid"]=qulonglong(QCoreApplication::applicationPid());
    const QPointer<QObject> guard=owner;
    const auto output=std::make_shared<QByteArray>();
    const auto delivered=std::make_shared<bool>(false);
    QElapsedTimer selectionClock;selectionClock.start();
    QObject::connect(owner,&QObject::destroyed,child,&QProcess::kill);
    QObject::connect(qApp,&QCoreApplication::aboutToQuit,child,&QProcess::kill);
    QObject::connect(child,&QProcess::started,child,[child,guard,request]{
        if(!guard){child->kill();return;}
        guard->setProperty("nativeSelectionProcessId",qulonglong(child->processId()));
        auto frame=QJsonDocument::fromVariant(request).toJson(QJsonDocument::Compact);frame.append('\n');
        child->write(frame);child->closeWriteChannel();
    });
    QObject::connect(child,&QProcess::readyReadStandardOutput,child,[child,guard,output,delivered,complete,selectionClock]{
        output->append(child->readAllStandardOutput());
        if(output->size()>4*1024*1024){child->kill();return;}
        const auto end=output->indexOf('\n');if(end<0||*delivered)return;
        const auto json=QJsonDocument::fromJson(output->left(end));if(!json.isObject()){child->kill();return;}
        *delivered=true;const auto result=json.object().toVariantMap();
        const auto timing=result.value("selectionTiming").toMap();
        const auto helperStart=timing.value("helperStartTickMs").toLongLong();
        const auto helperEnd=timing.value("helperEndTickMs").toLongLong();
        const auto startTick=selectionClock.msecsSinceReference();
        const auto elapsed=selectionClock.elapsed();
        qInfo()<<"native-file-selection elapsed-ms"<<elapsed<<"helper-start-ms"<<(helperStart?helperStart-startTick:-1)
               <<"delivery-ms"<<(helperEnd?elapsed-(helperEnd-startTick):-1)
               <<"phases"<<timing<<"result-count"<<result.value("paths").toStringList().size();
        // The native dialog and COM apartment have already retired. Do not
        // hold the caller's input lease while the disposable host exits.
        child->kill();if(guard&&complete)complete(result);
    });
    QObject::connect(child,&QProcess::errorOccurred,child,[child,guard,delivered,complete](QProcess::ProcessError error){
        if(error==QProcess::FailedToStart){if(!*delivered&&guard&&complete)complete({{"ok",false}});child->deleteLater();}
    });
    QObject::connect(child,&QProcess::finished,child,[child,guard,delivered,complete](int,QProcess::ExitStatus){
        if(!*delivered&&guard&&complete)complete({{"ok",false}});child->deleteLater();
    });
    QString name=QString::fromLatin1(ApplicationInfo::product);
#ifdef Q_OS_WIN
    name+=".exe";
#endif
    child->start(QDir(QCoreApplication::applicationDirPath()).filePath(name),{"--file-shell-host"});
}
FileShellCommands::FileShellCommands(QObject *parent,QueryBackend backend,QueryBackend associationBackend):QObject(parent),m_querySlot(std::make_shared<QuerySlot>()),m_associationSlot(std::make_shared<QuerySlot>()),m_prewarmSlot(std::make_shared<QuerySlot>()),m_queryBackend(std::move(backend)),m_associationBackend(std::move(associationBackend)),m_cancel(std::make_shared<std::atomic_bool>(false)){
    m_preferencesRoot=RuntimePaths::userConfigDirectory();
    m_applicationSaved=RuntimePaths::userData("fileBrowser/applicationCommands",&m_applicationStorageOkay).toMap();
    m_saved=RuntimePaths::userData(storageKey(),&m_storageOkay).toMap();
    // Re-key saved logical commands when their canonical identity changes.
    // Source-qualified and grouped descriptors retain their own identity.
    if(m_storageOkay){auto migrated=m_saved;
        for(auto it=m_saved.cbegin();it!=m_saved.cend();++it){auto row=it.value().toMap();const auto verb=row.value("verb").toString();bool numeric=false;verb.toUInt(&numeric);
#ifdef Q_OS_WIN
            if(row.contains("staticSource")&&row.value("groupPath").toStringList().isEmpty()){
                const auto source=row.value("staticSource").toMap();const auto oldLogical=row.value("logicalId").toString();
                if(source.value("choiceId").toString()==it.key()&&source.value("sourceVerb").toString().compare(verb,Qt::CaseInsensitive)==0&&ShellRegistrationCatalog::usableStaticSource(source,oldLogical)){
                    const auto id=commandId(verb,{},row.value("title").toString());migrated.remove(it.key());row.remove("staticSource");row.remove("logicalId");row.insert("id",id);
                    if(!migrated.contains(id))migrated.insert(id,row);continue;
                }
            }
#endif
            bool canonicalize=numeric;
#ifdef Q_OS_WIN
            canonicalize|=!verb.isEmpty()&&row.value("groupPath").toStringList().isEmpty()&&!row.contains("staticSource");
#endif
            if(!canonicalize)continue;const auto id=commandId(verb,row.value("parents").toStringList(),row.value("title").toString());
            if(id!=it.key()){migrated.remove(it.key());row.insert("id",id);if(!migrated.contains(id))migrated.insert(id,row);}}
        if(migrated!=m_saved&&RuntimePaths::setUserData(storageKey(),migrated))m_saved=migrated;
    }
    const auto initialized=storageKey()+"/openWithInitialized";
    if(m_storageOkay&&!RuntimePaths::userData(initialized).toBool()){
        const QStringList path{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};
        const auto id=commandId("@group",path,{});
        auto next=m_saved;next.insert(id,QVariantMap{{"id",id},{"title",path.first()},{"groupPath",path},{"openWith",true}});
        if(RuntimePaths::setUserData(storageKey(),next)){m_saved=next;RuntimePaths::setUserData(initialized,true);}
    }
    m_catalogRows=catalogInventory();commandOwners().insert(this);
#ifdef Q_OS_WIN
    if(!m_queryBackend&&!associationObserver()){
        associationObserver()=std::make_unique<ShellAssociationObserver>(associationsChanged);
        static const auto shutdown=QObject::connect(qApp,&QCoreApplication::aboutToQuit,qApp,[]{associationObserver().reset();});Q_UNUSED(shutdown);
    }
    if(!m_queryBackend&&(!catalogDemand().complete||catalogDemand().completedGeneration==0))refreshCatalog();
#else
    if(!m_queryBackend&&!catalogDemand().complete)refreshCatalog();
#endif
}
FileShellCommands::~FileShellCommands(){
    commandOwners().remove(this);m_cancel->store(true);m_querySlot->clear();m_associationSlot->clear();m_prewarmSlot->clear();
    // The cold catalogue is application-scoped. A FilesPage can be replaced
    // during startup or tab/window migration; cancelling here immediately
    // starts the same isolated helper again for the replacement owner.
}
void FileShellCommands::publishCatalog(const QVariantList &rows){
    mergeCatalog(rows);QList<QPointer<FileShellCommands>> changed;
    for(auto *owner:commandOwners())if(owner->m_catalogRows!=catalogInventory()){
        owner->m_catalogRows=catalogInventory();changed.append(owner);
    }
    for(const auto &owner:changed)if(owner)emit owner->changed();
}
void FileShellCommands::publishChoices(const QVariantMap &saved,bool application){
    QList<QPointer<FileShellCommands>> owners;for(auto *owner:commandOwners())if(owner->m_preferencesRoot==m_preferencesRoot)owners.append(owner);
    for(const auto &owner:owners)if(owner){if(application)owner->m_applicationSaved=saved;else owner->m_saved=saved;emit owner->changed();}
}
bool FileShellCommands::validNativePath(const QString &path){return path.size()<=32768&&!path.contains('\0')&&!path.contains("://")&&QDir::isAbsolutePath(path);}
QString FileShellCommands::applicationCommandId(const QString &name){return commandId("@application:"+name,{},{});}
QString FileShellCommands::commandId(const QString &verb,const QStringList &parents,const QString &title){
    bool numeric=false;verb.toUInt(&numeric);
#ifdef Q_OS_WIN
    // Windows Shell verbs and registry keys are case-insensitive; preserve the
    // provider's spelling for invocation, but not in the logical menu identity.
    const auto identity=verb.toCaseFolded();
#else
    const auto identity=verb;
#endif
    const auto value=QJsonDocument::fromVariant(QVariantList{identity,parents,verb.isEmpty()||numeric?title:QString()}).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(value,QCryptographicHash::Sha256).toHex());
}
bool FileShellCommands::builtIn(const QVariantMap &row){
    static const QSet<QString> verbs{"copy","cut","paste","pastelink","copyaspath","delete","rename","properties","newfolder","new","open","opennewwindow"};
    if(verbs.contains(row.value("verb").toString().toLower()))return true;
    QStringList labels=row.value("parents").toStringList();labels.append(row.value("title").toString());
    for(auto label:labels){label.remove('&');label.remove(QRegularExpression("\\s*\\([A-Za-z]\\)\\s*$"));label=label.trimmed();if(label.contains("7-zip",Qt::CaseInsensitive)||label.contains("7zip",Qt::CaseInsensitive)||label.compare("New",Qt::CaseInsensitive)==0||label==QString::fromUtf16(u"\u65b0\u5efa"))return true;}
    return false;
}
QVariantList FileShellCommands::menuRows(const QVariantList &rows){
    QVariantList roots;
    const auto &openWithId=openWithGroupId();
    const auto insert=[&](auto &&self,QVariantList &level,const QVariantMap &leaf,const QStringList &path,int depth)->void{
        if(depth==path.size()){
            const auto id=leaf.value("id");
            for(int index=0;index<level.size();++index)if(level[index].toMap().value("id")==id){
                auto merged=level[index].toMap();for(auto it=leaf.cbegin();it!=leaf.cend();++it)merged.insert(it.key(),it.value());
                level[index]=merged;return;
            }
            level.append(leaf);return;
        }
        const auto prefix=path.mid(0,depth+1);const auto id=commandId("@group",prefix,{});int position=-1;
        for(int i=0;i<level.size();++i)if(level[i].toMap().value("id")==id){position=i;break;}
        QVariantMap group=position<0?QVariantMap{{"id",id},{"title",path[depth]},{"groupPath",prefix},{"enabled",true}}:level[position].toMap();
        if(leaf.value("available").toBool())group.insert("available",true);
        if(id==openWithId||leaf.value("openWith").toBool())group.insert("openWith",true);
        const auto icons=leaf.value("parentIcons").toStringList();if(depth<icons.size())group.insert("icon",icons[depth]);
        auto children=group.value("children").toList();self(self,children,leaf,path,depth+1);group.insert("children",children);
        if(position<0)level.append(group);else level[position]=group;
    };
    for(const auto &value:rows){auto row=value.toMap();
        // Older saved group descriptors predate category metadata. Derive the
        // owned category from its stable group identity even before discovery,
        // so a pending row cannot migrate between the two menu insertion slots.
        if(row.value("id").toString()==openWithId&&!row.value("groupPath").toStringList().isEmpty())row.insert("openWith",true);
        insert(insert,roots,row,row.value("parents").toStringList(),0);
    }
    return roots;
}
bool FileShellCommands::isChosen(const QString &id)const{
    for(const auto &value:applicationCommands())if(value.toMap().value("id")==id)return m_applicationSaved.value(id,true).toBool();
    if(m_saved.contains(id))return true;
    for(const auto &value:m_saved){const auto row=value.toMap();const auto path=row.value("parents").toStringList();
        if(!path.isEmpty()&&commandId("@group",path.mid(0,1),{})==id)return true;
    }return false;
}
bool FileShellCommands::showOpenOnHover()const{
    return m_applicationSaved.value(applicationCommandId("openInNewWindowOnHover"),false).toBool();
}
bool FileShellCommands::setShowOpenOnHover(bool enabled){
    if(m_preferencesRoot!=RuntimePaths::userConfigDirectory()||!m_applicationStorageOkay)return false;
    auto next=m_applicationSaved;next.insert(applicationCommandId("openInNewWindowOnHover"),enabled);
    if(!RuntimePaths::setUserData("fileBrowser/applicationCommands",next))return false;
    publishChoices(next,true);return true;
}
QStringList FileShellCommands::menuOrder(const QStringList &visible){
    const auto saved=RuntimePaths::userData("fileBrowser/contextMenuOrder");const auto record=saved.toMap();const bool current=record.value("schema").toInt()==2;
    auto order=current?record.value("order").toStringList():saved.toStringList();
    if(order.size()>4096)order.clear();
    order.removeIf([](const QString &id){return id.isEmpty()||id.size()>256;});
    if(!current)order.removeIf([](const QString &id){return id.startsWith("@separator:");});
    order.removeDuplicates();QString following;
    // New identities inherit their offered boundary, not the end of an old
    // order. Legacy divider markers had no independent persisted positions.
    for(auto it=visible.crbegin();it!=visible.crend();++it){const auto &id=*it;if(id.isEmpty()||id.size()>256)continue;
        if(!order.contains(id)&&order.size()<4096){const int next=following.isEmpty()?-1:order.indexOf(following);order.insert(next<0?order.size():next,id);}following=id;
    }
    return order;
}
bool FileShellCommands::saveMenuOrder(const QStringList &visible){
    if(visible.size()>4096)return false;QSet<QString> unique;
    for(const auto &id:visible){if(id.isEmpty()||id.size()>256||unique.contains(id))return false;unique.insert(id);}
    auto order=menuOrder(visible);int position=0;
    // Replace only the currently offered slots; unavailable/unchecked rows stay.
    for(auto &id:order)if(unique.contains(id))id=visible.value(position++);
    return RuntimePaths::setUserData("fileBrowser/contextMenuOrder",QVariantMap{{"schema",2},{"order",order}});
}
QVariantList FileShellCommands::choices(bool includeSpecial)const{
    QVariantList available=applicationCommands();for(const auto &value:m_catalogRows){auto row=value.toMap();if(row.value("default").toBool()||(!includeSpecial&&!row.value("commonChoice").toBool()))continue;
        row.insert("available",true);
        available.append(row);
    }
    auto roots=menuRows(available);QSet<QString> present;for(const auto &value:roots)present.insert(value.toMap().value("id").toString());
    for(auto it=m_saved.cbegin();it!=m_saved.cend();++it){auto row=it.value().toMap();const auto parents=row.value("parents").toStringList();
        if(!parents.isEmpty()){row={{"id",commandId("@group",parents.mid(0,1),{})},{"title",parents.first()},{"groupPath",parents.mid(0,1)}};}
        const auto id=row.value("id").toString();if(present.contains(id))continue;row.insert("available",false);roots.append(row);present.insert(id);
    }return roots;
}
void FileShellCommands::setContext(QString directory,QStringList paths,QList<bool> folders,bool speculative){
    const auto reject=[this]{if(m_contextId.isEmpty()&&m_failed)return;m_cancel->store(true);m_contextId.clear();m_context.clear();m_rows.clear();m_ready=false;m_associationsReady=false;m_rootReady=false;m_failed=true;++m_generation;emit changed();};
    if(paths.size()>10000||(!folders.isEmpty()&&folders.size()!=paths.size())||!directory.isEmpty()&&!validNativePath(directory)){reject();return;}
    qsizetype characters=directory.size();for(const auto &path:paths){characters+=path.size();if(!validNativePath(path)||characters>1024*1024){reject();return;}}
    QList<QPair<QString,bool>> entries;entries.reserve(paths.size());for(int i=0;i<paths.size();++i)entries.append({paths[i],folders.value(i)});
    std::sort(entries.begin(),entries.end(),[](const auto &a,const auto &b){return a.first<b.first;});paths.clear();QList<bool> orderedFolders;
    for(const auto &entry:entries)if(paths.isEmpty()||paths.last()!=entry.first){paths.append(entry.first);if(!folders.isEmpty())orderedFolders.append(entry.second);}
    QVariantMap context{{"directory",directory},{"paths",paths}};if(!folders.isEmpty()){
        QVariantList values;values.reserve(orderedFolders.size());for(const bool folder:orderedFolders)values.append(folder);context.insert("folders",values);
    }
    const auto serialized=QJsonDocument::fromVariant(context).toJson(QJsonDocument::Compact);if(serialized.size()>1024*1024-128){reject();return;}
    const auto id=QString::fromLatin1(QCryptographicHash::hash(serialized,QCryptographicHash::Sha256).toHex());
    if(id==m_contextId){
        if(!speculative&&m_fallbackPrewarmState&&!m_ready){
            // The worker and the foreground race to claim a queued fallback.
            // A running worker keeps its progress; only an unstarted job moves.
            int queued=0;
            if(m_fallbackPrewarmState->compare_exchange_strong(queued,2)){
                m_cancel->store(true);m_cancel=std::make_shared<std::atomic_bool>(false);
                m_prewarmSlot->clear();m_fallbackPrewarmState.reset();m_inFlight=false;++m_generation;
            }
        }
        if(!speculative&&m_queued)m_queuedSpeculative=false;
        if(!speculative&&!m_inFlight&&!m_queued&&!m_ready)query();return;
    }
    // Retire obsolete discovery work instead of making the newest selection
    // queue behind an unrelated shell extension's timeout.
    m_cancel->store(true);m_cancel=std::make_shared<std::atomic_bool>(false);
    m_prewarmSlot->clear();m_fallbackPrewarmState.reset();m_inFlight=false;m_queued=false;
    m_contextId=id;m_context=context;m_knownRows=knownContextRows(paths,orderedFolders);++m_generation;m_failed=false;
    if(const auto *cached=cachedContext(id)){
        m_rows=cached->value("rows").toList();m_catalogRows=catalogInventory();
        m_ready=cached->value("ready",true).toBool();m_associationsReady=cached->value("associationsReady",true).toBool();m_rootReady=cached->value("rootReady",m_ready).toBool();
    }else{m_rows.clear();m_catalogRows=catalogInventory();m_ready=false;m_associationsReady=false;m_rootReady=false;}
    emit changed();
    if(m_queued||m_inFlight)return;m_queued=true;m_queuedSpeculative=speculative;const auto queuedGeneration=m_generation;QMetaObject::invokeMethod(this,[this,queuedGeneration]{if(queuedGeneration!=m_generation)return;const bool speculative=m_queuedSpeculative;m_queued=false;query(speculative);},Qt::QueuedConnection);
}
void FileShellCommands::refresh(){if(!m_contextId.isEmpty()&&!m_inFlight&&!m_queued)query();}
bool FileShellCommands::catalogueLoading()const{return catalogDemand().running;}
bool FileShellCommands::catalogueReady()const{return catalogDemand().complete;}
bool FileShellCommands::catalogueMetadataReady()const{return catalogDemand().metadataReady;}
bool FileShellCommands::catalogueFailed()const{return catalogDemand().failed;}
void FileShellCommands::setCatalogBackendForTesting(QueryBackend backend){
    auto &demand=catalogDemand();if(demand.cancel)demand.cancel->store(true);
    ++demand.generation;demand.running=false;demand.complete=false;demand.metadataReady=false;demand.failed=false;
    catalogInventory().clear();catalogBackendForTesting()=std::move(backend);
    for(auto *owner:commandOwners())owner->m_catalogRows.clear();
}
void FileShellCommands::refreshCatalog(){
    if(m_queryBackend)return;
    auto &demand=catalogDemand();if(demand.running&&demand.cancel&&!demand.cancel->load())return;
    static const auto shutdown=QObject::connect(qApp,&QCoreApplication::aboutToQuit,qApp,[]{if(catalogDemand().cancel)catalogDemand().cancel->store(true);});
    Q_UNUSED(shutdown)
    demand.running=true;demand.failed=false;const auto generation=++demand.generation;
    const auto cancel=demand.cancel=std::make_shared<std::atomic_bool>(false);
    static auto slot=std::make_shared<QuerySlot>();
    const auto backend=catalogBackendForTesting();
    slot->submit(workers(),[generation,cancel,backend]{
        const QVariantMap request{{"operation","catalog"},{"includeCatalog",true},{"streamCatalog",true}};
        const auto receive=[generation,cancel](QVariantMap frame){
            if(frame.value("phase")!="catalog"||!frame.value("ok").toBool())return;
            QMetaObject::invokeMethod(qApp,[generation,cancel,rows=frame.value("rows").toList()]{
                auto &current=catalogDemand();
                if(cancel->load()||generation!=current.generation||rows.isEmpty())return;
                const bool firstMetadata=!std::exchange(current.metadataReady,true);
                const auto previous=catalogInventory();
                FileShellCommands::publishCatalog(rows);
                if(firstMetadata&&previous==catalogInventory()){
                    QList<QPointer<FileShellCommands>> owners;
                    for(auto *owner:commandOwners())owners.append(owner);
                    for(const auto &owner:owners)if(owner)emit owner->changed();
                }
                qInfo()<<"shell-catalogue-stage"<<"generation"<<generation<<"phase"<<"registered"<<"rows"<<rows.size();
            },Qt::QueuedConnection);
        };
        const auto result=backend?backend(request,cancel,receive):call(request,cancel,8000,receive);
        QMetaObject::invokeMethod(qApp,[generation,cancel,result]{
            auto &current=catalogDemand();if(cancel->load()||generation!=current.generation)return;
            current.running=false;current.failed=!result.value("ok").toBool();
            qInfo()<<"shell-catalogue-stage"<<"generation"<<generation<<"phase"<<"finished"<<"ok"<<!current.failed<<"registered-ready"<<current.metadataReady;
            if(!current.failed){auto rows=result.value("catalog").toList();for(auto &value:rows){auto row=value.toMap();auto sources=row.value("sources").toList();
                for(auto &item:sources){auto source=item.toMap();source.insert("seenGeneration",QVariant::fromValue(generation));item=source;}
                if(!sources.isEmpty()){row.insert("sources",sources);value=row;}}
                current.completedGeneration=generation;publishCatalog(rows);current.complete=true;}
            const auto owners=commandOwners();for(auto *owner:owners)if(owner)emit owner->changed();
        },Qt::QueuedConnection);
    },0);
}
void FileShellCommands::whenContextReady(QObject *owner,std::function<void(bool)> complete,bool associationsOnly,bool rootOnly){
    if(!owner||owner->property("cancelled").toBool())return;if((rootOnly?rootReady():associationsOnly?m_associationsReady:m_ready)||m_failed){complete(true);return;}
    auto *admission=new QObject(owner);const auto generation=m_generation;auto once=std::make_shared<QMetaObject::Connection>();
    *once=connect(this,&FileShellCommands::changed,admission,[this,owner,admission,generation,once,associationsOnly,rootOnly,complete=std::move(complete)]{
        const bool current=generation==m_generation;if(current&&!(rootOnly?rootReady():associationsOnly?m_associationsReady:m_ready)&&!m_failed)return;
        QObject::disconnect(*once);admission->deleteLater();if(!owner->property("cancelled").toBool())complete(current);
    });
}
void FileShellCommands::query(bool speculative){
    if(m_inFlight||m_contextId.isEmpty())return;m_inFlight=true;m_failed=false;const auto generation=m_generation;auto request=m_context;request.insert("operation","list");request.insert("includeCatalog",false);request.insert("streamAssociations",true);
#ifdef Q_OS_WIN
    // Explorer initializes native submenu handlers only when that branch opens.
    // Recursing every branch here lets one extension block all context work.
    request.insert("rootOnly",true);
#endif
    static quint64 sequence=0;request.insert("querySequence",QString::number(++sequence));
    QStringList artwork=m_saved.keys();
    for(const auto &value:m_saved){
        const auto row=value.toMap();auto group=row.value("groupPath").toStringList();
        if(group.isEmpty())group=row.value("parents").toStringList();
        if(!group.isEmpty())artwork.append(commandId("@group",group.mid(0,1),{}));
    }
    artwork.removeDuplicates();request.insert("rootArtwork",artwork);
    if(QJsonDocument::fromVariant(request).toJson(QJsonDocument::Compact).size()>1024*1024)request.remove("rootArtwork");
    const auto cancel=m_cancel;const auto backend=m_queryBackend;QPointer<FileShellCommands> guard(this);
    const auto associationBackend=m_associationBackend;
#ifdef Q_OS_WIN
    const bool independentAssociations=!speculative&&(!backend||bool(associationBackend));
#else
    const bool independentAssociations=!speculative&&bool(associationBackend);
#endif
    const auto selectedPaths=request.value("paths").toStringList();const auto selectedFolders=request.value("folders").toList();
    const bool allFolders=!selectedPaths.isEmpty()&&selectedFolders.size()==selectedPaths.size()&&
        std::all_of(selectedFolders.cbegin(),selectedFolders.cend(),[](const QVariant &v){return v.toBool();});
    if(independentAssociations&&!selectedPaths.isEmpty()&&!allFolders){
        auto associationRequest=m_context;associationRequest.insert("operation","associations");
        m_associationSlot->submit(associationWorkers(),[guard,associationRequest,cancel,generation,associationBackend]{
            if(cancel->load())return;const auto result=associationBackend?associationBackend(associationRequest,cancel,{}):call(associationRequest,cancel,8000);
            QMetaObject::invokeMethod(qApp,[guard,result,generation]{
                if(!guard||generation!=guard->m_generation||guard->m_ready||!result.value("ok").toBool())return;
                guard->m_rows.removeIf([](const QVariant &value){return value.toMap().value("openWith").toBool();});
                for(const auto &value:result.value("rows").toList())if(value.toMap().value("openWith").toBool())guard->m_rows.append(value);
                guard->m_associationsReady=true;emit guard->changed();
            },Qt::QueuedConnection);
        });
    }
    QElapsedTimer queueClock;queueClock.start();
    auto work=[guard,request,cancel,generation,queueClock,backend]{
        if(cancel->load())return;
        const auto queueMs=queueClock.elapsed();if(queueMs>=250)qInfo()<<"shell-context-worker queue-ms"<<queueMs<<"request"<<request.value("querySequence");
        const auto receive=[guard,generation](QVariantMap stage){
        if(!stage.value("ok").toBool()||(stage.value("phase")!="root"&&stage.value("phase")!="associations"&&stage.value("phase")!="catalog"))return;
        QMetaObject::invokeMethod(qApp,[guard,generation,stage]{
            if(!guard||guard->m_generation!=generation)return;
            if(stage.value("phase")=="catalog"){
                publishCatalog(stage.value("rows").toList());return;
            }
            const auto stageRows=retainContextArtwork(stage.value("rows").toList(),guard->m_rows);
            if(stage.value("phase")=="root")guard->m_rows.removeIf([guard](const QVariant &value){return !guard->m_associationsReady||!value.toMap().value("openWith").toBool();});
            else guard->m_rows.removeIf([](const QVariant &value){return value.toMap().value("openWith").toBool();});
            for(const auto &value:stageRows)if(!builtIn(value.toMap())&&!(stage.value("phase")=="root"&&guard->m_associationsReady&&value.toMap().value("openWith").toBool()))guard->m_rows.append(value);
            if(stage.value("phase")=="root")guard->m_rootReady=true;
            if(stage.value("phase")=="associations")guard->m_associationsReady=true;
             if(!guard->m_ready)rememberContext(guard->m_contextId,guard->m_rows,guard->m_rootReady,guard->m_associationsReady,false);
             if(stage.value("phase")=="root"){
                 QVariantList artwork;
                 for(const auto &value:stageRows){
                     const auto row=value.toMap();
                     if(!builtIn(row)&&!row.value("default").toBool()&&(!row.value("icon").toString().isEmpty()||!row.value("parentIcons").toStringList().isEmpty()))artwork.append(value);
                 }
                 if(!artwork.isEmpty())publishCatalog(artwork);
                 if(!guard||guard->m_generation!=generation)return;
             }
             emit guard->changed();
        },Qt::QueuedConnection);
    };
        const auto result=backend?backend(request,cancel,receive):call(request,cancel,8000,receive);
        QMetaObject::invokeMethod(qApp,[guard,result,generation]{if(!guard||generation!=guard->m_generation)return;guard->m_inFlight=false;guard->m_fallbackPrewarmState.reset();
            const bool success=result.value("ok").toBool();if(!success){guard->m_failed=true;emit guard->changed();return;}guard->m_failed=false;
            QVariantList rows;for(const auto &value:result.value("rows").toList())if(!builtIn(value.toMap()))rows.append(value);
            QVariantList catalog;for(const auto &value:result.value("catalog",result.value("rows")).toList())if(!builtIn(value.toMap()))catalog.append(value);
            rows=retainContextArtwork(std::move(rows),guard->m_rows);rememberContext(guard->m_contextId,rows,true,true,true);
            const bool changed=!guard->m_ready||guard->m_rows!=rows;guard->m_rows=rows;guard->m_ready=true;guard->m_rootReady=true;guard->m_associationsReady=true;
            publishCatalog(catalog);if(guard&&changed)emit guard->changed();
        },Qt::QueuedConnection);
    };
    if(speculative){
        // 0 = queued, 1 = running, 2 = claimed by foreground promotion.
        const auto state=std::make_shared<std::atomic_int>(0);m_fallbackPrewarmState=state;
        m_prewarmSlot->submit(rootPrewarmWorkers(),[state,work=std::move(work)]() mutable {
            int queued=0;if(state->compare_exchange_strong(queued,1))work();
        });
    }else m_querySlot->submit(workers(),std::move(work));
}
QVariantList FileShellCommands::knownContextRows(const QStringList &paths,const QList<bool> &folders){
    QVariantList rows;
#ifdef Q_OS_WIN
    if(paths.size()==1){
        const auto root=QDir::fromNativeSeparators(paths.first());
        if(root.size()==3&&root[1]==':'&&root[2]=='/'&&FileLocations::isMappedNetworkDrive(root.front())){
            const auto title=QString::fromUtf16(u"\u65ad\u5f00\u8fde\u63a5");
            const QString verb="disconnect";
            rows.append(QVariantMap{{"id",commandId(verb,{},title)},{"title",title},{"verb",verb},{"enabled",true},{"default",true}});
        }
        if(folders.value(0,false))rows.append(systemFileManagerCommand());
    }
#else
    Q_UNUSED(paths);Q_UNUSED(folders);
#endif
    return rows;
}
QVariantMap FileShellCommands::systemFileManagerCommand(){
#ifdef Q_OS_WIN
            const QString verb="@explore-directory",title=systemFileManagerLabel();
            const QStringList parents{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};
            QVariantMap row{{"id",commandId(verb,parents,title)},{"title",title},{"parents",parents},{"verb",verb},{"enabled",true},{"openWith",true}};
            wchar_t windows[MAX_PATH]{};const auto count=GetWindowsDirectoryW(windows,MAX_PATH);
            if(count&&count<MAX_PATH){const auto explorer=QDir::toNativeSeparators(QDir(QString::fromWCharArray(windows)).filePath("explorer.exe"));SHFILEINFOW info{};
                if(SHGetFileInfoW(reinterpret_cast<LPCWSTR>(explorer.utf16()),0,&info,sizeof(info),SHGFI_ICON|SHGFI_SMALLICON)&&info.hIcon){
                    const auto image=QImage::fromHICON(info.hIcon);DestroyIcon(info.hIcon);QByteArray bytes;QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);
                    if(!image.isNull()&&image.save(&buffer,"PNG")&&bytes.size()<=65536)row.insert("icon",QString::fromLatin1(bytes.toBase64()));
                }}
            return row;
#else
    return {{"title",systemFileManagerLabel()},{"themeIcons",QStringList{"system-file-manager","folder"}}};
#endif
}
QVariantList FileShellCommands::chosenRows()const{
    if(m_contextId.isEmpty())return {};
    QVariantList result=m_knownRows;
    if(m_failed&&!m_rootReady&&!m_associationsReady)return result;
    QSet<QString> defaults;
    for(const auto &value:result)defaults.insert(value.toMap().value("id").toString());
    if((m_ready||m_rootReady||m_associationsReady)&&(!m_failed||m_rootReady))for(const auto &value:m_rows){
        const auto row=value.toMap();
        const auto id=row.value("id").toString();
        if(row.value("default").toBool()&&row.value("enabled",true).toBool()&&!defaults.contains(id)){
            result.append(value);defaults.insert(id);
        }
    }
    QSet<QString> emitted=defaults;
    for(auto it=m_saved.cbegin();it!=m_saved.cend();++it){if(defaults.contains(it.key()))continue;auto row=it.value().toMap();
#ifdef Q_OS_WIN
        const auto savedLogicalId=row.value("logicalId",it.key()).toString();
        if(m_ready&&row.contains("staticSource")){
            bool admitted=false;for(const auto &value:m_rows){const auto current=value.toMap();
                if(current.value("id").toString()==savedLogicalId&&current.value("contextAdmitted").toBool()&&current.value("enabled",true).toBool()){admitted=true;break;}}
            if(!admitted){qInfo()<<"shell-static-admission"<<"id"<<savedLogicalId<<"result"<<"vetoed-by-native-root";continue;}
        }
        // Saved choices can predate artwork discovery. The shared completed
        // catalogue owns fresher menu artwork for the same logical command.
        const auto artworkId=savedLogicalId;
        for(const auto &candidate:m_catalogRows){const auto catalog=candidate.toMap();if(catalog.value("id").toString()!=artworkId)continue;
            fillMissingArtwork(row,catalog);break;
        }
        // A single visible preference may cover several registered scopes. Only
        // pre-admit when all matching sources agree on the command; otherwise
        // the native context query remains the authority for this selection.
        if(!m_rootReady&&!m_ready&&!row.contains("staticSource")&&row.value("groupPath").toStringList().isEmpty()&&catalogueReady()&&sourceNotificationsReady()&&catalogDemand().completedGeneration!=0){
            // Only infer a source while waiting for the native root. Once it
            // arrives, fall through to the actual enabled row below: a ready
            // catalogue is not a reason to discard a positive native receipt.
            QVariantMap selected;QString digest;bool ambiguous=false;
            for(const auto &candidate:m_catalogRows){const auto catalog=candidate.toMap();if(catalog.value("id").toString()!=it.key())continue;
                for(const auto &item:catalog.value("sources").toList()){auto source=item.toMap();const auto seen=source.take("seenGeneration").toULongLong();
                    if(seen!=catalogDemand().completedGeneration)continue;
                    if(!ShellRegistrationCatalog::usableStaticSource(source,it.key())){ambiguous=true;break;}
                    if(!ShellRegistrationCatalog::appliesTo(source,m_context))continue;
                    const auto current=source.value("commandDigest").toString();if(!digest.isEmpty()&&digest!=current){ambiguous=true;break;}digest=current;selected=source;
                }break;
            }
            if(!selected.isEmpty()&&!ambiguous){row.insert("staticSource",selected);row.insert("logicalId",it.key());row.insert("provisionalStatic",true);row.insert("enabled",true);row.insert("pending",false);result.append(row);continue;}
        }
        if(row.contains("staticSource")){
            const auto selected=row.value("staticSource").toMap();const auto logicalId=row.value("logicalId").toString();bool verified=false;
            if(catalogueReady()&&sourceNotificationsReady()&&catalogDemand().completedGeneration!=0&&ShellRegistrationCatalog::usableStaticSource(selected,logicalId)&&ShellRegistrationCatalog::appliesTo(selected,m_context))
                for(const auto &candidate:m_catalogRows){const auto catalog=candidate.toMap();if(catalog.value("id").toString()!=logicalId)continue;
                    for(const auto &item:catalog.value("sources").toList()){auto current=item.toMap();const auto seen=current.take("seenGeneration").toULongLong();
                        if(seen==catalogDemand().completedGeneration&&current==selected){verified=true;break;}}if(verified)break;}
            if(verified&&m_ready){
                bool admitted=false;for(const auto &value:m_rows){const auto current=value.toMap();
                if(current.value("id").toString()==logicalId&&current.value("contextAdmitted").toBool()&&current.value("enabled",true).toBool()){auto native=current;fillMissingArtwork(native,row);row=native;admitted=true;break;}}
                if(!admitted){qInfo()<<"shell-static-admission"<<"id"<<logicalId<<"result"<<"vetoed-by-native-root";continue;}
            }
            if(verified){row.insert("enabled",true);row.insert("pending",false);result.append(row);}continue;
        }
#endif
        if(it.key()==openWithGroupId())row.insert("openWith",true);
        if(m_failed&&!m_rootReady&&!row.value("openWith").toBool())continue;
        auto path=row.value("groupPath").toStringList();if(path.isEmpty())path=row.value("parents").toStringList().mid(0,1);
        if(!path.isEmpty()){
            bool found=false;
            for(const auto &candidate:m_rows){const auto current=candidate.toMap();
                if(current.value("groupPath").toStringList()==path&&current.value("contextAdmitted").toBool()){
                    found=true;const auto key=current.value("id").toString();if(!emitted.contains(key)){result.append(current);emitted.insert(key);}continue;
                }
                if(current.value("parents").toStringList().mid(0,path.size())!=path)continue;
                if(!current.value("enabled",true).toBool())continue;found=true;
                const auto key=current.value("id").toString();if(!emitted.contains(key)){result.append(current);emitted.insert(key);}}
            const bool groupReady=row.value("openWith").toBool()?m_associationsReady:(m_rootReady||m_ready);
            // A saved submenu is stable presentation metadata. Admit its root
            // immediately and resolve its children only when that submenu is
            // opened; slow shell extensions must never hold the whole popup.
            if(!found&&!groupReady&&!m_failed){
                const auto groupId=commandId("@group",path,{});
                if(!emitted.contains(groupId)){
                    QVariantMap pending{{"id",groupId},{"title",path.last()},{"groupPath",path},{"enabled",true},{"pending",true}};
                    const auto parentIcons=row.value("parentIcons").toStringList();
                    const auto icon=row.value("groupPath").toStringList()==path?row.value("icon").toString():parentIcons.value(path.size()-1);
                    if(!icon.isEmpty())pending.insert("icon",icon);
                    fillMissingArtwork(pending,commandArtwork(groupId));
                    if(row.value("openWith").toBool())pending.insert("openWith",true);
                    result.append(pending);emitted.insert(groupId);
                }
            }
            continue;
        }
        // A preference is catalogue metadata, not current-selection admission.
        if(!m_ready){
#ifdef Q_OS_WIN
            // This built-in shortcut action is resolved by our own shortcut
            // pipeline, so its applicability is known from the selection and
            // does not depend on a slow Shell extension inventory.
            const auto selected=m_context.value("paths").toStringList();
            const auto folders=m_context.value("folders").toList();
            if(row.value("verb").toString().compare("opencontaining",Qt::CaseInsensitive)==0&&
               selected.size()==1&&(folders.isEmpty()||!folders.first().toBool())&&
               QFileInfo(selected.first()).suffix().compare("lnk",Qt::CaseInsensitive)==0){
                row.insert("enabled",true);row.insert("pending",false);result.append(row);continue;
            }
#endif
            for(const auto &value:m_rows){auto admitted=value.toMap();if(admitted.value("id")==it.key()&&admitted.value("contextAdmitted").toBool()&&admitted.value("enabled",true).toBool()){fillMissingArtwork(admitted,row);result.append(admitted);break;}}
            continue;
        }
        row.insert("enabled",false);row.insert("pending",false);
        if(m_ready){bool applicable=false;for(const auto &candidate:m_rows)if(candidate.toMap().value("id")==it.key()){
            auto native=candidate.toMap();fillMissingArtwork(native,row);row=native;applicable=row.value("enabled",true).toBool();break;}
            if(!applicable)continue;
        }
        result.append(row);
    }
#ifdef Q_OS_WIN
    if(m_ready)result.removeIf([this](const QVariant &value){const auto row=value.toMap();const auto id=row.value("id").toString();
        const auto saved=m_saved.value(id).toMap();const auto source=row.value("staticSource",saved.value("staticSource")).toMap();if(source.isEmpty())return false;
        const auto logical=row.value("logicalId",saved.value("logicalId",id)).toString();for(const auto &native:m_rows){const auto current=native.toMap();
            if(current.value("id").toString()==logical&&current.value("contextAdmitted").toBool()&&current.value("enabled",true).toBool())return false;}
        qInfo()<<"shell-static-admission"<<"id"<<logical<<"result"<<"vetoed-by-native-root";return true;
    });
#endif
    return result;
}
QVariantMap FileShellCommands::commandArtwork(const QString &id)const{
    if(id.isEmpty())return {};
    QVariantMap artwork;
    const auto collect=[&](const QVariantList &rows){
        for(const auto &value:rows){
            const auto row=value.toMap();
            if(row.value("id").toString()==id)fillMissingArtwork(artwork,row);
            const auto parents=row.value("parents").toStringList();
            const auto icons=row.value("parentIcons").toStringList();
            for(qsizetype depth=1;depth<=qMin(parents.size(),icons.size());++depth)
                if(!icons[depth-1].isEmpty()&&commandId("@group",parents.mid(0,depth),{})==id)
                    fillMissingArtwork(artwork,{{"icon",icons[depth-1]}});
        }
    };
    collect(m_rows);collect(m_catalogRows);return artwork;
}
void FileShellCommands::fillMissingArtwork(QVariantMap &row,const QVariantMap &fallback){
    if(row.value("icon").toString().isEmpty()&&!fallback.value("icon").toString().isEmpty())
        row.insert("icon",fallback.value("icon"));
    for(const auto *key:{"parentIcons","themeIcons"}){
        auto icons=row.value(key).toStringList();
        const auto prior=fallback.value(key).toStringList();
        for(int i=0;i<prior.size();++i){
            if(i==icons.size())icons.append(prior[i]);
            else if(icons[i].isEmpty())icons[i]=prior[i];
        }
        if(!icons.isEmpty())row.insert(key,icons);
    }
}
bool FileShellCommands::setChosen(const QString &id,bool chosen){
    for(const auto &value:applicationCommands())if(value.toMap().value("id")==id)return setChosen(value.toMap(),chosen);
    if(!chosen)return setChosen(QVariantMap{{"id",id}},false);
    for(const auto &value:menuRows(m_catalogRows))if(value.toMap().value("id")==id)return setChosen(value.toMap(),true);
    return false;
}
bool FileShellCommands::setChosen(const QVariantMap &offeredChoice,bool chosen){
    if(m_preferencesRoot!=RuntimePaths::userConfigDirectory())return false;
    for(const auto &value:applicationCommands())if(value.toMap().value("id")==offeredChoice.value("id")){
        if(!m_applicationStorageOkay)return false;auto next=m_applicationSaved;next.insert(offeredChoice.value("id").toString(),chosen);
        if(!RuntimePaths::setUserData("fileBrowser/applicationCommands",next))return false;publishChoices(next,true);return true;
    }
    const auto id=offeredChoice.value("id").toString();if(!m_storageOkay||id.size()!=64)return false;auto next=m_saved;
    if(chosen){
        // A live popup owns a native metadata snapshot. A later asynchronous
        // context query cannot revoke that preference; execution still re-queries.
        const auto group=offeredChoice.value("groupPath").toStringList();const auto title=offeredChoice.value("title").toString(),verb=offeredChoice.value("verb").toString();
        if(title.isEmpty()||title.size()>512||verb.size()>512||builtIn(offeredChoice)||!offeredChoice.value("parents").toStringList().isEmpty())return false;
        const auto source=offeredChoice.value("staticSource").toMap();const auto logicalId=offeredChoice.value("logicalId").toString();
        if(source.isEmpty()){
            if(group.isEmpty()?commandId(verb,{},title)!=id:group.size()!=1||title!=group.first()||commandId("@group",group,{})!=id)return false;
        }else{
            if(!group.isEmpty()||commandId(verb,{},title)!=logicalId||source.value("sourceVerb").toString()!=verb||source.value("choiceId").toString()!=id||!ShellRegistrationCatalog::usableStaticSource(source,logicalId))return false;
            bool offered=false;for(const auto &value:m_catalogRows){const auto candidate=value.toMap();if(candidate.value("id").toString()!=logicalId)continue;
                for(const auto &item:candidate.value("sources").toList()){auto current=item.toMap();current.remove("seenGeneration");if(current==source){offered=true;break;}}if(offered)break;}
            if(!offered)return false;
        }
        if(next.size()>=256&&!next.contains(id))return false;
        QVariantMap descriptor{{"id",id},{"title",title},{"verb",verb}};
        if(!source.isEmpty()){descriptor.insert("staticSource",source);descriptor.insert("logicalId",logicalId);}
        if(!group.isEmpty())descriptor.insert("groupPath",group);
        if(offeredChoice.value("openWith").toBool())descriptor.insert("openWith",true);
        const auto icon=offeredChoice.value("icon").toString();if(icon.size()<=90000)descriptor.insert("icon",icon);
        descriptor.insert("themeIcons",offeredChoice.value("themeIcons"));next.insert(id,descriptor);
    }
    else {
        next.remove(id);
        for(auto it=next.begin();it!=next.end();){const auto path=it.value().toMap().value("parents").toStringList();
            if(!path.isEmpty()&&commandId("@group",path.mid(0,1),{})==id)it=next.erase(it);else ++it;}
    }
    if(next==m_saved)return true;if(!RuntimePaths::setUserData(storageKey(),next))return false;publishChoices(next,false);return true;
}
QVariantMap FileShellCommands::readCreationTypesInWorker(const QString &templates,const std::shared_ptr<std::atomic_bool> &cancel){
    return call({{"operation","creationTypes"},{"directory",templates}},cancel,15000);
}
void FileShellCommands::setSubmenuBackendForTesting(QueryBackend backend){submenuSnapshots().clear();submenuBackendForTesting()=std::move(backend);}
std::shared_ptr<std::atomic_bool> FileShellCommands::resolveSubmenu(const QVariantMap &context,const QStringList &group,QObject *owner,std::function<void(QVariantList)> complete,bool speculative){
    if(!owner||group.isEmpty()||group.size()>8){if(complete)QMetaObject::invokeMethod(qApp,[complete=std::move(complete)]{complete({});},Qt::QueuedConnection);return {};}
    auto material=QJsonDocument::fromVariant(QVariantList{context,group}).toJson(QJsonDocument::Compact);const auto snapshotKey=QString::fromLatin1(QCryptographicHash::hash(material,QCryptographicHash::Sha256).toHex());
    if(auto *cached=submenuSnapshots().object(snapshotKey)){if(complete)QMetaObject::invokeMethod(qApp,[owner=QPointer<QObject>(owner),complete=std::move(complete),rows=*cached]{if(owner&&complete)complete(rows);},Qt::QueuedConnection);qInfo()<<"shell-submenu-admission"<<"group-id"<<commandId("@group",group,{})<<"mode"<<(speculative?"speculative":"foreground")<<"result"<<"snapshot";return std::make_shared<std::atomic_bool>(false);}
    auto *pool=speculative?submenuSpeculation():workers();
    // Leave admission for an explicitly opened branch even when prefetch is full.
    if(submenuOutstanding.fetch_add(1)>=(speculative?28:32)){
        --submenuOutstanding;
        if(complete)QMetaObject::invokeMethod(owner,[owner=QPointer<QObject>(owner),complete=std::move(complete)]{if(owner)complete({});},Qt::QueuedConnection);
        return {};
    }
    const auto admission=std::shared_ptr<int>(new int(0),[](int *value){delete value;--submenuOutstanding;});
    auto request=context;request.insert("operation","list");request.insert("includeCatalog",false);request.insert("streamAssociations",false);request.insert("requestedGroup",group);
    const auto backend=submenuBackendForTesting();
    QElapsedTimer clock;clock.start();const auto groupId=commandId("@group",group,{});
    qInfo()<<"shell-submenu-admission"<<"group-id"<<groupId<<"mode"<<(speculative?"speculative":"foreground")<<"result"<<"started";
    return FilePathRequest::start(pool,owner,[request,backend,clock,groupId,speculative,admission](const auto &cancel){
        Q_UNUSED(admission);
        const auto started=clock.elapsed();const auto result=backend?backend(request,cancel,{}):call(request,cancel,8000);
        qInfo()<<"shell-submenu-result"<<"group-id"<<groupId<<"mode"<<(speculative?"speculative":"foreground")<<"queue-ms"<<started<<"work-ms"<<clock.elapsed()-started<<"resolve-ms"<<result.value("resolveMs",-1).toLongLong()<<"query-ms"<<result.value("queryMs",-1).toLongLong()<<"walk-ms"<<result.value("walkMs",-1).toLongLong()<<"cancelled"<<cancel->load()<<"ok"<<result.value("ok").toBool()<<"stage"<<result.value("stage").toString().left(80)<<"rows"<<result.value("rows").toList().size();return result;
    },[complete=std::move(complete),group,snapshotKey](QVariantMap result){
        QVariantList rows;if(result.value("ok").toBool())for(const auto &value:result.value("rows").toList()){
            const auto parents=value.toMap().value("parents").toStringList();if(parents.mid(0,group.size())==group)rows.append(value);
        }
        if(result.value("ok").toBool()&&!rows.isEmpty()){const int cost=qMax(1,int(QJsonDocument::fromVariant(rows).toJson(QJsonDocument::Compact).size()));if(cost<=submenuSnapshots().maxCost())submenuSnapshots().insert(snapshotKey,new QVariantList(rows),cost);}
        if(complete)complete(rows);
    });
}
void FileShellCommands::invoke(const QVariantMap &context,const QString &id,quintptr owner,std::function<void(QVariantMap)> complete,const QVariantMap &staticSource){
#ifdef Q_OS_WIN
    if(!context.value("explorerBypassAdmitted").toBool()){
        const auto paths=context.value("paths").toStringList();
        if(paths.size()==1){const auto known=knownContextRows(paths,{true});
            for(const auto &entry:known){const auto row=entry.toMap();if(row.value("id")==id&&row.value("verb")=="@explore-directory"){
                FileManagerTakeover::bypass(paths.first(),qApp,[context,id,owner,complete=std::move(complete),staticSource](bool okay)mutable{
                    if(!okay){if(complete)complete({{"ok",false},{"stage","explorer-bypass"}});return;}
                    auto admitted=context;admitted.insert("explorerBypassAdmitted",true);invoke(admitted,id,owner,std::move(complete),staticSource);
                });return;
            }}
        }
    }
#endif
    if(invocations.fetch_add(1)>=2){--invocations;if(complete)complete({{"ok",false},{"stage","busy"}});return;}
    auto cancel=std::make_shared<std::atomic_bool>(false);auto connection=std::make_shared<QMetaObject::Connection>();
    *connection=connect(qApp,&QCoreApplication::aboutToQuit,qApp,[cancel]{cancel->store(true);});
    auto request=context;request.insert("operation",staticSource.isEmpty()?"invoke":"invokeStaticSource");request.insert("id",id);request.insert("owner",QString::number(owner));
    if(!staticSource.isEmpty())for(const auto *field:{"sourceId","sourceType","sourceVerb","commandDigest"})request.insert(QString::fromLatin1(field),staticSource.value(QString::fromLatin1(field)));
    workers()->start(QRunnable::create([request,cancel,complete=std::move(complete),connection]{const auto result=call(request,cancel,60*60*1000);--invocations;
        if(!result.value("ok").toBool())qWarning()<<"native-file-command-failed"<<"id"<<request.value("id").toString()
            <<"paths"<<request.value("paths").toStringList().mid(0,32)<<"status"<<result.value("nativeStatus","unavailable").toString()
            <<"facility"<<result.value("nativeFacility").toString()<<"provider"<<result.value("providerStatus").toString();
        QMetaObject::invokeMethod(qApp,[result,complete,connection]{QObject::disconnect(*connection);if(complete)complete(result);},Qt::QueuedConnection);
    }));
}
void FileShellCommands::showSystemProperties(const QStringList &paths,QWidget *owner,std::function<void(bool)> complete){
    if(!owner||paths.isEmpty()||std::any_of(paths.cbegin(),paths.cend(),[](const QString &path){return !validNativePath(path);})){if(complete)complete(false);return;}
    const QPointer<QWidget> guard=owner;
#ifdef Q_OS_WIN
    const QVariantMap context{{"directory",QFileInfo(paths.first()).absolutePath()},{"paths",paths},{"systemProperties",true}};
    invoke(context,commandId("properties",{},{}),quintptr(owner->window()->winId()),[guard,complete=std::move(complete)](QVariantMap result){if(guard&&complete)complete(result.value("ok").toBool());});
#elif defined(Q_OS_LINUX)
    QStringList uris;for(const auto &path:paths)uris.append(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded));
    auto message=QDBusMessage::createMethodCall("org.freedesktop.FileManager1","/org/freedesktop/FileManager1","org.freedesktop.FileManager1","ShowItemProperties");
    message.setArguments({uris,QString()});auto *watcher=new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message,3000),owner);
    QObject::connect(watcher,&QDBusPendingCallWatcher::finished,owner,[guard,complete=std::move(complete)](QDBusPendingCallWatcher *call){const QDBusPendingReply<> reply=*call;call->deleteLater();if(guard&&complete)complete(!reply.isError());});
#else
    if(complete)complete(false);
#endif
}
std::shared_ptr<std::atomic_bool> FileShellCommands::resolveBrowserLocation(const QString &address,QObject *owner,std::function<void(QVariantMap)> complete){
    return FilePathRequest::start(pathWorkers(address),owner,[address](const auto &cancel){
        return call({{"operation","browserLocation"},{"directory",address}},cancel,FilePathRequest::HelperTimeoutMs);
    },std::move(complete));
}
std::shared_ptr<std::atomic_bool> FileShellCommands::resolveLocation(const QString &address,QObject *owner,std::function<void(QString)> complete){
    return FilePathRequest::start(pathWorkers(address),owner,[address](const auto &cancel){
        return call({{"operation","resolveNetwork"},{"directory",address}},cancel,FilePathRequest::HelperTimeoutMs);
    },[complete=std::move(complete)](QVariantMap result){
        if(!result.value("ok").toBool())qWarning("network-directory-admission-failed stage=%s nativeStatus=%s",qPrintable(result.value("stage").toString()),qPrintable(result.value("nativeStatus").toString()));
        if(complete)complete(result.value("ok").toBool()?result.value("path").toString():QString());
    });
}
std::shared_ptr<std::atomic_bool> FileShellCommands::inspectEntry(const QString &path,QObject *owner,std::function<void(QVariantMap)> complete,std::function<void()> retired){
    const auto normalized=FileLocations::networkAddress(path).isEmpty()?path:FileLocations::localAddress(path,{});
    return FilePathRequest::start(pathWorkers(normalized),owner,[normalized](const auto &cancel){
        return call({{"operation","inspectEntry"},{"directory",normalized}},cancel,FilePathRequest::HelperTimeoutMs);
    },std::move(complete),std::move(retired));
}
void FileShellCommands::revealOperation(const QString &operation,const QString &path,QObject *owner,std::function<void(QVariantMap)> complete){
    if(!owner||!qApp||!complete)return;
    if(operation!="inspectEntry"&&operation!="revealSelection"&&operation!="openDefault"&&operation!="openSystemDirectory"){
        QMetaObject::invokeMethod(owner,[complete]{complete({{"ok",false}});},Qt::QueuedConnection);return;
    }
    constexpr int limit=8;
    if(revealOutstanding.fetch_add(1)>=limit){
        revealOutstanding.fetch_sub(1);
        QMetaObject::invokeMethod(owner,[complete]{complete({{"ok",false},{"stage","busy"}});},Qt::QueuedConnection);return;
    }
    // The lease lives with the queued/running work, including after its UI
    // owner is destroyed. An abandoned queued request cannot leak a slot.
    const auto lease=std::shared_ptr<void>(nullptr,[](void *){revealOutstanding.fetch_sub(1);});
    FilePathRequest::start(revealWorkers(),owner,[operation,path,lease](const auto &cancel){
        return call({{"operation",operation},{"directory",path}},cancel,FilePathRequest::HelperTimeoutMs);
    },std::move(complete));
}
QString FileShellCommands::systemFileManagerLabel(){
#ifdef Q_OS_WIN
    return QString::fromUtf16(u"Windows \u8d44\u6e90\u7ba1\u7406\u5668");
#else
    return QString::fromUtf16(u"\u5728\u7cfb\u7edf\u6587\u4ef6\u7ba1\u7406\u5668\u4e2d\u6253\u5f00");
#endif
}
void FileShellCommands::openInSystemFileManager(const QString &path,QObject *owner,std::function<void(bool)> complete){
    if(!owner||!complete)return;
    if(!path.isEmpty()&&!validNativePath(path)){complete(false);return;}
    const auto launch=[guard=QPointer<QObject>(owner),path,complete=std::move(complete)](bool admitted){
        if(!guard)return;
        if(!admitted){complete(false);return;}
        revealOperation("openSystemDirectory",path,guard,[complete](const QVariantMap &receipt){complete(receipt.value("ok").toBool());});
    };
#ifdef Q_OS_WIN
    if(FileManagerTakeover::admitLocation(path,true,true,false))FileManagerTakeover::bypass(path,owner,launch);
    else launch(true);
#else
    launch(true);
#endif
}
std::shared_ptr<std::atomic_bool> FileShellCommands::shortcutProperties(const QString &path,const QVariantMap &change,QObject *owner,std::function<void(QVariantMap)> complete){
    return FilePathRequest::start(pathWorkers(path),owner,[path,change](const auto &cancel){
        return call({{"operation",change.isEmpty()?"shortcutInspect":"shortcutUpdate"},{"directory",path},{"change",change}},cancel,FilePathRequest::HelperTimeoutMs);
    },std::move(complete));
}
std::shared_ptr<std::atomic_bool> FileShellCommands::shareProperties(const QString &path,const QVariantMap &change,QObject *owner,std::function<void(QVariantMap)> complete){
    return FilePathRequest::start(pathWorkers(path),owner,[path,change](const auto &cancel){
        return call({{"operation",change.isEmpty()?"shareInspect":"shareUpdate"},{"directory",path},{"change",change}},cancel,FilePathRequest::HelperTimeoutMs);
    },std::move(complete));
}
std::shared_ptr<std::atomic_bool> FileShellCommands::readDirectory(const QString &path,QObject *owner,std::function<void(QVariantMap)> complete,PathRequestClass requestClass){
    // Foreground navigation must never subscribe to a speculative worker that
    // may already be blocked in a disconnected network provider.  Requests in
    // the same class still coalesce, but the two scheduling lanes have distinct
    // ownership and cancellation.
    QString operation=QStringLiteral("directorySnapshot:foreground");
    if(requestClass==PathRequestClass::Speculative)operation=QStringLiteral("directorySnapshot:speculative");
    else if(requestClass==PathRequestClass::Interactive)operation=QStringLiteral("directorySnapshot:interactive");
    else if(requestClass==PathRequestClass::Reconciliation)operation=QStringLiteral("directorySnapshot:reconciliation");
    // A disconnected mapped drive can leave GetFileAttributes/enumeration in
    // the helper for the Windows redirector timeout. Bound only the isolated
    // remote helper; local storage retains the transport safety bound. Killing
    // this helper does not block or terminate unrelated directory lanes.
    const bool networkLane=FileLocations::usesNetworkPathLane(path);const int timeout=networkLane?5000:FilePathRequest::HelperTimeoutMs;
    static std::atomic_ullong sequence{0};const auto diagnostic=++sequence;auto *pool=pathWorkers(path,requestClass);
    if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-worker id=%llu stage=queued class=%d active=%d limit=%d",diagnostic,int(requestClass),pool->activeThreadCount(),pool->maxThreadCount());
    return coalescedPathRequest(operation,path,pool,owner,[path,timeout,networkLane,diagnostic](const auto &cancel){
        if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-worker id=%llu stage=started",diagnostic);
        auto receipt=readOnlySessionCall({{"operation","directorySnapshot"},{"directory",path},{"presentationMetadata",!networkLane}},cancel,timeout);
        if(receipt.isEmpty())receipt={{"ok",false},{"path",path},{"stage","timeout"},{"network",networkLane}};
        if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-worker id=%llu stage=finished ok=%d cancelled=%d",diagnostic,int(receipt.value("ok").toBool()),int(cancel->load()));
        return receipt;
    },[complete=std::move(complete),diagnostic](QVariantMap receipt){if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-worker id=%llu stage=delivered",diagnostic);if(complete)complete(std::move(receipt));});
}
void FileShellCommands::retainDirectoryFingerprintLane(QObject *owner){
    if(!owner||fingerprintLaneOwners().contains(owner))return;fingerprintLaneOwners().insert(owner);speculativeNetworkPathWorkers()->setExpiryTimeout(4000);
}
void FileShellCommands::releaseDirectoryFingerprintLane(QObject *owner){
    if(fingerprintLaneOwners().remove(owner)&&fingerprintLaneOwners().isEmpty())speculativeNetworkPathWorkers()->setExpiryTimeout(nativeHelperIdleMs);
}
std::shared_ptr<std::atomic_bool> FileShellCommands::fingerprintDirectory(const QString &path,QObject *owner,std::function<void(QVariantMap)> complete){
    if(fingerprintOutstanding.fetch_add(1)>=16){--fingerprintOutstanding;auto cancelled=std::make_shared<std::atomic_bool>(false);
        if(owner&&complete){const QPointer<QObject> guard=owner;QMetaObject::invokeMethod(owner,[guard,cancelled,complete=std::move(complete)]{
            if(guard&&!cancelled->load())complete({{"ok",false},{"stage","capacity"}});
        },Qt::QueuedConnection);}return cancelled;}
    auto lease=std::shared_ptr<int>(new int(0),[](int *value){delete value;--fingerprintOutstanding;});
    return FilePathRequest::start(speculativeNetworkPathWorkers(),owner,[path,lease](const auto &cancel){
        Q_UNUSED(lease);
        auto receipt=readOnlySessionCall({{"operation","directorySnapshot"},{"directory",path},{"presentationMetadata",false}},cancel,5000);
        if(!receipt.value("ok").toBool()||!receipt.value("complete",true).toBool()||receipt.value("entries").typeId()!=QMetaType::QVariantList||cancel->load())return QVariantMap{{"ok",false}};
        const auto entries=receipt.value("entries").toList();if(entries.size()>FileDirectorySnapshot::MaximumEntries)return QVariantMap{{"ok",false}};
        QVector<QByteArray> hashes;hashes.reserve(entries.size());
        for(const auto &entry:entries){if(cancel->load())return QVariantMap{{"ok",false}};
            hashes.append(QCryptographicHash::hash(QJsonDocument::fromVariant(entry).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256));}
        std::sort(hashes.begin(),hashes.end());QCryptographicHash total(QCryptographicHash::Sha256);
        for(const auto &hash:hashes)total.addData(hash);return QVariantMap{{"ok",true},{"digest",total.result()}};
    },std::move(complete));
}
std::shared_ptr<std::atomic_bool> FileShellCommands::searchDirectory(const QString &path,const QVariantList &revision,const QStringList &starred,QObject *owner,std::function<void(QVariantMap)> complete,std::function<void(QVariantMap)> frame){
    const QPointer<QObject> guard=owner;
    return FilePathRequest::start(pathWorkers(path),owner,[path,revision,starred,guard,frame](const auto &cancel){
        const auto receive=[guard,frame,cancel](QVariantMap receipt){
            auto acknowledgement=std::make_shared<QSemaphore>();
            QMetaObject::invokeMethod(qApp,[guard,frame,cancel,acknowledgement,receipt=std::move(receipt)]()mutable{
                if(guard&&!cancel->load()&&frame)frame(std::move(receipt));
                acknowledgement->release();
            },Qt::QueuedConnection);
            while(!acknowledgement->tryAcquire(1,25))if(cancel->load())return false;
            return !cancel->load();
        };
        return readOnlySessionCall({{"operation","directorySearch"},{"directory",path},{"revision",revision},{"starredPaths",starred},{"stream",bool(frame)}},cancel,FilePathRequest::HelperTimeoutMs,frame?std::function<bool(QVariantMap)>(receive):std::function<bool(QVariantMap)>());
    },std::move(complete));
}
void FileShellCommands::openDefault(const QString &path,QObject *owner,std::function<void(bool)> complete){
    static auto *pool=[] {auto *value=new QThreadPool(qApp);value->setMaxThreadCount(2);value->setExpiryTimeout(nativeHelperIdleMs);return value;}();
    FilePathRequest::start(pool,owner,[path](const auto &cancel){
        return call({{"operation","openDefault"},{"directory",path}},cancel,FilePathRequest::HelperTimeoutMs);
    },[complete=std::move(complete)](QVariantMap receipt){if(complete)complete(receipt.value("ok").toBool());});
}
std::shared_ptr<std::atomic_bool> FileShellCommands::readVolume(const QString &path,QObject *owner,std::function<void(QVariantMap)> complete){
    // Capacity probes never occupy command or directory-admission workers.
    static auto *pool=[] {auto *value=new QThreadPool(qApp);value->setMaxThreadCount(4);value->setExpiryTimeout(nativeHelperIdleMs);return value;}();
    return coalescedPathRequest("volumeSnapshot",path,pool,owner,[path](const auto &cancel){
        return call({{"operation","volumeSnapshot"},{"directory",path}},cancel,FilePathRequest::HelperTimeoutMs);
    },std::move(complete));
}
void FileShellCommands::revokeWindowRegistration(long cookie){
    if(cookie<=0)return;
    static auto *pool=[] {auto *value=new QThreadPool(qApp);value->setMaxThreadCount(2);value->setExpiryTimeout(nativeHelperIdleMs);return value;}();
    FilePathRequest::start(pool,qApp,[cookie](const auto &cancel){return call({{"operation","revokeWindowRegistration"},{"cookie",int(cookie)}},cancel,FilePathRequest::HelperTimeoutMs);},[](QVariantMap){});
}
void FileShellCommands::openSystemNamespace(const QString &address,QObject *owner,std::function<void(bool)> complete){
    static auto *pool=[] {auto *value=new QThreadPool(qApp);value->setMaxThreadCount(2);value->setExpiryTimeout(nativeHelperIdleMs);return value;}();
    FilePathRequest::start(pool,owner,[address](const auto &cancel){return call({{"operation","openSystemNamespace"},{"directory",address}},cancel,FilePathRequest::HelperTimeoutMs);},
        [complete=std::move(complete)](QVariantMap receipt){if(complete)complete(receipt.value("ok").toBool());});
}
QImage FileShellCommands::readThumbnailInWorker(const QString &path,int side,const std::shared_ptr<std::atomic_bool> &cancel,bool qtRaster,QSize *sourceSize,const QRect &region){
    if(QThread::currentThread()==qApp->thread()||side<1||side>(qtRaster?FileImagePreview::MaximumSide:256))return {};
    if(!region.isNull()&&(!qtRaster||region.isEmpty()))return {};
    QVariantMap request{{"operation",qtRaster?"imagePreview":"thumbnail"},{"directory",path},{"side",side}};
    if(!region.isNull())request.insert("region",QVariantList{region.x(),region.y(),region.width(),region.height()});
    const auto result=call(request,cancel,qtRaster?30000:5000);
    if(qtRaster){auto image=result.value("rasterImage").value<QImage>();if(sourceSize&&!image.isNull())*sourceSize=result.value("sourceSize").toSize();return image;}
    const auto encoded=result.value("image").toString();if(!result.value("ok").toBool()||encoded.size()>512*1024)return {};
    auto image=QImage::fromData(QByteArray::fromBase64(encoded.toLatin1()),"PNG");
    return image.width()<=256&&image.height()<=256?image:QImage();
}
QVariantMap FileShellCommands::readArtworkInWorker(const QString &path,const QString &kind,int side,const std::shared_ptr<std::atomic_bool> &cancel){
    if(QThread::currentThread()==qApp->thread()||side<1||side>256)return {};
    return call({{"operation","artwork"},{"directory",path},{"kind",kind},{"side",side}},cancel,ArtworkTimeoutMs);
}
QVariantMap FileShellCommands::readArtworkBatchInWorker(const QVariantList &items,const std::shared_ptr<std::atomic_bool> &cancel){
    if(QThread::currentThread()==qApp->thread()||items.isEmpty()||items.size()>64)return {};
    return readOnlySessionCall({{"operation","artworkBatch"},{"items",items}},cancel,ArtworkTimeoutMs);
}
QVariantMap FileShellCommands::readArtworkCatalogInWorker(const std::shared_ptr<std::atomic_bool> &cancel){
    if(QThread::currentThread()==qApp->thread())return {};
    return call({{"operation","artworkCatalog"}},cancel,FilePathRequest::HelperTimeoutMs);
}
QList<QSize> FileShellCommands::readImageSizesInWorker(const QStringList &paths,const std::shared_ptr<std::atomic_bool> &cancel){
    QList<QSize> result;if(QThread::currentThread()==qApp->thread()||paths.size()>10000)return result;
    for(int first=0;first<paths.size()&&!cancel->load();){
        QStringList batch;qsizetype characters=0;
        while(first+batch.size()<paths.size()&&batch.size()<64){
            const auto &path=paths[first+batch.size()];if(!validNativePath(path))return {};
            if(!batch.isEmpty()&&characters+path.size()>128*1024)break;
            characters+=path.size();batch.append(path);
        }
        const auto receipt=call({{"operation","imageMetadataBatch"},{"items",batch}},cancel,5000);
        const auto rows=receipt.value("rows").toList();
        for(int i=0;i<batch.size();++i){const auto row=rows.value(i).toMap();
            const QSize size(row.value("width").toInt(),row.value("height").toInt());
            result.append(receipt.value("ok").toBool()&&row.value("ok").toBool()&&size.width()>0&&size.height()>0&&size.width()<=1048576&&size.height()<=1048576?size:QSize{});
        }
        first+=batch.size();
    }
    return result;
}
QSize FileShellCommands::readImageSizeInWorker(const QString &path,const std::shared_ptr<std::atomic_bool> &cancel){
    const auto sizes=readImageSizesInWorker({path},cancel);return sizes.value(0);
}
void FileShellCommands::readThumbnailsInWorker(const QList<ThumbnailRequest> &requests,
        const std::shared_ptr<std::atomic_bool> &cancel,std::function<void(int,QImage,bool)> receipt,int parallel){
    if(!receipt||requests.isEmpty())return;
    const auto reject=[&]{for(int i=0;i<requests.size();++i)receipt(i,{},true);};
    if(QThread::currentThread()==qApp->thread()||requests.size()>ThumbnailBatchLimit||parallel<1||parallel>ThumbnailParallelLimit){reject();return;}
    QVariantList items;qsizetype characters=0;qint64 largestSourceBytes=0;
    for(const auto &request:requests){
        characters+=request.path.size();
        if(!validNativePath(request.path)||request.side<1||request.side>256||characters>128*1024){reject();return;}
        if(parallel>1&&!FileTypes::nativeImageReader(request.path))parallel=1;
        largestSourceBytes=qMax(largestSourceBytes,request.sourceBytes);
        items.append(QVariantMap{{"path",request.path},{"side",request.side}});
    }
    QSet<int> delivered;
    call({{"operation","thumbnailBatch"},{"items",items},{"parallel",qMin(parallel,int(requests.size()))}},cancel,thumbnailDeadlineMs(largestSourceBytes),[&](const QVariantMap &row){
        const int index=row.value("index",-1).toInt();if(index<0||index>=requests.size()||delivered.contains(index))return;
        delivered.insert(index);QImage image;
        const auto encoded=row.value("image").toString();
        if(row.value("ok").toBool()&&encoded.size()<=512*1024){
            image=QImage::fromData(QByteArray::fromBase64(encoded.toLatin1()),"PNG");
            if(image.width()>requests[index].side||image.height()>requests[index].side)image={};
        }
        receipt(index,image,true);
    });
    // A timed-out item cannot condemn the remaining valid files in the batch.
    // Retire the first missing item; unstarted items return to visible demand.
    bool retired=false;
    for(int i=0;i<requests.size();++i)if(!delivered.contains(i)){
        // A parallel host failure cannot identify one offending file. Retry each
        // missing item once in its original per-file isolation before failing it.
        if(parallel>1&&!cancel->load())receipt(i,readThumbnailInWorker(requests[i].path,requests[i].side,cancel),true);
        else {receipt(i,{},!retired);retired=true;}
    }
}
