#include "tile_thumbnails.h"
#include "runtime/file_types.h"
#include "runtime/file_locations.h"
#include "runtime/mime_classification_service.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_thumbnail_cache.h"
#include "runtime/file_png_stream.h"
#include "runtime/mapped_raster.h"
#include "runtime/native_lifecycle_backend.h"
#include "runtime/resource_monitor.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QImageIOHandler>
#include <QPointer>
#include <QRunnable>
#include <QThreadPool>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QThread>
#include <QFile>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <cmath>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
QSet<TileThumbnails *> owners;
QSet<QObject *> workspaces;
std::atomic<int> activeJobs{0};
int activeNativeHelpers=0;

// The helper accepts at most 16 MiPixels and caps a Qt image allocation at
// 128 MiB. Charge the reader's source pixel format, with an eight-byte
// fallback, plus the measured helper base rounded up to 8 MiB.
constexpr qint64 FullRasterHelperBase=8*1024*1024;
// One measured 64 MiB raster plus one 32 MiB raster and both helper bases.
constexpr qint64 FullRasterBudget=112*1024*1024;
constexpr qint64 FullRasterAllocationLimit=128*1024*1024;
std::mutex fullRasterMutex;
std::condition_variable fullRasterChanged;
qint64 fullRasterReserved=0;

void cancelLocalDecodes(const std::shared_ptr<std::atomic_bool> &cancel){
  {
    std::lock_guard lock(fullRasterMutex);
    cancel->store(true);
  }
  fullRasterChanged.notify_all();
}

