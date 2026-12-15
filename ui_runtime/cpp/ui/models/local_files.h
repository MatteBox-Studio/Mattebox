#pragma once
#include "file_directory_model.h"
#include "runtime/file_shell_commands.h"
#include <QPointer>
#include <QElapsedTimer>
#include <QSet>
#include <atomic>
#include <functional>
namespace FileCreation {struct Type;}
class DirectoryMonitor;
class DirectoryFallback;
struct LocalFileRows;

class FileVolumes final : public QObject {
  Q_OBJECT
public:
  static FileVolumes *instance();
  static QString systemRoot();
  QPair<qint64,qint64> capacity(const QString &path,bool requestMissing=true)const;
  QString label(const QString &path,const QString &kind={})const;
  void adoptLabel(const QVariantMap &receipt);
  QVariantMap labelHints()const;
  void restoreLabelHints(const QVariantMap &hints);
  void refresh(bool probeCapacity=false);
  void ensureTopology();
  void requestSystemCapacity();
  void notifyTopologyChanged();
signals:
  void changed(const QStringList &paths);
  void topologyChanged();
private:
  friend class FileShellPipelineTests;
  explicit FileVolumes(QObject *parent);
  QHash<QString,QPair<qint64,qint64>> m_volumes;
  QHash<QString,QString> m_labels;
  QSet<QString> m_rootPaths;
  bool m_topologyKnown=false;
  bool m_job=false,m_jobCapacity=false,m_pending=false,m_pendingCapacity=false,m_capacityRequestQueued=false;
  int m_outstanding=0;
  QElapsedTimer m_systemCapacityAdmission;
  QElapsedTimer m_lastTopologyRead;
};

