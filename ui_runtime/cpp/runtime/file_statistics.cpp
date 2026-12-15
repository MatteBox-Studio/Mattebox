#include "file_statistics.h"
#include "file_shell_commands.h"
#include "file_types.h"
#include "mime_classification_service.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QPointer>
#include <QRunnable>
#include <QSet>
#include <QThreadPool>
#include <filesystem>
#include <limits>
#include <mutex>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace {
namespace fs=std::filesystem;
struct Entry {bool valid=false,folder=false,link=false;quint64 bytes=0,allocated=0;bool allocationKnown=true;quint32 error=0;};
fs::path native(const QString &path){
#ifdef Q_OS_WIN
  const auto absolute=path.size()==2&&path.endsWith(':')?path+'/':path;
  auto value=QDir::toNativeSeparators(QFileInfo(absolute).absoluteFilePath());
  if(!value.startsWith("\\\\?\\"))value=value.startsWith("\\\\")?"\\\\?\\UNC\\"+value.mid(2):"\\\\?\\"+value;
  return fs::path(value.toStdWString());
#else
  return fs::u8path(path.toUtf8().constData());
#endif
}
QString key(const QString &path){
  auto value=QDir::cleanPath(QFileInfo(path).absoluteFilePath());
  if(value.size()>1&&value.endsWith('/'))value.chop(1);
#ifdef Q_OS_WIN
  value=value.toCaseFolded();
#endif
  return value;
}
QString displayPath(const fs::path &path){
#ifdef Q_OS_WIN
  return QDir::toNativeSeparators(QString::fromStdWString(path.native()));
#else
  return QFile::decodeName(path.native().c_str());
#endif
}
quint64 clusterSize(const fs::path &path){
#ifdef Q_OS_WIN
  wchar_t volume[32768];DWORD sectors=0,bytes=0,free=0,total=0;
  if(GetVolumePathNameW(path.c_str(),volume,32768)&&GetDiskFreeSpaceW(volume,&sectors,&bytes,&free,&total))return quint64(sectors)*bytes;
#endif
  Q_UNUSED(path)
  return 0;
}
Entry inspect(const fs::path &path,quint64 cluster=0){
  Entry result;
#ifdef Q_OS_WIN
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data)){result.error=GetLastError();return result;}
  const DWORD attributes=data.dwFileAttributes;
  result.folder=attributes&FILE_ATTRIBUTE_DIRECTORY;result.link=attributes&FILE_ATTRIBUTE_REPARSE_POINT;
  if(result.folder){result.valid=true;return result;}
  result.bytes=(quint64(data.nFileSizeHigh)<<32)|data.nFileSizeLow;result.valid=true;
  // Match Explorer: ordinary files round EOF to clusters, sparse/compressed use physical bytes.
  if(attributes&(FILE_ATTRIBUTE_SPARSE_FILE|FILE_ATTRIBUTE_COMPRESSED)){
    DWORD high=0;SetLastError(NO_ERROR);const DWORD low=GetCompressedFileSizeW(path.c_str(),&high);
    if(low!=INVALID_FILE_SIZE||GetLastError()==NO_ERROR)result.allocated=(quint64(high)<<32)|low;
    else {result.allocationKnown=false;result.error=GetLastError();}
  }else if(cluster&&result.bytes<=(std::numeric_limits<quint64>::max)()-(cluster-1))result.allocated=((result.bytes+cluster-1)/cluster)*cluster;
  else {result.allocationKnown=false;result.error=cluster?ERROR_ARITHMETIC_OVERFLOW:ERROR_NOT_SUPPORTED;}
#else
  Q_UNUSED(cluster)
  struct stat info{};if(lstat(path.c_str(),&info)!=0){result.error=errno;return result;}
  result.valid=true;result.folder=S_ISDIR(info.st_mode);result.link=S_ISLNK(info.st_mode);
  if(!result.folder){result.bytes=quint64(qMax<qint64>(0,info.st_size));result.allocated=quint64(qMax<qint64>(0,info.st_blocks))*512;}