QImage fullRasterPreview(const QString &path,int side,qint64 pixels,QImage::Format format,
    const std::shared_ptr<std::atomic_bool> &cancel){
  const int pixelBytes=format==QImage::Format_Invalid?8:qMax(4,(int(QImage::toPixelFormat(format).bitsPerPixel())+7)/8);
  const qint64 charge=qMin(FullRasterAllocationLimit,pixels*pixelBytes)+FullRasterHelperBase;
  {
    std::unique_lock lock(fullRasterMutex);
    fullRasterChanged.wait(lock,[&]{return cancel->load()||fullRasterReserved==0||charge<=FullRasterBudget-fullRasterReserved;});
    if(cancel->load())return {};
    fullRasterReserved+=charge;
  }
  const auto release=qScopeGuard([charge]{
    {
      std::lock_guard lock(fullRasterMutex);
      fullRasterReserved-=charge;
    }
    fullRasterChanged.notify_all();
  });
  return FileShellCommands::readThumbnailInWorker(path,side,cancel,true);
}
int activeVideoJobs=0;
TileThumbnails::BudgetState budgetState;
int &decodeSlots=budgetState.limit;
bool budgetKnown=false;
bool budgetProbeQueued=false;
QPointer<ResourceMonitor> budgetMonitor;
QPointer<QObject> budgetMonitorOwner;
QMetaObject::Connection budgetMonitorConnection;
QElapsedTimer budgetAge;
int admissionLimit(){
  if(decodeSlots&&!activeJobs&&(!budgetAge.isValid()||budgetAge.elapsed()>250)){
    decodeSlots=TileThumbnails::MinimumWorkerJobs;budgetKnown=false;
  }
  return decodeSlots;
}
// Sample only while demanded work runs. No idle observer, timer or extra thread.
struct BudgetSample {quint64 sequence=0;int limit=0;};
BudgetSample sampleDecodeBudget(int admitted){
  static std::mutex mutex;
  static std::chrono::steady_clock::time_point sampled;
  static quint64 previousTotal=0,previousIdle=0;
  static quint64 sequence=0;
  const std::unique_lock<std::mutex> lock(mutex,std::try_to_lock);
  if(!lock.owns_lock())return {};
  const auto now=std::chrono::steady_clock::now();
  if(sampled.time_since_epoch().count()&&now-sampled<std::chrono::milliseconds(250))return {};
  sampled=now;
  const auto memory=NativeLifecycle::systemMemory();
  quint64 total=0,idle=0;
#ifdef Q_OS_WIN
  FILETIME idleTime{},kernel{},user{};
  if(GetSystemTimes(&idleTime,&kernel,&user)){
    const auto ticks=[](FILETIME value){return (quint64(value.dwHighDateTime)<<32)|value.dwLowDateTime;};
    idle=ticks(idleTime);total=ticks(kernel)+ticks(user);
  }
#elif defined(Q_OS_LINUX)
  QFile file(QStringLiteral("/proc/stat"));
  if(file.open(QIODevice::ReadOnly)){
    const auto fields=file.readLine(1024).simplified().split(' ');
    // guest and guest_nice are already included in user and nice.
    if(fields.size()>=9&&fields[0]=="cpu"){
      for(int i=1;i<=8;++i)total+=fields[i].toULongLong();
      idle=fields[4].toULongLong()+fields[5].toULongLong();
    }
  }
#endif
  double fraction=-1;
  if(total>previousTotal&&previousTotal&&idle>=previousIdle)
    fraction=qBound(0.,double(idle-previousIdle)/double(total-previousTotal),1.);
  if(total){previousTotal=total;previousIdle=idle;}
  return {++sequence,TileThumbnails::concurrencyForResources(QThread::idealThreadCount(),
    memory.value("availableMb",-1).toDouble(),memory.value("availableCommitMb",-1).toDouble(),
    memory.value("totalMb",-1).toDouble(),fraction,admitted)};
}
enum class MediaKind {None,Image,Video,Unknown};
MediaKind mediaKind(const QString &path){
  if(path.isEmpty())return MediaKind::None;
  if(FileTypes::knownImageName(path))return MediaKind::Image;
  if(FileTypes::knownVideoName(path))return MediaKind::Video;
  if(FileTypes::definitelyNotMedia(path))return MediaKind::None;
  int flags=0;auto *service=MimeClassificationService::instance();
  if(!service||!service->lookup(path,&flags))return MediaKind::Unknown;
  return flags&1?MediaKind::Image:flags&2?MediaKind::Video:MediaKind::None;
}
QThreadPool *workers() {
  static auto *pool=[] {
    auto *result=new QThreadPool(QCoreApplication::instance());
    // Decoder credits remain capped at36. One short-lived support slot keeps
    // local cache presentation runnable while every decoder is waiting on I/O.
    result->setMaxThreadCount(TileThumbnails::MaximumWorkerJobs+1);
    result->setExpiryTimeout(1000);
    result->setObjectName(QStringLiteral("tileThumbnailWorkers"));
    return result;
  }();
  return pool;
}
bool localPath(const QString &path) {
  const auto clean=QDir::fromNativeSeparators(path);
  return QDir::isAbsolutePath(clean)&&!clean.startsWith("//")&&!clean.contains("://");
}
QThreadPool *localRasterWorkers(){
  static auto *pool=[] {
    auto *result=new QThreadPool(QCoreApplication::instance());
    result->setMaxThreadCount(TileThumbnails::MaximumLocalRasterJobs);
    result->setExpiryTimeout(1000);
    result->setObjectName(QStringLiteral("tileRasterWorkers"));
    return result;
  }();
  return pool;
}
QImage decode(const QString &path,int side,const std::shared_ptr<std::atomic_bool> &cancel,bool video) {
  if(video)return FileThumbnailCache::compactPreview(FileShellCommands::readThumbnailInWorker(path,side,cancel));
  const QFileInfo file(path);
  if(!localPath(file.canonicalFilePath())||!file.isFile()||file.size()>64*1024*1024)return {};
  const auto nativeThumbnail=[&]{return FileThumbnailCache::compactPreview(FileShellCommands::readThumbnailInWorker(path,qMin(side,256),cancel));};
  QImageReader reader(path);reader.setAutoTransform(true);
  const auto size=reader.size();
  // Bound full-raster codecs too: scaledSize alone is not an allocation bound.
  const qint64 pixels=qint64(size.width())*size.height();
  if(!size.isValid()||pixels>256*1024*1024)return {};
  if(pixels>16*1024*1024&&!reader.supportsOption(QImageIOHandler::ScaledSize)){
    if(reader.format()=="png"){
      auto streamed=fullRasterPreview(path,side,pixels,reader.imageFormat(),cancel);
      if(!streamed.isNull()||cancel->load())return streamed;
    }
    return nativeThumbnail();
  }
  // Concurrent full-raster decodes must not each expand tens of MiB in the
  // window process. Preserve the Qt decoder, full requested preview and cache.
  if(!reader.supportsOption(QImageIOHandler::ScaledSize)&&pixels*8>TileThumbnails::ByteLimit/2)
    return fullRasterPreview(path,side,pixels,reader.imageFormat(),cancel);
  const auto target=size.width()>side||size.height()>side?size.scaled(side,side,Qt::KeepAspectRatio):size;
  reader.setScaledSize(target);
  // PNG decoding can reuse caller-owned source storage before QImageReader
  // applies its unchanged scaling, transformation and metadata path.
  QImage image;
  const bool streamablePng=reader.format()=="png"&&!reader.supportsOption(QImageIOHandler::ScaledSize)&&target!=size&&
      reader.transformation()==QImageIOHandler::TransformationNone&&
      (reader.imageFormat()==QImage::Format_RGB32||reader.imageFormat()==QImage::Format_ARGB32);
  if(streamablePng)image=FilePngStream::read(path,size,target,cancel.get());
  const bool streamed=!image.isNull();
  if(streamablePng&&cancel->load())return {};
  if(!streamed&&streamablePng)image=TileThumbnails::sourceRaster(size,reader.imageFormat());
  else if(reader.format()=="jpeg"&&reader.supportsOption(QImageIOHandler::ScaledSize))
    image=TileThumbnails::jpegScaledRaster(size,target,reader.imageFormat());
  if((!streamed&&!reader.read(&image))||image.isNull()){
    image={};
    return cancel->load()?QImage():nativeThumbnail();
  }
  if(image.width()>side||image.height()>side)image=image.scaled(side,side,Qt::KeepAspectRatio,Qt::SmoothTransformation);
  return FileThumbnailCache::compactPreview(std::move(image).convertToFormat(QImage::Format_ARGB32_Premultiplied));
}
}
qint64 TileThumbnails::activeSourceRasterBytes(){return MappedRaster::liveBytes(MappedRaster::Domain::ThumbnailSource);}
QImage TileThumbnails::jpegScaledRaster(QSize source,QSize target,QImage::Format format){
  if(format!=QImage::Format_RGB32||!source.isValid()||!target.isValid())return {};
  const QSize intermediate(int((qint64(source.width())+7)/8),int((qint64(source.height())+7)/8));
  if(target.width()>intermediate.width()||target.height()>intermediate.height())return {};
  return sourceRaster(intermediate,format);
}
QImage TileThumbnails::sourceRaster(QSize size,QImage::Format format){
  if(size.width()<1||size.height()<1||size.width()>1048576||size.height()>1048576||
     format<=QImage::Format_Invalid||format>=QImage::NImageFormats)return {};
  const qint64 bits=QImage::toPixelFormat(format).bitsPerPixel();if(bits<1)return {};
  const qint64 stride=((qint64(size.width())*bits+31)/32)*4;
  const qint64 bytes=stride*size.height();
  if(bytes<256*1024||bytes>SourceRasterByteLimit)return {};
  const int limit=QImageReader::allocationLimit();
  const qint64 effectiveStride=((qint64(size.width())*qMax(bits,qint64(32))+31)/32)*4;
  if(limit>0&&effectiveStride*size.height()>qint64(limit)*1024*1024)return {};
  return MappedRaster::allocate(size,format,SourceRasterByteLimit,MappedRaster::Domain::ThumbnailSource);
}
TileThumbnails::TileThumbnails(QObject *parent):QObject(parent) {
  owners.insert(this);
  if(auto *service=MimeClassificationService::instance()){
    connect(service,&MimeClassificationService::changed,this,[this]{m_typeFailed.clear();m_typeFailedBytes=0;m_typeBlockedOnFailure=false;emit changed();});
    connect(service,&MimeClassificationService::capacityAvailable,this,[this]{if(m_typeWaitingCapacity){m_typeWaitingCapacity=false;emit changed();}});
  }
}
void TileThumbnails::retainWorkspace(QObject *owner){
  if(!owner||workspaces.contains(owner))return;
  Q_ASSERT(QThread::currentThread()==QCoreApplication::instance()->thread());
  workspaces.insert(owner);
  connect(owner,&QObject::destroyed,QCoreApplication::instance(),[owner]{
    workspaces.remove(owner);
    if(workspaces.isEmpty()&&owners.isEmpty())FileThumbnailCache::clearMemory();
  });
}
TileThumbnails::~TileThumbnails() {
  cancelLocalDecodes(m_cancel);m_nativeCancel->store(true);owners.remove(this);
  updateMemoryBudget();
  if(owners.isEmpty()&&workspaces.isEmpty())FileThumbnailCache::clearMemory();
  updateBudgetObservation();
}
int TileThumbnails::concurrencyForResources(int cores,double availableMb,double availableCommitMb,
    double totalMb,double idleFraction,int active){
  const int processors=qBound(1,cores,1024);
  int cpu=qBound(MinimumWorkerJobs,processors-1,MaximumWorkerJobs);
  if(std::isfinite(idleFraction)&&idleFraction>=0&&idleFraction<=1){
    // Existing single-thread decode jobs contribute to measured system load.
    // Add their admitted cores back before reserving one core for interaction.
    const int headroom=int(std::floor(processors*idleFraction+qBound(0,active,MaximumWorkerJobs)))-1;
    cpu=qMin(cpu,qMax(MinimumWorkerJobs,headroom));
  }
  if(!std::isfinite(availableMb)||availableMb<0)return MinimumWorkerJobs;
  if(std::isfinite(availableCommitMb)&&availableCommitMb>=0)availableMb=qMin(availableMb,availableCommitMb);
  const double reserve=qMax(512.,std::isfinite(totalMb)?qMax(0.,totalMb)*.1:0.);
  if(availableMb-reserve<MinimumWorkerJobs*256.)return 0;
  const int memory=int(qBound(double(MinimumWorkerJobs),std::floor((availableMb-reserve)/256.),double(MaximumWorkerJobs)));
  return qMin(cpu,memory);
}
int TileThumbnails::workerLimit(){return decodeSlots;}
TileThumbnails::BudgetState TileThumbnails::workerBudget(){return budgetState;}
int TileThumbnails::activeWorkerJobs() {return activeJobs;}
qint64 TileThumbnails::cachedBytes()const{return FileThumbnailCache::referencedBytes(m_admitted.keys());}
void TileThumbnails::updateMemoryBudget(){
  qint64 active=0;
  for(const auto *owner:owners)if(owner)active+=qint64(qMax(owner->m_reserved,owner->m_transitionReserved))*1024;
  FileThumbnailCache::setActiveMemoryBytes(active);
}
void TileThumbnails::clear() {cancelLocalDecodes(m_cancel);m_cancel=std::make_shared<std::atomic_bool>(false);m_failedAttempts.clear();m_typeFailed.clear();m_typeFailedBytes=0;m_typeBlockedOnFailure=false;beginVisibleSet();}
void TileThumbnails::retryClassification(){m_typeFailed.clear();m_typeFailedBytes=0;m_typeBlockedOnFailure=false;emit changed();}
void TileThumbnails::scheduleTypeLookup(const QString &path){
  const auto bytes=path.size()*qsizetype(sizeof(QChar));
  if(m_typeBlockedOnFailure||m_typeFailed.contains(path)||m_typePending.contains(path)||m_typePending.size()>=1024||bytes>128*1024-m_typePendingBytes)return;
  m_typePendingBytes+=bytes;m_typePending.insert(path);m_typeQueued.insert(path);if(m_typePumpQueued)return;m_typePumpQueued=true;
  QMetaObject::invokeMethod(this,[this]{
    m_typePumpQueued=false;if(m_typeQueued.isEmpty())return;auto *service=MimeClassificationService::instance();if(!service){m_typePending.clear();m_typeQueued.clear();m_typePendingBytes=0;return;}
    const auto names=m_typeQueued.values();m_typeQueued.clear();const auto generation=service->providerGeneration();
    if(!service->request(names,this,[this,names,generation](bool okay,QList<int>){
      for(const auto &name:names){const auto bytes=name.size()*qsizetype(sizeof(QChar));if(m_typePending.remove(name))m_typePendingBytes-=bytes;
        if(!okay&&MimeClassificationService::instance()->providerGeneration()==generation&&!m_typeFailed.contains(name)){
          if(m_typeFailed.size()<1024&&bytes<=128*1024-m_typeFailedBytes){m_typeFailed.insert(name);m_typeFailedBytes+=bytes;}else m_typeBlockedOnFailure=true;}}
      emit changed();
    })){
      for(const auto &name:names)if(m_typePending.remove(name))m_typePendingBytes-=name.size()*qsizetype(sizeof(QChar));
      m_typeWaitingCapacity=true;
    }
  },Qt::QueuedConnection);
}
void TileThumbnails::beginVisibleSet(int visibleCount,bool retainInFlight){
  m_transitionReserved=retainInFlight?qMax(m_transitionReserved,m_reserved):0;
  ++m_generation;m_admitted.clear();m_reserved=0;
  updateMemoryBudget();
  // A viewport reflow supersedes queued demand, not already running decodes.
  // Finish bounded in-flight work into the common cache instead of restarting
  // helpers for every resize pixel. Directory replacement/clear still cancels.
  if(!retainInFlight){m_nativeCancel->store(true);m_nativeCancel=std::make_shared<std::atomic_bool>(false);}
  m_nativeQueued.clear();m_nativeOrder.clear();
  m_waitingForBudget=false;updateBudgetObservation();
  if(visibleCount>=0){m_sideBudget=64;for(int side:{128,256,512,1024})if(qint64(side)*side*4*qMax(1,visibleCount)<=ByteLimit)m_sideBudget=side;}
}
void TileThumbnails::finishVisibleSet(){m_transitionReserved=0;updateMemoryBudget();}
QImage TileThumbnails::request(const QString &path,qint64 bytes,qint64 modified,int physicalSide) {
  if(!localPath(path))return {};
  const auto kind=mediaKind(path);if(kind==MediaKind::Unknown){scheduleTypeLookup(path);return {};}
  if(kind==MediaKind::None)return {};
  const bool video=kind==MediaKind::Video;
  const bool native=FileTypes::nativeImageReader(path);
  // One content identity retains its best raster; paint scales it continuously.
  int side=64;while(side<physicalSide&&side<1024)side*=2;
  side=qMin(side,m_sideBudget);if(video||native)side=qMin(side,256);
  const QString key=FileThumbnailCache::identity(path,bytes,modified);
  const auto cached=FileThumbnailCache::memory(key);
  const QImage fallback=cached.image;
  const int attempted=cached.attemptedSide;
  const int reservation=FileThumbnailCache::entryCostKiB(key,qint64(side)*side*4);
  const int previous=m_admitted.value(key);
  if(m_failedAttempts.value(key)>=side)return fallback;
  if((attempted>=side&&cached.validation!=FileThumbnailCache::Validation::NeedsVerification)||cached.validation==FileThumbnailCache::Validation::Presentation){
    // The shared cache retains the full raster even when this paint scales it
    // down. Charge its actual bytes so reflow cannot evict visible previews.
    const int charge=FileThumbnailCache::entryCostKiB(key,fallback.sizeInBytes());
    bool changed=false;
    if(previous&&charge!=previous){m_reserved+=charge-previous;m_admitted.insert(key,charge);changed=true;}
    else if(!previous&&m_admitted.size()<1024&&m_reserved+charge<=ByteLimit/1024){m_admitted.insert(key,charge);m_reserved+=charge;changed=true;}
    if(changed)updateMemoryBudget();
    return fallback;
  }
  if(reservation>previous) {
    if((!previous&&m_admitted.size()>=1024)||m_reserved+reservation-previous>ByteLimit/1024)return fallback;
    m_admitted.insert(key,reservation);m_reserved+=reservation-previous;
    updateMemoryBudget();
  }
  if(m_pending.contains(key)||m_nativeQueued.contains(key)||FileThumbnailCache::claimed(key))return fallback;
  if(native){m_nativeQueued.insert(key,{key,path,bytes,side});m_nativeOrder.append(key);scheduleNativePump();return fallback;}
  if(m_localJobs>=admissionLimit()||activeJobs>=decodeSlots||(video&&activeVideoJobs>=1)){
    if(!decodeSlots){m_waitingForBudget=true;updateBudgetObservation();}return fallback;
  }
  m_waitingForBudget=false;
  if(!FileThumbnailCache::claim(key))return fallback;
  QPointer<TileThumbnails> guard(this);
  const auto cancel=m_cancel;
  const int admitted=activeJobs+1;
  auto *job=QRunnable::create([guard,key,path,side,cancel,video,admitted] {
    const auto budget=sampleDecodeBudget(admitted);
    if(budget.sequence)QMetaObject::invokeMethod(qApp,[budget]{acceptWorkerBudget(budget.sequence,budget.limit);},Qt::QueuedConnection);
    auto release=qScopeGuard([&]{FileThumbnailCache::release(key);});
    QElapsedTimer timer;timer.start();
    auto stored=cancel->load()?FileThumbnailCache::Entry{}:FileThumbnailCache::disk(path,key,side);
    auto image=stored.image;auto proof=stored.sourceStamp;
    if(image.isNull()&&!cancel->load()){
      QMetaObject::invokeMethod(QCoreApplication::instance(),[guard]{if(guard)++guard->m_sourceDecodes;},Qt::QueuedConnection);
      image=decode(path,side,cancel,video);
      if(!image.isNull())proof=FileThumbnailCache::persist(path,key,image,side);
    }
    const int quality=stored.image.isNull()?side:stored.attemptedSide;
    if(!cancel->load())FileThumbnailCache::remember(key,image,quality,FileThumbnailCache::Validation::Verified,proof);
    const auto elapsed=timer.nsecsElapsed();
    FileThumbnailCache::release(key);release.dismiss();
    QMetaObject::invokeMethod(QCoreApplication::instance(),[guard,key,elapsed,video] {
      --activeJobs;
      if(video)--activeVideoJobs;
      if(guard) {
        --guard->m_localJobs;
        ++guard->m_completed;guard->m_decodeNanoseconds+=elapsed;
        guard->m_pending.remove(key);
      }
      // Wake visible owners that could not obtain the shared decode budget.
      wakeOwners();
    },Qt::QueuedConnection);
  });
  m_pending.insert(key);
  ++m_localJobs;
  ++m_submitted;
  ++activeJobs;
  if(video)++activeVideoJobs;
  // I/O admission is not a CPU-raster allocation budget. Reuse a small set of
  // decoder threads instead of retaining a source-sized allocator arena on
  // every admitted native/helper waiting thread.
  localRasterWorkers()->start(job);
  return fallback;
}
void TileThumbnails::prepareCachedPresentation(QObject *owner,QVariantList entries,const QString &directory,const QString &anchor,
    std::function<QVariantList(const QVariantList &)> select,std::function<void()> ready,FileThumbnailCache::ReadPolicy policy,QObject *budgetOwner){
  prepareCachedPresentationImpl(owner,std::move(entries),directory,anchor,std::move(select),std::move(ready),policy,budgetOwner,true);
}
void TileThumbnails::prepareCachedPresentationImpl(QObject *owner,QVariantList entries,const QString &directory,const QString &anchor,
    std::function<QVariantList(const QVariantList &)> select,std::function<void()> ready,FileThumbnailCache::ReadPolicy policy,QObject *budgetOwner,bool allowMemory){
  const QPointer<QObject> guard(owner);
  const QPointer<QObject> budgetGuard(budgetOwner);
  // Small retained screens can be fulfilled from the existing pixel LRU
  // without queuing a disk-index worker. Preserve the same selection and
  // presentation lease; any incomplete item returns to the normal path.
  if(allowMemory&&guard&&entries.size()<=64){
    QVariantList cached;bool complete=true;
    for(const auto &value:std::as_const(entries)){
      auto row=value.toMap();if(row.value("folder").toBool())continue;
      const auto path=FileLocations::directoryEntryPath(directory,row);if(path.isEmpty()){complete=false;break;}
      // The existing thumbnail admission rejects these names before ever
      // consulting the pixel cache, so they cannot contribute a tile preview.
      if(!FileTypes::knownImageName(path)&&!FileTypes::knownVideoName(path)&&FileTypes::definitelyNotMedia(path)){
        if(path==anchor){row.insert("path",path);row.insert("cacheSide",0);row.insert("cacheStamp",QByteArray());cached.append(std::move(row));}
        continue;
      }
      const auto key=FileThumbnailCache::identity(path,row.value("bytes").toLongLong(),row.value("modified").toLongLong());
      const auto entry=FileThumbnailCache::memory(key);if(entry.image.isNull()){complete=false;break;}
      row.insert("path",path);row.insert("cacheSide",entry.attemptedSide);row.insert("cacheStamp",entry.sourceStamp);cached.append(std::move(row));
    }
    if(complete&&!cached.isEmpty()){
      QMetaObject::invokeMethod(qApp,[guard,budgetGuard,cached,entries=std::move(entries),directory,anchor,select=std::move(select),ready=std::move(ready),policy]()mutable{
      if(!guard)return;const auto selected=select(cached);if(!guard)return;bool complete=true;
      for(const auto &value:selected){const auto row=value.toMap();const auto key=FileThumbnailCache::identity(row.value("path").toString(),row.value("bytes").toLongLong(),row.value("modified").toLongLong());
        const auto entry=FileThumbnailCache::memory(key);if(entry.image.isNull()||entry.attemptedSide<row.value("previewSide").toInt()){complete=false;break;}}
      if(complete){
        if(qEnvironmentVariableIsSet("FRAME_PROFILE_PRESENTATION_STAGES"))qInfo("thumbnail-stage memory-fast rows=%d",int(selected.size()));
        if(selected.isEmpty()){if(ready)ready();return;}
        quint64 lease=0;if(budgetGuard){qint64 bytes=0;for(const auto &value:selected){const auto row=value.toMap();const auto side=row.value("previewSide").toInt();
          bytes+=qint64(FileThumbnailCache::entryCostKiB(FileThumbnailCache::identity(row.value("path").toString(),row.value("bytes").toLongLong(),row.value("modified").toLongLong()),qint64(side)*side*4))*1024;}
          lease=FileThumbnailCache::reservePreparedMemory(budgetGuard,bytes);}
        if(policy==FileThumbnailCache::ReadPolicy::RetainedPresentation)for(const auto &value:selected){const auto row=value.toMap();
          const auto key=FileThumbnailCache::identity(row.value("path").toString(),row.value("bytes").toLongLong(),row.value("modified").toLongLong());
          FileThumbnailCache::retainPresentation(key,lease?budgetGuard.data():guard.data(),lease);}
        if(guard&&ready)ready();return;
      }
      prepareCachedPresentationImpl(guard,std::move(entries),directory,anchor,std::move(select),std::move(ready),policy,budgetGuard,false);
      },Qt::QueuedConnection);return;
    }
  }
  struct Trace {QElapsedTimer clock;std::atomic_int hits{0},reads{0};};
  std::shared_ptr<Trace> trace;qulonglong traceKey=0;if(qEnvironmentVariableIsSet("FRAME_PROFILE_PRESENTATION_STAGES")){trace=std::make_shared<Trace>();trace->clock.start();traceKey=qHash(directory);}
  workers()->start(QRunnable::create([guard,budgetGuard,entries=std::move(entries),directory,anchor,select=std::move(select),ready=std::move(ready),policy,trace,traceKey]()mutable{
    const auto cached=FileThumbnailCache::cachedEntries(entries,directory,anchor);
    if(trace)qInfo("thumbnail-stage index-ready key=%llu ms=%lld rows=%d",traceKey,trace->clock.elapsed(),int(cached.size()));
    QMetaObject::invokeMethod(qApp,[guard,budgetGuard,cached,select=std::move(select),ready=std::move(ready),policy,trace,traceKey]()mutable{
      if(!guard)return;auto selected=select(cached);
      if(trace)qInfo("thumbnail-stage projection-ready key=%llu ms=%lld rows=%d",traceKey,trace->clock.elapsed(),int(selected.size()));
      if(selected.isEmpty()){ready();return;}
      quint64 preparedLease=0;
      if(budgetGuard){qint64 bytes=0;for(const auto &value:selected){const auto row=value.toMap();const auto path=row.value("path").toString();const int side=row.value("previewSide").toInt();
        bytes+=qint64(FileThumbnailCache::entryCostKiB(FileThumbnailCache::identity(path,row.value("bytes").toLongLong(),row.value("modified").toLongLong()),qint64(side)*side*4))*1024;}
        preparedLease=FileThumbnailCache::reservePreparedMemory(budgetGuard,bytes);}
      struct Completion {
        Completion(int count,QObject *owner,std::function<void()> callback):remaining(count),guard(owner),ready(std::move(callback)){}
        std::atomic_int remaining;QPointer<QObject> guard;std::function<void()> ready;
      };
      const int lanes=qMin(4,selected.size());
      auto completion=std::make_shared<Completion>(lanes,guard.data(),std::move(ready));
      for(int lane=0;lane<lanes;++lane)workers()->start(QRunnable::create([guard,budgetGuard,preparedLease,selected,lane,lanes,completion,policy,trace,traceKey]{
        for(int index=lane;index<selected.size();index+=lanes){const auto &value=selected[index];
          if(!guard)break;const auto row=value.toMap();const auto path=row.value("path").toString();
          const auto key=FileThumbnailCache::identity(path,row.value("bytes").toLongLong(),row.value("modified").toLongLong());
          const int side=row.value("previewSide").toInt();
          const bool retained=policy==FileThumbnailCache::ReadPolicy::RetainedPresentation;
          const auto previous=FileThumbnailCache::memory(key);
          if(FileThumbnailCache::canReuseForPresentation(previous,side,row.value("cacheSide").toInt(),row.value("cacheStamp").toByteArray(),policy)){
            if(trace)++trace->hits;
            if(retained&&(previous.attemptedSide>=side||previous.validation!=FileThumbnailCache::Validation::Verified))FileThumbnailCache::retainPresentation(key,preparedLease?budgetGuard.data():guard.data(),preparedLease);
            continue;
          }
          if(trace)++trace->reads;
          const auto cached=retained?FileThumbnailCache::presentationDisk(key,side):FileThumbnailCache::disk(path,key,side,true);
          if(!cached.image.isNull())FileThumbnailCache::remember(key,cached.image,cached.attemptedSide,cached.validation,cached.sourceStamp,retained?(preparedLease?budgetGuard.data():guard.data()):nullptr,retained?preparedLease:0);
        }
        if(completion->remaining.fetch_sub(1)==1){if(trace)qInfo("thumbnail-stage reads-ready key=%llu ms=%lld memory-hits=%d disk-reads=%d",traceKey,trace->clock.elapsed(),trace->hits.load(),trace->reads.load());QMetaObject::invokeMethod(qApp,[completion]{if(completion->guard)completion->ready();},Qt::QueuedConnection);}
      }));
    },Qt::QueuedConnection);
  }));
}
void TileThumbnails::releaseCachedPresentation(QObject *owner){FileThumbnailCache::releasePreparedMemory(owner);updateMemoryBudget();}
void TileThumbnails::wakeOwners(){
  const auto live=owners;
  for(auto *owner:live)if(owners.contains(owner)){owner->scheduleNativePump();emit owner->changed();}
  updateBudgetObservation();
}
void TileThumbnails::acceptWorkerBudget(quint64 sequence,int limit){
  if(!budgetState.accept(sequence,limit))return;
  budgetKnown=true;budgetAge.start();wakeOwners();
}
void TileThumbnails::scheduleBudgetProbe(){
  if(budgetProbeQueued||owners.isEmpty())return;
  budgetProbeQueued=true;
  workers()->start(QRunnable::create([]{
    const auto budget=sampleDecodeBudget(activeJobs.load());
    QMetaObject::invokeMethod(qApp,[budget]{budgetProbeQueued=false;if(budget.sequence)acceptWorkerBudget(budget.sequence,budget.limit);},Qt::QueuedConnection);
  }));
}
void TileThumbnails::updateBudgetObservation(){
  bool demand=false;
  if(!decodeSlots)for(auto *owner:owners)if(owner->m_waitingForBudget||!owner->m_nativeQueued.isEmpty()){demand=true;break;}
  if(demand&&!budgetMonitorConnection&&!QCoreApplication::closingDown()){
    budgetMonitor=ResourceMonitor::instance();
    if(!budgetMonitorOwner)budgetMonitorOwner=new QObject(qApp);
    budgetMonitorConnection=QObject::connect(budgetMonitor,&ResourceMonitor::sampleCompleted,qApp,[](const QVariantMap &){scheduleBudgetProbe();});
    budgetMonitor->setBackgroundSampling(budgetMonitorOwner,true);
  }else if(!demand&&budgetMonitorConnection){
    QObject::disconnect(budgetMonitorConnection);budgetMonitorConnection={};
    if(budgetMonitor)budgetMonitor->setBackgroundSampling(budgetMonitorOwner,false);
  }
}
void TileThumbnails::scheduleNativePump(){
  if(m_nativePumpQueued||m_nativeQueued.isEmpty())return;
  m_nativePumpQueued=true;
  QMetaObject::invokeMethod(this,[this]{m_nativePumpQueued=false;pumpNativeBatches();},Qt::QueuedConnection);
}
void TileThumbnails::pumpNativeBatches(){
  if(!admissionLimit()){updateBudgetObservation();return;}
  while(activeJobs<admissionLimit()&&activeNativeHelpers<MaximumNativeHelpers&&!m_nativeOrder.isEmpty()){
    QList<NativeDemand> batch;
    QList<FileShellCommands::ThumbnailRequest> requests;
    const int free=qMax(1,decodeSlots-activeJobs);
    int decoders=qMin(FileShellCommands::ThumbnailParallelLimit,free);
    int batchLimit=qMin(FileShellCommands::ThumbnailBatchLimit,2*decoders);
    while(!m_nativeOrder.isEmpty()&&batch.size()<batchLimit){
      const auto key=m_nativeOrder.first();
      if(!m_nativeQueued.contains(key)){m_nativeOrder.takeFirst();continue;}
      const auto demand=m_nativeQueued.value(key);
      const auto codec=FileTypes::nativeImageCodec(demand.path);
      if(codec!=FileTypes::NativeImageCodec::None){decoders=qMin(decoders,4);batchLimit=decoders;}
      if(demand.bytes>LargeNativeSourceBytes){
        const int limit=codec==FileTypes::NativeImageCodec::Radiance?2:LargeNativeBatchLimit;
        if(batch.size()>=limit)break;
        decoders=qMin(decoders,codec==FileTypes::NativeImageCodec::Radiance?2:1);batchLimit=limit;
      }
      if(FileThumbnailCache::memory(key).attemptedSide>=demand.side){m_nativeOrder.takeFirst();m_nativeQueued.remove(key);continue;}
      if(!FileThumbnailCache::claim(key)){if(batch.isEmpty())return;break;}
      m_nativeOrder.takeFirst();m_nativeQueued.remove(key);
      batch.append(demand);requests.append({demand.path,demand.side,demand.bytes});m_pending.insert(key);
    }
    if(batch.isEmpty())continue;
    const int parallel=qMin(decoders,int(batch.size()));
    activeJobs+=parallel;++activeNativeHelpers;m_nativeJobs+=int(batch.size());m_submitted+=quint64(batch.size());
    const auto generation=m_generation;const auto cancel=m_nativeCancel;
    const QPointer<TileThumbnails> guard=this;
    const int admitted=activeJobs;
    workers()->start(QRunnable::create([guard,batch,requests,generation,cancel,admitted,parallel]{
      const auto budget=sampleDecodeBudget(admitted);
      if(budget.sequence)QMetaObject::invokeMethod(qApp,[budget]{acceptWorkerBudget(budget.sequence,budget.limit);},Qt::QueuedConnection);
      QSet<QString> held;for(const auto &item:batch)held.insert(item.key);QVector<QByteArray> proofs(batch.size());
      auto release=qScopeGuard([&]{for(const auto &key:held)FileThumbnailCache::release(key);});
      QElapsedTimer timer;timer.start();
      const auto receive=[guard,batch,generation,cancel,&held,&proofs](int index,QImage image,bool processed,int quality=0){
        const auto budget=sampleDecodeBudget(activeJobs.load());
        if(budget.sequence)QMetaObject::invokeMethod(qApp,[budget]{acceptWorkerBudget(budget.sequence,budget.limit);},Qt::QueuedConnection);
        const auto demand=batch[index];
        if(processed&&!cancel->load())FileThumbnailCache::remember(demand.key,image,quality?quality:demand.side,FileThumbnailCache::Validation::Verified,proofs[index]);
        if(held.remove(demand.key))FileThumbnailCache::release(demand.key);
        const bool failed=processed&&image.isNull();
        QMetaObject::invokeMethod(QCoreApplication::instance(),[guard,demand,generation,cancel,processed,failed]{
          if(!guard)return;
          --guard->m_nativeJobs;
          guard->m_pending.remove(demand.key);if(processed)++guard->m_completed;
          if(cancel->load())return;
          if(guard->m_generation!=generation){if(processed)wakeOwners();return;}
          if(!processed){
            if(!guard->m_nativeQueued.contains(demand.key)){guard->m_nativeQueued.insert(demand.key,demand);guard->m_nativeOrder.append(demand.key);}
          }else {
            if(failed&&guard->m_failedAttempts.size()<1024)
              guard->m_failedAttempts.insert(demand.key,qMax(guard->m_failedAttempts.value(demand.key),demand.side));
            else if(!failed)guard->m_failedAttempts.remove(demand.key);
            wakeOwners();
          }
        },Qt::QueuedConnection);
      };
      QList<FileShellCommands::ThumbnailRequest> missing;QList<int> indices;
      for(int i=0;i<batch.size();++i){
        const auto cached=cancel->load()?FileThumbnailCache::Entry{}:FileThumbnailCache::disk(batch[i].path,batch[i].key,batch[i].side);
        if(qEnvironmentVariableIsSet("FRAME_WORKLOAD_HELPER_ATTRIBUTION"))qInfo()<<"owned-thumbnail-demand"<<qHash(batch[i].key)<<"side"<<batch[i].side<<"disk"<<!cached.image.isNull()<<"quality"<<cached.attemptedSide;
        proofs[i]=cached.sourceStamp;
        if(!cached.image.isNull())receive(i,cached.image,true,cached.attemptedSide);
        else {missing.append(requests[i]);indices.append(i);}
      }
      if(!missing.isEmpty()&&!cancel->load()){
        const auto count=missing.size();
        QMetaObject::invokeMethod(QCoreApplication::instance(),[guard,count]{if(guard){++guard->m_nativeBatches;guard->m_sourceDecodes+=quint64(count);}},Qt::QueuedConnection);
        FileShellCommands::readThumbnailsInWorker(missing,cancel,[&](int item,QImage image,bool processed){
          const int index=indices[item];const auto &demand=batch[index];
          image=FileThumbnailCache::compactPreview(std::move(image));
          if(!image.isNull())proofs[index]=FileThumbnailCache::persist(demand.path,demand.key,image,demand.side);
          receive(index,image,processed);
        },qMin(parallel,int(missing.size())));
      }else for(int index:indices)receive(index,{},true);
      const auto elapsed=timer.nsecsElapsed();
      QMetaObject::invokeMethod(QCoreApplication::instance(),[guard,elapsed,parallel]{
        activeJobs-=parallel;--activeNativeHelpers;
        if(guard)guard->m_decodeNanoseconds+=elapsed;
        wakeOwners();
      },Qt::QueuedConnection);
    }));
  }
}
