#pragma once
#include <QWidget>
#include <QSet>
#include <QPointer>
#include <QHash>
#include <QModelIndex>
#include <memory>
#include <atomic>
#include <functional>
#include "../models/local_file_snapshot.h"
class FileModel;
class FileHierarchy;
class FileStarResults;
class FileShellRegistration;
class LocalFiles;
class QAbstractItemModel;
class FileViewFilter;
class QAbstractItemView;
class QTreeView;
class QVBoxLayout;
class QHBoxLayout;
class QAction;
class PathBar;
class TextInput;
class SelectableLabel;
class SegmentedControl;
class ScaleSlider;
class CheckBox;
class ActionButton;
class NoticeTip;

class FileBrowser final : public QWidget {
  Q_OBJECT
public:
  enum class Mode { Details, Tree, Tiles };
  enum class TabOrigin { View,Bookmarks,Address };
  Q_ENUM(TabOrigin)
  enum class Presentation { Browser, Table };
  enum class CommandRole { Always, HeaderAlternative };
  struct Location { QString directory; QStringList selection; QPoint scroll; QString scrollIdentity; int scrollOffset=0; QSet<QString> expanded; bool expandedKnown=true; };
  struct State {
    Mode mode = Mode::Details;
    QString directory, query;
    QString dateFrom, dateTo;
    int filterType = 0;
    bool regex = false, starredOnly = false;
    int treeZoom = 100, tileZoom = 100, sortColumn = -1;
    Qt::SortOrder sortOrder = Qt::AscendingOrder;
    QStringList selection;
    QSet<QString> expanded;
    QSet<QString> otherExpanded;
    QPoint scroll;
    QString scrollIdentity;
    int scrollOffset = 0;
    QList<Location> history;
    QByteArray treeHeader,detailsHeader,computerTreeHeader,computerDetailsHeader;
    QByteArray tabPresentation;
    QString tabCacheToken;
    bool tabCacheStale=false;
    bool tabRootRemoved=false;
    quint64 runtimeTabId=0; // Process-local identity, never serialized.
    bool retainedRowsPrepared=false;
    int historyIndex = -1;
    LocalFileSnapshot::Rows rows;
    QPointer<LocalFileSnapshot> tabProjection;
    bool tabProjectionFresh=false;
    bool tabProjectionProvisional=false;
    std::shared_ptr<FileStarResults> searchResults;
    void rebasePaths(const QString &before,const QString &after);
    void normalizeExpanded();
    void forgetExpandedUnder(const QString &directory);
    State forDirectory(const QString &)const;
  };
  explicit FileBrowser(FileModel *model = nullptr, QWidget *parent = nullptr,Presentation presentation=Presentation::Browser,
                       const State *initialState=nullptr,bool preferences=false);
  static FileBrowser *fromModel(QAbstractItemModel *records,QWidget *parent=nullptr);
  ~FileBrowser() override;
  void enablePreferences(bool restoreLocation=true);
  void setLocationPersistence(std::function<QVariant(bool *)> read,std::function<bool(const QVariantMap &)> write){m_locationRead=std::move(read);m_locationWrite=std::move(write);}
  // Only independent file windows participate in native reuse. A primary
  // workspace must never become the target of an external folder request.
  void setShellWindowRegistrationEnabled(bool enabled);
  bool shellWindowRegistrationEnabled()const{return m_allowShellReuse;}
  void setHeaderDesignHeight(int height);
  bool settleRestoration();
  QString fileReadFailureMessage(const QString &path,const QVariantMap &receipt={})const;
  void setTabPreparationPending(bool pending,const QString &target={});
  void setRetainedSnapshotPending(bool pending);
  void setTabRootRemoved(bool removed);
  bool adoptRetainedSnapshot(const QString &directory,const LocalFileSnapshot::Rows &rows);
  bool retainedFrameSeen()const{return m_retainedFrameSeen;}
  bool retainedSnapshotPending()const{return m_retainedSnapshotPending;}
  void restoreViewport(const State &state);
  State state() const;
  State retainedState() const;
  // GUI-thread, read-only intent used by tab recovery; it does not enumerate
  // selected rows or consult the filesystem.
  const State &presentationIntent() const{return m_state;}
  State newTabState(const QString &)const;
  State retirementState(qint64 snapshotBudget=-1) const;
  void checkpointPresentation();
  bool hasStartupPreview()const{return m_startupPreview;}
  bool startupPresentationPending()const{return m_startupPreview&&m_presentationInFlight;}
  bool presentationPending()const{return m_presentationInFlight;}
  bool treeRowsAwaitingRestoration()const{return m_treeRestoreMasked;}
  void requestPresentationReceipt();
  void prepareViewportPresentation();
  enum class StateRestore { Committed, Pending, Rejected };
  StateRestore restoreState(const State &state);
  void prepareNewTab(const QString &directory,QObject *lifetime,std::function<void(bool)> complete);
  enum class TabPreparation { Ready, Unavailable, Rejected };
  void prepareTabState(const State &,QObject *lifetime,std::function<void(TabPreparation)> complete);
  // Cached presentation may prepare asynchronously; settleRestoration is the
  // completion barrier before retaining the newly committed view pointer.
  void setMode(Mode mode);
  Mode mode() const { return m_state.mode; }
  QString directory() const { return m_state.directory; }
  bool navigate(const QString &id);
  void openAddress(const QString &address,const QStringList &selection={});
  void back();
  void forward();
  void up();
  bool setFilter(const QString &query, bool regex = false);
  void clearFilters();
  bool setConstraints(int type, const QString &from, const QString &to);
  void setZoom(int percent);
  void setStarredOnly(bool enabled);
  void sort(int column, Qt::SortOrder order);
  QList<int> selectedSourceRows() const;
  QStringList selectedIds() const;
  quint64 viewportIntentGeneration()const{return m_viewportIntentGeneration;}
  QVariant selectedMetadata(int role)const;
  QList<bool> folderFlags(const QStringList &ids) const;
  void selectIds(const QStringList &ids,bool ensureVisible=false);
  bool selectVisibleCommandTargets(const QStringList &ids);
  void revealSelection(const QStringList &ids,bool ensureVisible=true);
  QString adjacentImage(const QString &id,int direction)const;
  void requestAdjacentImage(const QString &id,int direction,QObject *lifetime,std::function<void(bool,QString)> complete)const;
  void clearSelection();
  void renameSelected();
  void bookmarkSelection(const QString &group={});
  void bookmarkCurrentDirectory(const QString &group={});
  void starSelection(bool starred);
  void refresh(bool settle=true);
  void requestRefresh();
  ActionButton *addCommand(QAction *action,bool primary=false,CommandRole role=CommandRole::Always);
   QAbstractItemView *activeView() const { return m_view; }
   QWidget *footer()const{return m_footer;}
  void setTabScreenGeometryTransient(bool active);
  bool tabScreenGeometryTransient()const{return m_tabScreenGeometryTransient;}
  LocalFiles *localFiles() const { return m_local; }
  LocalFileSnapshot *activeTabProjection()const{return m_tabProjectionActive?m_snapshot:nullptr;}
  bool retainedTreeVerificationPending()const;
  void useLiveDirectoryIfReady(LocalFileSnapshot *expected);
  bool revealChangedItems(const QStringList &,std::function<void()> completion={});
  void revealOnPresentedDirectory(const QString &directory,const QStringList &paths);
  using ChangedItemsPresenter=std::function<bool(const QStringList &,std::function<void()>)>;
  void routeTransferResult(quint64 job,ChangedItemsPresenter presenter);
  ChangedItemsPresenter captureChangedItemsPresenter(bool selectResult=false);
signals:
  void toolbarMenuOpened();
  void restorationReady();
  void retainedFrameReady();
  void mediaRestorationFailed();
  void presentationPrepared();
  void tabScreenReady();
  void viewportIntentChanged();
  void tabTreeDisclosureChanged(const QString &path);
  void viewChanged();
  void navigationRequested();
  void directoryChanged(const QString &directory);
  void selectionCountChanged(int count);
  void contextMenuPreparing(QPoint globalPoint);
  void moreRequested(QPoint globalPosition);
  void shareRequested();
  void fileActivated(const QString &id);
  void openInNewWindowRequested(const QString &path,bool folder);
  void openInNewTabRequested(const QString &path,TabOrigin origin=TabOrigin::View);
  void extractNamedRequested(const QStringList &paths);
protected:
  void showEvent(QShowEvent *) override;
  void hideEvent(QHideEvent *) override;
  bool eventFilter(QObject *, QEvent *) override;
  void mousePressEvent(QMouseEvent *) override;
  void mouseReleaseEvent(QMouseEvent *) override;
private:
  friend class FolderTabRecoveryTests;
  void clearRevealFilters();
  QPersistentModelIndex m_middleFolder;
  bool sameLocation(const QString &,const QString &)const;
  bool requestNavigation(const QString &,const QStringList &selection={},int historyPosition=-1);
  void cancelPendingNavigation();
  void commitNavigation(const QString &,const QStringList &,int historyPosition);
  QString m_navigationPending;
  bool m_navigationInFlight=false;
  quint64 m_navigationRequest=0;
  State m_navigationOrigin;
  FileBrowser(FileModel *,QAbstractItemModel *,QWidget *,Presentation,const State *,bool);
  void prepareCachedPresentation(const QString &,const QVariantList &,QObject *,std::function<void()>,const QByteArray &media={});
  void prefetchRetainedArtwork(const State &,const State &filterState);
  bool prepareMediaReceipt(const QString &,const QVariantList &,QObject *,std::function<void(bool,QByteArray)>);
  bool prepareSnapshotMedia(const State &);
  void watchMediaProvider();
  bool tabPreparationMatches(const QString &,const State &)const;
  void createView();
  bool prepareRestorationDirectories();
  bool restorationBranchFailed(const QString &path) const;
  void recordRestorationFailure(const QString &path,const QVariantMap &receipt);
  void publishRefreshSuccess();
  void logTreeRestore(const char *stage) const;
  bool settleTabProjection();
  void scheduleProjectionRootRecovery(QAbstractItemView *view);
  void restoreNavigationPresentation();
  void verifyEnteredDirectory();
  void bindSystemDirectoryCommand();
  void commitPreparedView();
  quint64 m_presentationRevision=0;
  bool m_presentationInFlight=false;
  bool m_decorationInFlight=false;
  bool m_restorationAdmissionPending=false;
  bool m_treeRestoreMasked=false;
  QSet<QString> m_failedRestorationBranches;
  quint64 m_refreshSuccessNavigation=0;
  bool m_refreshSuccessPending=false;
  bool m_reuseNavigationView=false;
  QSize m_cachedPresentationExtent;
  QSize m_cachedPresentationPixels;
  void updateShellRegistration();
  void releaseView();
  bool updateStarProjection();
  QSet<QString> retainedDirectories()const;
  bool recursiveFilterActive() const;
  void updateBookmarkIndicator();
  void rebuildHistoryButtons();
  void showToolbarMenu(QWidget *toolbar,const QPoint &point);
  void savePreferences();
  void ensureHistoryOrigin();
  bool applyFilters(const QString &,bool,int,const QString &,const QString &,bool);
  QPointer<QObject> m_mediaFilterPreparation;
  QPointer<QObject> m_mediaRestorePreparation;
  QByteArray m_mediaRestoreFlags;
  quint64 m_mediaRestoreProviderGeneration=0;
  bool m_mediaRestoreReady=false;
  QMetaObject::Connection m_mediaProviderChanged;
  bool m_mediaFilterReady=false,m_mediaFilterRevalidate=false,m_mediaFilterRetrying=false;
  int m_mediaFilterRetries=0;
  void updateFilterControls();
  static QString filterTypeText(int);
  QAction *m_clearFilterAction=nullptr;
  void enableToolbarHint();
  void enableStarSearchHint();
  bool loadPreferences(State &state,bool restoreLocation=true);
  void restoreViewPreferences();
  void updateNavigation();
  void updateStatus();
  void restoreSelection();
  void restoreScrollPosition();
  void captureScrollPosition(State &)const;
  void captureMutationState();
  void queueRefresh();
  void removeExpandedUnder(const QString &path);
  void beginStructureChange();
  void endStructureChange();
  void commitStructureChange();
  void noteTreeDisclosureIntent(QTreeView *,const QModelIndex &,bool awaitReceipt);
  void completeTreeDisclosureIntent(const QString &);
  void cancelTreeDisclosureIntent(const QString &);
  void visitHistory(int position);
  QModelIndex viewIndex(const QString &id) const;
  QModelIndex identityIndex(const QString &id, int column = 0) const;
  bool validDirectory(const QString &id) const;
  QString parentDirectory(const QString &id) const;
  int nameColumn() const { return m_records?m_records->property("fileNameColumn").toInt():m_local?0:1; }
  FileModel *m_model;
  FileHierarchy *m_hierarchy;
  LocalFiles *m_local = nullptr;
  FileStarResults *m_starResults=nullptr;
  std::shared_ptr<FileStarResults> m_queryLease;
  FileShellRegistration *m_shellRegistration=nullptr;
  bool m_allowShellReuse=false;
  QMetaObject::Connection m_shellBinding;
  QPointer<QAbstractItemModel> m_records;
  std::shared_ptr<std::atomic_bool> m_locationJob;
  quint64 m_locationRequest=0;
  LocalFileSnapshot *m_snapshot = nullptr;
  bool m_tabProjectionActive=false;
  QMetaObject::Connection m_tabProjectionBeforeReset,m_tabProjectionAfterReset,m_tabProjectionDestroyed;
  bool m_tabProjectionPriorRestoring=false,m_tabProjectionResetPending=false,m_projectionRootRecoveryQueued=false;
  QAbstractItemModel *m_projection;
  FileViewFilter *m_filter;
  QAbstractItemView *m_view = nullptr;
  QObject *m_viewSubscriptions=nullptr;
  QVBoxLayout *m_layout;
  QHBoxLayout *m_navigationRow=nullptr;
  QWidget *m_navigationButtons=nullptr;
  NoticeTip *m_toolbarHint=nullptr;
  QWidget *m_historyButtons=nullptr;
  QHBoxLayout *m_addressRow=nullptr;
  PathBar *m_path=nullptr;
  TextInput *m_address=nullptr, *m_search=nullptr;
  SelectableLabel *m_status=nullptr;
  QList<QPointer<QWidget>> m_headerAlternatives;
  SegmentedControl *m_modes=nullptr;
  ScaleSlider *m_zoom=nullptr;
  QWidget *m_footer=nullptr;
  QAction *m_back=nullptr, *m_forward=nullptr, *m_up=nullptr;
  ActionButton *m_bookmarkButton=nullptr;
  State m_state;
  QHash<QString,State> m_tabPreparations;
  QHash<QString,int> m_tabPreparationUsers;
  QSet<QString> m_preparedTabs;
  State m_structureAnchor;
  int m_structureDepth=0;
  bool m_structureAnchorValid=false;
  bool m_structureAnchorAwaitingReceipt=false;
  bool m_structureCommitQueued=false;
  QSet<QString> m_pendingTreeDisclosures;
  bool m_restoring = false;
  bool m_tabScreenDirty = true;
  bool m_tabScreenGeometryTransient = false;
  void bindTabScreenTracking();
  void trackTabScreenEvent(QObject *object,QEvent *event);
  bool m_refreshQueued = false;
  bool m_preferences=false;
  bool m_locationStorageOkay=true;
  std::function<QVariant(bool *)> m_locationRead;
  std::function<bool(const QVariantMap &)> m_locationWrite;
  bool m_pendingRestoration=false;
  bool m_unavailableRestoration=false;
  bool m_preserveUnavailableViewport=false;
  State m_unavailableState;
  bool m_hasUnavailableState=false;
  bool m_tabPreparationPending=false;
  QString m_tabPreparationTarget;
  bool m_startupPreview=false,m_startupVerificationStarted=false,m_retainedPresentation=false,m_retainedFrameSeen=false;
  bool m_retainedSnapshotPending=false;
  bool m_earlyVerificationPending=false;
  std::function<void()> m_earlyVerificationReceipt;
  bool m_presentationBudgetReleaseQueued=false;
  quint64 m_presentationBudgetEpoch=0,m_presentationBudgetReadyEpoch=0;
  QPointer<QWidget> m_presentationBudgetViewport;
  QSet<QString> m_presentationBudgetVisible;
  QSet<QString> m_startupVerificationDirectories;
  void verifyStartupPreview();
  void startupDirectoryVerified(const QString &,bool success);
  bool m_settlingRestoration=false;
  bool m_userViewportIntent=false;
  quint64 m_viewportIntentGeneration=0;
  QHash<quint64,ChangedItemsPresenter> m_transferPresenters;
  QPointer<QObject> m_pendingResultAttention;
  QPointer<QObject> m_pendingPresentedReveal;
  void noteViewportIntent();
  bool revealChangedItemsForIntent(const QStringList &,std::function<void()>,quint64 intent,quint64 navigation,bool selectResult=false);
  bool m_ensureSelectionVisible=false;
  QPointer<QWidget> m_filterMenu;
  QPointer<QWidget> m_bookmarksMenu;
  class WrapLayout *m_fieldRow=nullptr;
  int m_headerDesignHeight=34;
};
