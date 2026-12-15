#include "tab_manifest_store.h"
#include "runtime_paths.h"
#include "runtime_paths_internal.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QThreadPool>
#include <algorithm>
#include <utility>

namespace {
constexpr int maximumManifestBytes=1024*1024;
constexpr int maximumWaiters=64;
QThreadPool *manifestPool(){
    static QPointer<QThreadPool> pool;
    if(!pool&&QCoreApplication::instance()){
        pool=new QThreadPool(QCoreApplication::instance());pool->setObjectName("tabManifestWorker");
        pool->setMaxThreadCount(1);pool->setExpiryTimeout(1000);
    }
    return pool;
}
}
TabManifestStore::TabManifestStore(QVariantMap initial,QObject *parent,Writer writer,std::optional<QVariantMap> baseline)
    :QObject(parent),m_root(RuntimePaths::applicationRoot()),m_current(std::move(initial)),m_writer(std::move(writer)),m_cancel(std::make_shared<std::atomic_bool>(false)),m_conflict(std::make_shared<std::atomic_bool>(false)){
    setObjectName("tabManifestStore");m_rootEpoch=RuntimePathsInternal::rootEpoch();
    if(!m_writer){const auto epoch=m_rootEpoch;auto base=std::make_shared<QVariantMap>(baseline.value_or(m_current));auto conflict=m_conflict;m_committedResult=std::make_shared<QVariantMap>();auto result=m_committedResult;
        m_writer=[epoch,base,conflict,result](const QString &root,const QVariantMap &value,const std::atomic_bool *cancel){
            bool changed=false;QVariantMap committed;const bool success=RuntimePaths::commitTabManifest(root,value,cancel,epoch,base.get(),&changed,&committed);conflict->store(changed);
            if(success){*base=committed;*result=std::move(committed);}return success;};}
}
TabManifestStore::~TabManifestStore(){m_cancel->store(true);}
QVariantMap TabManifestStore::location()const{return RuntimePaths::tabManifestLocation(m_current);}
bool TabManifestStore::submit(QVariantMap manifest,QObject *lifetime,Completion complete){
    return enqueue(RuntimePaths::mergeTabManifest(m_current,std::move(manifest)),lifetime,std::move(complete));
}
bool TabManifestStore::enqueue(QVariantMap manifest,QObject *lifetime,Completion complete){
    if(manifest.value("schema").toInt()!=1||QJsonDocument::fromVariant(manifest).toJson(QJsonDocument::Compact).size()>maximumManifestBytes||
       (complete&&!lifetime)||!manifestPool())return false;
    m_waiters.erase(std::remove_if(m_waiters.begin(),m_waiters.end(),[](const Waiter &waiter){return !waiter.lifetime;}),m_waiters.end());
    if(complete&&m_waiters.size()>=maximumWaiters)return false;
    const auto generation=++m_generation;m_current=manifest;m_pending=std::move(manifest);m_pendingGeneration=generation;m_hasPending=true;
    if(complete)m_waiters.append({generation,lifetime,std::move(complete),true});pump();return true;
}
bool TabManifestStore::updateLocation(const QVariantMap &location,QObject *lifetime,Completion complete){
    auto next=m_current;if(!RuntimePaths::updateTabManifestLocation(&next,location))return false;
    return enqueue(std::move(next),lifetime,std::move(complete));
}
bool TabManifestStore::flush(QObject *lifetime,Completion complete){
    if(!lifetime||!complete)return false;
    if(idle()){complete(m_lastOkay);return true;}
    m_waiters.erase(std::remove_if(m_waiters.begin(),m_waiters.end(),[](const Waiter &waiter){return !waiter.lifetime;}),m_waiters.end());
    if(m_waiters.size()>=maximumWaiters)return false;
    m_waiters.append({m_generation,lifetime,std::move(complete),false});return true;
}
bool TabManifestStore::writeRecovery(QVariantMap manifest,QObject *lifetime,std::function<void(bool,QString)> complete){
    if(m_recoveryActive||!lifetime||!complete||manifest.value("schema").toInt()!=1||
       QJsonDocument::fromVariant(manifest).toJson(QJsonDocument::Compact).size()>maximumManifestBytes)return false;
    auto *pool=manifestPool();if(!pool)return false;m_recoveryActive=true;
    const QPointer<TabManifestStore> owner=this;const QPointer<QObject> recipient=lifetime;const auto root=m_root;const auto epoch=m_rootEpoch;const auto cancel=m_cancel;
    pool->start([owner,recipient,root,epoch,cancel,manifest=std::move(manifest),complete=std::move(complete)]{
        QString id;const bool okay=!cancel->load()&&RuntimePaths::writeTabRecovery(root,manifest,&id,cancel.get(),epoch);
        if(auto *app=QCoreApplication::instance())QMetaObject::invokeMethod(app,[owner,recipient,okay,id,complete]{if(owner){owner->m_recoveryActive=false;if(recipient)complete(okay,id);}},Qt::QueuedConnection);
    });return true;
}
bool TabManifestStore::listRecoveries(QObject *lifetime,std::function<void(bool,QStringList)> complete){
    if(m_recoveryActive||!lifetime||!complete)return false;auto *pool=manifestPool();if(!pool)return false;m_recoveryActive=true;
    const QPointer<TabManifestStore> owner=this;const QPointer<QObject> recipient=lifetime;const auto root=m_root;const auto epoch=m_rootEpoch;const auto cancel=m_cancel;
    pool->start([owner,recipient,root,epoch,cancel,complete=std::move(complete)]{
        bool okay=false;QStringList ids;{std::shared_lock<std::shared_mutex> lease(RuntimePathsInternal::rootMutex());
            if(!cancel->load()&&epoch==RuntimePathsInternal::rootEpoch()&&root==RuntimePaths::applicationRoot())ids=RuntimePaths::tabRecoveryRecords(&okay);}
        if(auto *app=QCoreApplication::instance())QMetaObject::invokeMethod(app,[owner,recipient,okay,ids,complete]{if(owner){owner->m_recoveryActive=false;if(recipient)complete(okay,ids);}},Qt::QueuedConnection);
    });return true;
}
bool TabManifestStore::readRecovery(const QString &id,QObject *lifetime,std::function<void(bool,QVariantMap)> complete){
    if(m_recoveryActive||!lifetime||!complete)return false;auto *pool=manifestPool();if(!pool)return false;m_recoveryActive=true;
    const QPointer<TabManifestStore> owner=this;const QPointer<QObject> recipient=lifetime;const auto root=m_root;const auto epoch=m_rootEpoch;const auto cancel=m_cancel;
    pool->start([owner,recipient,root,epoch,cancel,id,complete=std::move(complete)]{
        bool okay=false;QVariantMap manifest;{std::shared_lock<std::shared_mutex> lease(RuntimePathsInternal::rootMutex());
            if(!cancel->load()&&epoch==RuntimePathsInternal::rootEpoch()&&root==RuntimePaths::applicationRoot())manifest=RuntimePaths::tabRecoveryRecord(id,&okay);}
        if(auto *app=QCoreApplication::instance())QMetaObject::invokeMethod(app,[owner,recipient,okay,manifest,complete]{if(owner){owner->m_recoveryActive=false;if(recipient)complete(okay,manifest);}},Qt::QueuedConnection);
    });return true;
}
bool TabManifestStore::removeRecovery(const QString &id,QObject *lifetime,Completion complete){
    if(m_recoveryActive||!lifetime||!complete)return false;auto *pool=manifestPool();if(!pool)return false;m_recoveryActive=true;
    const QPointer<TabManifestStore> owner=this;const QPointer<QObject> recipient=lifetime;const auto root=m_root;const auto epoch=m_rootEpoch;const auto cancel=m_cancel;
    pool->start([owner,recipient,root,epoch,cancel,id,complete=std::move(complete)]{
        const bool okay=!cancel->load()&&RuntimePaths::removeTabRecovery(id,root,epoch);
        if(auto *app=QCoreApplication::instance())QMetaObject::invokeMethod(app,[owner,recipient,okay,complete]{if(owner){owner->m_recoveryActive=false;if(recipient)complete(okay);}},Qt::QueuedConnection);
    });return true;
}
bool TabManifestStore::resetIdle(QVariantMap manifest){
    if(!idle()||manifest.value("schema").toInt()!=1)return false;
    m_current=RuntimePaths::mergeTabManifest(m_current,std::move(manifest));return true;
}
void TabManifestStore::pump(){
    if(m_active||!m_hasPending)return;auto *pool=manifestPool();if(!pool)return;
    m_active=true;m_hasPending=false;auto value=std::move(m_pending);m_pending.clear();const auto generation=m_pendingGeneration;
    const auto writer=m_writer;const auto root=m_root;const auto cancel=m_cancel;const QPointer<TabManifestStore> owner=this;
    pool->start([owner,writer,root,cancel,generation,value=std::move(value)]{
        const bool success=!cancel->load()&&writer(root,value,cancel.get());
        if(auto *app=QCoreApplication::instance())QMetaObject::invokeMethod(app,[owner,generation,success,value]{if(owner)owner->finished(generation,success,value);},Qt::QueuedConnection);
    });
}
void TabManifestStore::finished(quint64 generation,bool success,const QVariantMap &manifest){
    m_active=false;m_lastOkay=success;m_lastConflict=!success&&m_conflict->load();
    if(success&&m_committedResult){
        const auto rebase=[&](QVariantMap &value){if(value.value("volumeLabels")==manifest.value("volumeLabels")){
            if(m_committedResult->contains("volumeLabels"))value.insert("volumeLabels",m_committedResult->value("volumeLabels"));else value.remove("volumeLabels");}};
        rebase(m_current);if(m_hasPending)rebase(m_pending);
    }
    const QPointer<TabManifestStore> guard=this;
    if(m_observer&&(success||!m_hasPending))m_observer(manifest,success);
    if(!guard)return;
    if(success||!m_hasPending){
        QList<Waiter> ready;
        for(int i=m_waiters.size()-1;i>=0;--i)if(!m_waiters[i].lifetime||(!success||m_waiters[i].generation<=generation))ready.prepend(m_waiters.takeAt(i));
        for(auto &waiter:ready){if(waiter.lifetime&&waiter.complete)waiter.complete(success&&(!waiter.exact||waiter.generation==generation));if(!guard)return;}
    }
    pump();
}