#endif
  return result;
}
void add(quint64 &total,quint64 value,FileStatisticsResult &result){
  if(value>(std::numeric_limits<quint64>::max)()-total){++result.errors;total=(std::numeric_limits<quint64>::max)();}else total+=value;
}
QThreadPool *pool(){
  static auto *owner=[] {auto *value=new QThreadPool(qApp);value->setMaxThreadCount(2);value->setExpiryTimeout(1000);return value;}();
  return owner;
}
}
FileStatistics::FileStatistics(QObject *parent):QObject(parent){
  qRegisterMetaType<FileStatisticsResult>();connect(qApp,&QCoreApplication::aboutToQuit,this,&FileStatistics::cancel);
}
FileStatistics::~FileStatistics(){cancel();}
void FileStatistics::cancel(){++m_generation;delete m_classification.data();m_classification.clear();m_hasPending=false;m_pendingReady=false;m_pending.clear();if(m_cancel)m_cancel->store(true);}
void FileStatistics::classifyImageNames(const QStringList &paths,QObject *lifetime,std::function<void(bool,bool)> complete){
  if(!lifetime){complete(false,false);return;}
  struct State {QStringList paths;qsizetype position=0;quint64 generation=0;QPointer<QObject> owner;QMetaObject::Connection death;std::function<void(bool,bool)> done;};
  auto state=std::make_shared<State>();state->paths=paths;state->owner=lifetime;state->done=std::move(complete);
  auto *service=MimeClassificationService::instance();state->generation=service->providerGeneration();
  auto next=std::make_shared<std::function<void()>>();
  state->death=QObject::connect(lifetime,&QObject::destroyed,[weak=std::weak_ptr<std::function<void()>>(next)]{
    if(auto action=weak.lock())QMetaObject::invokeMethod(qApp,[action]{*action={};},Qt::QueuedConnection);
  });
  const auto finish=[state,next](bool known,bool images){QObject::disconnect(state->death);auto done=std::move(state->done);
    QMetaObject::invokeMethod(qApp,[next]{*next={};},Qt::QueuedConnection);done(known,images);};
  *next=[state,next,service,finish]{
    if(!state->owner){QMetaObject::invokeMethod(qApp,[next]{*next={};},Qt::QueuedConnection);return;}
    if(state->generation!=service->providerGeneration()){finish(false,false);return;}
    QStringList names;qsizetype bytes=0;int examined=0;
    while(state->position<state->paths.size()&&names.size()<128&&examined++<128){
      const auto &path=state->paths.at(state->position);
      if(FileTypes::knownImageName(path)){++state->position;continue;}
      int flags=0;if(service->lookup(path,&flags)){++state->position;if(!(flags&1)){finish(true,false);return;}continue;}
      const auto cost=path.size()*2;if(!names.isEmpty()&&bytes+cost>512*1024)break;
      if(cost>512*1024){finish(false,false);return;}
      names.append(path);bytes+=cost;++state->position;
    }
    if(names.isEmpty()){if(state->position<state->paths.size()){
        QMetaObject::invokeMethod(state->owner,[next]{if(*next)(*next)();},Qt::QueuedConnection);return;}
      finish(true,!state->paths.isEmpty());return;}
    const bool accepted=service->request(names,state->owner,[state,next,service,finish,count=names.size()](bool okay,QList<int> flags){
      if(!state->owner){QMetaObject::invokeMethod(qApp,[next]{*next={};},Qt::QueuedConnection);return;}
      if(!okay||flags.size()!=count||state->generation!=service->providerGeneration()){
        finish(false,false);return;}
      for(int value:flags)if(!(value&1)){finish(true,false);return;}
      (*next)();
    });
    if(!accepted)finish(false,false);
  };
  (*next)();
}
FileStatisticsResult FileStatistics::scan(const QStringList &paths,const std::atomic_bool &cancelled,
    const std::function<void(const FileStatisticsResult &)> &progress){
  FileStatisticsResult result;
  if(cancelled.load()){result.cancelled=true;result.complete=true;return result;}
  QSet<QString> selected,consumed;for(const auto &path:paths){if(cancelled.load())break;selected.insert(key(path));}
  QElapsedTimer clock;clock.start();
  const auto issue=[&](const fs::path &path,const char *operation,quint32 code){
    ++result.errors;
    if(result.errorDetails.size()<8)result.errorDetails.append(displayPath(path)+" ["+operation+": "+QString::number(code)+']');
  };
  quint64 cluster=0;
  const auto visit=[&](const fs::path &path,bool includeFolder=true){
    const auto entry=inspect(path,cluster);if(!entry.valid){issue(path,"metadata",entry.error);return false;}
    if(entry.folder){if(includeFolder)++result.folders;}
    else {++result.files;add(result.bytes,entry.bytes,result);add(result.allocated,entry.allocated,result);if(!entry.allocationKnown)issue(path,"allocation",entry.error);}
    if(progress&&clock.elapsed()>=100){progress(result);clock.restart();}
    return entry.folder&&!entry.link;
  };
  for(const auto &path:paths){
    if(cancelled.load())break;
    const auto identity=key(path);if(consumed.contains(identity))continue;consumed.insert(identity);
    bool covered=false;auto ancestor=identity;
    for(int slash=ancestor.lastIndexOf('/');slash>=0;slash=ancestor.lastIndexOf('/')){
      ancestor=slash==0?QString("/"):ancestor.left(slash);
      if(selected.contains(ancestor)){const auto entry=inspect(native(ancestor));covered=entry.valid&&entry.folder&&!entry.link;}
      if(covered||slash==0)break;
    }
    if(covered)continue;
    const auto root=native(path);cluster=clusterSize(root);if(!visit(root,selected.size()!=1))continue;
    std::error_code error;std::vector<fs::directory_iterator> stack;
    fs::directory_iterator begin(root,error);if(error){issue(root,"enumeration",error.value());continue;}stack.push_back(std::move(begin));
    while(!stack.empty()&&!cancelled.load()){
      auto &iterator=stack.back();if(iterator==fs::directory_iterator()){stack.pop_back();continue;}
      const auto child=iterator->path();iterator.increment(error);
      if(error){issue(child,"enumeration",error.value());stack.pop_back();error.clear();}
      if(visit(child)){
        fs::directory_iterator children(child,error);
        if(error){issue(child,"enumeration",error.value());error.clear();}else stack.push_back(std::move(children));
      }
    }
  }
  result.cancelled=cancelled.load();result.complete=true;if(progress)progress(result);return result;
}
void FileStatistics::start(QStringList paths){
  cancel();m_pending=std::move(paths);m_hasPending=true;const auto generation=m_generation;
  auto *classification=new QObject(this);m_classification=classification;
  classifyImageNames(m_pending,classification,[this,generation,classification](bool known,bool images){
    if(generation!=m_generation||!m_hasPending)return;m_pendingReady=true;m_pendingImages=known&&images;
    m_classification.clear();classification->deleteLater();
    const QPointer<FileStatistics> guard(this);if(!known||!images)emit imageClassification(known,false);if(guard&&!m_running)launch();
  });
}
void FileStatistics::launch(){
  if(!m_pendingReady)return;
  auto paths=std::move(m_pending);const bool onlyImages=m_pendingImages;m_pendingReady=false;m_hasPending=false;m_running=true;
  m_cancel=std::make_shared<std::atomic_bool>(false);const auto stop=m_cancel;
  struct Pending {std::mutex mutex;FileStatisticsResult latest;bool queued=false;};
  auto pending=std::make_shared<Pending>();QPointer<FileStatistics> target(this);QPointer<QCoreApplication> app(qApp);
  const auto report=[pending,target,stop,app](const FileStatisticsResult &value){
    if(stop->load()||!app)return;
    {std::lock_guard<std::mutex> lock(pending->mutex);pending->latest=value;if(pending->queued)return;pending->queued=true;}
    QMetaObject::invokeMethod(app,[pending,target,stop]{
      FileStatisticsResult value;{std::lock_guard<std::mutex> lock(pending->mutex);value=pending->latest;pending->queued=false;}
      if(target&&!stop->load()&&target->m_cancel==stop)emit target->changed(value);
    },Qt::QueuedConnection);
  };
  pool()->start(QRunnable::create([paths=std::move(paths),stop,report,target,app,onlyImages]{
    bool imageFiles=onlyImages;
    if(imageFiles)for(const auto &path:paths){
      if(stop->load()){imageFiles=false;break;}
      std::error_code error;const bool regular=fs::is_regular_file(native(path),error);
      if(error||!regular){imageFiles=false;break;}
    }
    if(onlyImages&&!stop->load()&&app)QMetaObject::invokeMethod(app,[target,stop,imageFiles]{
      if(target&&!stop->load()&&target->m_cancel==stop)emit target->imageClassification(true,imageFiles);
    },Qt::QueuedConnection);
    auto result=scan(paths,*stop,[&](const FileStatisticsResult &value){if(!value.complete)report(value);});
    QStringList images;QSet<QString> seen;
    for(const auto &path:paths){const auto identity=key(path);if(seen.contains(identity))continue;seen.insert(identity);images.append(path);
    }
    if(imageFiles&&result.files==quint64(images.size())&&!result.folders&&!stop->load()){
      const auto sizes=FileShellCommands::readImageSizesInWorker(images,stop);
      for(int i=0;i<images.size();++i){const auto size=sizes.value(i);
        if(!size.isValid()){++result.unknownImageSizes;continue;}
        if(!result.imageSize.isValid())result.imageSize=size;else if(result.imageSize!=size)result.mixedImageSizes=true;
      }
    }
    report(result);
    if(app)QMetaObject::invokeMethod(app,[target]{
      if(target){target->m_running=false;if(target->m_hasPending)target->launch();}
    },Qt::QueuedConnection);
  }));
}
