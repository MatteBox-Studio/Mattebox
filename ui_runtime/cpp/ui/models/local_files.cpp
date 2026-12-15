#include "local_files.h"
#include "runtime/mime_classification_service.h"
#include "../controls/file_drag_source.h"
#include "file_model.h"
#include "local_file_snapshot.h"
#include "runtime/file_operations.h"
#include "runtime/file_locations.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_bookmarks.h"
#include "runtime/directory_monitor.h"
#include "runtime/runtime_log.h"
#include "runtime/directory_fallback.h"
#include "../theme/localized_text.h"
#include <QDir>
#include <QMimeData>
#include <QUrl>
#include <QGuiApplication>
#include <QPointer>
#include <utility>
#include <algorithm>
#include <QLocale>
#include <QDateTime>

namespace {
int kind(int column) {
  switch (column) { case 0: return FileModel::Name; case 1: return FileModel::Size;
    case 3: return FileModel::Modified; default: return -1; }
}
QString volumeKey(QString path){
  path=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
  path=path.toCaseFolded();
#endif
  return path;
}
QString volumeLabel(const QString &path,QString label,int type){
#ifdef Q_OS_WIN
  if(label.isEmpty()||volumeKey(label)==volumeKey(path))label=UiText::text(type==4?"Network drive":type==2?"Removable drive":type==5?"Optical drive":type==6?"RAM drive":"Local disk");
  if(!label.isEmpty())label+=" ("+QDir::fromNativeSeparators(path).left(2).toUpper()+")";
#else
  Q_UNUSED(path);Q_UNUSED(type);
#endif
  return label;
}
QString directoryKey(const QString &address){
  auto key=FileLocations::networkAddress(address);if(key.isEmpty())return volumeKey(address);
#ifdef Q_OS_WIN
  key=key.toCaseFolded();
#endif
  return key;
}

}
FileVolumes *FileVolumes::instance(){static QPointer<FileVolumes> value;if(!value)value=new FileVolumes(qApp);return value;}
QString FileVolumes::systemRoot(){
#ifdef Q_OS_WIN
  const auto drive=qEnvironmentVariable("SystemDrive");
  if(drive.size()==2&&drive.at(0).isLetter()&&drive.at(1)==QChar(':'))return drive+QLatin1Char('/');
#endif
  return QDir::rootPath();
}
FileVolumes::FileVolumes(QObject *parent):QObject(parent){
  setObjectName("sharedFileVolumes");
  connect(qGuiApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState state){if(state==Qt::ApplicationActive)refresh(false);});
}
QPair<qint64,qint64> FileVolumes::capacity(const QString &path,bool requestMissing)const{
  const auto key=volumeKey(path);
  const auto cached=m_volumes.value(key);
  if(cached.first>0||!requestMissing)return cached;
  const auto clean=QDir::cleanPath(QDir::fromNativeSeparators(path));
  const bool root=m_rootPaths.contains(key)||(!m_topologyKnown&&!clean.isEmpty()&&QDir(clean).isRoot());
  auto *self=const_cast<FileVolumes *>(this);
  if(root&&!self->m_capacityRequestQueued){
    self->m_capacityRequestQueued=true;
    // A model data() query must stay side-effect free for the current paint
    // stack. Coalesce demand and begin the probe on the next event turn.
    QMetaObject::invokeMethod(self,[self]{self->m_capacityRequestQueued=false;self->refresh(true);},Qt::QueuedConnection);
  }
  return cached;
}
QString FileVolumes::label(const QString &path,const QString &kind)const{
  const auto cached=m_labels.value(volumeKey(path));if(!cached.isEmpty())return cached;
#ifdef Q_OS_WIN
  const auto lexical=QDir::fromNativeSeparators(path);if(lexical.size()==3&&lexical[1]==':'&&lexical[2]=='/')return volumeLabel(path,{},kind=="network-drive"?4:3);
#else
  Q_UNUSED(kind);
#endif
  return {};
}
void FileVolumes::adoptLabel(const QVariantMap &receipt){
  const auto path=receipt.value("path").toString();if(path.isEmpty())return;
  if(!receipt.value("known",receipt.value("ok")).toBool())return;
  const auto key=volumeKey(path),text=volumeLabel(path,receipt.value("label").toString(),receipt.value("type").toInt());
  if(text.isEmpty()||m_labels.value(key)==text)return;
  if(!m_labels.contains(key)&&m_labels.size()>=32)return;
  m_labels.insert(key,text);emit changed({path});
}
QVariantMap FileVolumes::labelHints()const{
  QVariantMap labels;for(auto it=m_labels.cbegin();it!=m_labels.cend();++it)if(it.key().size()<=16&&it.value().size()<=512)labels.insert(it.key(),it.value());
  QVariantMap capacities;
  for(auto it=m_volumes.cbegin();it!=m_volumes.cend()&&capacities.size()<32;++it)
    if(it.key().size()<=16&&it.value().first>0)capacities.insert(it.key(),QVariantList{it.value().first,it.value().second});
  return {{"locale",UiText::text("Local disk")},{"labels",labels},{"capacities",capacities}};
}
void FileVolumes::restoreLabelHints(const QVariantMap &hints){
  const auto capacities=hints.value("capacities").toMap();QStringList restored;
  if(capacities.size()<=32)for(auto it=capacities.cbegin();it!=capacities.cend();++it){
    const auto key=volumeKey(it.key());const auto pair=it.value().toList();
    if(key.isEmpty()||key.size()>16||!QDir::isAbsolutePath(key)||pair.size()!=2||m_volumes.contains(key)||m_volumes.size()>=32)continue;
    const auto total=pair[0].toLongLong(),available=pair[1].toLongLong();
    if(total<=0||available<0||available>total)continue;
    m_volumes.insert(key,{total,available});restored.append(key);
  }
  if(!restored.isEmpty())emit changed(restored);
  const auto labels=hints.value("labels").toMap();if(hints.value("locale").toString()!=UiText::text("Local disk")||labels.size()>32)return;
  QStringList changed;
  for(auto it=labels.cbegin();it!=labels.cend();++it){const auto key=volumeKey(it.key()),text=it.value().toString();
    if(key.isEmpty()||key.size()>16||text.isEmpty()||text.size()>512||m_labels.contains(key)||m_labels.size()>=32)continue;
    m_labels.insert(key,text);changed.append(key);
  }
  if(!changed.isEmpty())emit this->changed(changed);
}
LocalFiles::LocalFiles(QObject *parent,DirectoryAdmission admission,ReadPolicy reads):FileDirectoryModel(parent),m_reads(reads),m_directoryAdmission(std::move(admission)){
  if(!m_directoryAdmission.required)m_directoryAdmission.required=[](const QString &path){return !FileLocations::networkAddress(path).isEmpty();};
  setProperty("fileNameColumn", 0);setReadOnly(false);
  // Admission and presentation are separate: public UNC shares can inherit a
  // hidden backing root. FileViewFilter owns contextual visibility for all views.
  if(m_reads==ReadPolicy::Native){setRootPath(QString());FileVolumes::instance()->ensureTopology();}
  FileBookmarks::instance()->isStarred({});
  connect(FileBookmarks::instance(),&FileBookmarks::starsChanged,this,[this](const QStringList &paths){
    if(m_retiredForSnapshot)return;
    for(const auto &path:paths){const auto entry=index(path);if(entry.isValid())emit dataChanged(entry,entry.siblingAtColumn(3),{FileModel::StarredRole});}
  });
  connect(FileVolumes::instance(),&FileVolumes::changed,this,[this](const QStringList &paths){
    if(m_retiredForSnapshot)return;
    for(const auto &path:paths){const auto root=index(path);if(root.isValid())emit dataChanged(root,root.siblingAtColumn(columnCount(root.parent())-1),{Qt::DisplayRole,FileModel::VolumeTotalRole,FileModel::VolumeAvailableRole});}
  });
  connect(FileVolumes::instance(),&FileVolumes::topologyChanged,this,[this]{
    if(m_retiredForSnapshot)return;
    if(isDirectoryLoaded({}))queueReload({},false,false,true);
    if(!m_location.isEmpty())checkLocation();
  });
  connect(this,&QAbstractItemModel::rowsInserted,this,[this](const QModelIndex &parent){
    if(!parent.isValid()&&m_reads==ReadPolicy::Native)FileVolumes::instance()->ensureTopology();
  });
  connect(this,&QAbstractItemModel::rowsInserted,this,[this]{if(m_tabRetentionTrimPending)scheduleTabRetentionTrim();});
  connect(this,&QAbstractItemModel::rowsRemoved,this,[this]{if(m_tabRetentionTrimPending)scheduleTabRetentionTrim();});
  connect(this,&QAbstractItemModel::modelReset,this,[this]{if(m_tabRetentionTrimPending)scheduleTabRetentionTrim();});
  connect(FileOperations::instance(),&FileOperations::directoryContentsChanged,this,[this](quint64 operation,const QStringList &paths){if(!m_retiredForSnapshot)synchronizeDirectories(operation,paths);});
  connect(FileOperations::instance(),&FileOperations::renamed,this,[this](const QString &before,const QString &after){
    if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection rename native=%p retired=%d has-index=%d",static_cast<void *>(this),int(m_retiredForSnapshot),int(index(before).isValid()));
    if(m_retiredForSnapshot)return;
    const auto source=QDir::fromNativeSeparators(before),target=QDir::fromNativeSeparators(after);const int sourceSlash=source.lastIndexOf('/'),targetSlash=target.lastIndexOf('/');
    if(sourceSlash<0||targetSlash<0||sourceSlash==source.size()-1||targetSlash==target.size()-1||pathIdentity(source.left(sourceSlash+1))!=pathIdentity(target.left(targetSlash+1)))return;
    const auto old=index(before);const auto directory=old.isValid()?filePath(old.parent()):QDir::cleanPath(source.left(sourceSlash+1)),name=old.isValid()?fileName(old):source.mid(sourceSlash+1);
    auto [mediaFlags,mediaGeneration]=FileOperations::instance()->renameMediaReceipt(before,after);auto *service=MimeClassificationService::existingInstance();
    if(!service||mediaGeneration!=service->providerGeneration())mediaFlags=-1;
    if(old.isValid()&&!renameCachedEntry(before,after,mediaFlags)){if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection rename cache-rejected native=%p",static_cast<void *>(this));return;}
    const auto relocate=[&](const QString &path){return FileLocations::rebasePath(path,before,after);};
    const auto keys=m_locations.keys();
    for(const auto &key:keys){
      const auto record=m_locations.value(key);const auto path=record.resolved.isEmpty()?record.address:record.resolved;const auto updated=relocate(path);if(updated==path)continue;
      auto pending=m_locations.take(key);if(pending.cancel)pending.cancel->store(true);pending.address=updated;pending.resolved=updated;pending.cancel.reset();pending.generation=++m_locationGeneration;pending.mediaPrepared=false;
      const auto replacement=directoryKey(updated);m_locations.insert(replacement,std::move(pending));readLocation(replacement,updated);
    }
    QHash<QString,QString> rekeyed;QHash<QString,Reload> relocatedActive;
    for(auto it=m_activeReloads.cbegin();it!=m_activeReloads.cend();++it){auto request=it.value();request.path=relocate(request.path);const auto next=directoryKey(request.path);rekeyed.insert(it.key(),next);
      if(relocatedActive.contains(next))relocatedActive[next].requests+=request.requests;else relocatedActive.insert(next,request);}
    m_activeReloads=std::move(relocatedActive);
    QHash<QString,Reload> relocatedReloads;QStringList relocatedOrder;
    for(const auto &key:m_reloadOrder){auto request=m_queuedReloads.value(key);request.path=relocate(request.path);const auto next=directoryKey(request.path);rekeyed.insert(key,next);
      if(!relocatedReloads.contains(next)){relocatedOrder.append(next);relocatedReloads.insert(next,request);}else relocatedReloads[next].requests+=request.requests;
    }
    m_queuedReloads=std::move(relocatedReloads);m_reloadOrder=std::move(relocatedOrder);
    for(auto &presentation:m_presentations){QSet<QString> updated;for(const auto &key:presentation.keys)updated.insert(rekeyed.value(key,key));presentation.keys=std::move(updated);}
    QSet<QString> expanded;for(const auto &path:m_expandedDirectories)expanded.insert(relocate(path));
    const auto location=relocate(m_location);watchDirectory(location,expanded);
    // Publish only after the model and all background request identities agree.
    const auto updated=index(after);emit fileRenamed(directory,name,updated.isValid()?fileName(updated):target.mid(targetSlash+1));
  });
  connect(FileOperations::instance(), &FileOperations::finished, this, [this](quint64 id, bool ok, const QString &message) {
    if(m_retiredForSnapshot)return;
    if(m_jobs.contains(id)){
      // The native operation receipt owns user feedback.  Directory
      // reconciliation is a separate background concern and can be delayed by
      // a disconnected provider without withholding a successful Toast.
      m_jobs.remove(id);emit operationFinished(ok,message);
    }
  });
  connect(FileOperations::instance(),&FileOperations::transferCancelled,this,[this](quint64 id){if(!m_retiredForSnapshot)m_jobs.remove(id);});
  connect(FileOperations::instance(),&FileOperations::transferHandedOff,this,[this](quint64 id){if(!m_retiredForSnapshot)m_jobs.remove(id);});
  connect(FileOperations::instance(),&FileOperations::nativeFailureRetryStarted,this,[this](quint64 id,QObject *requester){
    if(requester==this&&!m_retiredForSnapshot){m_jobs.insert(id);FileOperations::instance()->setFeedbackOwner(id,this);}
  });
  connect(FileOperations::instance(),&FileOperations::nativeFailureRetryRejected,this,[this](quint64,QObject *requester,const QString &message){
    if(requester==this&&!m_retiredForSnapshot)emit operationFinished(false,message);
  });
}
bool LocalFiles::needsDirectoryAdmission(const QString &path)const{return m_directoryAdmission.required(path);}
QString LocalFiles::readFailureMessage(const QString &path,const QVariantMap &receipt)const{
  auto classified=receipt;
#ifdef Q_OS_WIN
  const auto normalized=QDir::fromNativeSeparators(path);
  if(normalized.size()>=3&&normalized[1]==':'&&normalized[2]=='/'){
    const auto root=index(normalized.left(3));
    if(root.isValid()&&metadataValue(root,QStringLiteral("kind")).toString()==QStringLiteral("network-drive"))classified.insert("network",true);
  }
#endif
  return FileLocations::readFailureMessage(path,classified);
}
bool LocalFiles::hasDirectoryLoadError(const QString &path)const{return !directoryError(path).isEmpty();}
bool LocalFiles::isConfirmedLocalMissing(const QString &path,const QVariantMap &receipt)const{
  if(!receipt.contains("nativeStatus")||receipt.value("network").toBool()||receipt.value("stage").toString()==QStringLiteral("timeout"))return false;
  const int code=receipt.value("nativeStatus").toInt();
#ifdef Q_OS_WIN
  const bool missing=code==2||code==3||code==267;
#else
  const bool missing=code==2||code==20;
#endif
  if(!missing)return false;
  const auto previous=m_mountEvidence.value(pathIdentity(path));const auto current=receipt.value("mountEvidence").toMap();
  return previous.value("local").toBool()&&current.value("local").toBool()&&
    !previous.value("identity").toString().isEmpty()&&previous.value("identity")==current.value("identity");
}
bool LocalFiles::directoryMissing(const QString &path)const{
  return isConfirmedLocalMissing(path,directoryError(path));
}
void LocalFiles::requestDirectory(const QString &path){prepareLocation(path,this);}
void LocalFiles::retireLocation(const QString &key){
  const auto found=m_locations.find(key);if(found==m_locations.end())return;
  const auto request=m_locations.take(key);if(request.cancel)request.cancel->store(true);
  if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-retired generation=%llu class=%d waiters=%d",qulonglong(request.generation),int(request.requestClass),int(request.waiters.size()));
  // A cancelled request no longer owns the model's pending state. Leaving the
  // bit set makes canFetchMore permanently reject a later expansion.
  clearDirectoryPending(request.address);
  m_queuedReloads.remove(key);m_reloadOrder.removeAll(key);
  if(m_activeReloads.contains(key)){m_activeReloads[key].requests=0;completeReload(key,false);}
  else pumpReloads();
}
void LocalFiles::cancelLocationPreparation(const QString &address,QObject *lifetime){
  const auto key=directoryKey(address);auto request=m_locations.find(key);if(request==m_locations.end())return;
  auto &waiters=request->waiters;
  waiters.erase(std::remove_if(waiters.begin(),waiters.end(),[lifetime](const auto &waiter){return !waiter.lifetime||waiter.lifetime==lifetime;}),waiters.end());
  if(!waiters.isEmpty()||pathIdentity(address)==pathIdentity(m_location)||m_expandedDirectories.contains(address))return;
  const QPointer<LocalFiles> owner=this;
  if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-retire-reason reason=cancel-waiter");retireLocation(key);if(!owner)return;discardProvisionalDirectory(address,m_location);
  if(owner)replayDeferredRetention();
}
void LocalFiles::prepareLocation(const QString &address,QObject *lifetime,std::function<void(QString)> complete,bool speculative){
  prepareLocationClass(address,lifetime,std::move(complete),speculative?FileShellCommands::PathRequestClass::Speculative:FileShellCommands::PathRequestClass::Foreground);
}
bool LocalFiles::canAdmitLocation(FileShellCommands::PathRequestClass requestClass)const{
  // Keep admission capacity reserved for direct interaction and operation
  // reconciliation. A collection of disconnected speculative/foreground
  // roots must never consume every logical request slot before those lanes
  // reach their independently bounded worker pools.
  int speculative=0,foreground=0;
  for(const auto &request:m_locations){
    speculative+=request.requestClass==FileShellCommands::PathRequestClass::Speculative;
    foreground+=request.requestClass==FileShellCommands::PathRequestClass::Foreground;
  }
  if(m_locations.size()>=48)return false;
  if(requestClass==FileShellCommands::PathRequestClass::Speculative)return speculative<16;
  if(requestClass==FileShellCommands::PathRequestClass::Foreground)return foreground<24;
  return true;
}
void LocalFiles::prepareLocationClass(const QString &address,QObject *lifetime,std::function<void(QString)> complete,FileShellCommands::PathRequestClass requestClass,bool supersede){
  if(structuralChangeInProgress()){
    const QPointer<QObject> guard=lifetime;
    QMetaObject::invokeMethod(this,[this,address,guard,complete=std::move(complete),requestClass,supersede]()mutable{if(guard)prepareLocationClass(address,guard,std::move(complete),requestClass,supersede);},Qt::QueuedConnection);return;
  }
  if(m_reads==ReadPolicy::ReceiptsOnly){if(lifetime&&complete)complete({});return;}
  const bool explicitRetry=bool(complete);
  const auto key=directoryKey(address);auto existing=m_locations.find(key);
  if(existing!=m_locations.end()){
    auto &waiters=existing->waiters;waiters.erase(std::remove_if(waiters.begin(),waiters.end(),[](const auto &waiter){return !waiter.lifetime;}),waiters.end());
    if(lifetime&&complete){if(waiters.size()<32)waiters.append({lifetime,std::move(complete)});else complete({});}
    const auto priority=[](FileShellCommands::PathRequestClass value){
      return value==FileShellCommands::PathRequestClass::Speculative?0:
        value==FileShellCommands::PathRequestClass::Foreground?1:
        value==FileShellCommands::PathRequestClass::Interactive?2:3;
    };
    // Move a higher-priority request to its physical worker lane. Merely
    // changing the logical class leaves the runnable queued behind a stalled
    // provider and makes diagnostics claim an upgrade that never happened.
    if(supersede||priority(requestClass)>priority(existing->requestClass)){
      if(existing->cancel)existing->cancel->store(true);
      existing->cancel.reset();existing->requestClass=requestClass;existing->mediaPrepared=false;
      const auto generation=++m_locationGeneration;existing->generation=generation;
      if(explicitRetry)clearDirectoryError(address);
      markDirectoryPending(address,generation);const QPointer<LocalFiles> owner=this;
      if(!address.isEmpty()&&m_directoryAdmission.resolve&&needsDirectoryAdmission(address))
        m_directoryAdmission.resolve(address,this,[owner,key,generation](QString resolved){if(owner)owner->readLocation(key,resolved,generation);});
      else readLocation(key,address,generation);
    }
    return;
  }
  if(!canAdmitLocation(requestClass)){if(lifetime&&complete)complete({});return;}
  LocationRequest request;request.address=address;request.generation=++m_locationGeneration;request.requestClass=requestClass;request.existingBeforeRead=index(address).isValid();const auto generation=request.generation;
  if(lifetime&&complete)request.waiters.append({lifetime,std::move(complete)});
  m_locations.insert(key,std::move(request));const QPointer<LocalFiles> owner=this;
  if(explicitRetry)clearDirectoryError(address);
  markDirectoryPending(address,generation);if(!owner)return;
  if(!address.isEmpty()&&m_directoryAdmission.resolve&&needsDirectoryAdmission(address))
    m_directoryAdmission.resolve(address,this,[owner,key,generation](QString resolved){if(owner)owner->readLocation(key,resolved,generation);});
  else readLocation(key,address,generation);
}
void LocalFiles::readLocation(const QString &key,const QString &resolved,quint64 generation){
  if(!m_locations.contains(key))return;
  if(!generation)generation=m_locations[key].generation;
  if(m_locations[key].generation!=generation)return;
  if(resolved.isEmpty()&&!m_locations.value(key).address.isEmpty()){
    finishLocation(key,{},{{"ok",false},{"stage","admission"}},generation);return;
  }
  const QPointer<LocalFiles> owner=this;
  m_locations[key].resolved=resolved;
  m_locations[key].mutationRevision=m_mutationRevisions.value(key);
  const auto requestClass=m_locations[key].requestClass;
  m_locations[key].cancel=FileShellCommands::readDirectory(resolved,this,[owner,key,resolved,generation](QVariantMap receipt){
    if(owner)owner->finishLocation(key,resolved,receipt,generation);
  },requestClass);
}
void LocalFiles::finishLocation(const QString &key,const QString &resolved,const QVariantMap &receipt,quint64 generation){
  if(!m_locations.contains(key)){if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-receipt generation=%llu outcome=retired",qulonglong(generation));return;}
  if(m_locations[key].generation!=generation){if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-receipt generation=%llu outcome=superseded",qulonglong(generation));return;}
  if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-receipt generation=%llu outcome=%s",qulonglong(generation),receipt.value("ok").toBool()?"success":"failure");
  if(receipt.contains("mediaClassification")){
    auto *service=MimeClassificationService::instance();
    if(!service||receipt.value("mediaProviderGeneration").toULongLong()!=service->providerGeneration()){
      auto failed=receipt;failed.insert("ok",false);failed.insert("stage","media-provider-changed");failed.remove("mediaClassification");
      finishLocation(key,resolved,failed,generation);return;
    }
    const auto flags=receipt.value("mediaClassification").toByteArray();const auto rows=receipt.value("entries").toList();
    bool valid=flags.size()==rows.size();
    for(qsizetype i=0;valid&&i<rows.size();++i){const auto value=quint8(flags[i]);const bool folder=rows[i].toMap().value("folder").toBool();
      valid=value<=8&&(folder?value==0:value!=0);}
    if(!valid){auto failed=receipt;failed.insert("ok",false);failed.insert("stage","media-schema");failed.remove("mediaClassification");
      finishLocation(key,resolved,failed,generation);return;}
  }
  if(m_directoryAdmission.deferReceipt){const QPointer<LocalFiles> owner=this;
    if(m_directoryAdmission.deferReceipt(m_locations.value(key).address,[owner,key,resolved,receipt,generation]{if(owner)owner->finishLocation(key,resolved,receipt,generation);}))return;}
  if(receipt.value("ok").toBool()&&!m_locations[key].mediaPrepared&&m_directoryAdmission.prepareMedia){
    m_locations[key].mediaPrepared=true;const QPointer<LocalFiles> owner=this;
    const bool pending=m_directoryAdmission.prepareMedia(resolved,receipt.value("entries").toList(),this,[owner,key,resolved,receipt,generation](bool okay,QByteArray flags){
      if(!owner)return;auto prepared=receipt;
      if(okay){auto *service=MimeClassificationService::instance();
        if(service){prepared.insert("mediaClassification",flags);prepared.insert("mediaProviderGeneration",QVariant::fromValue(service->providerGeneration()));}
        else {prepared.insert("ok",false);prepared.insert("stage","media-classification");}}
      else {prepared.insert("ok",false);prepared.insert("stage","media-classification");}
      owner->finishLocation(key,resolved,prepared,generation);
    });
    if(pending)return;
  }
  const auto request=m_locations.take(key);bool success=receipt.value("ok").toBool();
  if(success){const auto evidence=receipt.value("mountEvidence").toMap();const auto identity=pathIdentity(request.address);
    if(!identity.isEmpty()&&!evidence.value("identity").toString().isEmpty()){
      m_mountEvidence.insert(identity,evidence);m_mountEvidenceOrder.removeAll(identity);m_mountEvidenceOrder.append(identity);
      while(m_mountEvidenceOrder.size()>512)m_mountEvidence.remove(m_mountEvidenceOrder.takeFirst());
    }
  }
  const bool repeatedFailure=!success&&hasDirectoryLoadError(request.address);
  const QPointer<LocalFiles> owner=this;
  if(success&&receipt.contains("volume"))FileVolumes::instance()->adoptLabel(receipt.value("volume").toMap());
  if(!owner)return;
  auto accepted=success?receipt.value("path",resolved).toString():QString();
  const bool demanded=std::any_of(request.waiters.cbegin(),request.waiters.cend(),[](const auto &waiter){return !waiter.lifetime.isNull();})||
    pathIdentity(request.address)==pathIdentity(m_location);
  const bool retired=!request.address.isEmpty()&&!index(request.address).isValid()&&!demanded;
  clearDirectoryPending(request.address);
  auto taggedReceipt=receipt;taggedReceipt.insert("readGeneration",generation);taggedReceipt.insert("requestClass",int(request.requestClass));
  const int status=receipt.value("nativeStatus").toInt();
  const bool missingStatus=isConfirmedLocalMissing(request.address,receipt);
  // A watcher can race removal or relocation of an expanded child. Its
  // automatic refresh retires the branch; it is not a failed user request.
  const bool explicitReload=m_activeReloads.contains(key)&&m_activeReloads.value(key).requests>0;
  const bool retainedReload=request.retainOnFailure||(m_activeReloads.contains(key)&&m_activeReloads.value(key).retainOnFailure);
   const bool vanishedRefresh=!success&&!repeatedFailure&&!explicitReload&&!retainedReload&&request.waiters.isEmpty()&&
    pathIdentity(request.address)!=pathIdentity(m_location)&&missingStatus;
  // Publish one failure transition per retry generation. Several consumers can
  // legitimately converge after a cached frame is committed (view fetch,
  // explicit verification, monitor subscription), but replaying the same
  // terminal error fans one outage out into repeated toasts and structural
  // invalidations. A user retry clears the stored error before admission.
   // Remember a failed child receipt before asking its parent to reconcile.
   // Otherwise restoring the expansion can fetch the same missing child again.
   const auto reloadGeneration=m_activeReloads.value(key).generation;
   success=!retired&&!repeatedFailure&&applyDirectory(success?accepted:request.address,taggedReceipt);
   if(!owner)return;
   if(success&&request.mutationRevision==m_mutationRevisions.value(key)&&request.mutationRevision)
     m_reconciledRevisions.insert(key,request.mutationRevision);
   // Cached restoreRows also emits directoryLoaded. Only the matching physical
   // receipt may settle a refresh, after all model admission callbacks return.
   if(success&&reloadGeneration)QMetaObject::invokeMethod(this,[this,reloadGeneration]{
     const auto current=std::find_if(m_activeReloads.begin(),m_activeReloads.end(),[reloadGeneration](const Reload &entry){return entry.generation==reloadGeneration;});
     if(current!=m_activeReloads.end())completeReload(current.key(),true);
   },Qt::QueuedConnection);
   if(success&&!request.address.isEmpty()){
    const auto admitted=index(request.address);if(admitted.isValid())accepted=filePath(admitted);
  }
  // Directory data is the synchronization receipt. Icons and thumbnails are
  // decoration and must never hold refresh, disclosure, tab activation, or a
  // completed file operation behind their cache/worker lifecycle.
  if(success&&!receipt.value("entries").toList().isEmpty()&&m_directoryAdmission.preparePresentation)
    m_directoryAdmission.preparePresentation(resolved,receipt.value("entries").toList(),receipt.value("mediaClassification").toByteArray(),this,[]{});
  if(!success){auto active=m_activeReloads.find(key);if(active!=m_activeReloads.end()){
    active->failure=directoryError(request.address);if(active->failure.isEmpty())active->failure=taggedReceipt;
  }}
  if(success){
    if(pathIdentity(request.address)==pathIdentity(m_location))updateLocationWatchPaths();
    else if(receipt.value("mountEvidence").toMap().value("remote").toBool())updateFallbackMonitoring();
  }
  if(!success)accepted.clear();
  if(!owner)return;
  if(!success){
    qWarning().noquote()<<QStringLiteral("directory-admission-failed path=%1 stage=%2 nativeStatus=%3 intent=%4 generation=%5 retired=%6 waiters=%7")
      .arg(request.address,receipt.value("stage").toString()).arg(status).arg(int(request.requestClass)).arg(generation).arg(int(retired)).arg(request.waiters.size());
    const bool missing=vanishedRefresh||directoryMissing(request.address);
    // Keep only the active address/root. Arbitrary failed probes must not leave
    // provisional rows behind; existing volume/network rows are not provisional.
    if(!request.retainOnFailure&&!request.existingBeforeRead&&pathIdentity(request.address)!=pathIdentity(m_location)&&pathIdentity(request.address)!=pathIdentity(rootPath()))
      discardProvisionalDirectory(request.address,m_location);
    if(!owner)return;
    emit directoryLoadFailed(request.address,taggedReceipt);
    if(owner&&missing){suspendUnavailableLocation(request.address);emit directoryInvalidated(request.address);}
    // A parent enumeration may have begun before this child was observed
    // missing. Re-read its loaded parent after that observation so its newer
    // generation can retire the child without reviving an older snapshot.
    if(owner&&vanishedRefresh){const auto parent=QDir::cleanPath(QDir(request.address).filePath(".."));
      if(directoryLoadedFromCache(parent))queueReload(parent,false,false,true);}
    if(owner&&m_activeReloads.contains(key))completeReload(key,false);
  }
  if(!owner)return;
  for(const auto &waiter:request.waiters){if(waiter.lifetime&&waiter.callback)waiter.callback(accepted);if(!owner)return;}
  replayDeferredRetention();if(!owner)return;
  pumpReloads();
}
bool LocalFiles::canFetchMore(const QModelIndex &parent)const{
  if(m_reads==ReadPolicy::ReceiptsOnly)return false;
  if(!FileDirectoryModel::canFetchMore(parent))return false;
  const auto path=filePath(parent);
  const auto key=directoryKey(path);return !m_locations.contains(key)&&!hasDirectoryLoadError(path)&&canAdmitLocation(FileShellCommands::PathRequestClass::Speculative);
}
void LocalFiles::fetchMore(const QModelIndex &parent){
  if(m_reads==ReadPolicy::ReceiptsOnly)return;
  if(!FileDirectoryModel::canFetchMore(parent))return;
  const auto path=filePath(parent);
  if(!hasDirectoryLoadError(path))prepareLocation(path,this);
}
LocalFiles::~LocalFiles(){stopFallbackMonitoring();if(m_locationProbe)m_locationProbe->store(true);for(const auto &request:m_locations)if(request.cancel)request.cancel->store(true);const auto jobs=m_jobs;for(auto id:jobs)FileOperations::instance()->cancelTransfer(id);}
void LocalFiles::retireForSnapshot(){
  stopFallbackMonitoring();m_retiredForSnapshot=true;m_reads=ReadPolicy::ReceiptsOnly;m_watchingEnabled=false;delete m_locationWatcher.data();m_locationWatcher.clear();
  FileOperations::instance()->releaseFeedbackOwner(this);
  disconnect(FileBookmarks::instance(),nullptr,this,nullptr);disconnect(FileVolumes::instance(),nullptr,this,nullptr);
  disconnect(FileOperations::instance(),nullptr,this,nullptr);++m_locationProbeGeneration;
  if(m_locationProbe)m_locationProbe->store(true);m_locationProbe.reset();m_locationProbeDirty=false;
  for(const auto &request:std::as_const(m_locations))if(request.cancel)request.cancel->store(true);
  m_locations.clear();m_directoryAdmission={};m_directoryAdmission.required=[](const QString &){return false;};
  m_queuedReloads.clear();m_activeReloads.clear();m_reloadOrder.clear();m_presentations.clear();
  const auto jobs=std::exchange(m_jobs,{});for(auto id:jobs)FileOperations::instance()->cancelTransfer(id);
}
QVariantList LocalFiles::cachedDirectoryEntries(const QString &directory)const{
  QVariantList entries;if(!isDirectoryLoaded(directory))return entries;
  const auto parent=directory.isEmpty()?QModelIndex():index(directory);if(!directory.isEmpty()&&!parent.isValid())return entries;
  const int count=rowCount(parent);entries.reserve(count);
  for(int row=0;row<count;++row)entries.append(cachedEntryMetadata(index(row,0,parent)));return entries;
}
void LocalFiles::adoptSearchEntries(const QString &directory,const QVariantList &entries,bool complete){
  if(entries.isEmpty()&&!index(directory).isValid())return;
  applyDirectory(directory,{{"ok",true},{"complete",complete},{"entries",entries}});
}
bool LocalFiles::isDirectoryLoaded(const QString &path) const {return directoryLoadedFromCache(path);}
void LocalFiles::restoreRows(const std::shared_ptr<const LocalFileRows> &rows,const QByteArray &media){
  if(!rows)return;
  const auto metadataFor=[&](const LocalFileRows::Row &row){
    if(rows->startupPreview){
      const auto stored=rows->startupMetadata.constFind(pathIdentity(row.path));
      if(stored!=rows->startupMetadata.cend())return *stored;
    }
    return QVariantMap{{"name",row.editName},{"displayName",row.display[0]},{"path",row.path},{"folder",row.folder},
      {"bytes",row.bytes},{"modified",row.modified.isValid()?row.modified.toMSecsSinceEpoch():qint64(0)},
      {"hidden",!row.visible},{"listedRoot",row.visible},{"kind",row.folder?"directory":"file"}};
  };
  const auto apply=[&](const QString &path,const QVector<int> &indices,bool complete){
    QVariantList entries;entries.reserve(indices.size());QByteArray flags;if(media.size()==rows->rows.size())flags.reserve(indices.size());
    for(const auto index:indices){entries.append(metadataFor(rows->rows.at(index)));if(media.size()==rows->rows.size())flags.append(media.at(index));}
    const bool partial=rows->partialStartupPreview&&(pathIdentity(path)!=pathIdentity(rows->directory)||!rows->completeStartupDirectory);
    QVariantMap receipt{{"ok",true},{"complete",complete},{"cachedSnapshot",true},{"cachedPartial",partial},{"entries",entries}};
    if(media.size()==rows->rows.size())receipt.insert("mediaClassification",flags);applyDirectory(path,receipt);
  };
  // Callers may supply flat rows with parentPath but without the optional
  // model indices. Preserve that public representation as well as the
  // indexed form produced by the snapshot decoders.
  if(rows->roots.isEmpty()&&!rows->rows.isEmpty()){
    QHash<QString,QVector<int>> groups;QHash<QString,QString> paths;
    QSet<QString> complete{pathIdentity(rows->directory)};
    paths.insert(pathIdentity(rows->directory),rows->directory);
    for(int i=0;i<rows->rows.size();++i){
      const auto &row=rows->rows.at(i);const auto parent=pathIdentity(row.parentPath),identity=pathIdentity(row.path);
      paths.insert(parent,row.parentPath);paths.insert(identity,row.path);groups[parent].append(i);
      if(row.childrenComplete)complete.insert(identity);
    }
    for(const auto &identity:std::as_const(complete))if(!groups.contains(identity))groups.insert(identity,{});
    for(auto it=groups.cbegin();it!=groups.cend();++it)apply(paths.value(it.key()),it.value(),false);
    for(const auto &identity:std::as_const(complete))apply(paths.value(identity),groups.value(identity),true);
    return;
  }
  const auto outer=rows->roots.isEmpty()?rows->directory:rows->rows.at(rows->roots.first()).parentPath;
  const auto scope=pathIdentity(rows->directory);
  apply(outer,rows->roots,false);
  for(const auto &row:rows->rows)if(row.folder&&(!row.children.isEmpty()||row.childrenComplete||pathIdentity(row.path)==scope))apply(row.path,row.children,false);
  if(pathIdentity(outer)==scope)apply(outer,rows->roots,true);
  for(const auto &row:rows->rows)if(row.folder&&(row.childrenComplete||pathIdentity(row.path)==scope))apply(row.path,row.children,true);
}
void LocalFiles::checkLocation(){
  if(m_reads==ReadPolicy::ReceiptsOnly)return;
  if(m_location.isEmpty())return;
  if(m_locationProbe){m_locationProbeDirty=true;return;}
  const auto path=m_location;const auto generation=++m_locationProbeGeneration;
  m_locationProbeDirty=false;const QPointer<LocalFiles> owner=this;
  // A parent notification may concern any sibling. Check only whether our
  // directory still exists; never enumerate all its rows because of that noise.
  m_locationProbe=FileShellCommands::inspectEntry(path,this,[owner,path,generation](QVariantMap receipt){
    if(!owner||owner->m_locationProbeGeneration!=generation)return;
    owner->m_locationProbe.reset();const bool again=std::exchange(owner->m_locationProbeDirty,false);
     if((receipt.value("missing").toBool()&&owner->isConfirmedLocalMissing(path,receipt))||(receipt.value("exists").toBool()&&!receipt.value("folder").toBool())){
      owner->suspendUnavailableLocation(path);emit owner->directoryInvalidated(path);return;
    }
    if(again&&owner)owner->checkLocation();
  });
}
QString LocalFiles::pathIdentity(const QString &path){return volumeKey(path);}
bool LocalFiles::hasEntryVisibilityRules(const QString &parent){
#ifdef Q_OS_WIN
  auto root=QDir::fromNativeSeparators(parent);while(root.endsWith('/'))root.chop(1);
  const auto server=root.mid(2);
  return root.startsWith("//")&&!server.isEmpty()&&!server.contains('/')&&server!="."&&server!="?";
#else
  Q_UNUSED(parent);return false;
#endif
}
bool LocalFiles::entryVisible(const QString &parent,const QString &name,bool folder,bool hidden){
  Q_UNUSED(hidden);
  if(hasEntryVisibilityRules(parent))return folder&&!name.endsWith('$');
  // Visibility is shared by native rows, snapshots and all view projections.
  // Hidden filesystem attributes are metadata, not a default exclusion rule.
  return true;
}
bool LocalFiles::entryVisible(const QModelIndex &entry)const{
  if(!entry.isValid())return false;
  if(metadataValue(entry,QStringLiteral("provisional")).toBool())return false;
  if(!entry.parent().isValid())return isListedRoot(entry);
  return entryVisible(filePath(entry.parent()),fileName(entry),isDir(entry),metadataValue(entry,QStringLiteral("hidden")).toBool());
}
bool LocalFiles::locationContains(const QString &root,const QString &path)const{
  const auto base=pathIdentity(root),key=pathIdentity(path);
  if(!base.isEmpty())return key==base||key.startsWith(base.endsWith('/')?base:base+'/');
  auto entry=index(path);if(!entry.isValid())return false;
  while(entry.parent().isValid())entry=entry.parent();
  return isListedRoot(entry);
}
void LocalFiles::updateLocationWatchPaths(){
  if(!m_locationWatcher||!m_watchingEnabled)return;
  QStringList paths=m_expandedDirectories.values();if(!m_location.isEmpty())paths.prepend(m_location);
  paths.removeIf([](const QString &path){return RuntimeLog::ownsPath(path);});
  for(const auto &directory:QStringList(paths)){const auto parent=QDir::cleanPath(QDir(directory).filePath(".."));if(!RuntimeLog::ownsPath(parent))paths.append(parent);}
  paths.removeDuplicates();m_locationWatcher->setPaths(paths);updateFallbackMonitoring();
}
QStringList LocalFiles::fallbackPaths()const{
  if(!m_fallbackVisible||!m_watchingEnabled||!m_locationWatcher)return {};
  // Some remote providers accept native registration but omit changes made
  // through another client/alias. Keep native delivery and verify these paths
  // through the same bounded sampler used for explicit unsupported results.
  auto candidates=m_locationWatcher->unsupportedPaths();
  const auto remote=[this](const QString &path){
    const auto evidence=m_mountEvidence.value(pathIdentity(path));
    return FileLocations::usesNetworkPathLane(path)||evidence.value("remote").toBool();
  };
  if(!m_location.isEmpty()&&!RuntimeLog::ownsPath(m_location)&&remote(m_location))candidates.append(m_location);
  for(const auto &path:m_expandedDirectories)
    if(!RuntimeLog::ownsPath(path)&&remote(path))candidates.append(path);
  QStringList paths;for(const auto &path:candidates){
    const auto key=pathIdentity(path);bool active=!m_location.isEmpty()&&key==pathIdentity(m_location);
    if(!active)for(const auto &expanded:m_expandedDirectories)if(pathIdentity(expanded)==key){active=true;break;}
    if(active&&!path.isEmpty())paths.append(path);
  }paths.removeDuplicates();std::sort(paths.begin(),paths.end());return paths;
}
void LocalFiles::stopFallbackMonitoring(){
  delete m_fallback.data();m_fallback.clear();
}
void LocalFiles::setFallbackVisible(bool visible){if(m_fallbackVisible==visible)return;m_fallbackVisible=visible;updateFallbackMonitoring();}
void LocalFiles::updateFallbackMonitoring(){
  const auto paths=fallbackPaths();if(paths.isEmpty()){if(m_fallback)stopFallbackMonitoring();return;}
  if(!m_fallback){m_fallback=new DirectoryFallback(this);connect(m_fallback,&DirectoryFallback::changed,this,&LocalFiles::handleExternalDirectoryChange);}
  m_fallback->setPaths(paths);
}
void LocalFiles::suspendUnavailableLocation(const QString &path){
  if(m_locationWatcher&&pathIdentity(path)==pathIdentity(m_location)){m_locationWatcher->setPaths({});stopFallbackMonitoring();}
}
void LocalFiles::handleExternalDirectoryChange(const QString &changed){
   if(pathIdentity(changed)==pathIdentity(m_location)||m_expandedDirectories.contains(changed))queueReload(changed,false,true,true);
  else checkLocation();
}
void LocalFiles::watchDirectory(const QString &path,const QSet<QString> &expanded){
  QSet<QString> active;
  const auto root=pathIdentity(path);
  QSet<QString> expandedKeys;for(const auto &candidate:expanded)expandedKeys.insert(pathIdentity(candidate));
  for(const auto &candidate:expanded){
    const auto entry=index(candidate);
    if(!entry.isValid()||!locationContains(path,candidate))continue;
    bool visible=true;
    for(auto parent=entry.parent();parent.isValid()&&pathIdentity(filePath(parent))!=root;parent=parent.parent())
      if(!expandedKeys.contains(pathIdentity(filePath(parent)))){visible=false;break;}
    if(visible)active.insert(candidate);
  }
  if(path==m_location&&active==m_expandedDirectories){updateFallbackMonitoring();return;}
  if(pathIdentity(path)!=pathIdentity(m_location)){
    // A rapid tab switch must retire background expansion reads owned only by
    // the tab being left. They have no presentation waiter and the retained
    // snapshot already owns that tab's first frame; allowing them to finish
    // keeps one isolated helper per worker alive across successive tabs.
    const auto target=directoryKey(path);QSet<QString> retainedKeys{target};
    for(const auto &candidate:active)retainedKeys.insert(directoryKey(candidate));
    const auto requests=m_locations.keys();
    for(const auto &key:requests){
      const auto request=m_locations.value(key);
      if(request.requestClass==FileShellCommands::PathRequestClass::Speculative&&request.waiters.isEmpty()&&!retainedKeys.contains(key))
        {if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-retire-reason reason=inactive-speculative");retireLocation(key);}
    }
    ++m_locationProbeGeneration;if(m_locationProbe)m_locationProbe->store(true);
    m_locationProbe.reset();m_locationProbeDirty=false;
  }
  m_location=path;m_expandedDirectories=std::move(active);
  FileDirectoryModel::setRootPath(path);
  if((path.isEmpty()&&m_expandedDirectories.isEmpty())||!m_watchingEnabled){delete m_locationWatcher.data();m_locationWatcher.clear();updateFallbackMonitoring();return;}
  if(!m_locationWatcher){
    m_locationWatcher=new DirectoryMonitor(this);
    connect(m_locationWatcher,&DirectoryMonitor::changed,this,&LocalFiles::handleExternalDirectoryChange);
    connect(m_locationWatcher,&DirectoryMonitor::settled,this,[this]{
      // Close only the registration gap of new subscriptions. Existing native
      // handles stayed armed and already deliver their own change receipts.
      for(const auto &directory:m_locationWatcher->newlySubscribedPaths())
        if((pathIdentity(directory)==pathIdentity(m_location)||m_expandedDirectories.contains(directory))&&!hasDirectoryLoadError(directory))queueReload(directory,false,false,true);
      updateFallbackMonitoring();
    });
  }
  updateLocationWatchPaths();
}
quint64 LocalFiles::retainSnapshotDirectories(const QString &directory,const QSet<QString> &expanded,QObject *owner,bool requireLoaded){
  if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("snapshot-lease admission structural=%d used=%d pending=%d owner=%s loaded=%d",int(structuralChangeInProgress()),int(m_snapshotLeases.size()),int(m_pendingSnapshotLeases.size()),owner?owner->metaObject()->className():"null",int(isDirectoryLoaded(directory)));
  // The four long-lived capture slots cannot consume the presentation slot.
  // Presentation restores rows and releases its lease in the same dispatch.
  const int limit=requireLoaded?4:5;
  if(!owner||structuralChangeInProgress()||m_snapshotLeases.size()>=limit||expanded.size()>4096||
     (!directory.isEmpty()&&(!QDir::isAbsolutePath(directory)||directory.contains(QChar::Null)))||
     (requireLoaded&&!isDirectoryLoaded(directory)))return 0;
  if(requireLoaded)for(const auto &path:expanded)if(!isDirectoryLoaded(path)){if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("snapshot-lease unloaded-expanded");return 0;}
  auto id=++m_nextSnapshotLease;if(!id)id=++m_nextSnapshotLease;
  SnapshotLease lease{directory,expanded,{}};
  lease.ownerDestroyed=connect(owner,&QObject::destroyed,this,[this,id]{releaseSnapshotDirectories(id);});
  m_snapshotLeases.insert(id,std::move(lease));if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("snapshot-lease granted id=%llu",static_cast<unsigned long long>(id));return id;
}
bool LocalFiles::snapshotCaptureSlotsFull()const{return m_snapshotLeases.size()>=4;}
bool LocalFiles::pendingSnapshotLeaseValid(quint64 lease)const{
  const auto found=m_pendingSnapshotLeases.constFind(lease);if(found==m_pendingSnapshotLeases.cend())return false;
  QSet<QString> paths=found->expanded;paths.insert(found->directory);for(const auto &path:paths){if(!isDirectoryLoaded(path))return false;
    if(!path.isEmpty()&&!index(path).isValid())return false;}return true;
}
bool LocalFiles::pendingSnapshotBudgetValid(){
  if(structuralChangeInProgress())return false;int total=0;QHash<quint64,int> measured;
  for(auto it=m_pendingSnapshotLeases.cbegin();it!=m_pendingSnapshotLeases.cend();++it){QSet<QString> paths=it->expanded;paths.insert(it->directory);int rows=0;
    for(const auto &path:paths){if(!isDirectoryLoaded(path))return false;const auto parent=index(path);if(!path.isEmpty()&&!parent.isValid())return false;
      const int count=rowCount(parent);if(count>8192-rows)return false;rows+=count;}
    if(rows>8192-total)return false;total+=rows;measured.insert(it.key(),rows);}
  m_pendingSnapshotRows=std::move(measured);return true;
}
quint64 LocalFiles::retainPendingSnapshotDirectories(const QString &directory,const QSet<QString> &expanded,QObject *owner,bool requireLoaded){
  if(!owner||structuralChangeInProgress()||m_pendingSnapshotLeases.size()>=4||expanded.size()>4096||!pendingSnapshotBudgetValid())return 0;
  QSet<QString> paths=expanded;paths.insert(directory);int rows=0;
  if(!requireLoaded){if(!m_pendingSnapshotLeases.isEmpty())return 0;rows=8192;}
  else for(const auto &path:paths){if(!isDirectoryLoaded(path))return 0;const auto parent=index(path);if(!path.isEmpty()&&!parent.isValid())return 0;
    const int count=rowCount(parent);if(count>8192-rows)return 0;rows+=count;}
  const int ownRows=rows;for(const auto count:m_pendingSnapshotRows){rows+=count;if(rows>8192)return 0;}
  auto id=++m_nextSnapshotLease;if(!id)id=++m_nextSnapshotLease;SnapshotLease lease{directory,expanded,{}};
  lease.ownerDestroyed=connect(owner,&QObject::destroyed,this,[this,id]{releasePendingSnapshotDirectories(id);});
  m_pendingSnapshotRows.insert(id,ownRows);
  m_pendingSnapshotLeases.insert(id,std::move(lease));return id;
}
void LocalFiles::releasePendingSnapshotDirectories(quint64 lease){
  auto found=m_pendingSnapshotLeases.find(lease);if(found==m_pendingSnapshotLeases.end())return;
  disconnect(found->ownerDestroyed);m_pendingSnapshotLeases.erase(found);m_pendingSnapshotRows.remove(lease);
  if(m_pendingSnapshotLeases.isEmpty()&&m_snapshotLeases.isEmpty())replayDeferredRetention();
  emit snapshotLeaseAvailable();
}
bool LocalFiles::snapshotLeaseProtects(const QString &path)const{
  const auto identity=pathIdentity(path);if(identity.isEmpty())return false;
  const auto prefix=identity.endsWith('/')?identity:identity+'/';
  for(const auto &lease:std::as_const(m_snapshotLeases)){
    const auto root=pathIdentity(lease.directory);if(root==identity||root.startsWith(prefix))return true;
  }
  for(const auto &lease:std::as_const(m_pendingSnapshotLeases)){const auto root=pathIdentity(lease.directory);if(root==identity||root.startsWith(prefix))return true;}
  return false;
}
bool LocalFiles::isRetainedAnchor(const QString &path)const{return snapshotLeaseProtects(path);}
void LocalFiles::releaseSnapshotDirectories(quint64 lease){
  if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("snapshot-lease release id=%llu structural=%d",static_cast<unsigned long long>(lease),int(structuralChangeInProgress()));
  if(structuralChangeInProgress()){
    QMetaObject::invokeMethod(this,[this,lease]{releaseSnapshotDirectories(lease);},Qt::QueuedConnection);return;
  }
  auto found=m_snapshotLeases.find(lease);if(found==m_snapshotLeases.end())return;
  disconnect(found->ownerDestroyed);m_snapshotLeases.erase(found);
  if(m_snapshotLeases.isEmpty()&&m_pendingSnapshotLeases.isEmpty())replayDeferredRetention();
  emit snapshotLeaseAvailable();
}
void LocalFiles::replayDeferredRetention(){
  if(!m_snapshotLastRetentionValid)return;
  if(structuralChangeInProgress()){
    QMetaObject::invokeMethod(this,[this]{replayDeferredRetention();},Qt::QueuedConnection);return;
  }
  auto retained=std::move(m_snapshotLastRetained);const bool includeOtherRoots=m_snapshotLastIncludeOtherRoots;
  m_snapshotLastRetentionValid=false;releaseUnreferencedDirectories(retained,includeOtherRoots);
}
void LocalFiles::setTabRetainedDirectories(const QSet<QString> &paths){
  if(m_tabRetainedDirectories==paths)return;auto removed=m_tabRetainedDirectories;removed.subtract(paths);m_tabRetainedDirectories=paths;
  if(!removed.isEmpty()){m_tabRetentionTrimPending=true;scheduleTabRetentionTrim();}
}
void LocalFiles::scheduleTabRetentionTrim(){
  if(m_tabRetentionTrimQueued)return;m_tabRetentionTrimQueued=true;
  QMetaObject::invokeMethod(this,[this]{m_tabRetentionTrimQueued=false;if(!m_tabRetentionTrimPending||structuralChangeInProgress())return;
    m_tabRetentionTrimPending=false;releaseUnreferencedDirectories();},Qt::QueuedConnection);
}
void LocalFiles::releaseUnreferencedDirectories(const QSet<QString> &expanded,bool includeOtherRoots){
  if(structuralChangeInProgress()){
    return;
  }
  const bool waiting=std::any_of(m_locations.cbegin(),m_locations.cend(),[](const LocationRequest &request){return !request.waiters.isEmpty();});
  if(!m_snapshotLeases.isEmpty()||!m_pendingSnapshotLeases.isEmpty()||waiting){
    m_snapshotLastRetained=expanded;m_snapshotLastIncludeOtherRoots=includeOtherRoots;m_snapshotLastRetentionValid=true;
  }else{m_snapshotLastRetained.clear();m_snapshotLastRetentionValid=false;}
  QStringList retained;for(const auto &path:expanded)if(includeOtherRoots||locationContains(m_location,path))retained.append(path);
  retained.append(m_expandedDirectories.values());retained.prepend(m_location);retained.append(rootPath());
  retained.append(m_tabRetainedDirectories.values());
  for(const auto &lease:std::as_const(m_snapshotLeases)){retained.append(lease.directory);retained.append(lease.expanded.values());}
  for(const auto &lease:std::as_const(m_pendingSnapshotLeases)){retained.append(lease.directory);retained.append(lease.expanded.values());}
  const auto keys=m_locations.keys();
  for(const auto &key:keys){
    const auto request=m_locations.value(key);
    const bool active=std::any_of(retained.cbegin(),retained.cend(),[&](const QString &path){return directoryKey(path)==key;});
    const bool currentForeground=(request.requestClass==FileShellCommands::PathRequestClass::Foreground||request.requestClass==FileShellCommands::PathRequestClass::Interactive)&&locationContains(m_location,request.address);
    if(!active&&!currentForeground&&!request.address.isEmpty()&&request.waiters.isEmpty()){if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("directory-retire-reason reason=retention");retireLocation(key);}
    else retained.append(request.resolved.isEmpty()?request.address:request.resolved);
  }
  retainDirectories(retained);
}
void LocalFiles::setWatchingEnabled(bool enabled){
  if(m_watchingEnabled==enabled)return;
  m_watchingEnabled=enabled;const auto path=m_location;const auto expanded=m_expandedDirectories;
  m_location.clear();m_expandedDirectories.clear();
  if(!enabled){delete m_locationWatcher.data();m_locationWatcher.clear();}
  watchDirectory(path,expanded);
}
void LocalFiles::reloadDirectory(const QString &path,bool userRequest,bool retainOnFailure,bool notify){
  if(!userRequest&&!retainOnFailure&&hasDirectoryLoadError(path))return;
  if(path.isEmpty())refreshVolumes(userRequest);
  if(userRequest)clearDirectoryError(path);
  if(notify&&!userRequest)emit directoryReadStarted(path);
  queueReload(path,userRequest,retainOnFailure,userRequest);
}
void LocalFiles::revalidateEnteredDirectory(const QString &path){
  if(path.isEmpty())refreshVolumes(false);
  queueReload(path,false,true,false,true);
}
void LocalFiles::reconcileDirectory(const QString &path){const auto key=directoryKey(path);++m_mutationRevisions[key];queueReload(path,false,true,true,false,true);}
bool LocalFiles::isUserReload(const QString &path)const{
  const auto key=directoryKey(path);const auto active=m_activeReloads.constFind(key),queued=m_queuedReloads.constFind(key);
  return (active!=m_activeReloads.cend()&&active->requests>0)||(queued!=m_queuedReloads.cend()&&queued->requests>0);
}
void LocalFiles::retainPendingDirectoryFailures(const QStringList &paths){
  for(const auto &path:paths){const auto key=directoryKey(path);
    auto pending=m_locations.find(key);if(pending!=m_locations.end())pending->retainOnFailure=true;
    auto active=m_activeReloads.find(key);if(active!=m_activeReloads.end())active->retainOnFailure=true;
    auto queued=m_queuedReloads.find(key);if(queued!=m_queuedReloads.end())queued->retainOnFailure=true;
  }
}
void LocalFiles::synchronizeDirectories(quint64 operation,const QStringList &paths){
  bool locationAffected=false;const auto location=volumeKey(m_location);
  for(const auto &path:paths){const auto key=directoryKey(path);
    locationAffected|=!m_location.isEmpty()&&(location==key||location.startsWith(key.endsWith('/')?key:key+'/'));
    if(directoryLoadedFromCache(path)||m_locations.contains(key)||m_queuedReloads.contains(key)||m_activeReloads.contains(key)){
      ++m_mutationRevisions[key];
      const bool operationOwned=m_jobs.contains(operation);
      queueReload(path,false,false,true,operationOwned,true);
    }
  }
  if(locationAffected)checkLocation();
}
void LocalFiles::queueReload(const QString &path,bool userRequest,bool retainOnFailure,bool requireFreshRead,bool foreground,bool reconciliation){
  if(m_reads==ReadPolicy::ReceiptsOnly)return;
  const auto clean=path.isEmpty()?QString():QDir::cleanPath(QDir::fromNativeSeparators(path));const auto key=directoryKey(clean);
  // A navigation, refresh, and retained-frame verification can converge on the
  // same directory in one event turn. They share one physical read. Only a
  // later filesystem/operation receipt requires a follow-up read because the
  // active request may have captured the pre-mutation generation.
  if(!requireFreshRead){auto active=m_activeReloads.find(key);if(active!=m_activeReloads.end()){
    if(userRequest)++active->requests;active->retainOnFailure|=retainOnFailure;active->foreground|=foreground;return;}}
  if(retainOnFailure){auto active=m_activeReloads.find(key);if(active!=m_activeReloads.end())active->retainOnFailure=true;
    auto pending=m_locations.find(key);if(pending!=m_locations.end())pending->retainOnFailure=true;}
  if(requireFreshRead&&reconciliation&&m_locations.contains(key)){
    auto active=m_activeReloads.find(key);
    if(active!=m_activeReloads.end()&&active->reconciliation){
      // The running receipt already started after an earlier mutation. Record
      // one dirty follow-up instead of repeatedly cancelling it: a sustained
      // stream of operations must still publish intermediate progress and
      // converge once the last mutation completes.
      if(!m_queuedReloads.contains(key)){m_reloadOrder.append(key);m_queuedReloads.insert(key,{clean,0,FileLocations::usesNetworkPathLane(path)});}
      auto &followup=m_queuedReloads[key];followup.reconciliation=true;followup.foreground|=foreground;followup.retainOnFailure|=retainOnFailure;
      pumpReloads();return;
    }
  }
  // A post-mutation snapshot must be newer than every read that started before
  // the mutation.  Do not queue it behind an older request for the same path:
  // retire that physical helper and restart the shared logical request on the
  // reconciliation lane. Existing navigation/disclosure waiters stay attached
  // and consume the fresh receipt, while unrelated paths remain independent.
  if(requireFreshRead&&reconciliation&&m_locations.contains(key)){
    Reload merged{clean,0,FileLocations::usesNetworkPathLane(path)};
    if(auto queued=m_queuedReloads.find(key);queued!=m_queuedReloads.end()){
      merged=*queued;m_queuedReloads.erase(queued);m_reloadOrder.removeAll(key);
    }
    auto active=m_activeReloads.find(key);
    if(active==m_activeReloads.end())active=m_activeReloads.insert(key,std::move(merged));
    else {active->requests+=merged.requests;active->retainOnFailure|=merged.retainOnFailure;active->foreground|=merged.foreground;}
    active->path=clean;active->network=FileLocations::usesNetworkPathLane(path);active->generation=++m_reloadGeneration;
    active->retainOnFailure|=retainOnFailure;active->foreground|=foreground;active->reconciliation=true;active->mutationRevision=m_mutationRevisions.value(key);
    prepareLocationClass(clean,this,{},FileShellCommands::PathRequestClass::Reconciliation,true);return;
  }
  // A physical read started for tab preparation must not make an explicit
  // refresh wait behind its original lane. Adopt it as the active refresh and
  // promote the worker to the interactive lane in place.
  if(userRequest&&m_locations.contains(key)){
    auto active=m_activeReloads.find(key);
    if(active==m_activeReloads.end())active=m_activeReloads.insert(key,{clean,0,FileLocations::usesNetworkPathLane(path)});
    ++active->requests;active->retainOnFailure|=retainOnFailure;active->foreground=true;if(!active->generation)active->generation=++m_reloadGeneration;
    emit directoryReadStarted(clean);prepareLocationClass(clean,this,{},FileShellCommands::PathRequestClass::Interactive);return;
  }
  if(!m_queuedReloads.contains(key)){m_reloadOrder.append(key);m_queuedReloads.insert(key,{clean,0,FileLocations::usesNetworkPathLane(path)});}
  if(userRequest){++m_queuedReloads[key].requests;emit directoryReadStarted(clean);}m_queuedReloads[key].retainOnFailure|=retainOnFailure;m_queuedReloads[key].foreground|=foreground;m_queuedReloads[key].reconciliation|=reconciliation;pumpReloads();
}
void LocalFiles::completeReload(QString key,bool success){
  const auto active=m_activeReloads.take(key);const auto path=active.path;const int requests=active.requests;
  if(!success&&m_fallback)m_fallback->invalidate(path);
  const QPointer<LocalFiles> owner=this;
  const bool currentMutation=active.reconciliation&&active.mutationRevision==m_mutationRevisions.value(key);
  const bool reconciled=currentMutation&&success&&m_reconciledRevisions.value(key)==active.mutationRevision;
  if(currentMutation){
    emit directoryReconciled(path,active.mutationRevision,reconciled);
    if(!owner)return;
  }
  if(auto next=m_queuedReloads.find(key);next!=m_queuedReloads.end()){
    // The previous failure says nothing about a later file operation. Keep
    // its coalesced reconciliation; only discard an ordinary passive retry.
    if(!success&&!next->requests&&!next->reconciliation){m_queuedReloads.erase(next);m_reloadOrder.removeAll(key);emit directoryReloaded(path,false,requests);if(!owner)return;if(requests)emit directoryReloadFailed(path,active.failure,requests);if(owner)pumpReloads();return;}
    next->requests+=requests;next->retainOnFailure|=active.retainOnFailure;next->foreground|=active.foreground;next->reconciliation|=active.reconciliation;pumpReloads();return;
  }
  emit directoryReloaded(path,success,requests,reconciled);if(!owner)return;if(!success&&requests)emit directoryReloadFailed(path,active.failure,requests);if(owner)pumpReloads();
}
void LocalFiles::pumpReloads(){
  if(m_reloadPumpQueued)return;m_reloadPumpQueued=true;
  QMetaObject::invokeMethod(this,[this]{
    const QPointer<LocalFiles> owner=this;m_reloadPumpQueued=false;
    int local=0,network=0,interactiveLocal=0,interactiveNetwork=0,reconciliationLocal=0,reconciliationNetwork=0;
    for(const auto &entry:m_activeReloads){int *count=entry.reconciliation?(entry.network?&reconciliationNetwork:&reconciliationLocal):
        entry.requests>0?(entry.network?&interactiveNetwork:&interactiveLocal):(entry.network?&network:&local);++*count;}
    for(int i=0;i<m_reloadOrder.size();){
      const auto key=m_reloadOrder.at(i);auto request=m_queuedReloads.value(key);
      int &active=request.reconciliation?(request.network?reconciliationNetwork:reconciliationLocal):
        request.requests>0?(request.network?interactiveNetwork:interactiveLocal):(request.network?network:local);
      bool foreground=request.foreground||key==directoryKey(m_location);
      const int limit=(request.reconciliation||request.requests>0)?2:(foreground?4:3);
      if(m_activeReloads.contains(key)||m_locations.contains(key)||active>=limit){++i;continue;}
      const auto requestClass=request.reconciliation?FileShellCommands::PathRequestClass::Reconciliation:
        request.requests>0?FileShellCommands::PathRequestClass::Interactive:
        foreground?FileShellCommands::PathRequestClass::Foreground:FileShellCommands::PathRequestClass::Speculative;
      if(!canAdmitLocation(requestClass)){++i;continue;}
      m_reloadOrder.removeAt(i);m_queuedReloads.remove(key);request.generation=++m_reloadGeneration;if(request.reconciliation)request.mutationRevision=m_mutationRevisions.value(key);m_activeReloads.insert(key,request);++active;
      prepareLocationClass(request.path,this,{},requestClass);if(!owner)return;
    }
    const auto presentations=std::exchange(m_presentations,{});
    for(const auto &entry:presentations){if(!entry.lifetime)continue;
      if(synchronizationBusy(entry.keys,entry.all)){m_presentations.append(entry);continue;}
      entry.callback();if(!owner)return;
    }
  },Qt::QueuedConnection);
}
bool LocalFiles::snapshotReconciliationReady(const QString &directory,const QSet<QString> &expanded)const{
  auto paths=expanded;paths.insert(directory);for(const auto &path:paths){const auto key=directoryKey(path);if(m_mutationRevisions.value(key)!=m_reconciledRevisions.value(key))return false;}return true;
}
bool LocalFiles::synchronizationBusy(const QSet<QString> &keys,bool all)const{
  if(all)return !m_activeReloads.isEmpty()||!m_reloadOrder.isEmpty()||m_locations.contains(directoryKey(m_location));
  for(const auto &key:keys)if(m_activeReloads.contains(key)||m_queuedReloads.contains(key)||m_locations.contains(key))return true;
  return false;
}
QVariantMap LocalFiles::synchronizationState()const{
  QVariantList pending;for(auto it=m_locations.cbegin();it!=m_locations.cend();++it)pending.append(QVariantMap{{"key",it.key()},{"address",it->address},{"resolved",it->resolved}});
  QVariantList queued;for(const auto &key:m_reloadOrder)queued.append(QVariantMap{{"key",key},{"path",m_queuedReloads.value(key).path}});
  QVariantList active;for(auto it=m_activeReloads.cbegin();it!=m_activeReloads.cend();++it)active.append(QVariantMap{{"key",it.key()},{"path",it->path},{"network",it->network}});
  return {{"reloadActive",!m_activeReloads.isEmpty()},{"active",active},{"pumpQueued",m_reloadPumpQueued},{"pending",pending},{"queued",queued},{"presentations",m_presentations.size()}};
}
bool LocalFiles::whenSynchronized(QObject *lifetime,std::function<void()> callback){
  if(!lifetime||!callback||m_presentations.size()>=32)return false;
  m_presentations.append({lifetime,std::move(callback),{},true});pumpReloads();return true;
}
bool LocalFiles::whenDirectoriesSynchronized(const QStringList &paths,QObject *lifetime,std::function<void()> callback){
  if(!lifetime||!callback||m_presentations.size()>=32||paths.size()>65)return false;QSet<QString> keys;
  for(const auto &path:paths){if(path.size()>32768)return false;keys.insert(directoryKey(path));}
  m_presentations.append({lifetime,std::move(callback),std::move(keys),false});pumpReloads();return true;
}
bool LocalFiles::setData(const QModelIndex &index,const QVariant &value,int role){
  if(role==Qt::EditRole){
    const auto name=value.toString();
    if(index.isValid()&&index.model()==this&&index.column()==0&&name==data(index,Qt::EditRole).toString())return true;
    if(name.isEmpty()||name=="."||name==".."||name.contains('/')||name.contains('\\')){
      rejectOperation(QString::fromUtf16(u"\u91cd\u547d\u540d\u5931\u8d25\uff1a\u6587\u4ef6\u540d\u65e0\u6548"));return false;
    }
  }
  if(role!=Qt::EditRole||!index.isValid()||index.column()!=0||!flags(index).testFlag(Qt::ItemIsEditable))return false;
  return renamePath(filePath(index),fileName(index),value.toString());
}
bool LocalFiles::renamePath(const QString &path,const QString &currentName,const QString &name){
  if(name.isEmpty()||name=="."||name==".."||name.contains('/')||name.contains('\\')){rejectOperation(QString::fromUtf16(u"\u91cd\u547d\u540d\u5931\u8d25\uff1a\u6587\u4ef6\u540d\u65e0\u6548"));return false;}
  if(path.isEmpty()||!QDir::isAbsolutePath(path)||path.contains(QChar::Null))return false;
  if(name==currentName)return true;return admitJob(FileOperations::instance()->rename(path,name,this));
}
QString LocalFiles::displayMetadata(const QVariantMap &metadata,int column){
  const bool folder=metadata.value("folder").toBool();
  if(column==0)return metadata.value("displayName",metadata.value("name")).toString();
  if(column==1)return folder?QString():QLocale().formattedDataSize(qMax<qint64>(0,metadata.value("bytes").toLongLong()));
  if(column==2){const auto name=metadata.value("name").toString();const auto dot=name.lastIndexOf('.');
    return folder?UiText::text("Folder"):dot>0?name.mid(dot+1).toUpper():QString();}
  const auto modified=metadata.value("modified").toLongLong();
  return column==3&&modified?QDateTime::fromMSecsSinceEpoch(modified).toString("yyyy-MM-dd HH:mm"):QString();
}
QVariant LocalFiles::data(const QModelIndex &index, int role) const {
  if (!index.isValid()) return {};
  if(role==FileModel::EntryVisibleRole)return entryVisible(index);
  if(role==Qt::DisplayRole&&index.column()==0){
    const auto metadata=cachedEntryMetadata(index);
    if(!index.parent().isValid()){
      const auto label=FileVolumes::instance()->label(filePath(index),metadata.value("kind").toString());if(!label.isEmpty())return label;
    }
    if(metadata.contains("displayName"))return metadata.value("displayName");
  }
  if(role==FileModel::VolumeTotalRole||role==FileModel::VolumeAvailableRole){
    const auto capacity=FileVolumes::instance()->capacity(filePath(index));
    if(capacity.first<=0)return {};
    return role==FileModel::VolumeTotalRole?capacity.first:capacity.second;
  }
  if (role == FileModel::IdentityRole || role == FileModel::PathRole) return filePath(index);
  if (role == FileModel::ParentRole) return filePath(index.parent());
  if (role == FileModel::FolderRole) return isDir(index);
  if (role == FileModel::BytesRole) return size(index);
  if (role == FileModel::ColumnKindRole) return kind(index.column());
  if(role==FileModel::ModifiedTimeRole){
    const auto modified=metadataValue(index,QStringLiteral("modified")).toLongLong();
    return modified?QDateTime::fromMSecsSinceEpoch(modified):QDateTime();
  }
  if(role==FileModel::StarredRole)return FileBookmarks::instance()->isStarred(filePath(index));
  if(role==FileModel::SharedRole)return false;
  if (role == Qt::DecorationRole) return {};
  if(role==Qt::DisplayRole&&index.column()>0)return displayMetadata(cachedEntryMetadata(index),index.column());
  if(role==FileModel::DeferredChildrenRole)return isDir(index)&&!isDirectoryLoaded(filePath(index));
  return FileDirectoryModel::data(index, role);
}
QHash<int,QByteArray> LocalFiles::roleNames()const{
  auto result=FileDirectoryModel::roleNames();result[FileModel::VolumeTotalRole]="volumeTotalBytes";
  result[FileModel::VolumeAvailableRole]="volumeAvailableBytes";return result;
}
void FileVolumes::notifyTopologyChanged(){emit topologyChanged();refresh(false);}
void FileVolumes::ensureTopology(){
  if(m_job||(m_lastTopologyRead.isValid()&&m_lastTopologyRead.elapsed()<30000))return;
  refresh(false);
}
void FileVolumes::requestSystemCapacity(){
  // Reentering the Console only needs the system drive, not This PC discovery.
  if(m_systemCapacityAdmission.isValid()&&m_systemCapacityAdmission.elapsed()<30000)return;
  m_systemCapacityAdmission.start();
  const auto path=systemRoot();
  FileShellCommands::readVolume(path,this,[this,path](QVariantMap receipt){
    const auto total=receipt.value("total").toLongLong();
    if(!receipt.value("ok").toBool()||total<=0)return;
    const auto key=volumeKey(path);
    const QPair<qint64,qint64> sample{total,qBound<qint64>(0,receipt.value("available").toLongLong(),total)};
    if(m_volumes.value(key)==sample)return;
    m_volumes.insert(key,sample);
    emit changed({path});
  });
}
void LocalFiles::refreshVolumes(bool probeCapacity){if(m_reads==ReadPolicy::Native)FileVolumes::instance()->refresh(probeCapacity);}
void FileVolumes::refresh(bool probeCapacity){
  if(m_job){
    // Repaints can query the same missing capacity many times. One capacity
    // flight is sufficient; never turn those reads into a second helper wave.
    if(!probeCapacity||!m_jobCapacity){m_pending=true;m_pendingCapacity|=probeCapacity;}
    return;
  }
  m_job=true;m_jobCapacity=probeCapacity;
  FileShellCommands::readDirectory({},this,[this,probeCapacity](QVariantMap receipt){
    if(receipt.value("ok").toBool())m_lastTopologyRead.start();
    const auto rows=receipt.value("entries").toList();QSet<QString> retained;
    m_outstanding=rows.size();
    const auto finish=[this]{if(--m_outstanding>0)return;m_job=false;m_jobCapacity=false;if(m_pending){const bool capacity=m_pendingCapacity;m_pending=false;m_pendingCapacity=false;refresh(capacity);}};
    for(const auto &row:rows){
      const auto path=row.toMap().value("path").toString();retained.insert(volumeKey(path));
      const auto key=volumeKey(path);
      // Topology refresh is part of ordinary browser startup. Capacity is
      // needed only by the This PC volume presentation; do not start one
      // isolated native helper per drive while restoring an unrelated tab.
      if(!probeCapacity){adoptLabel(row.toMap());finish();continue;}
      FileShellCommands::readVolume(path,this,[this,path,finish](QVariantMap value){
        const auto key=volumeKey(path);QPair<qint64,qint64> capacity;
        if(value.value("ok").toBool()&&value.value("total").toLongLong()>0){
          capacity.first=value.value("total").toLongLong();capacity.second=qBound<qint64>(0,value.value("available").toLongLong(),capacity.first);
          if(key==volumeKey(systemRoot()))m_systemCapacityAdmission.start();
        }
        value.insert("path",path);adoptLabel(value);
        const bool changed=m_volumes.value(key)!=capacity;
        if(changed){m_volumes.insert(key,capacity);emit this->changed({path});}finish();
      });
    }
    QStringList removed;
    if(receipt.value("ok").toBool()){
      const bool topology=m_topologyKnown&&m_rootPaths!=retained;
      m_rootPaths=retained;m_topologyKnown=true;if(topology)emit topologyChanged();
    }
    if(receipt.value("ok").toBool())for(auto it=m_volumes.begin();it!=m_volumes.end();){if(!retained.contains(it.key())){removed.append(it.key());m_labels.remove(it.key());it=m_volumes.erase(it);}else ++it;}
    if(!removed.isEmpty())emit changed(removed);
    if(rows.isEmpty()){m_outstanding=1;finish();}
  },FileShellCommands::PathRequestClass::Foreground);
}
QVariant LocalFiles::headerData(int section, Qt::Orientation orientation, int role) const {
  if (role == FileModel::ColumnKindRole) return kind(section);
  if (orientation==Qt::Horizontal && role==Qt::DisplayRole) {
    const QStringList names{UiText::text("Name"),UiText::text("File size"),UiText::text("Type"),UiText::text("Modified")};
    return names.value(section);
  }
  return FileDirectoryModel::headerData(section, orientation, role);
}
bool LocalFiles::canDropMimeData(const QMimeData *data, Qt::DropAction action, int, int, const QModelIndex &parent) const {
  return parent.isValid()&&isDir(parent)&&canDropToDirectory(data,action,filePath(parent));
}
bool LocalFiles::canDropToDirectory(const QMimeData *data,Qt::DropAction action,const QString &directory)const{
  if (!data || directory.isEmpty() || !QDir::isAbsolutePath(directory) || !data->hasUrls() ||
      (action != Qt::MoveAction && action != Qt::CopyAction)) return false;
  const auto target=pathIdentity(directory);
  for (const auto &url : data->urls()) {
    if (!url.isLocalFile()) return false;
    const auto original=QDir::fromNativeSeparators(url.toLocalFile());if(!QDir::isAbsolutePath(original))return false;
    const auto path=pathIdentity(original);
#ifdef Q_OS_WIN
    constexpr auto sensitivity = Qt::CaseInsensitive;
#else
    constexpr auto sensitivity = Qt::CaseSensitive;
#endif
    const auto sourceParent=pathIdentity(QDir::cleanPath(QDir(original).filePath("..")));
    if(path.isEmpty()||path==target||(action==Qt::MoveAction&&sourceParent.compare(target,sensitivity)==0)||
       (target+'/').startsWith(path+'/',sensitivity))return false;
  }
  return !data->urls().isEmpty();
}
QMimeData *LocalFiles::mimeData(const QModelIndexList &indexes)const{
  auto *data=new QMimeData;QSet<QString> seen;QList<QUrl> urls;
  for(const auto &index:indexes){const auto path=filePath(index);const auto key=pathIdentity(path);if(path.isEmpty()||seen.contains(key))continue;seen.insert(key);urls.append(QUrl::fromLocalFile(path));}
  data->setUrls(urls);return data;
}
bool LocalFiles::dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column, const QModelIndex &parent) {
  Q_UNUSED(row); Q_UNUSED(column);
  return dropToDirectory(data,action,parent.isValid()&&isDir(parent)?filePath(parent):QString());
}
bool LocalFiles::dropToDirectory(const QMimeData *data,Qt::DropAction action,const QString &directory,quint64 *job){
  return transferToDirectory(data,action,directory,false,job);
}
bool LocalFiles::pasteClipboard(const QMimeData *data,Qt::DropAction action,const QString &directory,quint64 *job,bool *duplicate){
  return transferToDirectory(data,action,directory,true,job,duplicate);
}
bool LocalFiles::transferToDirectory(const QMimeData *data,Qt::DropAction action,const QString &directory,bool clipboard,quint64 *output,bool *duplicate){
  if(output)*output=0;if(duplicate)*duplicate=false;
  if(!clipboard&&m_jobs.size()>=32)return admitJob(0);
  if (!canDropToDirectory(data,action,directory)) {
    rejectOperation(QString::fromUtf16(u"\u65e0\u6cd5\u653e\u5165\u6b64\u76ee\u5f55\uff1a\u76ee\u6807\u91cd\u540d\u3001\u4e0d\u53ef\u5199\u6216\u4f1a\u5f62\u6210\u5faa\u73af")); return false;
  }
  QStringList sources; for (const auto &url : data->urls()) sources.append(url.toLocalFile());
  // A parent and its selected descendants are one operation, not duplicate jobs.
  QStringList roots;
  for (const auto &source : sources) {
    bool nested = false;
    for (const auto &other : sources) if (source != other && source.startsWith(other + '/')) { nested = true; break; }
    if (!nested && !roots.contains(source)) roots.append(source);
  }
  auto *operations=FileOperations::instance();quint64 job=0;
  if(clipboard){const auto admission=operations->transferClipboard(roots,directory,action==Qt::CopyAction,this);job=admission.id;
    if(output)*output=job;if(duplicate)*duplicate=admission.duplicate;if(admission.duplicate)return true;
  }else {job=operations->transfer(roots,directory,action==Qt::CopyAction,FileDragSource::lease(data),this);if(output)*output=job;}
  const bool admitted=admitJob(job);if(admitted)emit transferBegan(job);return admitted;
}
void LocalFiles::rejectOperation(const QString &message){
  emit operationFinished(false,message);emit operationRejected(message);
}
bool LocalFiles::admitJob(quint64 job){
  if(job){m_jobs.insert(job);FileOperations::instance()->setFeedbackOwner(job,this);return true;}
  rejectOperation(QString::fromUtf16(u"\u65e0\u6cd5\u63d0\u4ea4\u6587\u4ef6\u64cd\u4f5c\uff1a\u961f\u5217\u5df2\u6ee1\u6216\u672a\u9009\u4e2d\u6587\u4ef6"));return false;
}
void LocalFiles::moveToTrash(const QStringList &paths) {
  if(m_jobs.size()>=32){admitJob(0);return;}
  admitJob(FileOperations::instance()->trash(paths,this,true));
}
void LocalFiles::removePermanently(const QStringList &paths){
  if(m_jobs.size()>=32){admitJob(0);return;}
  admitJob(FileOperations::instance()->removePermanently(paths,this,true));
}
bool LocalFiles::createEntry(const FileCreation::Type &type,const QString &directory,const QString &name){
  const auto job=m_jobs.size()>=32?0:FileOperations::instance()->create(type,directory,name,this);
  if(!admitJob(job))return false;
  emit creationBegan(job);
  return true;
}
bool LocalFiles::undoOperation(){
  if(!FileOperations::instance()->canUndo())return false;return m_jobs.size()>=32?admitJob(0):admitJob(FileOperations::instance()->undo());
}
bool LocalFiles::redoOperation(){
  if(!FileOperations::instance()->canRedo())return false;return m_jobs.size()>=32?admitJob(0):admitJob(FileOperations::instance()->redo());
}
