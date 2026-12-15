#include "file_thumbnail_cache.h"
#include "file_locations.h"
#include "file_image_cache_store.h"
#include "file_types.h"
#include <QBuffer>
#include <QCache>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLockFile>
#include <QMutex>
#include <QMutexLocker>
#include <QSaveFile>
#include <QScopeGuard>
#include <QThread>
#include <QCoreApplication>
#include <QDateTime>
#include <QColorSpace>
#include <QSet>
#include <cstring>
#include <map>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
struct Preparation {qint64 bytes=0;quint64 lease=0;QMetaObject::Connection destroyed;};
struct CachedEntry:FileThumbnailCache::Entry {
  std::map<int,int> *costs;int cost;
  CachedEntry(FileThumbnailCache::Entry value,std::map<int,int> *owner,int charge):FileThumbnailCache::Entry(std::move(value)),costs(owner),cost(charge){++(*costs)[cost];}
  ~CachedEntry(){auto it=costs->find(cost);if(it!=costs->end()&&!--it->second)costs->erase(it);}
};
struct Memory {QMutex mutex;QSet<QString> pending;QHash<quintptr,Preparation> prepared;QHash<quintptr,QSet<QString>> presentation;QHash<QByteArray,QString> pixels;qint64 activeBytes=0;quint64 nextLease=0;std::map<int,int> costs;QCache<QString,CachedEntry> entries{int(FileThumbnailCache::RetainedMemoryLimit/1024)};};
Memory &memoryState(){static Memory state;return state;}
bool retainedPresentation(const Memory &state){for(const auto &keys:state.presentation)if(!keys.isEmpty())return true;return false;}
int charge(const QString &key,const QImage &image);
qint64 passiveMemoryLimit(const Memory &state){
  int largest=0;const auto it=state.costs.upper_bound(int(FileThumbnailCache::RetainedLargeEntryLimit/1024));
  if(it!=state.costs.begin())largest=std::prev(it)->first;
  return qMax(FileThumbnailCache::RetainedMemoryLimit,qint64(largest)*1024);
}
void applyMemoryLimit(Memory &state){
  qint64 prepared=0;for(const auto &item:state.prepared){prepared+=item.bytes;if(prepared>=FileThumbnailCache::ActiveMemoryLimit){prepared=FileThumbnailCache::ActiveMemoryLimit;break;}}
  const auto floor=retainedPresentation(state)?FileThumbnailCache::PresentationMemoryLimit:passiveMemoryLimit(state);
  const auto limit=qBound(floor,qMax(state.activeBytes,prepared),FileThumbnailCache::ActiveMemoryLimit);
  if(qEnvironmentVariableIsSet("FRAME_THUMBNAIL_CACHE_TRACE"))qInfo("thumbnail-budget active=%lld prepared=%lld floor=%lld limit=%lld currentKiB=%d",state.activeBytes,prepared,floor,limit,state.entries.totalCost());
  const int cost=int((limit+1023)/1024);if(state.entries.maxCost()!=cost)state.entries.setMaxCost(cost);
}
void releasePreparation(Memory &state,quintptr id){
  const auto prepared=state.prepared.take(id);if(prepared.destroyed)QObject::disconnect(prepared.destroyed);
  const auto released=state.presentation.take(id);
  for(const auto &key:released){
    bool retained=false;for(const auto &keys:state.presentation)if(keys.contains(key)){retained=true;break;}
    if(!retained)if(auto *entry=state.entries.object(key);entry&&entry->validation==FileThumbnailCache::Validation::Presentation)entry->validation=FileThumbnailCache::Validation::NeedsVerification;
  }
  applyMemoryLimit(state);
}
int charge(const QString &key,const QImage &image){return FileThumbnailCache::entryCostKiB(key,image.sizeInBytes());}
QByteArray hash(const QByteArray &value){return QCryptographicHash::hash(value,QCryptographicHash::Sha256);}
QByteArray pixelStamp(const QImage &image){
  if(image.isNull())return {};
  QCryptographicHash digest(QCryptographicHash::Sha256);
  const qint32 width=image.width(),height=image.height(),format=int(image.format());
  const qreal ratio=image.devicePixelRatio();const auto color=image.colorSpace().iccProfile();
  digest.addData(QByteArrayView(reinterpret_cast<const char *>(&width),sizeof(width)));
  digest.addData(QByteArrayView(reinterpret_cast<const char *>(&height),sizeof(height)));
  digest.addData(QByteArrayView(reinterpret_cast<const char *>(&format),sizeof(format)));
  digest.addData(QByteArrayView(reinterpret_cast<const char *>(&ratio),sizeof(ratio)));
  digest.addData(color);digest.addData(QByteArrayView(reinterpret_cast<const char *>(image.constBits()),image.sizeInBytes()));
  return digest.result();
}
bool exactPixels(const QImage &one,const QImage &two){
  return one.size()==two.size()&&one.format()==two.format()&&one.devicePixelRatio()==two.devicePixelRatio()&&
      one.colorSpace()==two.colorSpace()&&one.sizeInBytes()==two.sizeInBytes()&&
      !std::memcmp(one.constBits(),two.constBits(),one.sizeInBytes());
}
QByteArray fingerprint(const QString &path,QByteArray *legacy=nullptr,qint64 *changedMs=nullptr){
  const QFileInfo info(path);if(!info.isFile())return {};
  const auto prefix=info.canonicalFilePath().toUtf8()+'\0'+QByteArray::number(info.size())+':'+QByteArray::number(info.lastModified().toMSecsSinceEpoch())+':';
  const auto suffix=':'+QByteArray::number(info.birthTime().toMSecsSinceEpoch());
  auto change=QByteArray::number(info.metadataChangeTime().toMSecsSinceEpoch());
  if(legacy)*legacy=hash(prefix+change+suffix);if(changedMs)*changedMs=0;
#ifdef Q_OS_WIN
  // QFileInfo does not expose NTFS ChangeTime on every Qt/Windows backend.
  // Attribute-only access shares deletion and closes before this worker returns.
  const auto native=FileLocations::nativeFilePath(path);
  const auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(handle==INVALID_HANDLE_VALUE)return {};
  const auto close=qScopeGuard([&]{CloseHandle(handle);});FILE_BASIC_INFO basic{};
  if(GetFileInformationByHandleEx(handle,FileBasicInfo,&basic,sizeof(basic))){
    change=QByteArray::number(basic.ChangeTime.QuadPart);
    if(changedMs)*changedMs=basic.ChangeTime.QuadPart/10000-11644473600000LL;
  }
#endif
  return hash(prefix+change+suffix);
}
// Owned workers may finish persistence while QApplication itself is retiring.
// Keep disk access off the main thread without discarding those final writes.
bool worker(){return !QThread::isMainThread();}

}
int FileThumbnailCache::entryCostKiB(const QString &key,qint64 pixelBytes){return qMax(1,int((pixelBytes+key.size()*2+192+1023)/1024));}
QString FileThumbnailCache::identity(const QString &path,qint64 bytes,qint64 modified){
  auto normalized=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
  normalized=normalized.toCaseFolded();
#endif
  return QStringLiteral("image-preview-v1:")+normalized+QChar(0)+QString::number(bytes)+':'+QString::number(modified)
      +(FileTypes::nativeImageCodec(path)==FileTypes::NativeImageCodec::Radiance?QStringLiteral(":radiance-v1"):QString());
}
QImage FileThumbnailCache::compactPreview(QImage image){
  if(image.isNull()||image.width()>1024||image.height()>1024)return {};
  const QColorSpace srgb(QColorSpace::SRgb);
  if(image.colorSpace().isValid()&&image.colorSpace()!=srgb)image.convertToColorSpace(srgb);
  image=std::move(image).convertToFormat(QImage::Format_ARGB32_Premultiplied);
  QImage result(image.size(),QImage::Format_ARGB32_Premultiplied);if(result.isNull())return {};
  for(int row=0;row<image.height();++row)std::memcpy(result.scanLine(row),image.constScanLine(row),size_t(image.width())*4);
  result.setColorSpace(srgb);result.setDevicePixelRatio(image.devicePixelRatio());return result;
}
FileThumbnailCache::Entry FileThumbnailCache::memory(const QString &key){
  auto &state=memoryState();QMutexLocker guard(&state.mutex);const auto *entry=state.entries.object(key);return entry?static_cast<const Entry &>(*entry):Entry{};
}
bool FileThumbnailCache::canReuseForPresentation(const Entry &entry,int requestedSide,int diskSide,const QByteArray &diskStamp,ReadPolicy policy){
  const bool retained=policy==ReadPolicy::RetainedPresentation;
  if(entry.attemptedSide>=requestedSide&&(!retained||!entry.image.isNull()))return true;
  return !entry.image.isNull()&&diskSide>0&&entry.attemptedSide>=diskSide&&!diskStamp.isEmpty()&&entry.sourceStamp==diskStamp&&
      (retained||entry.validation==Validation::Verified);
}
void FileThumbnailCache::remember(const QString &key,const QImage &image,int side,Validation validation,const QByteArray &stamp,const QObject *presentationOwner,quint64 preparedLease){
  if(key.size()>65536||side<1||side>1024||image.width()>1024||image.height()>1024||(!stamp.isEmpty()&&stamp.size()!=32))return;
  const auto pixels=pixelStamp(image);
  auto &state=memoryState();QMutexLocker guard(&state.mutex);const auto *old=state.entries.object(key);
  const bool validLease=!preparedLease||(presentationOwner&&state.prepared.value(quintptr(presentationOwner)).lease==preparedLease);
  if(!validLease&&validation==Validation::Presentation)validation=Validation::NeedsVerification;
  Entry entry{image,side,validation,stamp,pixels};
  if(qEnvironmentVariableIsSet("FRAME_THUMBNAIL_CACHE_TRACE"))qInfo("thumbnail-remember key=%s old=%lld oldSize=%dx%d new=%lld newSize=%dx%d side=%d validation=%d",hash(key.toUtf8()).toHex().constData(),old?old->image.cacheKey():0,old?old->image.width():0,old?old->image.height():0,image.cacheKey(),image.width(),image.height(),side,int(validation));
  const bool reuseOwnPixels=old&&!image.isNull()&&old->pixelStamp==pixels&&exactPixels(old->image,image);
  if(reuseOwnPixels)entry.image=old->image;
  const bool same=old&&old->sourceStamp==stamp&&(!stamp.isEmpty()||(old->validation==Validation::Verified&&validation==Validation::Verified));
  if(same){entry.attemptedSide=qMax(side,old->attemptedSide);if(image.isNull()||old->image.sizeInBytes()>image.sizeInBytes()){entry.image=old->image;entry.pixelStamp=old->pixelStamp;}}
  // An inaccessible source must not trigger a paint/retry loop or turn retained
  // pixels into verified content. A later directory receipt re-arms validation.
  if(old&&old->validation!=Validation::Verified&&image.isNull()&&stamp.isEmpty()){
    entry=*old;entry.validation=validLease?Validation::Presentation:Validation::NeedsVerification;
  }
  if(entry.validation==Validation::Presentation){
    if(presentationOwner)state.presentation[quintptr(presentationOwner)].insert(key);
    const int presentationCost=int(PresentationMemoryLimit/1024);
    if(state.entries.maxCost()<presentationCost)state.entries.setMaxCost(presentationCost);
  }
  if(!entry.image.isNull()&&!entry.pixelStamp.isEmpty()&&key.size()<=4096){
    const auto sharedKey=state.pixels.value(entry.pixelStamp);
    if(!reuseOwnPixels&&sharedKey!=key)if(const auto *shared=state.entries.object(sharedKey);shared&&shared->pixelStamp==entry.pixelStamp&&exactPixels(shared->image,entry.image))entry.image=shared->image;
    if(state.pixels.size()>=64&&!state.pixels.contains(entry.pixelStamp))state.pixels.clear();
    state.pixels.insert(entry.pixelStamp,key);
  }
  const int cost=charge(key,entry.image);state.entries.insert(key,new CachedEntry(std::move(entry),&state.costs,cost),cost);
  if(!validLease)applyMemoryLimit(state);
}
void FileThumbnailCache::retainPresentation(const QString &key,const QObject *owner,quint64 preparedLease){
  auto &state=memoryState();QMutexLocker guard(&state.mutex);
  if(preparedLease&&(!owner||state.prepared.value(quintptr(owner)).lease!=preparedLease))return;
  if(auto *entry=state.entries.object(key);entry&&!entry->image.isNull()){
    entry->validation=Validation::Presentation;if(owner)state.presentation[quintptr(owner)].insert(key);
    const int presentationCost=int(PresentationMemoryLimit/1024);
    if(state.entries.maxCost()<presentationCost)state.entries.setMaxCost(presentationCost);
  }
}
void FileThumbnailCache::revalidatePresentation(const QString &directory){
  const auto marker=identity(directory,0,0);const int end=marker.indexOf(QChar::Null);
  const int beginning=QStringLiteral("image-preview-v1:").size();
  const auto directoryKey=marker.mid(beginning,end-beginning);const auto prefix=directoryKey.endsWith('/')?directoryKey:directoryKey+'/';
  auto &state=memoryState();QMutexLocker guard(&state.mutex);
  const auto belongsToDirectory=[&](const QString &key){
    const int finish=key.indexOf(QChar::Null);if(finish<beginning)return false;const auto path=key.mid(beginning,finish-beginning);
    return path.startsWith(prefix)&&!path.mid(prefix.size()).contains('/');
  };
  for(const auto &key:state.entries.keys()){
    auto *entry=state.entries.object(key);if(!entry||entry->validation!=Validation::Presentation)continue;
    if(!belongsToDirectory(key))continue;
    entry->validation=Validation::NeedsVerification;
  }
  for(auto owner=state.presentation.begin();owner!=state.presentation.end();){
    for(auto key=owner->begin();key!=owner->end();)key=belongsToDirectory(*key)?owner->erase(key):++key;
    owner=owner->isEmpty()?state.presentation.erase(owner):++owner;
  }
  applyMemoryLimit(state);
}
qint64 FileThumbnailCache::memoryBytes(){auto &state=memoryState();QMutexLocker guard(&state.mutex);return state.entries.totalCost()*1024LL;}
void FileThumbnailCache::setActiveMemoryBytes(qint64 bytes){
  auto &state=memoryState();QMutexLocker guard(&state.mutex);
  const auto demand=qMax(qint64(0),bytes);
  state.activeBytes=qMin(ActiveMemoryLimit,demand+(demand?ActiveTransitionReserve:0));applyMemoryLimit(state);
}
quint64 FileThumbnailCache::reservePreparedMemory(const QObject *owner,qint64 bytes){
  if(!owner)return 0;auto &state=memoryState();QMutexLocker guard(&state.mutex);
  const auto key=quintptr(owner);auto &item=state.prepared[key];
  if(!item.lease){
    if(!++state.nextLease)++state.nextLease;item.lease=state.nextLease;const auto lease=item.lease;
    if(auto *app=QCoreApplication::instance())item.destroyed=QObject::connect(owner,&QObject::destroyed,app,[key,lease]{
      auto &live=memoryState();QMutexLocker lock(&live.mutex);
      if(live.prepared.value(key).lease==lease)releasePreparation(live,key);
    },Qt::DirectConnection);
  }
  item.bytes=qMin(ActiveMemoryLimit,item.bytes+qMax(qint64(0),bytes));applyMemoryLimit(state);return item.lease;
}
void FileThumbnailCache::releasePreparedMemory(const QObject *owner){
  if(!owner)return;auto &state=memoryState();QMutexLocker guard(&state.mutex);
  releasePreparation(state,quintptr(owner));
}
qint64 FileThumbnailCache::preparedMemoryBytes(const QObject *owner){
  if(!owner)return 0;auto &state=memoryState();QMutexLocker guard(&state.mutex);return state.prepared.value(quintptr(owner)).bytes;
}
qint64 FileThumbnailCache::referencedBytes(const QStringList &keys){
  auto &state=memoryState();QMutexLocker guard(&state.mutex);qint64 total=0;
  for(const auto &key:keys)if(const auto *entry=state.entries.object(key))total+=charge(key,entry->image)*1024LL;
  return total;
}
void FileThumbnailCache::clearMemory(){auto &state=memoryState();QMutexLocker guard(&state.mutex);state.entries.clear();state.pixels.clear();state.presentation.clear();}
bool FileThumbnailCache::claim(const QString &key){auto &state=memoryState();QMutexLocker guard(&state.mutex);if(key.size()>65536||state.pending.size()>=64||state.pending.contains(key))return false;state.pending.insert(key);return true;}
bool FileThumbnailCache::claimed(const QString &key){auto &state=memoryState();QMutexLocker guard(&state.mutex);return state.pending.contains(key);}
void FileThumbnailCache::release(const QString &key){auto &state=memoryState();QMutexLocker guard(&state.mutex);state.pending.remove(key);}
QVariantList FileThumbnailCache::cachedEntries(const QVariantList &entries,const QString &directory,const QString &anchor){
  QVariantList result;if(!worker())return result;
  const auto available=FileImageCacheStore::index(FileImageCacheStore::Domain::Images);
  for(const auto &value:entries){
    auto row=value.toMap();const auto path=FileLocations::directoryEntryPath(directory,row);
    if(row.value("folder").toBool())continue;
    const auto key=identity(path,row.value("bytes").toLongLong(),row.value("modified").toLongLong());
    const auto digest=hash(key.toUtf8());
    if(available.contains(digest)||(!anchor.isEmpty()&&path==anchor)){const auto item=available.value(digest);row.insert("path",path);row.insert("cacheSide",item.side);row.insert("cacheStamp",item.stamp);result.append(row);}
  }
  return result;
}
namespace {
FileThumbnailCache::Entry presentationValue(FileImageCacheStore::Entry &&entry,int requestedSide,FileThumbnailCache::Validation validation){
  if(entry.image.isNull())return {};
  auto image=std::move(entry.image);const int side=qBound(1,requestedSide,1024);
  if(image.width()>side||image.height()>side)image=image.scaled(side,side,Qt::KeepAspectRatio,Qt::SmoothTransformation);
  return {FileThumbnailCache::compactPreview(std::move(image)),qMin(entry.side,side),validation,entry.stamp};
}
}
FileThumbnailCache::Entry FileThumbnailCache::disk(const QString &path,const QString &key,int requestedSide,bool allowSmaller){
  if(!worker()||requestedSide<1||requestedSide>1024)return {};QByteArray legacy;qint64 changedMs=0;
  const auto stamp=fingerprint(path,&legacy,&changedMs);if(stamp.isEmpty())return {};
  auto cached=memory(key);
  if(!cached.image.isNull()&&cached.sourceStamp==stamp&&cached.attemptedSide>=requestedSide){cached.validation=Validation::Verified;return cached;}
  auto entry=FileImageCacheStore::read(FileImageCacheStore::Domain::Images,hash(key.toUtf8()),stamp,allowSmaller?1:requestedSide,legacy);
  if(qEnvironmentVariableIsSet("FRAME_THUMBNAIL_CACHE_TRACE"))
    qInfo("thumbnail-cache-read key=%s side=%d hit=%d",hash(key.toUtf8()).toHex().constData(),requestedSide,!entry.image.isNull());
  if(!entry.image.isNull()&&entry.stamp!=stamp){
    // Upgrade an older proof without decoding the source only when the cached
    // pixels were written strictly after its latest native metadata change.
    if(changedMs<=0||entry.writtenMs<=changedMs)return {{},0,Validation::Verified,stamp};
    FileImageCacheStore::write(FileImageCacheStore::Domain::Images,entry.key,stamp,entry.image,entry.side,entry.metadata);entry.stamp=stamp;
  }
  if(entry.image.isNull())return {{},0,Validation::Verified,stamp};
  return presentationValue(std::move(entry),requestedSide,Validation::Verified);
}
FileThumbnailCache::Entry FileThumbnailCache::presentationDisk(const QString &key,int requestedSide){
  if(!worker()||requestedSide<1||requestedSide>1024)return {};
  return presentationValue(FileImageCacheStore::readPresentation(hash(key.toUtf8()),1),requestedSide,Validation::Presentation);
}
QByteArray FileThumbnailCache::persist(const QString &path,const QString &key,const QImage &image,int side){
  if(!worker()||side<1||side>1024||image.isNull()||image.width()>1024||image.height()>1024)return {};
  const auto stamp=fingerprint(path);if(stamp.isEmpty())return {};
  const auto cacheKey=hash(key.toUtf8());
  if(!FileImageCacheStore::write(FileImageCacheStore::Domain::Images,cacheKey,stamp,image,side))
    qWarning("thumbnail-cache-persist-failed key=%s side=%d",cacheKey.toHex().constData(),side);
  return stamp;
}