// Isolated probes own filesystem access; this model only publishes metadata.
class LocalFiles final : public FileDirectoryModel {
  Q_OBJECT
public:
  enum class ReadPolicy { Native, ReceiptsOnly };
  struct DirectoryAdmission {
    std::function<bool(const QString &)> required;
    std::function<void(const QString &,QObject *,std::function<void(QString)>)> resolve;
    std::function<void(const QString &,const QVariantList &,const QByteArray &,QObject *,std::function<void()>)> preparePresentation;
    std::function<bool(const QString &,const QVariantList &,QObject *,std::function<void(bool,QByteArray)>)> prepareMedia;
    std::function<bool(const QString &,std::function<void()>)> deferReceipt;
  };
  explicit LocalFiles(QObject *parent=nullptr,DirectoryAdmission admission={},ReadPolicy reads=ReadPolicy::Native);
  bool needsDirectoryAdmission(const QString &)const;
  bool hasDirectoryLoadError(const QString &)const;
  bool directoryMissing(const QString &)const;
  bool isConfirmedLocalMissing(const QString &,const QVariantMap &)const;
  void prepareLocation(const QString &,QObject *lifetime,std::function<void(QString)> complete={},bool speculative=false);
  bool canFetchMore(const QModelIndex &)const override;
  void fetchMore(const QModelIndex &)override;
  ~LocalFiles()override;
  QVariant data(const QModelIndex &, int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation, int role = Qt::DisplayRole) const override;
  QHash<int,QByteArray> roleNames()const override;
  void refreshVolumes(bool probeCapacity=true);
  bool canDropMimeData(const QMimeData *, Qt::DropAction, int, int, const QModelIndex &) const override;
  bool dropMimeData(const QMimeData *, Qt::DropAction, int, int, const QModelIndex &) override;
  bool canDropToDirectory(const QMimeData *,Qt::DropAction,const QString &) const;
  bool dropToDirectory(const QMimeData *,Qt::DropAction,const QString &,quint64 *job=nullptr);
  bool pasteClipboard(const QMimeData *,Qt::DropAction,const QString &,quint64 *job,bool *duplicate);
  void moveToTrash(const QStringList &paths);
  void removePermanently(const QStringList &paths);
  bool createEntry(const FileCreation::Type &,const QString &directory,const QString &name);
  bool undoOperation();
  bool redoOperation();
  QVariantList cachedDirectoryEntries(const QString &)const;
  void adoptSearchEntries(const QString &directory,const QVariantList &entries,bool complete);
  bool isDirectoryLoaded(const QString &path) const;
  void cancelLocationPreparation(const QString &path,QObject *lifetime);
  static QString pathIdentity(const QString &path);
  static QString displayMetadata(const QVariantMap &,int column);
  static bool entryVisible(const QString &parent,const QString &name,bool folder,bool hidden);
  static bool hasEntryVisibilityRules(const QString &parent);
  bool entryVisible(const QModelIndex &)const;
  QString readFailureMessage(const QString &path,const QVariantMap &receipt={})const;
  void reloadDirectory(const QString &path,bool userRequest=true,bool retainOnFailure=false,bool notify=false);
  void revalidateEnteredDirectory(const QString &path);
  void reconcileDirectory(const QString &path);
  void beginDirectoryRetry(const QString &path){clearDirectoryError(path);}
  bool isUserReload(const QString &path)const;
  void retainPendingDirectoryFailures(const QStringList &paths);
  void watchDirectory(const QString &path,const QSet<QString> &expanded={});
  QString watchedDirectory()const{return m_location;}
  void releaseUnreferencedDirectories(const QSet<QString> &retained={},bool includeOtherRoots=false);
  void setTabRetainedDirectories(const QSet<QString> &paths);
  quint64 retainSnapshotDirectories(const QString &directory,const QSet<QString> &expanded,QObject *owner,bool requireLoaded=true);
  bool snapshotCaptureSlotsFull()const;
  bool snapshotReconciliationReady(const QString &directory,const QSet<QString> &expanded)const;
  quint64 retainPendingSnapshotDirectories(const QString &directory,const QSet<QString> &expanded,QObject *owner,bool requireLoaded=true);
  void releasePendingSnapshotDirectories(quint64 lease);
  bool pendingSnapshotBudgetValid();
  bool pendingSnapshotLeaseValid(quint64 lease)const;
  void releaseSnapshotDirectories(quint64 lease);
  bool snapshotLeaseProtects(const QString &path)const;
  void setWatchingEnabled(bool enabled);
  void setFallbackVisible(bool visible);
  void retireForSnapshot();
  bool whenSynchronized(QObject *lifetime,std::function<void()>);
  bool whenDirectoriesSynchronized(const QStringList &,QObject *lifetime,std::function<void()>);
  QVariantMap synchronizationState()const;
  bool setData(const QModelIndex &,const QVariant &,int role=Qt::EditRole) override;
  bool renamePath(const QString &path,const QString &currentName,const QString &newName);
  void restoreRows(const std::shared_ptr<const LocalFileRows> &,const QByteArray &media={});
  QStringList mimeTypes()const override{return {"text/uri-list"};}
  QMimeData *mimeData(const QModelIndexList &)const override;
  Qt::DropActions supportedDropActions()const override{return Qt::MoveAction|Qt::CopyAction;}
signals:
  void snapshotLeaseAvailable();
  void directoryLoadFailed(const QString &path,const QVariantMap &receipt);
  void directoryReloaded(const QString &path,bool success,int requests,bool reconciled=false);
  void directoryReconciled(const QString &path,quint64 revision,bool success);
  void directoryReloadFailed(const QString &path,const QVariantMap &receipt,int requests);
  void directoryReadStarted(const QString &path);
  void operationFinished(bool success, const QString &message);
  void operationRejected(const QString &message);
  void transferConflict(quint64 id,const QStringList &names);
  void transferBegan(quint64 id);
  void creationBegan(quint64 id);
  void directoryInvalidated(const QString &path);
  void fileRenamed(const QString &directory,const QString &before,const QString &after);
protected:
  bool isRetainedAnchor(const QString &path)const override;
private:
  friend class FolderTabRecoveryTests;
  bool transferToDirectory(const QMimeData *,Qt::DropAction,const QString &,bool clipboard,quint64 *job=nullptr,bool *duplicate=nullptr);
  ReadPolicy m_reads=ReadPolicy::Native;
  bool locationContains(const QString &root,const QString &path)const;
  void requestDirectory(const QString &)override;
  void retireLocation(const QString &key);
  void replayDeferredRetention();
  void prepareLocationClass(const QString &,QObject *,std::function<void(QString)>,FileShellCommands::PathRequestClass,bool supersede=false);
  bool canAdmitLocation(FileShellCommands::PathRequestClass)const;
  void readLocation(const QString &key,const QString &resolved,quint64 generation=0);
  void finishLocation(const QString &key,const QString &resolved,const QVariantMap &receipt,quint64 generation);
  struct LocationWaiter {QPointer<QObject> lifetime;std::function<void(QString)> callback;};
  struct LocationRequest {QString address,resolved;QList<LocationWaiter> waiters;std::shared_ptr<std::atomic_bool> cancel;quint64 generation=0,mutationRevision=0;FileShellCommands::PathRequestClass requestClass=FileShellCommands::PathRequestClass::Foreground;bool mediaPrepared=false,retainOnFailure=false,existingBeforeRead=false;};
  // Successful directory observations establish bounded mount identity evidence.
  QHash<QString,QVariantMap> m_mountEvidence;
  QStringList m_mountEvidenceOrder;
  DirectoryAdmission m_directoryAdmission;
  QHash<QString,LocationRequest> m_locations;
  quint64 m_locationGeneration=0;
  void rejectOperation(const QString &message);
  bool admitJob(quint64 job);
  void queueReload(const QString &path,bool userRequest,bool retainOnFailure=false,bool requireFreshRead=false,bool foreground=false,bool reconciliation=false);
  void pumpReloads();
  void completeReload(QString key,bool success);
  void synchronizeDirectories(quint64 operation,const QStringList &);
  void scheduleTabRetentionTrim();
  bool synchronizationBusy(const QSet<QString> &keys,bool all)const;
  void checkLocation();
  void updateLocationWatchPaths();
  void suspendUnavailableLocation(const QString &path);
  struct Reload {QString path;int requests=0;bool network=false;quint64 generation=0;bool retainOnFailure=false;bool foreground=false;bool reconciliation=false;QVariantMap failure;quint64 mutationRevision=0;};
  QHash<QString,quint64> m_mutationRevisions,m_reconciledRevisions;
  QHash<QString,Reload> m_queuedReloads;
  QHash<QString,Reload> m_activeReloads;
  quint64 m_reloadGeneration=0;
  QStringList m_reloadOrder;
  struct Presentation {QPointer<QObject> lifetime;std::function<void()> callback;QSet<QString> keys;bool all=true;};
  QList<Presentation> m_presentations;
  bool m_reloadPumpQueued=false;
  QSet<quint64> m_jobs;
  QPointer<DirectoryMonitor> m_locationWatcher;
  QPointer<DirectoryFallback> m_fallback;
  bool m_fallbackVisible=false;
  QStringList fallbackPaths()const;
  void updateFallbackMonitoring();
  void handleExternalDirectoryChange(const QString &path);
  void stopFallbackMonitoring();
  QString m_location;
  std::shared_ptr<std::atomic_bool> m_locationProbe;
  bool m_locationProbeDirty=false;
  quint64 m_locationProbeGeneration=0;
  QSet<QString> m_expandedDirectories;
  QSet<QString> m_tabRetainedDirectories;
  bool m_tabRetentionTrimPending=false,m_tabRetentionTrimQueued=false;
  struct SnapshotLease {QString directory;QSet<QString> expanded;QMetaObject::Connection ownerDestroyed;};
  QHash<quint64,SnapshotLease> m_snapshotLeases;
  QHash<quint64,SnapshotLease> m_pendingSnapshotLeases;
  QHash<quint64,int> m_pendingSnapshotRows;
  QSet<QString> m_snapshotLastRetained;
  quint64 m_nextSnapshotLease=0;
  bool m_snapshotLastRetentionValid=false,m_snapshotLastIncludeOtherRoots=false;
  bool m_watchingEnabled=true,m_retiredForSnapshot=false;
};
