#include "live_snapshot_capture.h"
#include "local_files.h"
#include <QCoreApplication>
#include <QFutureWatcher>
#include <QList>
#include <QMetaObject>
#include <QPromise>
#include <QRunnable>
#include <QThread>
#include <QThreadPool>
#include <utility>

namespace {
int activeLiveCaptures=0; constexpr int maximumLiveCaptures=2;
struct Waiter {QPointer<QObject> owner;std::function<void()> wake;QMetaObject::Connection destroyed;};
QList<Waiter> waiters;constexpr int maximumWaiters=256;
void postWake(Waiter waiter){QObject::disconnect(waiter.destroyed);if(!waiter.owner)return;const auto owner=waiter.owner;QMetaObject::invokeMethod(owner,[owner,wake=std::move(waiter.wake)]{if(owner&&wake)wake();},Qt::QueuedConnection);}
void wakeNext(){if(activeLiveCaptures>=maximumLiveCaptures||!QCoreApplication::instance()||QCoreApplication::closingDown())return;
  while(!waiters.isEmpty()){auto waiter=waiters.takeFirst();if(waiter.owner){postWake(std::move(waiter));break;}}}
struct DecodeResult {bool okay=false,end=false;LocalFileSnapshot::Rows rows;};
}

LiveSnapshotCapture::LiveSnapshotCapture(QObject *owner,qint64 maximumBytes,Completion completion)
    :QObject(owner),m_cancelled(std::make_shared<std::atomic_bool>(false)),m_completion(std::move(completion)),m_maximumBytes(maximumBytes){++activeLiveCaptures;}
LiveSnapshotCapture::~LiveSnapshotCapture(){m_cancelled->store(true);if(m_slotOwned){--activeLiveCaptures;wakeNext();}}
bool LiveSnapshotCapture::uses(const LocalFiles *source)const{return m_producer&&m_producer->uses(source);}
bool LiveSnapshotCapture::whenAvailable(QObject *owner,std::function<void()> wake){
  if(!owner||!wake||!QCoreApplication::instance()||QCoreApplication::closingDown()||QThread::currentThread()!=QCoreApplication::instance()->thread()||owner->thread()!=QThread::currentThread())return false;
  if(activeLiveCaptures<maximumLiveCaptures){postWake({owner,std::move(wake),{}});return true;}
  for(const auto &waiter:std::as_const(waiters))if(waiter.owner==owner)return true;
  for(auto it=waiters.begin();it!=waiters.end();)if(!it->owner)it=waiters.erase(it);else ++it;
  if(waiters.size()>=maximumWaiters)return false;Waiter waiter{owner,std::move(wake),{}};
  waiter.destroyed=QObject::connect(owner,&QObject::destroyed,QCoreApplication::instance(),[]{for(auto it=waiters.begin();it!=waiters.end();)if(!it->owner)it=waiters.erase(it);else ++it;});waiters.append(std::move(waiter));return true;
}
LiveSnapshotCapture *LiveSnapshotCapture::start(LocalFiles *source,const QString &directory,const QSet<QString> &expanded,
    QObject *owner,qint64 maximumBytes,Completion completion,const char **reason){
  const auto reject=[reason](const char *why)->LiveSnapshotCapture *{if(reason)*reason=why;return nullptr;};
  if(reason)*reason="none";
  if(!source||!owner||!completion||maximumBytes<=0||!QCoreApplication::instance()||
      QThread::currentThread()!=owner->thread()||source->thread()!=owner->thread()||owner->thread()!=QCoreApplication::instance()->thread())return reject("invalid-owner");
  if(activeLiveCaptures>=maximumLiveCaptures)return reject("capacity");
  auto capture=std::unique_ptr<LiveSnapshotCapture>(new LiveSnapshotCapture(owner,maximumBytes,std::move(completion)));
  capture->m_producer=LocalFileSnapshotCapture::create(source,directory,expanded,capture.get(),reason);
  if(!capture->m_producer)return nullptr;
  capture->m_decoder=std::make_shared<LocalFileSnapshotChunkDecoder>(directory);
  auto *result=capture.release();QMetaObject::invokeMethod(result,[result]{result->next();},Qt::QueuedConnection);return result;
}
void LiveSnapshotCapture::next(){
  if(m_finished||!m_producer||m_producer->invalidated()){fail();return;}
  QByteArray chunk;const auto result=m_producer->next(&chunk);
  if(result==FolderTabCache::ChunkResult::Error){fail();return;}
  const bool end=result==FolderTabCache::ChunkResult::End;
  if(!end&&(chunk.isEmpty()||chunk.size()>m_maximumBytes-m_bytes)){fail();return;}
  m_bytes+=chunk.size();const auto decoder=m_decoder;const auto cancelled=m_cancelled;
  auto *watcher=new QFutureWatcher<DecodeResult>(this);connect(watcher,&QFutureWatcher<DecodeResult>::finished,this,[this,watcher]{if(watcher->future().resultCount()==0){watcher->deleteLater();fail();return;}const auto result=watcher->result();watcher->deleteLater();decoded(result.okay,result.end,result.rows);});
  auto promise=std::make_shared<QPromise<DecodeResult>>();auto future=promise->future();promise->start();watcher->setFuture(future);
  QThreadPool::globalInstance()->start(QRunnable::create([promise,decoder,cancelled,chunk=std::move(chunk),end]{
    DecodeResult result;result.end=end;if(!cancelled->load()){if(end){result.rows=decoder->finish();result.okay=bool(result.rows);}else result.okay=decoder->append(chunk);}
    promise->addResult(std::move(result));promise->finish();
  }));
}
void LiveSnapshotCapture::decoded(bool okay,bool end,LocalFileSnapshot::Rows rows){
  if(m_finished||!okay||!m_producer||m_producer->invalidated()){fail();return;}
  if(!end){next();return;}
  if(!rows){fail();return;}deliver(true,std::move(rows));
}
void LiveSnapshotCapture::fail(){deliver(false,{});}
void LiveSnapshotCapture::deliver(bool okay,LocalFileSnapshot::Rows rows){
  if(m_finished)return;m_finished=true;m_cancelled->store(true);const QPointer<LiveSnapshotCapture> guard=this;
  if(auto producer=m_producer){m_producer.clear();delete producer.data();if(!guard)return;}
  if(m_slotOwned){--activeLiveCaptures;m_slotOwned=false;wakeNext();}const auto done=std::move(m_completion);const auto bytes=m_bytes;deleteLater();if(done)done(okay,std::move(rows),bytes);
}
