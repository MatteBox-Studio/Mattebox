#include "file_operations.h"
#include "file_operation_history.h"
#include "file_history_storage.h"
#include "file_mutation.h"
#include "native_file_operations.h"
#include "native_file_operation_host.h"
#include <QWidget>
#include <QWindow>
#include <QMutex>
#include <QMutexLocker>
#include <QScopedValueRollback>
#include "directory_monitor.h"
#include "file_locations.h"
#include "mime_classification_service.h"
#include <QCoreApplication>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QDir>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QMetaMethod>
#include <QRunnable>
#include <algorithm>
#include <utility>
#ifdef Q_OS_WIN
#include <windows.h>
#include <sherrors.h>
#endif

namespace {
struct RenameMediaReceipt {int flags=-1;quint64 generation=0;};
#ifdef Q_OS_WIN
bool localForcePath(const QString &path){
  const auto clean=QDir::fromNativeSeparators(path);
  if(clean.size()<3||!clean.at(0).isLetter()||clean.at(1)!=':'||clean.at(2)!='/')return false;
  const auto root=QDir::toNativeSeparators(clean.left(3));const auto type=GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16()));
  return type==DRIVE_FIXED||type==DRIVE_REMOVABLE||type==DRIVE_RAMDISK;
}
bool sameForcePath(const QString &a,const QString &b){return QDir::cleanPath(QDir::fromNativeSeparators(a)).compare(QDir::cleanPath(QDir::fromNativeSeparators(b)),Qt::CaseInsensitive)==0;}
bool sourceSharingFailure(int value){
  const auto status=HRESULT(value);
  return status==COPYENGINE_E_SHARING_VIOLATION_SRC;
}
bool genericSharingFailure(int value){
  const auto status=HRESULT(value);
  return status==HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)||status==HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION);
}
#endif
class RenameMediaPreparation final:public QObject {
public:
  RenameMediaPreparation(MimeClassificationService *service,QString name,std::shared_ptr<RenameMediaReceipt> receipt,
                         QObject *parent,std::function<void()> ready)
      :QObject(parent),m_service(service),m_name(std::move(name)),m_receipt(std::move(receipt)),m_ready(std::move(ready)){
    if(m_service)connect(m_service,&QObject::destroyed,this,[this]{finish();});
  }
  void start(){
    if(!m_service||!m_service->hasMediaConsumers()||m_name.size()>32768||m_name.contains(QChar::Null)){finish();return;}
    const QPointer<RenameMediaPreparation> guard(this);
    if(m_service->request({m_name},this,[guard](bool okay,QList<int> flags){
      if(!guard)return;if(okay&&flags.size()==1&&guard->m_service){guard->m_receipt->flags=flags.first();guard->m_receipt->generation=guard->m_service->providerGeneration();}
      guard->finish();
    }))return;
    connect(m_service,&MimeClassificationService::capacityAvailable,this,[this]{start();},Qt::SingleShotConnection);
  }
private:
  void finish(){
    const QPointer<RenameMediaPreparation> guard(this);auto ready=std::move(m_ready);if(ready)ready();if(guard)deleteLater();
  }
  QPointer<MimeClassificationService> m_service;QString m_name;std::shared_ptr<RenameMediaReceipt> m_receipt;
  std::function<void()> m_ready;
};
}

struct FileOperations::NativeFailureState {
  Transfer request;
  FileHistoryStorage source,destination;
  QList<FileHistoryStorage> sources;
  QByteArray sourceIdentity;
  QString renameName;
  bool hasDestination=false,renaming=false;
  QMetaObject::Connection ownerDestroyed;
};

