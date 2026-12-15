#pragma once
#include <QObject>
#include <QPointer>
#include <QSet>
#include <functional>
#include <memory>
#include "../controls/file_browser.h"
#include "runtime/folder_tab_cache.h"
class FramelessWindow;
class TitleTabBar;
class Surface;
class QAction;
class QMenu;
class LocalFileSnapshotCapture;
class LiveSnapshotCapture;
class LocalFiles;
class TabManifestStore;
struct FolderTabRecoveryBackup;
struct FolderTabRecoveryImport;
struct LocalFileRows;

class WindowFolderTabs final:public QObject {
    Q_OBJECT
public:
    explicit WindowFolderTabs(FramelessWindow *,std::function<FileBrowser *()> activateBrowser,bool preserveCaption=false);
    ~WindowFolderTabs()override;
    static WindowFolderTabs *forBrowser(FileBrowser *);
    void bind(FileBrowser *);
    void unbind();
    void retireBrowserPage();
    FileBrowser::State browserPageState()const;
    void prepareExit(std::function<void()> complete);
    void cancelExitPreparation();
    bool enablePersistence();
    bool open(const QString &directory,const QStringList &selection={});
    void activate(int);
    void close(int);
    void move(int from,int to);
    using DetachHandler=std::function<void(const FileBrowser::State &,std::function<void(bool)>)>;
    void setDetachHandler(DetachHandler handler){m_detachHandler=std::move(handler);}
    void detach(int index);
    bool adoptTransferredRows(const FileBrowser::State &state);
    void setMergeTarget(WindowFolderTabs *target);
    bool mergeToMain(int index=-1);
    void setRevealHandler(std::function<void()> handler){m_revealWindow=std::move(handler);}
    int count()const{return m_states.size();}
    int currentIndex()const{return m_current;}
    FileBrowser::State stateAt(int index)const{return index>=0&&index<m_states.size()?m_states[index]:FileBrowser::State{};}
    qint64 decodedSnapshotBytes()const{return m_decodedSnapshotBytes;}
    TitleTabBar *bar()const;
signals:
    void changed();
protected:
    bool eventFilter(QObject *,QEvent *)override;
private:
    friend class FolderTabRecoveryTests;
    using SnapshotWriter=std::function<void(const QString &,QObject *,FolderTabCache::ChunkSource,std::function<void(bool)>,FolderTabCache::WriteObserver)>;
    SnapshotWriter m_snapshotWriter;
    using SnapshotReader=std::function<void(const QString &,QObject *,FolderTabCache::ChunkSink,std::function<void(bool)>,std::function<void()>)>;
    SnapshotReader m_exitSnapshotReader;
    QHash<QString,quint64> m_exitSnapshotChecks;
    void synchronizeConnection();
    QMenu *showTabMenu(int index,QPoint globalPosition);
    void closeOthers(int index);
    bool deferCloseDuringModelChange(int index,bool others);
    void activateRetained(int index,bool captureCurrent,bool focusFromPointer=false);
    quint64 cancelActivation();
    void capture(bool retainQuery=true,quint64 protectedRecoveryId=0);
    void rebaseTabPaths(const QString &oldPath,const QString &newPath);
    bool startSnapshotCapture(const FileBrowser::State &state,LocalFiles *source,const char **reason=nullptr,bool allowRetry=true);
    bool queueSnapshotCapture(const FileBrowser::State &state,LocalFiles *source);
    void drainSnapshotCaptures(LocalFiles *source);
    void discardQueuedCapture(quint64 tabId);
    void deferSnapshotCapture(quint64 tabId,LocalFiles *source);
    void watchPendingCaptureModel(LocalFiles *source);
    void adoptUnboundOverflow(LocalFiles *source);
    void ensureTabIds();
    void queueActivePresentation();
    void releaseRetiredSnapshotModel();
    void finishExitPreparation();
    void abortExitPreparation(bool conflict=false);
    void saveConflictRecovery();
    void continueConflictRecovery(const std::shared_ptr<FolderTabRecoveryBackup> &backup);
    void startRecoveryImport();
    void nextRecoveryImport();
    void finishRecoveryImport();
    void reportRecoveryImportFailure(bool capacity=false);
    void verifyRecoveryImport(const std::shared_ptr<FolderTabRecoveryImport> &recovery);
    void commitRecoveryImport(const std::shared_ptr<FolderTabRecoveryImport> &recovery);
    void bindLocationPersistence();
    void retireToken(const QString &token);
    void preloadSnapshot(const QString &token,const QString &directory,quint64 revision);
    void retainTabRows(const QString &token,LocalFileSnapshot::Rows rows,qint64 rawBytes,quint64 revision);
    bool retainLiveTabRows(quint64 tabId,LocalFileSnapshot::Rows rows,qint64 rawBytes,
                           const QString &renamedFrom={},const QString &renamedTo={});
    void requestLiveTabRefresh(quint64 tabId,LocalFiles *source);
    void fallbackToLiveTab(quint64 tabId,LocalFiles *source);
    void drainLiveTabRefreshes();
    void revealPendingTransfer();
    quint64 m_pendingTransferTab=0;
    QStringList m_pendingTransferPaths;
    void refreshLiveTabRetention(LocalFiles *source);
    void preloadInactiveSnapshots();
    void deliverLateSnapshot();
    void cancelLateSnapshot();
    void startLegacyRecovery(quint64 activeTabId=0);
    void cancelLegacyRecovery(bool retry=false);
    void resumeLegacyRecovery();
    void invalidateLegacyRecoveryForId(quint64 tabId);
    void invalidateSnapshot(const QString &token);
    void releaseSnapshotMetadata(const QString &token);
    void retireTabCapture(quint64 tabId);
    void retireCommittedTokens();
    void manifestCommitted(const QVariantMap &manifest,bool success);
    FileBrowser::State preparedState(int index)const;
    void present();
    bool persist();
    QVariantMap encoded()const;
    QPointer<FramelessWindow> m_window;
    QPointer<FileBrowser> m_browser;
    QPointer<Surface> m_surface;
    QMetaObject::Connection m_locationConnection;
    QMetaObject::Connection m_navigationConnection;
    QMetaObject::Connection m_screenConnection;
    QMetaObject::Connection m_lateIntentConnection,m_lateSelectionConnection;
    QMetaObject::Connection m_treeDisclosureConnection;
    QMetaObject::Connection m_sidebarTransitionConnection;
    QMetaObject::Connection m_contentConnection;
    QMetaObject::Connection m_directoryReceiptConnection;
    QMetaObject::Connection m_renameConnection;
    QMetaObject::Connection m_activationReady;
    QPointer<QObject> m_activationContext;
    struct LateSnapshotDelivery {quint64 tabId=0,generation=0,contentRevision=0,snapshotRevision=0,viewportGeneration=0;QString token;QByteArray key;QStringList selection;bool published=false;};
    LateSnapshotDelivery m_lateSnapshot;
    QPointer<QObject> m_lateSnapshotContext;
    QHash<QString,QPointer<LocalFileSnapshotCapture>> m_snapshotCaptures;
    QHash<quint64,QPointer<LocalFileSnapshot>> m_tabProjections;
    QHash<quint64,QString> m_tabProjectionTokens;
    QHash<LocalFileSnapshot *,QString> m_deferredProjectionRetirement;
    QHash<quint64,QPointer<LiveSnapshotCapture>> m_liveProjectionCaptures;
    QPointer<QObject> m_legacyRecovery;
    QPointer<LocalFiles> m_legacyRecoverySource;
    QString m_legacyRecoveryPath;
    bool m_legacyRecoveryRequestActive=false;
    bool m_legacyRecoveryStartQueued=false;
    quint64 m_legacyRecoveryId=0;
    quint64 m_legacyRecoveryResumeId=0,m_legacyRecoveryResumeGeneration=0;
    QSet<quint64> m_legacyRecoveryAttempted;
    QHash<quint64,quint64> m_liveProjectionCaptureRevisions;
    QHash<quint64,QPointer<LocalFiles>> m_liveProjectionPending;
    bool m_liveProjectionWakeRegistered=false;
    QSet<LocalFiles *> m_liveProjectionLeaseWakeSources;
    QHash<LocalFiles *,QMetaObject::Connection> m_liveProjectionLeaseDestroyConnections;
    QSet<LocalFiles *> m_liveProjectionStructureWakeSources;
    QHash<LocalFiles *,QMetaObject::Connection> m_liveProjectionStructureDestroyConnections;
    QHash<quint64,QString> m_captureById;
    QHash<quint64,quint64> m_captureRevisions;
    QHash<quint64,quint64> m_contentRevisions;
    QSet<quint64> m_failedTabCaptures;
    QSet<quint64> m_retryingTabCaptures;
    struct PendingCapture {FileBrowser::State state;QPointer<LocalFiles> source;quint64 lease=0;};
    QHash<quint64,PendingCapture> m_pendingCaptures;
    QList<quint64> m_pendingCaptureOrder;
    QHash<quint64,QPointer<LocalFiles>> m_overflowCaptures;
    QHash<quint64,quint64> m_overflowPins;
    QHash<quint64,QString> m_overflowReads;
    QSet<quint64> m_overflowVerified;
    QHash<quint64,quint64> m_overflowReadGenerations;
    QHash<quint64,QMetaObject::Connection> m_overflowReadConnections;
    QHash<quint64,QByteArray> m_overflowKeys;
    quint64 m_nextOverflowReadGeneration=0;
    QSet<quint64> m_unsavedSnapshotCaptures;
    QList<quint64> m_overflowCaptureOrder;
    int m_liveCaptures=0;
    QSet<LocalFiles *> m_pendingMonitoredModels;
    QSet<LocalFiles *> m_pendingRecheckQueued;
    struct DecodedSnapshot {std::shared_ptr<const LocalFileRows> rows;quint64 revision=0;qint64 bytes=0;};
    QHash<QString,DecodedSnapshot> m_decodedSnapshots;
    QHash<QString,QVariantMap> m_committedSnapshotStates;
    QHash<QString,quint64> m_snapshotRevisions,m_snapshotPreloads,m_snapshotUnavailable,m_snapshotAttempted;
    quint64 m_nextSnapshotRevision=0;
    QList<quint64> m_liveTabRetentionOrder;
    QStringList m_snapshotLru;
    qint64 m_decodedSnapshotBytes=0;
    QList<QPointer<LocalFiles>> m_retiredSnapshotModels;
    QSet<QString> m_failedSnapshotTokens;
    QSet<QString> m_snapshotChecks;
    QList<std::function<void()>> m_exitWaiters;
    QStringList m_recoveryQueue;
    std::function<FileBrowser *()> m_activateBrowser;
    std::function<void()> m_revealWindow;
    DetachHandler m_detachHandler;
    quint64 m_detachGeneration=0;
    quint64 m_activationGeneration=0,m_activationTargetId=0;
    quint64 m_exitGeneration=0;
    QVector<FileBrowser::State> m_states;
    QPointer<TitleTabBar> m_bar;
    QPointer<TabManifestStore> m_manifest;
    QSet<QString> m_retiredTokens;
    QSet<QString> m_committedTokens;
    QPointer<WindowFolderTabs> m_mergeTarget;
    QPointer<QAction> m_mergeAction;
    QAction *m_captionAction=nullptr;
    int m_current=-1,m_viewIndex=-1;
    int m_deferredActivation=-1;
    quint64 m_deferredDetachGeneration=0;
    quint64 m_structuralTargetId=0;
    bool m_deferredCapture=false,m_deferredPointerFocus=false;
    bool m_structuralActivationQueued=false,m_structuralCapture=false,m_structuralPointerFocus=false;
    bool m_persistent=false,m_storageOkay=true,m_switching=false,m_restoreOnBind=false,m_preserveCaption=false;
    bool m_exitPreparing=false,m_exitPrepared=false,m_manifestFlushing=false,m_mergePending=false,m_recoveryImportActive=false,m_recoveryScanStarted=false;
    bool m_screenQueued=false,m_screenAgain=false;
};
