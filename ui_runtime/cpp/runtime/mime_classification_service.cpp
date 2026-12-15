#include "mime_classification_service.h"
#include "mime_batch_owner.h"
#include "directory_monitor.h"
#include "mime_provider_identity.h"
#include <QCoreApplication>
#include <QMetaObject>
#include <QTimer>
#include <QDebug>
#include <utility>

namespace {QPointer<MimeClassificationService> &sharedClassification(){static QPointer<MimeClassificationService> owner;return owner;}}
MimeClassificationService *MimeClassificationService::instance(){
    auto &owner=sharedClassification();
    if(!owner&&qApp)owner=new MimeClassificationService(MimeBatchOwner::instance(),qApp);
    return owner;
}
MimeClassificationService *MimeClassificationService::existingInstance(){return sharedClassification();}
MimeClassificationService::MimeClassificationService(MimeBatchOwner *batch,QObject *parent):QObject(parent),m_batch(batch){
    m_monitorDeadline=new QTimer(this);m_monitorDeadline->setSingleShot(true);
    connect(m_monitorDeadline,&QTimer::timeout,this,[this]{if(m_waitingMonitor)finish(false);});
    if(batch)connect(batch,&QObject::destroyed,this,[this]{
        m_batch.clear();const QPointer<MimeClassificationService> guard(this);invalidate();if(!guard)return;
        if(m_busy)finish(false);if(guard)emit capacityAvailable();
    });
}
void MimeClassificationService::retain(QObject *lifetime){
    if(lifetime&&!m_owners.contains(lifetime))m_owners.insert(lifetime,connect(lifetime,&QObject::destroyed,this,[this,lifetime]{retireOwner(lifetime);}));
}
void MimeClassificationService::release(QObject *lifetime){
    if(!lifetime||!m_owners.contains(lifetime))return;
    disconnect(m_owners.value(lifetime));retireOwner(lifetime);
}
void MimeClassificationService::retainMediaConsumer(QObject *lifetime){if(!lifetime)return;retain(lifetime);m_mediaConsumers.insert(lifetime);}
void MimeClassificationService::releaseMediaConsumer(QObject *lifetime){if(!m_mediaConsumers.remove(lifetime))return;release(lifetime);}
bool MimeClassificationService::lookup(const QString &name,int *flags)const{return m_verified&&m_cache.lookup(name,flags);}
bool MimeClassificationService::request(QStringList names,QObject *lifetime,Completion complete){
    if(!m_batch||!lifetime||!complete||names.size()>4096||m_pending.size()+(m_busy?1:0)>=16)return false;
    qsizetype bytes=0;for(const auto &name:names){if(name.size()>32768||name.contains(QChar::Null))return false;bytes+=name.size()*qsizetype(sizeof(QChar));if(bytes>1024*1024)return false;}
    if(bytes>4*1024*1024-m_queuedBytes)return false;
    m_queuedBytes+=bytes;m_pending.append({std::move(names),lifetime,std::move(complete),bytes,m_generation});
    retain(lifetime);
    QMetaObject::invokeMethod(this,[this]{pump();},Qt::QueuedConnection);return true;
}
void MimeClassificationService::invalidate(){
    if(++m_generation==0)++m_generation;m_verified=false;m_cache.invalidate();m_identity.clear();m_watch.clear();
    // Names are independent of the provider snapshot. Preserve requests that
    // have not started so they are classified against the replacement provider,
    // rather than reporting an unrelated directory operation as failed.
    for(auto &request:m_pending)request.generation=m_generation;
    const bool waiting=m_waitingMonitor;m_waitingMonitor=false;const QPointer<MimeClassificationService> guard(this);
    if(m_batch)m_batch->invalidate();if(!guard)return;emit changed();if(guard&&waiting)finish(false);
}
void MimeClassificationService::retireOwner(QObject *owner){
    const QPointer<MimeClassificationService> guard(this);
    bool freed=false;
    m_mediaConsumers.remove(owner);
    m_owners.remove(owner);
    for(auto it=m_pending.begin();it!=m_pending.end();)if(!it->lifetime||it->lifetime.data()==owner){m_queuedBytes-=it->bytes;it=m_pending.erase(it);freed=true;}else ++it;
    if(m_busy&&(!m_active.lifetime||m_active.lifetime.data()==owner)){
        m_active.lifetime.clear();m_active.complete={};const bool waiting=m_waitingMonitor;m_waitingMonitor=false;
        if(m_batch)m_batch->invalidate();if(!guard)return;if(waiting)finish(false);
    }
    if(!guard)return;
    if(m_owners.isEmpty()){
        invalidate();if(!guard)return;if(m_monitor){delete m_monitor;m_monitor=nullptr;}
    }
    if(freed&&guard)emit capacityAvailable();
}
void MimeClassificationService::pump(){
    if(m_busy)return;
    while(!m_pending.isEmpty()&&!m_pending.first().lifetime){m_queuedBytes-=m_pending.first().bytes;m_pending.removeFirst();}
    if(m_pending.isEmpty())return;
    m_active=m_pending.takeFirst();m_queuedBytes-=m_active.bytes;m_busy=true;const auto requestId=++m_requestId;
    if(!m_batch){finish(false);return;}
    if(m_active.generation!=m_generation){finish(false);return;}
    QList<int> cached;bool all=m_verified;for(const auto &name:m_active.names){int flags=0;if(!lookup(name,&flags)){all=false;break;}cached.append(flags);}
    if(all){m_flags=std::move(cached);finish(true);return;}
    const auto generation=m_generation;
    if(m_verified){
      if(!m_batch->submitDetailed(m_active.names,this,[this,generation,requestId](bool okay,QList<int> flags,QByteArray identity,QStringList watch){
        if(!m_busy||requestId!=m_requestId)return;
        if(generation!=m_generation||!okay||identity.isEmpty()||watch.isEmpty()){finish(false);return;}
        if(m_verified&&m_identity==identity&&m_watch==watch){m_flags=std::move(flags);finish(true);return;}
        invalidate();finish(false);
      }))finish(false);
      return;
    }
    if(!m_batch->submitSession(m_active.names,this,[this,generation,requestId](bool okay,QList<int> flags,QByteArray identity,QStringList watch){
        if(!m_busy||requestId!=m_requestId)return;
        if(generation!=m_generation||!okay||identity.isEmpty()||watch.isEmpty()){if(m_batch)m_batch->invalidate();finish(false);return;}
        m_verified=false;m_cache.invalidate();m_identity=std::move(identity);m_watch=std::move(watch);m_flags=std::move(flags);
        if(!m_monitor){m_monitor=new DirectoryMonitor(this);
            connect(m_monitor,&DirectoryMonitor::changed,this,[this](const QString &path){if(qEnvironmentVariableIsSet("FRAME_DIAG_MIME"))qInfo()<<"mime-monitor-changed"<<path;invalidate();});
            connect(m_monitor,&DirectoryMonitor::subscriptionLost,this,[this](const QString &path){if(qEnvironmentVariableIsSet("FRAME_DIAG_MIME"))qInfo()<<"mime-monitor-lost"<<path;invalidate();});
            connect(m_monitor,&DirectoryMonitor::settled,this,&MimeClassificationService::monitorSettled);
        }
        m_waitingMonitor=true;m_monitorDeadline->start(120000);m_monitor->setChildNameInterests(mimeProviderWatchInterests(mimeProviderRoots(),m_watch));m_monitor->setPaths(m_watch);monitorSettled();
    },[this,generation,requestId](bool okay,QList<int>,QByteArray identity,QStringList watch){
        if(!m_busy||requestId!=m_requestId)return;
        if(!okay||generation!=m_generation||identity!=m_identity||watch!=m_watch){finish(false);return;}
        m_verified=true;m_cache.verifyProvider(identity);finish(true);
    }))finish(false);
}
void MimeClassificationService::monitorSettled(){
    if(!m_waitingMonitor||!m_monitor||!m_monitor->isSettled())return;
    m_waitingMonitor=false;m_monitorDeadline->stop();const auto registered=m_monitor->registeredPaths();
    for(const auto &path:std::as_const(m_watch))if(!registered.contains(path)){if(qEnvironmentVariableIsSet("FRAME_DIAG_MIME"))qInfo()<<"mime-monitor-missing"<<path<<registered;if(m_batch)m_batch->invalidate();finish(false);return;}
    if(!m_batch||!m_batch->confirmSession())finish(false);
}
void MimeClassificationService::finish(bool okay){
    if(!m_busy)return;
    const bool replaced=m_active.generation!=m_generation;
    okay=okay&&!replaced;
    if(qEnvironmentVariableIsSet("FRAME_DIAG_MIME"))qInfo()<<"mime-finish"<<okay<<"verified"<<m_verified<<"generation"<<m_active.generation<<m_generation;
    if(okay){const auto cacheGeneration=m_cache.generation();
        for(int i=0;i<m_active.names.size();++i)m_cache.store(cacheGeneration,m_identity,m_active.names[i],m_flags[i]);}
    auto done=std::move(m_active);auto flags=std::move(m_flags);m_active={};m_flags.clear();m_busy=false;m_waitingMonitor=false;m_monitorDeadline->stop();
    const QPointer<MimeClassificationService> guard(this);
    if(replaced&&done.lifetime&&done.complete){
        // The already-admitted work retains its original ownership and byte
        // reservation. A provider change is not a failed directory receipt.
        done.generation=m_generation;m_queuedBytes+=done.bytes;m_pending.prepend(std::move(done));
    }else if(done.lifetime&&done.complete)done.complete(okay,okay?flags:QList<int>{});
    if(guard){emit capacityAvailable();if(guard)QMetaObject::invokeMethod(this,[this]{pump();},Qt::QueuedConnection);}
}
