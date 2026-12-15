#include "folder_tab_cache.h"
#include "runtime_paths.h"
#include "runtime_paths_internal.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThread>
#include <QCoreApplication>
#include <QPointer>
#include <QQueue>
#include <QThreadPool>
#include <QSet>
#include <QMutex>
#include <QWaitCondition>
#include <QUuid>
#include <QtEndian>
#include <memory>
#include <limits>
#include <utility>
#include <shared_mutex>
#include <filesystem>
#include <QScopeGuard>

namespace {
thread_local QString expectedJobRoot;
thread_local std::uint64_t expectedJobEpoch=0;
bool tokenValid(const QString &token){
  static const QRegularExpression pattern(QStringLiteral("\\A[0-9a-v]{16}\\z"));
  return pattern.match(token).hasMatch();
}
QString shortId(){
  static constexpr char alphabet[]="0123456789abcdefghijklmnopqrstuv";
  const auto bytes=QUuid::createUuid().toRfc4122();quint64 bits=0;
  for(int i=0;i<5;++i)bits=(bits<<8)|quint8(bytes.at(i));
  QString result;result.reserve(8);for(int shift=35;shift>=0;shift-=5)result.append(QLatin1Char(alphabet[(bits>>shift)&31]));return result;
}
QString tokenSession(const QString &token){return token.left(8);}
QString directoryPath(){return RuntimePaths::folderTabCacheDirectory();}
QString filePath(const QString &token){return QDir(directoryPath()).filePath(token+QStringLiteral(".bin"));}
bool safeDirectory(){
  const auto root=QDir(RuntimePaths::userConfigDirectory()).absolutePath();
  const auto relative=QDir(root).relativeFilePath(directoryPath());
  if(relative!=QStringLiteral("secure/browser/tabs")||QFileInfo(root).isSymLink())return false;
  auto current=root;
  for(const auto &part:relative.split('/')){current=QDir(current).filePath(part);if(QFileInfo(current).isSymLink())return false;}
  return true;
}
bool prepareDirectory(){
  return safeDirectory()&&QDir().mkpath(directoryPath())&&safeDirectory()&&
    QFile::setPermissions(directoryPath(),QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner);
}
template<typename F> bool transactUnderRoot(const QString &token,F operation){
  if(!tokenValid(token)||!prepareDirectory())return false;
  const auto path=filePath(token);if(QFileInfo(path).isSymLink()||QFileInfo(path+QStringLiteral(".lock")).isSymLink())return false;
  QLockFile lock(path+QStringLiteral(".lock"));lock.setStaleLockTime(0);
  if(!lock.tryLock(1000))return false;
  return operation(path);
}
template<typename F> bool transact(const QString &token,F operation){
  std::shared_lock<std::shared_mutex> rootGuard(RuntimePathsInternal::rootMutex());
  if(!expectedJobRoot.isEmpty()&&(expectedJobRoot!=RuntimePaths::applicationRoot()||expectedJobEpoch!=RuntimePathsInternal::rootEpoch()))return false;
  return transactUnderRoot(token,std::move(operation));
}
constexpr auto chunkMagic="CRFT2";
QByteArray chunkIdentity(const QString &token,const QByteArray &nonce,quint64 sequence,char kind){
  QByteArray result=token.toLatin1()+nonce;char number[8];qToBigEndian(sequence,reinterpret_cast<uchar *>(number));
  result.append(number,8);result.append(kind);return result;
}
bool writeChunkRecord(QIODevice *file,const QByteArray &plain){
  const auto encrypted=RuntimePaths::sealTemporaryCache(plain);
  if(encrypted.isEmpty()||encrypted.size()>FolderTabCache::maximumChunkBytes+2048)return false;
  char size[4];qToBigEndian(quint32(encrypted.size()),reinterpret_cast<uchar *>(size));
  return file->write(size,4)==4&&file->write(encrypted)==encrypted.size();
}
bool readChunkFile(QFile &file,const QString &token,const FolderTabCache::ChunkSink &sink){
  if(!file.open(QIODevice::ReadOnly))return false;
  RuntimePathsInternal::TemporaryCacheReadContext context;
  const auto magic=file.read(5);
  if(magic==QByteArrayLiteral("CRF1\n")){
    // The previous durable format sealed token + compressed snapshot in one
    // authenticated envelope. Bound its old size before reading it at all.
    constexpr qint64 legacyLimit=256*1024+1024;
    if(file.size()>legacyLimit||!file.seek(0))return false;
    const auto plain=context.open(file.readAll());const auto prefix=token.toLatin1();
    if(!plain.startsWith(prefix)||!plain.mid(prefix.size()).startsWith("CRFS1"))return false;
    return context.stillValid()&&sink(plain.mid(prefix.size()));
  }
  if(magic!=QByteArray(chunkMagic,5))return false;
  const auto nonce=file.read(16);if(nonce.size()!=16)return false;quint64 sequence=0;
  while(true){
    const auto sizeBytes=file.read(4);if(sizeBytes.size()!=4)return false;
    const auto size=qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(sizeBytes.constData()));
    if(!size||size>FolderTabCache::maximumChunkBytes+2048)return false;
    const auto sealed=file.read(size);if(sealed.size()!=size)return false;
    const auto plain=context.open(sealed);
    const auto dataPrefix=chunkIdentity(token,nonce,sequence,'D'),compressedPrefix=chunkIdentity(token,nonce,sequence,'Z'),endPrefix=chunkIdentity(token,nonce,sequence,'E');
    if(plain==endPrefix)return sequence>0&&file.atEnd()&&context.stillValid();
    QByteArray payload;
    if(plain.startsWith(dataPrefix))payload=plain.mid(dataPrefix.size());
    else if(plain.startsWith(compressedPrefix)){
      const auto compressed=plain.mid(compressedPrefix.size());if(compressed.size()<4)return false;
      const auto size=qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(compressed.constData()));
      if(!size||size>FolderTabCache::maximumChunkBytes)return false;
      payload=qUncompress(compressed);if(payload.size()!=size)return false;
    }else return false;
    if(payload.isEmpty()||payload.size()>FolderTabCache::maximumChunkBytes||!sink(payload))return false;
    if(sequence==(std::numeric_limits<quint64>::max)())return false;++sequence;
  }
}
bool existingSnapshotValid(const QString &path,const QString &token){
  if(!QFileInfo::exists(path))return true;QFile file(path);
  return readChunkFile(file,token,[](const QByteArray &){return true;});
}
bool copyAuthenticated(const QString &source,const QString &target,const std::function<bool()> &cancelled){
  std::shared_lock<std::shared_mutex> rootGuard(RuntimePathsInternal::rootMutex());
  if(!expectedJobRoot.isEmpty()&&(expectedJobRoot!=RuntimePaths::applicationRoot()||expectedJobEpoch!=RuntimePathsInternal::rootEpoch()))return false;
  if(!tokenValid(source)||!tokenValid(target)||source==target||!prepareDirectory())return false;
  const auto input=filePath(source),output=filePath(target);
  if(QFileInfo(input).isSymLink()||QFileInfo(output).exists()||QFileInfo(output).isSymLink()||
     QFileInfo(input+".lock").isSymLink()||QFileInfo(output+".lock").isSymLink())return false;
  const auto first=source<target?input:output,second=source<target?output:input;
  QLockFile firstLock(first+".lock"),secondLock(second+".lock");firstLock.setStaleLockTime(0);secondLock.setStaleLockTime(0);
  if(!firstLock.tryLock(1000)||!secondLock.tryLock(1000)||QFileInfo(output).exists()||cancelled())return false;
  QSaveFile file(output);if(!file.open(QIODevice::WriteOnly)||!file.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner))return false;
  const auto nonce=QUuid::createUuid().toRfc4122();if(nonce.size()!=16||file.write(chunkMagic,5)!=5||file.write(nonce)!=nonce.size())return false;
  quint64 sequence=0;QFile sourceFile(input);
  const bool verified=readChunkFile(sourceFile,source,[&](const QByteArray &chunk){
    if(cancelled()||sequence==(std::numeric_limits<quint64>::max)())return false;
    const auto compressed=qCompress(chunk,1);const bool useCompressed=!compressed.isEmpty()&&compressed.size()<chunk.size();
    auto plain=chunkIdentity(target,nonce,sequence,useCompressed?'Z':'D');plain.append(useCompressed?compressed:chunk);
    if(!writeChunkRecord(&file,plain))return false;++sequence;return true;
  });
  return verified&&!cancelled()&&sequence&&writeChunkRecord(&file,chunkIdentity(target,nonce,sequence,'E'))&&file.commit();
}
}
bool FolderTabCache::writeChunks(const QString &token,const ChunkSource &source){
  if(!tokenValid(token)||!source)return false;
  return transact(token,[&](const QString &path){
    if(!existingSnapshotValid(path,token))return false;
    QSaveFile file(path);if(!file.open(QIODevice::WriteOnly)||!file.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner))return false;
    const auto nonce=QUuid::createUuid().toRfc4122();if(nonce.size()!=16||file.write(chunkMagic,5)!=5||file.write(nonce)!=nonce.size())return false;
    quint64 sequence=0;while(true){
      QByteArray chunk;const auto next=source(&chunk);
      if(next==ChunkResult::Error)return false;
      if(next==ChunkResult::End)return sequence>0&&writeChunkRecord(&file,chunkIdentity(token,nonce,sequence,'E'))&&file.commit();
      if(chunk.isEmpty()||chunk.size()>maximumChunkBytes||sequence==(std::numeric_limits<quint64>::max)())return false;
      const auto compressed=qCompress(chunk,1);const bool useCompressed=!compressed.isEmpty()&&compressed.size()<chunk.size();
      auto plain=chunkIdentity(token,nonce,sequence,useCompressed?'Z':'D');plain.append(useCompressed?compressed:chunk);if(!writeChunkRecord(&file,plain))return false;++sequence;
    }
  });
}
bool FolderTabCache::readChunks(const QString &token,const ChunkSink &sink){
  if(!tokenValid(token)||!sink)return false;
  // Writers publish complete authenticated streams with QSaveFile::commit.
  // Read the committed file directly: the per-token lock protects writers and
  // removal, but a stalled or orphaned writer must not block an existing view.
  std::shared_lock<std::shared_mutex> rootGuard(RuntimePathsInternal::rootMutex());
  if(!expectedJobRoot.isEmpty()&&(expectedJobRoot!=RuntimePaths::applicationRoot()||expectedJobEpoch!=RuntimePathsInternal::rootEpoch()))return false;
  if(!safeDirectory())return false;const auto path=filePath(token);
  if(QFileInfo(path).isSymLink()||QFileInfo(path+QStringLiteral(".lock")).isSymLink())return false;
  QFile file(path);return readChunkFile(file,token,sink);
}
bool FolderTabCache::remove(const QString &token){
  return transact(token,[](const QString &path){return !QFileInfo::exists(path)||QFile::remove(path);});
}

