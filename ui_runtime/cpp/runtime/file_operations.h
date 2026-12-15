#pragma once
#include <QByteArray>
#include <QObject>
#include <QThreadPool>
#include <QSet>
#include <QHash>
#include <QPointer>
#include <QPair>
#include <QList>
#include <QVariantMap>
#include <QMutex>
#include <memory>
#include <functional>
#include "file_archive.h"
#include "file_creation.h"
struct FileOperationTransaction;

// Application-owned jobs outlive page trees. No filesystem mutation runs on the GUI thread.
class FileOperations final : public QObject {
  Q_OBJECT
public:
  static FileOperations *instance();
  static bool recycleBinEnabled();
  static QString clipboardPaths(const QStringList &paths);
  void notifyChangedDirectories(const QStringList &,quint64 operation=0);
  void setFeedbackOwner(quint64 operation,QObject *owner);
  void releaseFeedbackOwner(QObject *owner);
  bool hasFeedbackOwner(quint64 operation)const;
  QPair<int,quint64> renameMediaReceipt(const QString &before,const QString &after)const;
  ~FileOperations() override;
  quint64 transfer(const QStringList &sources, const QString &directory, bool copy,std::shared_ptr<void> sourceLease={},QObject *requester=nullptr);
  struct ClipboardTransfer {quint64 id=0;bool duplicate=false;};
  ClipboardTransfer transferClipboard(const QStringList &sources,const QString &directory,bool copy,QObject *requester=nullptr);
  quint64 rename(const QString &path,const QString &name,QObject *requester=nullptr);
  void resolveTransferConflict(quint64 id,bool replace);
  void cancelTransfer(quint64 id);
  // One-shot retry after an acknowledged native sharing failure. Validation
  // runs off the UI thread and rejects replacement or a changed directory.
  bool retryNativeFailure(quint64 id);
  void discardNativeFailure(quint64 id);
  quint64 trash(const QStringList &sources,QObject *requester=nullptr,bool confirmed=false);
  quint64 removePermanently(const QStringList &sources,QObject *requester=nullptr,bool confirmed=false);
  quint64 undo();
  quint64 redo();
  bool canUndo()const;
  bool canRedo()const;
  bool clearHistory();
  int undoCount()const{return m_undo.size();}
  int redoCount()const{return m_redo.size();}
  int historyCleanupCount()const{return m_historyCleanup.load();}
  quint64 archive(const FileArchive::Request &request,bool reportProgress=false);
  void cancelArchive(quint64 id);
  bool setArchivePaused(quint64 id,bool paused);
  QVector<FileCreation::Type> creationTypes()const{return m_creationTypes;}
  void refreshCreationTypes();
  quint64 create(const FileCreation::Type &,const QString &directory,const QString &name,QObject *requester=nullptr);
  int pendingCount() const { return m_pending.size(); }
signals:
  void historyChanged();
  void directoryContentsChanged(quint64 operation,const QStringList &directories);
  void sourceRootsChanged(quint64 operation,const QStringList &roots,bool incomplete);
  void finished(quint64 id, bool success, const QString &message);
  void transferHandedOff(quint64 id);
  void transferOutputsReady(QObject *requester, const QStringList &paths,quint64 job);
  void archiveProgress(quint64 id,int percent);
  void archiveProgressDetails(quint64 id,const ArchiveProcess::Progress &details);
  void archiveFinished(quint64 id,const FileArchive::Result &result);
  void transferConflict(quint64 id,const QStringList &names);
  void transferCancelled(quint64 id);
  void transferProgress(quint64 id,qint64 completed,qint64 total,const QString &name);
  void renamed(const QString &before,const QString &after);
  void nativeFailure(quint64 id,QObject *requester,const QVariantMap &receipt);
  void nativeFailureRetryStarted(quint64 id,QObject *requester);
  void nativeFailureRetryRejected(quint64 id,QObject *requester,const QString &message);
private:
  friend class FileSynchronizationTests;
  friend class FileOperationHistoryTests;
  friend class WorkspaceMemoryTests;
  explicit FileOperations(QObject *parent);
  enum class Kind { Copy, Move, Trash, Permanent };
  quint64 startNative(const QStringList &,const QString &,Kind,std::shared_ptr<void>,QObject *,bool confirmedDeletion=false);
  static QString perform(const QStringList &,const QString &,Kind,FileOperationTransaction *history=nullptr,const QString &targetName={});
  std::shared_ptr<FileOperationTransaction> makeHistory();
  QMutex m_historyRegistryMutex;
  QList<std::weak_ptr<FileOperationTransaction>> m_historyRegistry;
  void recordHistory(const std::shared_ptr<FileOperationTransaction> &entry);
  void retireHistory(const QList<std::shared_ptr<FileOperationTransaction>> &entries);
  quint64 replayHistory(bool backwards);
  QList<std::shared_ptr<FileOperationTransaction>> m_undo,m_redo;
  bool m_historyBusy=false;
  std::atomic_int m_historyCleanup{0};
  struct Transfer {QStringList sources;QString directory;Kind kind;std::shared_ptr<void> lease;QPointer<QObject> requester;bool tracksRequester=false,awaiting=false;std::shared_ptr<std::atomic_bool> cancelled;quintptr nativeOwner=0;bool interactive=true,recordUndo=true,confirmedDeletion=false;};
  struct NativeFailureState;
  QHash<quint64,std::shared_ptr<NativeFailureState>> m_nativeFailures;
  void runRename(quint64 id,const QString &path,const QString &name,QPointer<QObject> requester);
  QHash<quint64,Transfer> m_transfers;
  QHash<quint64,QByteArray> m_clipboardTransfers;
  quint64 m_clipboardGeneration=1;
  static QByteArray clipboardRevision(quint32 nativeSequence,quint64 notifiedGeneration);
  ClipboardTransfer transferClipboardWithRevision(const QStringList &,const QString &,bool,QObject *,const QByteArray &);
  void runTransfer(quint64 id);
  void beginShutdown();
  void reportFinished(quint64 id,bool success,const QString &message);
  void runMutation(QStringList paths,std::function<void()> operation,QStringList inputs={},
                   std::function<void(std::function<void()>)> prepare={});
  void pumpMutations();
  struct Mutation {QStringList writes,reads;std::function<void()> operation;bool network=false;std::function<void(std::function<void()>)> prepare;};
  struct ActiveMutation {QStringList writes,reads;bool network=false,started=false,ready=false;std::function<void()> start;};
  QList<Mutation> m_mutations;
  QHash<quint64,ActiveMutation> m_activeMutations;
  quint64 m_mutationSequence=0;
  quint64 submit(const QStringList &, const QString &,Kind,std::shared_ptr<void> sourceLease={});
  QThreadPool m_pool;
  QSet<quint64> m_pending;
  QHash<quint64,QPointer<QObject>> m_feedbackOwners;
  struct RenameMediaPublication {QString before,after;int flags=-1;quint64 generation=0;};
  RenameMediaPublication m_renameMediaPublication;
  QHash<quint64,std::shared_ptr<std::atomic_bool>> m_archiveCancelled;
  QHash<quint64,std::shared_ptr<std::atomic_bool>> m_archivePauses;
  quint64 m_next = 0;
  QVector<FileCreation::Type> m_creationTypes=FileCreation::defaults();
  bool m_discoveringCreationTypes=false;
  std::shared_ptr<std::atomic_bool> m_creationCancelled;
  bool m_shuttingDown=false;
};