QString FileOperations::perform(const QStringList &sources,const QString &directory,Kind kind,FileOperationTransaction *history,const QString &targetName){
  if(kind==Kind::Trash&&!recycleBinEnabled())return QString::fromUtf16(u"\u7cfb\u7edf\u653f\u7b56\u5df2\u7981\u7528\u56de\u6536\u7ad9");
  for(const auto &source:sources){
    const QFileInfo info(source);
    if(!info.isAbsolute()||info.isRoot()||(!info.exists()&&!info.isSymLink()))return FileMutation::describe(FileMutation::Action::Move,source,std::make_error_code(std::errc::no_such_file_or_directory));
#ifndef Q_OS_WIN
    if(kind==Kind::Trash){FileTrash::Receipt receipt;const auto error=FileTrash::move(source,receipt);FileHistory::recycled(history,receipt);if(!error.isEmpty())return error;continue;}
    if(kind==Kind::Permanent){
      const bool removed=info.isDir()&&!info.isSymLink()?QDir(source).removeRecursively():QFile::remove(source);
      if(!removed)return FileMutation::describe(FileMutation::Action::Remove,source);continue;
    }
#else
    if(kind==Kind::Trash||kind==Kind::Permanent)return FileMutation::describe(FileMutation::Action::Remove,source,std::make_error_code(std::errc::operation_not_supported));
#endif
    // This path serves existing rename/create history only. Public copy/move
    // requests go exclusively through the native operation service below.
    if(kind!=Kind::Move)return FileMutation::describe(FileMutation::Action::Copy,source,std::make_error_code(std::errc::operation_not_supported));
    const auto target=QDir(directory).filePath(targetName.isEmpty()?info.fileName():targetName);
    const auto error=FileMutation::rename(source,target);
    if(error)return FileMutation::describe(FileMutation::Action::Move,source,error);
    FileHistory::moved(history,source,target);
  }
  return {};
}
FileOperations::FileOperations(QObject *parent) : QObject(parent) {
  m_pool.setMaxThreadCount(3);m_pool.setExpiryTimeout(1000);refreshCreationTypes();
  if(qobject_cast<QApplication *>(QCoreApplication::instance()))connect(QApplication::clipboard(),&QClipboard::dataChanged,this,[this]{if(++m_clipboardGeneration==0)++m_clipboardGeneration;});
  connect(QCoreApplication::instance(),&QCoreApplication::aboutToQuit,this,&FileOperations::beginShutdown,Qt::DirectConnection);
}
QString FileOperations::clipboardPaths(const QStringList &paths) {
  QStringList result;
  result.reserve(paths.size());
  for (const auto &path : paths)
    result.append(QDir::toNativeSeparators(QDir::cleanPath(QFileInfo(path).absoluteFilePath())));
  return result.join('\n');
}
bool FileOperations::recycleBinEnabled(){
#ifdef Q_OS_WIN
  for(const auto root:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE}){
    DWORD disabled=0,size=sizeof(disabled);
    const auto result=RegGetValueW(root,L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer",L"NoRecycleFiles",RRF_RT_REG_DWORD,nullptr,&disabled,&size);
    if((result==ERROR_SUCCESS&&disabled)||result==ERROR_ACCESS_DENIED)return false;
  }
#endif
  return true;
}
FileOperations::~FileOperations() {
  beginShutdown();
  // Finish admitted work before collecting storage: its GUI completion may
  // never run after the event loop stops. Weak registration includes those
  // transactions without retaining evicted history throughout the session.
  m_pool.waitForDone();
  QList<std::shared_ptr<FileOperationTransaction>> history;
  {
    QMutexLocker lock(&m_historyRegistryMutex);
    for(const auto &weak:m_historyRegistry)if(const auto entry=weak.lock())history.append(entry);
    m_historyRegistry.clear();
  }
  m_mutations.clear();m_undo.clear();m_redo.clear();
  // Shutdown consumes only this owner's reserved undo storage. Directory
  // observers use root notifications/inotify and need no GUI acknowledgement
  // to release descendant handles here. User mutations keep their normal lease.
  if(!history.isEmpty())m_pool.start(QRunnable::create([history]{for(const auto &entry:history)FileHistory::cleanup(*entry);}));
  m_pool.waitForDone();
}
void FileOperations::beginShutdown(){
  if(m_shuttingDown)return;m_shuttingDown=true;m_mutations.clear();
  for(const auto &failure:std::as_const(m_nativeFailures))QObject::disconnect(failure->ownerDestroyed);
  m_nativeFailures.clear();
  if(m_creationCancelled)m_creationCancelled->store(true);
  for(const auto &cancelled:m_archiveCancelled)cancelled->store(true);
  for(const auto &entry:m_transfers)if(entry.cancelled)entry.cancelled->store(true);
#ifdef Q_OS_WIN
  QSet<HWND> owners;
  for(const auto &entry:m_transfers)if(entry.nativeOwner)owners.insert(reinterpret_cast<HWND>(entry.nativeOwner));
  for(const auto owner:owners)if(IsWindow(owner)){
    PostMessageW(owner,WM_CANCELMODE,0,0);
    struct Context {HWND owner;};Context context{owner};
    EnumWindows([](HWND window,LPARAM value)->BOOL{
      const auto *context=reinterpret_cast<const Context *>(value);
      for(auto current=GetWindow(window,GW_OWNER);current;current=GetWindow(current,GW_OWNER))if(current==context->owner){
        PostMessageW(window,WM_CANCELMODE,0,0);PostMessageW(window,WM_CLOSE,0,0);break;
      }
      return TRUE;
    },reinterpret_cast<LPARAM>(&context));
  }
#endif
}
FileOperations *FileOperations::instance() {
  static auto *owner = new FileOperations(QCoreApplication::instance()); return owner;
}
void FileOperations::runMutation(QStringList paths,std::function<void()> operation,QStringList inputs,std::function<void(std::function<void()>)> prepare){
  auto scopes=paths;scopes.append(inputs);
  const bool network=std::any_of(scopes.cbegin(),scopes.cend(),[](const QString &path){return FileLocations::usesNetworkPathLane(path);});
  m_mutations.append({std::move(paths),std::move(inputs),std::move(operation),network,std::move(prepare)});pumpMutations();
}
namespace {
QString mutationIdentity(const QString &path){auto value=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
  value=value.toCaseFolded();
#endif
  return value;}
bool mutationConflict(const QStringList &one,const QStringList &two){
  if(one.isEmpty()||two.isEmpty())return false;
  for(const auto &first:one){const auto a=mutationIdentity(first);
    for(const auto &second:two){const auto b=mutationIdentity(second);
      if(a==b||a.startsWith(b.endsWith('/')?b:b+'/')||b.startsWith(a.endsWith('/')?a:a+'/'))return true;}}
  return false;
}
}
void FileOperations::pumpMutations(){
  int local=0,network=0;for(const auto &active:m_activeMutations)if(active.started)(active.network?network:local)++;
  const auto ready=m_activeMutations.keys();
  for(const auto id:ready){auto active=m_activeMutations.find(id);if(active==m_activeMutations.end()||active->started||!active->ready)continue;
    int &count=active->network?network:local;if(local+network>=3||count>=2)continue;
    active->started=true;++count;auto start=std::move(active->start);if(start)start();}
  for(int index=0;index<m_mutations.size();){const auto &candidate=m_mutations.at(index);int &count=candidate.network?network:local;
    // Independent paths may run together, but the existing three-worker
    // process budget and per-lane bounds remain authoritative.
    bool conflict=local+network>=3||count>=2;
    for(const auto &active:m_activeMutations)if(!conflict&&(mutationConflict(candidate.writes,active.writes)||mutationConflict(candidate.writes,active.reads)||mutationConflict(candidate.reads,active.writes)))conflict=true;
    for(int prior=0;!conflict&&prior<index;++prior){const auto &waiting=m_mutations.at(prior);
      if(mutationConflict(candidate.writes,waiting.writes)||mutationConflict(candidate.writes,waiting.reads)||mutationConflict(candidate.reads,waiting.writes))conflict=true;}
    if(conflict){++index;continue;}
    auto request=m_mutations.takeAt(index);const auto id=++m_mutationSequence;
    m_activeMutations.insert(id,{request.writes,request.reads,request.network,!bool(request.prepare),false,{}});
    const auto start=[this,id,writes=request.writes,operation=std::move(request.operation)]{
      DirectoryMonitor::prepareMutation(writes,this,[this,id,operation](std::shared_ptr<void> lease){
        m_pool.start(QRunnable::create([this,id,lease=std::move(lease),operation]{
          operation();QMetaObject::invokeMethod(this,[this,id]{m_activeMutations.remove(id);pumpMutations();},Qt::QueuedConnection);
        }));
      });
    };
    if(request.prepare){m_activeMutations[id].start=start;
      request.prepare([this,id]{QMetaObject::invokeMethod(this,[this,id]{auto active=m_activeMutations.find(id);
        if(active==m_activeMutations.end())return;active->ready=true;pumpMutations();},Qt::QueuedConnection);});
    }else{m_activeMutations[id].started=true;++count;start();}
  }
}
void FileOperations::notifyChangedDirectories(const QStringList &directories,quint64 operation){
  QSet<QString> identities;QStringList changed;
  for(const auto &path:directories){if(path.isEmpty())continue;const auto clean=QDir::cleanPath(QDir::fromNativeSeparators(path));if(!QDir::isAbsolutePath(clean))continue;
#ifdef Q_OS_WIN
    const auto identity=clean.toCaseFolded();
#else
    const auto &identity=clean;
#endif
    if(!identities.contains(identity)){identities.insert(identity);changed.append(clean);}
  }if(!changed.isEmpty())emit directoryContentsChanged(operation,changed);
}
void FileOperations::setFeedbackOwner(quint64 operation,QObject *owner){if(m_pending.contains(operation)&&owner)m_feedbackOwners.insert(operation,owner);}
void FileOperations::releaseFeedbackOwner(QObject *owner){
  if(!owner)return;for(auto it=m_feedbackOwners.begin();it!=m_feedbackOwners.end();)if(it.value()==owner)it=m_feedbackOwners.erase(it);else ++it;
}
bool FileOperations::hasFeedbackOwner(quint64 operation)const{return !m_feedbackOwners.value(operation).isNull();}
QPair<int,quint64> FileOperations::renameMediaReceipt(const QString &before,const QString &after)const{
  return m_renameMediaPublication.before==before&&m_renameMediaPublication.after==after
      ?qMakePair(m_renameMediaPublication.flags,m_renameMediaPublication.generation):qMakePair(-1,quint64(0));
}
void FileOperations::reportFinished(quint64 id,bool success,const QString &message){emit finished(id,success,message);m_feedbackOwners.remove(id);}
quint64 FileOperations::transfer(const QStringList &sources,const QString &directory,bool copy,std::shared_ptr<void> sourceLease,QObject *requester){
  return startNative(sources,directory,copy?Kind::Copy:Kind::Move,std::move(sourceLease),requester);
}
FileOperations::ClipboardTransfer FileOperations::transferClipboard(const QStringList &sources,const QString &directory,bool copy,QObject *requester){
  quint32 sequence=0;
#ifdef Q_OS_WIN
  // Read the window station's sequence directly. Qt's dataChanged signal can
  // arrive after another copy and paste, and would otherwise reuse an old key.
  sequence=GetClipboardSequenceNumber();
#endif
  return transferClipboardWithRevision(sources,directory,copy,requester,clipboardRevision(sequence,m_clipboardGeneration));
}
QByteArray FileOperations::clipboardRevision(quint32 nativeSequence,quint64 notifiedGeneration){
  return nativeSequence?QByteArrayLiteral("native:")+QByteArray::number(nativeSequence):QByteArrayLiteral("qt:")+QByteArray::number(notifiedGeneration);
}
FileOperations::ClipboardTransfer FileOperations::transferClipboardWithRevision(const QStringList &sources,const QString &directory,bool copy,QObject *requester,const QByteArray &revision){
  QStringList identities;identities.reserve(sources.size());for(const auto &path:sources)identities.append(mutationIdentity(path));identities.removeDuplicates();identities.sort();
  QCryptographicHash hash(QCryptographicHash::Sha256);const auto add=[&](const QByteArray &value){hash.addData(QByteArray::number(value.size()));hash.addData(":");hash.addData(value);};
  add(revision);add(copy?QByteArrayLiteral("copy"):QByteArrayLiteral("move"));add(mutationIdentity(directory).toUtf8());for(const auto &path:identities)add(path.toUtf8());
  const auto key=hash.result();for(auto it=m_clipboardTransfers.cbegin();it!=m_clipboardTransfers.cend();++it){const auto pending=m_transfers.constFind(it.key());
    if(it.value()==key&&pending!=m_transfers.cend()&&pending->cancelled&&!pending->cancelled->load())return {it.key(),true};}
  const auto id=startNative(sources,directory,copy?Kind::Copy:Kind::Move,{},requester);if(id)m_clipboardTransfers.insert(id,key);return {id,false};
}
quint64 FileOperations::startNative(const QStringList &sources,const QString &directory,Kind kind,std::shared_ptr<void> sourceLease,QObject *requester,bool confirmedDeletion){
  if(sources.isEmpty()||m_pending.size()>=32||m_historyBusy)return 0;
  const auto id=++m_next;m_pending.insert(id);
  if(kind==Kind::Copy||kind==Kind::Move){
    qInfo().noquote()<<"file-transfer-admitted id="<<id<<"kind="<<int(kind)<<"destination="<<directory<<"source-count="<<sources.size();
    for(int i=0;i<qMin(sources.size(),qsizetype(32));++i)
      qInfo().noquote()<<"file-transfer-source id="<<id<<"index="<<i<<"path="<<sources.at(i);
  }
  if(kind==Kind::Trash||kind==Kind::Permanent){
    qInfo()<<"file-delete-admitted"<<"id"<<id<<"kind"<<int(kind)<<"source-count"<<sources.size();
    for(int i=0;i<qMin(sources.size(),qsizetype(32));++i)
      qInfo()<<"file-delete-source"<<"id"<<id<<"index"<<i<<"path"<<sources.at(i);
  }
  Transfer request{sources,directory,kind,std::move(sourceLease),requester,requester!=nullptr,false,std::make_shared<std::atomic_bool>(false)};
  const auto recording=qApp->property("nativeFileOperationRecordUndo");
  const auto interaction=qApp->property("nativeFileOperationInteractive");
  request.recordUndo=(!recording.isValid()||recording.toBool())&&!QCoreApplication::arguments().contains("--acceptance");
  request.interactive=!interaction.isValid()||interaction.toBool();
  request.confirmedDeletion=confirmedDeletion;
  for(auto *object=requester;object;object=object->parent())if(auto *widget=qobject_cast<QWidget *>(object)){
    if(auto *window=widget->window()->windowHandle())request.nativeOwner=quintptr(window->winId());break;
  }
  m_transfers.insert(id,std::move(request));runTransfer(id);return id;
}
quint64 FileOperations::rename(const QString &path,const QString &name,QObject *requester){
  if(path.isEmpty()||!QDir::isAbsolutePath(path)||name.isEmpty()||name=="."||name==".."||name.contains('/')||name.contains('\\')||m_pending.size()>=32||m_historyBusy)return 0;
  const auto id=++m_next;m_pending.insert(id);runRename(id,path,name,requester);return id;
}
void FileOperations::runRename(quint64 id,const QString &path,const QString &name,QPointer<QObject> requester){
  std::shared_ptr<RenameMediaReceipt> media;
  std::function<void(std::function<void()>)> prepare;
  if(auto *service=MimeClassificationService::existingInstance();service&&service->hasMediaConsumers()){
    media=std::make_shared<RenameMediaReceipt>();
    prepare=[this,name,media](std::function<void()> ready){
      auto *service=MimeClassificationService::existingInstance();
      if(!service||!service->hasMediaConsumers()){ready();return;}
      auto *request=new RenameMediaPreparation(service,name,media,this,std::move(ready));request->start();
    };
  }
  // Both the old and new names are mutated; reserve both before any I/O.
  const auto targetPath=QDir(QFileInfo(path).absolutePath()).filePath(name);
  runMutation({path,targetPath},[this,id,path,name,media,requester]{
    const QFileInfo source(path);const auto directory=source.absolutePath(),target=QDir(directory).filePath(name);
    const auto history=makeHistory();QString error;FileMutation::Failure classified;
    std::shared_ptr<NativeFailureState> failureState;std::error_code nativeError;
#ifdef Q_OS_WIN
    if(requester&&localForcePath(path)){
      const auto nativePath=FileLocations::nativeFilePath(path);
      const auto attributes=GetFileAttributesW(reinterpret_cast<LPCWSTR>(nativePath.utf16()));
      if(attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){
        auto state=std::make_shared<NativeFailureState>();state->renaming=true;state->renameName=name;state->hasDestination=true;
        state->request.sources={path};state->request.directory=directory;state->request.kind=Kind::Move;
        state->request.requester=requester;state->request.tracksRequester=true;
        state->source=FileHistoryStorage::capture(path);state->destination=FileHistoryStorage::capture(directory);
        if(state->source.hasStableIdentity()&&state->destination.hasStableIdentity()){
          state->sourceIdentity=state->source.serialize().value("entryId").toByteArray();
          if(state->sourceIdentity.startsWith("w128"))failureState=std::move(state);
        }
      }
    }
#endif
    if(source.isRoot()||(!source.exists()&&!source.isSymLink()))error=FileMutation::describe(FileMutation::Action::Rename,path,std::make_error_code(std::errc::no_such_file_or_directory));
    else if(path!=target){
      const QFileInfo destination(target);
      if((destination.exists()||destination.isSymLink())&&source.canonicalFilePath()!=destination.canonicalFilePath())error=FileMutation::describe(FileMutation::Action::Rename,target,std::make_error_code(std::errc::file_exists));
      else {
        const auto failure=FileMutation::rename(path,target);nativeError=failure;
        if(failure)error=FileMutation::describe(FileMutation::Action::Rename,path,failure,{},&classified);
        else FileHistory::moved(history.get(),path,target);
      }
    }
    QMetaObject::invokeMethod(this,[this,id,path,target,directory,error,history,media,requester,nativeError,failureState,classified]{
      m_pending.remove(id);recordHistory(history);
      auto *service=MimeClassificationService::existingInstance();
      const bool validMedia=service&&media&&media->flags>=0&&media->generation==service->providerGeneration();
      if(error.isEmpty()){
        const QScopedValueRollback<RenameMediaPublication> publication(m_renameMediaPublication,{path,target,validMedia?media->flags:-1,validMedia?media->generation:0});
        emit renamed(path,target);
      }
      const QPointer<FileOperations> guard=this;
      reportFinished(id,error.isEmpty(),error.isEmpty()?QString::fromUtf16(u"\u91cd\u547d\u540d\u5b8c\u6210"):error);if(!guard)return;
      notifyChangedDirectories({directory},id);
#ifdef Q_OS_WIN
      if(requester&&classified.reason==FileMutation::Reason::Busy&&
         isSignalConnected(QMetaMethod::fromSignal(&FileOperations::nativeFailure))){
        const bool safe=failureState&&m_nativeFailures.size()<32;
        if(safe){failureState->ownerDestroyed=connect(requester,&QObject::destroyed,this,[this,id]{discardNativeFailure(id);},Qt::SingleShotConnection);m_nativeFailures.insert(id,failureState);}
        emit nativeFailure(id,requester.data(),{{"action",QStringLiteral("rename")},{"sources",QStringList{path}},{"directory",directory},
            {"failedPath",path},{"nativeStatus",int(HRESULT_FROM_WIN32(nativeError.value()))},{"completedRoots",QStringList{}},
            {"completedRootsComplete",true},{"failuresComplete",true},{"sourceIdentity",safe?failureState->sourceIdentity:QByteArray()},{"retrySafe",safe},{"occupants",classified.occupants}});
      }
#endif
    },Qt::QueuedConnection);
  },{},prepare);
}
void FileOperations::resolveTransferConflict(quint64 id,bool replace){
  // Collision choices belong to the platform service. Legacy callers may only
  // cancel an outstanding request; they cannot make an overwrite decision here.
  if(!replace)cancelTransfer(id);
}
void FileOperations::cancelTransfer(quint64 id){
  auto entry=m_transfers.find(id);if(entry!=m_transfers.end())entry->cancelled->store(true);
}
void FileOperations::discardNativeFailure(quint64 id){
  const auto failure=m_nativeFailures.take(id);if(failure)QObject::disconnect(failure->ownerDestroyed);
}
bool FileOperations::retryNativeFailure(quint64 id){
#ifndef Q_OS_WIN
  Q_UNUSED(id);return false;
#else
  const auto failure=m_nativeFailures.take(id);if(!failure)return false;QObject::disconnect(failure->ownerDestroyed);
  if(m_shuttingDown||!failure->request.requester||m_pending.size()>=32||m_historyBusy)return false;
  m_pending.insert(id);const auto request=failure->request;
  QStringList writes=request.kind==Kind::Copy?QStringList():request.sources;
  if(failure->hasDestination)for(const auto &source:request.sources)writes.append(QDir(request.directory).filePath(QFileInfo(source).fileName()));
  runMutation(writes,[this,id,failure]{
    bool valid=true;
    if(failure->renaming)valid=sameForcePath(failure->source.verifiedLocation(),failure->request.sources.first());
    else if(failure->sources.size()!=failure->request.sources.size())valid=false;
    else for(qsizetype i=0;valid&&i<failure->sources.size();++i)valid=sameForcePath(failure->sources.at(i).verifiedLocation(),failure->request.sources.at(i));
    if(valid&&failure->hasDestination)valid=sameForcePath(failure->destination.verifiedLocation(),failure->request.directory);
    QMetaObject::invokeMethod(this,[this,id,failure,valid]{
      if(m_shuttingDown||!failure->request.requester){m_pending.remove(id);return;}
      if(!valid){m_pending.remove(id);emit nativeFailureRetryRejected(id,failure->request.requester.data(),
          QString::fromUtf16(u"\u6587\u4ef6\u6216\u76ee\u6807\u5df2\u53d8\u66f4\uff0c\u8bf7\u91cd\u65b0\u9009\u62e9\u540e\u64cd\u4f5c"));return;}
      auto request=failure->request;request.cancelled=std::make_shared<std::atomic_bool>(false);
      if(!failure->renaming)m_transfers.insert(id,request);const QPointer<FileOperations> guard=this;
      emit nativeFailureRetryStarted(id,request.requester.data());
      if(!guard)return;if(!request.requester){m_transfers.remove(id);m_pending.remove(id);return;}
      if(failure->renaming)runRename(id,request.sources.first(),failure->renameName,request.requester);else runTransfer(id);
    },Qt::QueuedConnection);
  },request.sources);return true;
#endif
}
void FileOperations::runTransfer(quint64 id){
  const auto request=m_transfers.value(id);
  auto elapsed=std::make_shared<QElapsedTimer>();elapsed->start();
  const bool deleting=request.kind==Kind::Trash||request.kind==Kind::Permanent;
  QStringList paths=request.kind!=Kind::Copy?request.sources:QStringList();
  if(!deleting)for(const auto &source:request.sources)paths.append(QDir(request.directory).filePath(QFileInfo(source).fileName()));
  runMutation(paths,[this,id,request,elapsed]{
    const auto queuedMs=elapsed->elapsed();
    NativeFileOperations::Request native{request.sources,request.directory,request.kind==Kind::Copy,request.interactive,request.recordUndo,request.nativeOwner};
    const bool deleting=request.kind==Kind::Trash||request.kind==Kind::Permanent;
    native.action=request.kind==Kind::Trash?NativeFileOperations::Action::Recycle:
        request.kind==Kind::Permanent?NativeFileOperations::Action::Delete:NativeFileOperations::Action::Transfer;
    if(request.kind==Kind::Permanent)native.recordUndo=false;
    native.confirmedDeletion=request.confirmedDeletion;
    native.diagnosticId=id;
    std::shared_ptr<NativeFailureState> failureState;
#ifdef Q_OS_WIN
    // Capture identities before the original operation. No lease, network
    // location or reparse point is eligible for auto retry. Directory roots
    // are eligible only when the root itself is the identified busy item.
    if(request.tracksRequester&&request.requester&&!request.lease&&!request.sources.isEmpty()&&request.sources.size()<=32&&
       (deleting||localForcePath(request.directory))){
        auto state=std::make_shared<NativeFailureState>();state->request=request;state->hasDestination=!deleting;
        bool eligible=true;QStringList seen;
        for(const auto &path:request.sources){
          if(!localForcePath(path)){eligible=false;break;}
          for(const auto &prior:seen){
            const auto a=QDir::cleanPath(QDir::fromNativeSeparators(prior)).toCaseFolded();
            const auto b=QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded();
            if(a==b||a.startsWith(b+'/')||b.startsWith(a+'/')){eligible=false;break;}
          }
          if(!eligible)break;seen.append(path);
          const auto nativePath=FileLocations::nativeFilePath(path);
          const auto attributes=GetFileAttributesW(reinterpret_cast<LPCWSTR>(nativePath.utf16()));
          if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT)){eligible=false;break;}
          auto proof=FileHistoryStorage::capture(path);
          if(!proof.hasStableIdentity()||!proof.serialize().value("entryId").toByteArray().startsWith("w128")){eligible=false;break;}
          state->sources.append(std::move(proof));
        }
        if(state->hasDestination)state->destination=FileHistoryStorage::capture(request.directory);
        if(eligible&&(!state->hasDestination||state->destination.hasStableIdentity()))failureState=std::move(state);
    }
#endif
    // Reuse the existing ten-entry undo receipt owner. Only system PIDL handles
    // are retained, never source bytes, a replacement policy or a private copy.
    const auto recycled=request.kind==Kind::Trash?makeHistory():std::shared_ptr<FileOperationTransaction>();
    if(recycled)native.recycled=[recycled](const QString &source,const QByteArray &item){
      FileTrash::Receipt receipt;receipt.original=source;receipt.nativeItem=item;FileHistory::recycled(recycled.get(),receipt);
    };
    NativeFileOperations::Result result;
    const bool policyBlocked=request.kind==Kind::Trash&&!recycleBinEnabled();
    if(policyBlocked)result.error=std::make_error_code(std::errc::permission_denied);
    else {
#ifdef Q_OS_WIN
      result=NativeFileOperationHost::transfer(native,[cancelled=request.cancelled]{return cancelled->load();});
#else
      result=NativeFileOperations::transfer(native,[cancelled=request.cancelled]{return cancelled->load();});
#endif
    }
    QStringList changed;if(!deleting)changed.append(request.directory);
    if(request.kind!=Kind::Copy)for(const auto &source:request.sources)changed.append(QFileInfo(source).absolutePath());
    QString error;FileMutation::Failure classified;
    const auto action=request.kind==Kind::Trash?FileMutation::Action::Trash:
        request.kind==Kind::Permanent?FileMutation::Action::Remove:request.kind==Kind::Copy?FileMutation::Action::Copy:FileMutation::Action::Move;
    int busyFailure=-1;
#ifdef Q_OS_WIN
    for(int i=0;i<result.failures.size();++i){const auto &item=result.failures.at(i);
      if(sourceSharingFailure(item.nativeStatus)||(genericSharingFailure(item.nativeStatus)&&
          FileMutation::inspect(action,item.path).reason==FileMutation::Reason::Busy)){busyFailure=i;break;}
    }
#endif
    if(policyBlocked)error=QString::fromUtf16(u"\u7cfb\u7edf\u653f\u7b56\u5df2\u7981\u7528\u56de\u6536\u7ad9");
    else if(result.error==std::errc::operation_not_supported)error=QString::fromUtf16(u"\u5f53\u524d\u684c\u9762\u672a\u63d0\u4f9b\u53ef\u7528\u7684\u539f\u751f\u6587\u4ef6\u64cd\u4f5c\u670d\u52a1");
    else if(result.error)error=FileMutation::describe(action,busyFailure>=0?result.failures.at(busyFailure).path:request.sources.value(0),result.error,{},&classified);
    const auto nativeMs=elapsed->elapsed()-queuedMs;
    QMetaObject::invokeMethod(this,[this,id,request,result,changed,error,recycled,deleting,queuedMs,nativeMs,failureState,busyFailure,classified]{
      if(!deleting)qInfo().noquote()<<"file-transfer-result id="<<id<<"completed="<<result.completed
          <<"cancelled="<<result.cancelled<<"handed-off="<<result.handedOff<<"error="<<error<<"output-count="<<result.outputs.size();
      if(!deleting)for(int i=0;i<qMin(result.outputs.size(),qsizetype(32));++i)
        qInfo().noquote()<<"file-transfer-output id="<<id<<"index="<<i<<"path="<<result.outputs.at(i);
      if(deleting)qInfo()<<"file-delete-result"<<"id"<<id<<"completed"<<result.completed<<"cancelled"<<result.cancelled
                         <<"error"<<error<<"queued-ms"<<queuedMs<<"native-ms"<<nativeMs;
      if(queuedMs+nativeMs>=500)qInfo("file-operation-latency id=%llu kind=%d queued-ms=%lld native-ms=%lld completed=%d cancelled=%d",qulonglong(id),int(request.kind),queuedMs,nativeMs,result.completed,result.cancelled);
      m_transfers.remove(id);m_clipboardTransfers.remove(id);m_pending.remove(id);
      // Only a routing receipt is retained. The system owns all undo data and
      // decides whether a particular native operation can actually be undone.
      if(recycled)recordHistory(recycled);
      else if(!deleting&&request.recordUndo&&result.completed>0){auto receipt=makeHistory();receipt->nativeDirectory=request.directory;receipt->nativeChanged=changed;recordHistory(receipt);}
      if(request.kind==Kind::Permanent&&result.completed>0){retireHistory(m_redo);m_redo.clear();emit historyChanged();}
      const QPointer<FileOperations> sourceGuard=this;
      if(request.kind!=Kind::Copy&&result.completed>0)emit sourceRootsChanged(id,result.completedRoots,result.completedRootsTruncated||result.completedRoots.size()!=result.completed);
      if(!sourceGuard)return;
       if(result.cancelled){if(result.completed>0)notifyChangedDirectories(changed,id);m_feedbackOwners.remove(id);if(request.requester)emit transferOutputsReady(request.requester.data(),{},id);emit transferCancelled(id);return;}
      const QPointer<FileOperations> guard=this;
      if(result.handedOff){m_feedbackOwners.remove(id);emit transferHandedOff(id);}
      else reportFinished(id,result.ok(),result.ok()?QString::fromUtf16(u"\u6587\u4ef6\u64cd\u4f5c\u5b8c\u6210"):error);
      if(!guard)return;
      // User feedback is owned by the native receipt. Directory/view
      // reconciliation is a separate asynchronous fan-out and must not sit in
      // front of the Toast on the GUI event queue.
      if(result.completed>0||result.handedOff)notifyChangedDirectories(changed,id);
       if(request.requester)emit transferOutputsReady(request.requester.data(),result.outputs,id);
#ifdef Q_OS_WIN
      if(result.error&&request.requester&&(busyFailure>=0||classified.reason==FileMutation::Reason::Busy)&&isSignalConnected(QMetaMethod::fromSignal(&FileOperations::nativeFailure))){
        const bool identified=busyFailure>=0&&busyFailure<result.failures.size();
        const auto busy=identified?result.failures.at(busyFailure):NativeFileOperations::Result::ItemFailure{request.sources.value(0),int(result.error.value())};
          bool safe=identified&&failureState&&m_nativeFailures.size()<32&&!result.failuresTruncated&&!result.completedRootsTruncated&&
              result.failures.size()==1&&result.completed==result.completedRoots.size();
          if(safe){
            QStringList remaining;QList<FileHistoryStorage> remainingProofs;bool foundBusy=false;
            for(qsizetype i=0;i<request.sources.size();++i){
              const auto &path=request.sources.at(i);bool completed=false;
              for(const auto &root:result.completedRoots)if(sameForcePath(root,path)){completed=true;break;}
              if(completed)continue;
              remaining.append(path);remainingProofs.append(failureState->sources.at(i));
              if(sameForcePath(path,busy.path)){foundBusy=true;failureState->sourceIdentity=failureState->sources.at(i).serialize().value("entryId").toByteArray();}
            }
            safe=foundBusy&&remaining.size()+result.completedRoots.size()==request.sources.size();
            if(safe){failureState->request.sources=remaining;failureState->sources=remainingProofs;}
          }
          if(safe){
            failureState->ownerDestroyed=connect(request.requester,&QObject::destroyed,this,[this,id]{discardNativeFailure(id);},Qt::SingleShotConnection);
            m_nativeFailures.insert(id,failureState);
          }
          const auto action=request.kind==Kind::Copy?QStringLiteral("copy"):request.kind==Kind::Move?QStringLiteral("move"):
              request.kind==Kind::Trash?QStringLiteral("trash"):QStringLiteral("delete");
          emit nativeFailure(id,request.requester.data(),{{"action",action},{"sources",request.sources},{"directory",request.directory},
              {"failedPath",busy.path},{"nativeStatus",busy.nativeStatus},{"completedRoots",result.completedRoots},
              {"remainingRoots",safe?failureState->request.sources:QStringList()},
              {"completedRootsComplete",!result.completedRootsTruncated&&result.completed==result.completedRoots.size()},
              {"failuresComplete",!result.failuresTruncated},{"sourceIdentity",safe?failureState->sourceIdentity:QByteArray()},{"retrySafe",safe},{"occupants",classified.occupants}});
      }
#endif
    },Qt::QueuedConnection);
  },request.sources);
}
quint64 FileOperations::trash(const QStringList &sources,QObject *requester,bool confirmed) {
#ifdef Q_OS_WIN
  return startNative(sources,{},Kind::Trash,{},requester,confirmed);
#else
  Q_UNUSED(requester);Q_UNUSED(confirmed);return submit(sources,{},Kind::Trash);
#endif
}
quint64 FileOperations::removePermanently(const QStringList &sources,QObject *requester,bool confirmed) {
#ifdef Q_OS_WIN
  return startNative(sources,{},Kind::Permanent,{},requester,confirmed);
#else
  Q_UNUSED(requester);return submit(sources,{},Kind::Permanent);
#endif
}
quint64 FileOperations::submit(const QStringList &sources, const QString &directory,Kind kind,std::shared_ptr<void> sourceLease) {
  if (sources.isEmpty() || m_pending.size() >= 32||m_historyBusy) return 0;
  const auto id = ++m_next; m_pending.insert(id);
  runMutation(sources,[this, id, sources, directory, kind,sourceLease=std::move(sourceLease)] {
    const auto history=makeHistory();const auto error = perform(sources,directory,kind,kind==Kind::Permanent?nullptr:history.get());
    auto changed=FileHistory::changedDirectories(*history);for(const auto &source:sources)changed.append(QFileInfo(source).absolutePath());
    QMetaObject::invokeMethod(this, [this, id, error,history,kind,changed,sources] {
      m_pending.remove(id);recordHistory(history);
      if(kind==Kind::Permanent&&error.isEmpty()){retireHistory(m_redo);m_redo.clear();emit historyChanged();}
      const QPointer<FileOperations> guard=this;
      if(error.isEmpty()&&kind!=Kind::Copy)emit sourceRootsChanged(id,sources,false);
      if(!guard)return;
      reportFinished(id, error.isEmpty(), error.isEmpty() ? QString::fromUtf16(u"\u6587\u4ef6\u64cd\u4f5c\u5b8c\u6210") : error);
      if(guard&&error.isEmpty())notifyChangedDirectories(changed,id);
    }, Qt::QueuedConnection);
  });
  return id;
}