namespace {
bool removeOwned(const QSet<QString> &tokens){
  bool okay=true;for(const auto &token:tokens)okay=FolderTabCache::remove(token)&&okay;return okay;
}
QString leasePath(const QString &session){return QDir(directoryPath()).filePath(QStringLiteral("session-")+session+QStringLiteral(".lock"));}
bool pruneAbandonedUnderRoot(){
  if(!prepareDirectory())return false;
  bool manifestOkay=false;const auto manifest=RuntimePaths::userData("fileBrowser/tabs",&manifestOkay).toMap();if(!manifestOkay)return false;
  QSet<QString> persistent;
  const auto retainManifest=[&](const QVariantMap &value){
    if(value.isEmpty())return true;
    const auto tabs=value.value("tabs");if(value.value("schema").toInt()!=1||tabs.metaType().id()!=QMetaType::QVariantList||tabs.toList().size()>256)return false;
    for(const auto &item:tabs.toList()){
      if(item.metaType().id()!=QMetaType::QVariantMap)return false;
      const auto token=item.toMap().value("cacheToken").toString();
      if(!token.isEmpty()){if(!tokenValid(token))return false;persistent.insert(token);}
    }return true;
  };
  if(!retainManifest(manifest))return false;
  bool recoveryOkay=false;const auto recoveries=RuntimePaths::tabRecoveryRecords(&recoveryOkay);if(!recoveryOkay)return false;
  for(const auto &id:recoveries){const auto recovered=RuntimePaths::tabRecoveryRecord(id,&recoveryOkay);if(!recoveryOkay||!retainManifest(recovered))return false;}
  const auto names=QDir(directoryPath()).entryList({QStringLiteral("*.bin")},QDir::Files|QDir::Hidden);
  QHash<QString,bool> dead;
  for(const auto &name:names){
    const auto token=name.left(name.size()-4);if(!tokenValid(token))continue;const auto session=tokenSession(token);
    if(!dead.contains(session)){
      const auto leaseFile=leasePath(session);if(QFileInfo(leaseFile).isSymLink())return false;
      QLockFile lease(leaseFile);lease.setStaleLockTime(0);
      if(lease.tryLock(0)){dead.insert(session,true);lease.unlock();}
      else if(lease.error()==QLockFile::LockFailedError)dead.insert(session,false);
      else return false;
    }
    if(dead.value(session)&&!persistent.contains(token)){
      if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-cache prune token=%s",qPrintable(token));
      if(!transactUnderRoot(token,[](const QString &path){return !QFileInfo::exists(path)||QFile::remove(path);}))return false;
    }
  }
  // A terminated session may leave its lock after its last snapshot was
  // retired. Those locks cannot be discovered by enumerating *.bin alone.
  // QLockFile verifies ownership before recovering a stale lock; never unlink
  // a live session or follow an untrusted link.
  static const QRegularExpression leaseName(QStringLiteral("\\Asession-[0-9a-v]{8}\\.lock\\z"));
  const auto leases=QDir(directoryPath()).entryList({QStringLiteral("session-*.lock")},QDir::Files|QDir::Hidden);
  for(const auto &name:leases){
    if(!leaseName.match(name).hasMatch())continue;
    const auto path=QDir(directoryPath()).filePath(name);if(QFileInfo(path).isSymLink())continue;
    QLockFile lease(path);lease.setStaleLockTime(0);
    if(lease.tryLock(0))lease.unlock();
    else if(lease.error()!=QLockFile::LockFailedError)return false;
  }
  return true;
}
bool pruneAbandoned(){
  std::shared_lock<std::shared_mutex> rootGuard(RuntimePathsInternal::rootMutex());
  if(!expectedJobRoot.isEmpty()&&(expectedJobRoot!=RuntimePaths::applicationRoot()||expectedJobEpoch!=RuntimePathsInternal::rootEpoch()))return false;
  return pruneAbandonedUnderRoot();
}
struct StreamBridge:std::enable_shared_from_this<StreamBridge> {
  QPointer<QObject> owner;FolderTabCache::ChunkSource source;
  FolderTabCache::WriteObserver observer;
  QMetaObject::Connection ownerDestroyed;
  QMutex mutex;QWaitCondition available;bool cancelled=false,ready=false;
  FolderTabCache::ChunkResult result=FolderTabCache::ChunkResult::Error;QByteArray chunk;
  ~StreamBridge(){QObject::disconnect(ownerDestroyed);}
  void cancel(){QMutexLocker guard(&mutex);cancelled=true;available.wakeAll();}
  bool isCancelled(){QMutexLocker guard(&mutex);return cancelled;}
  FolderTabCache::ChunkResult next(QObject *dispatcher,QByteArray *output){
    QMutexLocker guard(&mutex);if(cancelled)return FolderTabCache::ChunkResult::Error;ready=false;
    const auto self=shared_from_this();
    if(!QMetaObject::invokeMethod(dispatcher,[self]{
      {QMutexLocker lock(&self->mutex);if(self->cancelled)return;}
      QByteArray bytes;const auto status=self->owner&&self->source?self->source(&bytes):FolderTabCache::ChunkResult::Error;
      QMutexLocker lock(&self->mutex);if(self->cancelled)return;
      self->result=status;self->chunk=std::move(bytes);self->ready=true;self->available.wakeAll();
    },Qt::QueuedConnection))return FolderTabCache::ChunkResult::Error;
    while(!ready&&!cancelled)available.wait(&mutex);
    if(cancelled)return FolderTabCache::ChunkResult::Error;*output=std::move(chunk);return result;
  }
};
class CacheScheduler final:public QObject {
public:
  enum class Kind {Stream,StreamRead,Copy,Remove,Prune,Missing};
  struct Job {Kind kind;QString token;QPointer<QObject> owner;std::shared_ptr<StreamBridge> stream;
    std::function<void(bool)> complete;FolderTabCache::ChunkSink sink;QString root,source;std::uint64_t rootEpoch=0;std::function<void()> workerFinished;};
  explicit CacheScheduler(QObject *parent):QObject(parent),session(shortId()),contextRoot(RuntimePaths::applicationRoot()),contextEpoch(RuntimePathsInternal::rootEpoch()){pool.setMaxThreadCount(4);pool.setExpiryTimeout(1000);}
  ~CacheScheduler()override{
    for(const auto &stream:std::as_const(activeStreams))if(stream)stream->cancel();for(const auto &job:std::as_const(jobs))if(job.stream)job.stream->cancel();
    pool.waitForDone();
    if(contextRoot==RuntimePaths::applicationRoot()&&contextEpoch==RuntimePathsInternal::rootEpoch()){
      expectedJobRoot=contextRoot;expectedJobEpoch=contextEpoch;
      for(const auto &job:std::as_const(jobs))if(job.kind==Kind::Remove)FolderTabCache::remove(job.token);
      removeOwned(owned-retained-recoveryRetained);
      expectedJobRoot.clear();expectedJobEpoch=0;
    }
  }
  bool idle()const{return !active&&jobs.isEmpty();}
  QString token(){refreshContext();return session+shortId();}
  void setPersistent(const QStringList &tokens){if(!refreshContext())return;retained.clear();for(const auto &token:tokens)if(tokenValid(token))retained.insert(token);}
  void protectRecovery(const QStringList &tokens){if(!refreshContext())return;for(const auto &token:tokens)if(tokenValid(token))recoveryRetained.insert(token);}
  void retainRecovery(const QStringList &tokens){if(!refreshContext())return;for(const auto &token:tokens)if(tokenValid(token)){recoveryRetained.insert(token);owned.remove(token);}if(owned.isEmpty()&&jobs.isEmpty()&&!active)lease.reset();}
  void releaseRecovery(const QStringList &tokens){if(!refreshContext())return;for(const auto &token:tokens)if(tokenValid(token)){recoveryRetained.remove(token);add({Kind::Remove,token,{},{},{},{}});}}
  void cleanup(){if(!cleanupQueued){cleanupQueued=true;add({Kind::Prune,{},{},{},{},{}});}}
  void add(Job job){
    if(!refreshContext()){
      if(job.stream)job.stream->cancel();if(job.owner&&job.complete)job.complete(false);return;
    }
    job.rootEpoch=RuntimePathsInternal::rootEpoch();job.root=RuntimePaths::applicationRoot();
    if(job.kind==Kind::Stream||job.kind==Kind::Copy){
      int replacedJobs=0;for(const auto &pending:std::as_const(jobs))if(pending.token==job.token&&pending.kind==Kind::Stream)++replacedJobs;
      if(jobs.size()-replacedJobs>=512){job.stream->cancel();if(job.owner&&job.complete)job.complete(false);return;}
    }
    if(job.kind==Kind::Remove||job.kind==Kind::Stream||job.kind==Kind::Copy)if(auto stream=activeStreams.value(job.token))stream->cancel();
    const auto discard=[this](int index){
      auto old=jobs.takeAt(index);if(old.stream)old.stream->cancel();
      if(old.kind==Kind::Copy)owned.remove(old.token);
      if(old.owner&&old.complete)QMetaObject::invokeMethod(old.owner,[old]{if(old.owner&&old.complete)old.complete(false);},Qt::QueuedConnection);
    };
    if(job.kind==Kind::Stream||job.kind==Kind::Remove)for(int i=jobs.size()-1;i>=0;--i){
      if(jobs[i].token==job.token&&(jobs[i].kind==Kind::Stream||(job.kind==Kind::Remove&&(jobs[i].kind==Kind::Remove||jobs[i].kind==Kind::StreamRead||jobs[i].kind==Kind::Copy))))discard(i);
    }
    if(jobs.size()>=512&&job.kind==Kind::Remove){
      for(int i=0;i<jobs.size();++i)if(jobs[i].kind==Kind::StreamRead||jobs[i].kind==Kind::Stream||jobs[i].kind==Kind::Copy||
        (jobs[i].kind==Kind::Remove&&!persisted.contains(jobs[i].token)&&!activeTokens.contains(jobs[i].token))){discard(i);break;}
    }
    if(jobs.size()>=512){
      if(job.kind==Kind::Remove)denied.insert(job.token);if(job.kind==Kind::Prune)cleanupQueued=false;
      if(job.stream)job.stream->cancel();if(job.owner&&job.complete)job.complete(false);return;
    }
    if(job.kind==Kind::Stream||job.kind==Kind::Copy)owned.insert(job.token);
    if(job.kind==Kind::StreamRead){
      // A selected tab is the only cache consumer on the interaction path.
      // Read it ahead of unrelated background writes/removals, while keeping
      // every earlier transaction for the same token ordered before the read.
      int position=0;
      for(int i=0;i<jobs.size();++i)if(jobs[i].token==job.token)position=i+1;
      while(position<jobs.size()&&jobs[position].kind==Kind::StreamRead)++position;
      jobs.insert(position,std::move(job));
    }else jobs.enqueue(std::move(job));
    pump();
  }
private:
  bool refreshContext(){
    const auto root=RuntimePaths::applicationRoot();const auto epoch=RuntimePathsInternal::rootEpoch();
    if(root==contextRoot&&epoch==contextEpoch)return true;
    if(active||!jobs.isEmpty())return false;
    lease.reset();owned.clear();persisted.clear();denied.clear();retained.clear();recoveryRetained.clear();cleanupQueued=false;
    session=shortId();contextRoot=root;contextEpoch=epoch;return true;
  }
  void pump(){
    int chosen=-1;
    // Retiring an old token must not occupy the commit lane for a different
    // token. activeTokens still serializes all work on the same token, and a
    // prune remains exclusive with every lane.
    for(int i=0;i<jobs.size();++i){const auto &candidate=jobs[i];const bool read=candidate.kind==Kind::StreamRead,remove=candidate.kind==Kind::Remove;
      if(activePrune||activeTokens.contains(candidate.token)||(read?activeReads>=2:remove?activeRemovals>=1:activeWrites>=1)||(candidate.kind==Kind::Prune&&active))continue;
      bool earlier=false;for(int j=0;j<i;++j)if(jobs[j].token==candidate.token){earlier=true;break;}if(!earlier){chosen=i;break;}}
    if(chosen<0)return;auto job=jobs.takeAt(chosen);const bool reading=job.kind==Kind::StreamRead;
    ++active;if(reading)++activeReads;else if(job.kind==Kind::Remove)++activeRemovals;else ++activeWrites;if(job.kind==Kind::Prune)activePrune=true;
    activeTokens.insert(job.token);if(job.stream)activeStreams.insert(job.token,job.stream);
    if(job.kind==Kind::StreamRead&&denied.contains(job.token)){
      --active;--activeReads;activeTokens.remove(job.token);activeStreams.remove(job.token);if(job.owner&&job.complete)job.complete(false);pump();return;
    }
    const QPointer<CacheScheduler> owner=this;
    pool.start([owner,job=std::move(job)]()mutable{
      expectedJobRoot=job.root;expectedJobEpoch=job.rootEpoch;const auto clearRoot=qScopeGuard([]{expectedJobRoot.clear();expectedJobEpoch=0;});
      bool success=false;
      if(job.kind==Kind::Stream){bool observing=bool(job.stream->observer.chunk);
        auto source=[bridge=job.stream,dispatcher=owner.data(),&observing](QByteArray *chunk){
          const auto status=bridge->next(dispatcher,chunk);if(status==FolderTabCache::ChunkResult::Data&&observing){
            try{observing=bridge->observer.chunk(*chunk);}catch(...){observing=false;}
            if(!observing&&bridge->observer.failed)try{bridge->observer.failed();}catch(...){}
          }return status;};
        success=owner&&owner->ensureLease()&&FolderTabCache::writeChunks(job.token,source);
        if(success&&observing&&job.stream->observer.finished)try{job.stream->observer.finished();}catch(...){if(job.stream->observer.failed)try{job.stream->observer.failed();}catch(...){}}}
      else if(job.kind==Kind::Copy)success=owner&&owner->ensureLease()&&copyAuthenticated(job.source,job.token,[bridge=job.stream]{return bridge->isCancelled();});
      else if(job.kind==Kind::StreamRead){success=FolderTabCache::readChunks(job.token,[bridge=job.stream,sink=job.sink](const QByteArray &chunk){return !bridge->isCancelled()&&sink(chunk);});
        if(success&&job.workerFinished)try{job.workerFinished();}catch(...){success=false;}}
      else if(job.kind==Kind::Remove)success=FolderTabCache::remove(job.token);
      else if(job.kind==Kind::Missing)success=transact(job.token,[](const QString &path){
        std::error_code error;
#ifdef Q_OS_WIN
        const auto status=std::filesystem::symlink_status(std::filesystem::path(path.toStdWString()),error);
#else
        const auto status=std::filesystem::symlink_status(std::filesystem::path(QFile::encodeName(path).constData()),error);
#endif
        return error==std::errc::no_such_file_or_directory||(!error&&status.type()==std::filesystem::file_type::not_found);
      });
      else success=pruneAbandoned();
      if(owner)QMetaObject::invokeMethod(owner,[owner,job=std::move(job),success]()mutable{
        if(!owner)return;--owner->active;if(job.kind==Kind::StreamRead)--owner->activeReads;else if(job.kind==Kind::Remove)--owner->activeRemovals;else --owner->activeWrites;
        if(job.kind==Kind::Prune)owner->activePrune=false;owner->activeTokens.remove(job.token);owner->activeStreams.remove(job.token);
        if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE")&&(job.kind==Kind::Stream||job.kind==Kind::Remove))qInfo("tab-cache job=%d token=%s success=%d",int(job.kind),qPrintable(job.token),int(success));
        if((job.kind==Kind::Stream||job.kind==Kind::Copy)&&success){owner->persisted.insert(job.token);owner->denied.remove(job.token);}
        if(job.kind==Kind::Copy&&!success)owner->owned.remove(job.token);
        if(job.kind==Kind::Remove&&success){owner->persisted.remove(job.token);owner->denied.remove(job.token);bool pending=false;
          for(const auto &next:owner->jobs)if(next.token==job.token&&next.kind==Kind::Stream){pending=true;break;}if(!pending)owner->owned.remove(job.token);}
        else if(job.kind==Kind::Remove&&!success)owner->denied.insert(job.token);
        if(job.owner&&job.complete)job.complete(success);
        else if(job.kind==Kind::Copy&&success&&owner)owner->add({Kind::Remove,job.token,{},{},{},{}});
        if(owner){if(owner->owned.isEmpty()&&owner->jobs.isEmpty()&&!owner->active)owner->lease.reset();owner->pump();}
      },Qt::QueuedConnection);
    });
    pump();
  }
  bool ensureLease(){
    std::shared_lock<std::shared_mutex> rootGuard(RuntimePathsInternal::rootMutex());
    const auto root=RuntimePaths::applicationRoot();const auto epoch=RuntimePathsInternal::rootEpoch();
    if(!expectedJobRoot.isEmpty()&&(expectedJobRoot!=root||expectedJobEpoch!=epoch))return false;
    if(lease)return leaseRoot==root&&leaseEpoch==epoch;if(!prepareDirectory())return false;
    const auto name=leasePath(session);if(QFileInfo(name).isSymLink())return false;
    auto acquired=std::make_unique<QLockFile>(name);acquired->setStaleLockTime(0);
    if(!acquired->tryLock(0))return false;lease=std::move(acquired);leaseRoot=root;leaseEpoch=epoch;
    if(!pruneAbandonedUnderRoot())qWarning("Folder tab cache cleanup incomplete; retry deferred");
    return true;
  }
  QThreadPool pool;QQueue<Job> jobs;QSet<QString> owned,persisted,denied,retained,recoveryRetained,activeTokens;QString session;
  QHash<QString,std::shared_ptr<StreamBridge>> activeStreams;
  std::unique_ptr<QLockFile> lease;int active=0,activeReads=0,activeWrites=0,activeRemovals=0;bool activePrune=false,cleanupQueued=false;
  QString leaseRoot;std::uint64_t leaseEpoch=0;
  QString contextRoot;std::uint64_t contextEpoch=0;
};
CacheScheduler *scheduler(){
  static QPointer<CacheScheduler> instance;
  if(!instance&&QCoreApplication::instance())instance=new CacheScheduler(QCoreApplication::instance());
  return instance;
}
}
QString FolderTabCache::createToken(){auto *owner=scheduler();return owner?owner->token():QString();}
void FolderTabCache::cleanupAbandonedAsync(){if(auto *owner=scheduler())owner->cleanup();}
void FolderTabCache::setPersistentTokens(const QStringList &tokens){if(auto *owner=scheduler())owner->setPersistent(tokens);}
void FolderTabCache::protectRecoveryTokens(const QStringList &tokens){if(auto *owner=scheduler())owner->protectRecovery(tokens);}
void FolderTabCache::retainRecoveryTokens(const QStringList &tokens){if(auto *owner=scheduler())owner->retainRecovery(tokens);}
void FolderTabCache::releaseRecoveryTokens(const QStringList &tokens){if(auto *owner=scheduler())owner->releaseRecovery(tokens);}
void FolderTabCache::copyForRecoveryAsync(const QString &source,QObject *owner,std::function<void(bool,QString)> complete){
  if(auto *schedulerOwner=scheduler();schedulerOwner&&owner&&complete&&tokenValid(source)){
    const auto target=schedulerOwner->token();auto bridge=std::make_shared<StreamBridge>();bridge->owner=owner;
    const std::weak_ptr<StreamBridge> weak=bridge;
    bridge->ownerDestroyed=QObject::connect(owner,&QObject::destroyed,schedulerOwner,[weak]{if(auto state=weak.lock())state->cancel();});
    CacheScheduler::Job job{CacheScheduler::Kind::Copy,target,owner,std::move(bridge),[complete=std::move(complete),target](bool success){complete(success,success?target:QString());},{}};
    job.source=source;schedulerOwner->add(std::move(job));
  }else if(owner&&complete)complete(false,{});
}
void FolderTabCache::writeChunksAsync(const QString &token,QObject *owner,ChunkSource source,std::function<void(bool)> complete,WriteObserver observer){
  if(auto *schedulerOwner=scheduler();schedulerOwner&&owner&&source){
    auto bridge=std::make_shared<StreamBridge>();bridge->owner=owner;bridge->source=std::move(source);bridge->observer=std::move(observer);
    const std::weak_ptr<StreamBridge> weak=bridge;
    bridge->ownerDestroyed=QObject::connect(owner,&QObject::destroyed,schedulerOwner,[weak]{if(auto state=weak.lock())state->cancel();});
    CacheScheduler::Job job{CacheScheduler::Kind::Stream,token,owner,std::move(bridge),std::move(complete),{}};schedulerOwner->add(std::move(job));
  }else if(owner&&complete)complete(false);
}
void FolderTabCache::readChunksAsync(const QString &token,QObject *owner,ChunkSink sink,std::function<void(bool)> complete,std::function<void()> workerFinished){
  if(auto *schedulerOwner=scheduler();schedulerOwner&&owner&&sink){
    auto bridge=std::make_shared<StreamBridge>();bridge->owner=owner;const std::weak_ptr<StreamBridge> weak=bridge;
    bridge->ownerDestroyed=QObject::connect(owner,&QObject::destroyed,schedulerOwner,[weak]{if(auto state=weak.lock())state->cancel();});
    CacheScheduler::Job job{CacheScheduler::Kind::StreamRead,token,owner,std::move(bridge),std::move(complete),std::move(sink)};job.workerFinished=std::move(workerFinished);schedulerOwner->add(std::move(job));
  }else if(owner&&complete)complete(false);
}
void FolderTabCache::removeAsync(const QString &token){
  if(auto *owner=scheduler())owner->add({CacheScheduler::Kind::Remove,token,{},{},{},{}});
}
void FolderTabCache::isMissingAsync(const QString &token,QObject *owner,std::function<void(bool)> complete){
  if(auto *schedulerOwner=scheduler();schedulerOwner&&owner&&complete){
    CacheScheduler::Job job{CacheScheduler::Kind::Missing,token,owner,{},std::move(complete),{}};schedulerOwner->add(std::move(job));
  }else if(owner&&complete)complete(false);
}
bool FolderTabCache::idle(){const auto *owner=scheduler();return !owner||owner->idle();}
