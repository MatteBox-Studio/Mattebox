#include "file_browser.h"
#include "../../runtime/file_locations.h"
#include "../../runtime/file_types.h"
#include "../../runtime/mime_classification_service.h"
#include "../../runtime/first_screen_profile.h"
#include "../models/local_files.h"
#include "../models/file_presentation_candidates.h"
#include "../models/system_file_icons.h"
#include "../delegates/file_delegate.h"
#include <QApplication>
#include <QShowEvent>
#include <QHideEvent>
#include <QDir>
#include <QPointer>
#include "file_tree.h"
#include "file_table.h"
#include "file_drag_source.h"
#include "text_input.h"
#include "path_bar.h"
#include "app_toast.h"
#include "runtime/file_shell_commands.h"
#include "../models/file_hierarchy.h"
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <utility>
#include <algorithm>
#include <QAbstractItemView>
#include <QListView>
#include <QDebug>
#include <QFileInfo>
#include <QScrollBar>
#include <QtMath>
#include "../models/file_star_results.h"
#include "../theme/theme.h"

void FileBrowser::showEvent(QShowEvent *event){QWidget::showEvent(event);if(m_local)m_local->setFallbackVisible(!m_navigationInFlight&&!m_tabPreparationPending&&sameLocation(m_local->watchedDirectory(),m_state.directory));}
void FileBrowser::hideEvent(QHideEvent *event){m_refreshSuccessPending=false;if(m_local)m_local->setFallbackVisible(false);QWidget::hideEvent(event);}
void FileBrowser::setTabPreparationPending(bool pending,const QString &target){
  if(!pending&&m_mediaRestorePreparation)delete m_mediaRestorePreparation.data();
  m_tabPreparationPending=pending;m_tabPreparationTarget=pending?target:QString();
  if(!pending&&m_local)m_local->setFallbackVisible(isVisible()&&!m_navigationInFlight&&sameLocation(m_local->watchedDirectory(),m_state.directory));
}

QModelIndex FileBrowser::viewIndex(const QString &id) const {
  if(!m_view)return {};
  const auto source=m_starResults?m_starResults->mapFromSource(identityIndex(id,nameColumn())):identityIndex(id,nameColumn());
  if(auto *table=qobject_cast<FileTable *>(m_view)){
    auto *proxy=static_cast<QSortFilterProxyModel *>(table->model());
    const auto index=m_model?m_model->index(m_model->rowForId(id),FileModel::Name):source;
    return index.isValid()&&index.model()!=proxy->sourceModel()?QModelIndex():proxy->mapFromSource(index);
  }
  if(source.isValid()&&source.model()!=m_filter->sourceModel())return {};
  return m_filter->mapFromSource(source);
}

bool FileBrowser::selectVisibleCommandTargets(const QStringList &ids){
  if(!m_view||m_navigationInFlight||m_presentationInFlight||m_treeRestoreMasked)return false;
  const auto root=m_view->rootIndex();
  for(const auto &id:ids){
    auto index=viewIndex(id);
    if(!index.isValid()||index==root)return false;
    while(index.isValid()&&index!=root)index=index.parent();
    if(index!=root)return false;
  }
  // Context commands must resolve against the committed view without navigating.
  m_state.selection=ids;
  restoreSelection();
  const auto selected=selectedIds();
  updateStatus();
  emit selectionCountChanged(selected.size());
  return QSet<QString>(selected.cbegin(),selected.cend())==QSet<QString>(ids.cbegin(),ids.cend());
}

void FileBrowser::bindTabScreenTracking(){
  m_tabScreenDirty=true;const auto dirty=[this]{m_tabScreenDirty=true;};
  connect(m_view->verticalScrollBar(),&QScrollBar::valueChanged,m_viewSubscriptions,dirty);
  connect(m_view->horizontalScrollBar(),&QScrollBar::valueChanged,m_viewSubscriptions,dirty);
  connect(m_view->model(),&QAbstractItemModel::rowsInserted,m_viewSubscriptions,dirty);
  connect(m_view->model(),&QAbstractItemModel::rowsRemoved,m_viewSubscriptions,dirty);
  connect(m_view->model(),&QAbstractItemModel::modelReset,m_viewSubscriptions,dirty);
  connect(m_view->model(),&QAbstractItemModel::layoutChanged,m_viewSubscriptions,dirty);
  connect(m_view->model(),&QAbstractItemModel::dataChanged,m_viewSubscriptions,[dirty](const QModelIndex &,const QModelIndex &,const QList<int> &roles){
    if(roles.isEmpty()||roles.contains(Qt::DisplayRole)||roles.contains(Qt::EditRole)||roles.contains(FileModel::BytesRole)||
       roles.contains(FileModel::ModifiedTimeRole)||roles.contains(FileModel::FolderRole)||roles.contains(FileModel::IdentityRole)||
       roles.contains(FileModel::EntryVisibleRole)||roles.contains(FileModel::VolumeTotalRole)||roles.contains(FileModel::VolumeAvailableRole))dirty();
  });
  if(auto *tree=qobject_cast<QTreeView *>(m_view)){connect(tree,&QTreeView::expanded,m_viewSubscriptions,dirty);connect(tree,&QTreeView::collapsed,m_viewSubscriptions,dirty);}
}
void FileBrowser::setTabScreenGeometryTransient(bool active){
  if(m_tabScreenGeometryTransient==active)return;m_tabScreenGeometryTransient=active;m_tabScreenDirty=true;
  if(!active&&m_view&&m_view->viewport())m_view->viewport()->update();
}
void FileBrowser::requestPresentationReceipt(){
  m_tabScreenDirty=true;if(m_view&&m_view->viewport())m_view->viewport()->update();
}
void FileBrowser::trackTabScreenEvent(QObject *object,QEvent *event){
  if(!m_view||object!=m_view->viewport())return;
  if(event->type()==QEvent::Resize)m_tabScreenDirty=true;
  if(event->type()==QEvent::Paint&&m_tabScreenDirty&&m_local&&!m_state.directory.isEmpty()&&m_view->model()&&!m_view->property("fileRootMismatchReported").toBool()){
    const auto root=m_view->rootIndex();const auto actual=root.data(FileModel::IdentityRole).toString();const auto count=m_view->model()->rowCount(root);
    if(count>0&&(!root.isValid()||!sameLocation(actual,m_state.directory))){
      m_view->setProperty("fileRootMismatchReported",true);
      qWarning().noquote()<<"browser-root-mismatch target="<<m_state.directory<<"actual="<<actual<<"rows="<<count
        <<"first="<<m_view->model()->index(0,0,root).data(FileModel::IdentityRole).toString()
        <<"snapshot="<<bool(m_snapshot)<<"retained="<<m_retainedPresentation<<"pending="<<m_pendingRestoration
        <<"navigation="<<m_navigationInFlight<<"presentation="<<m_presentationInFlight<<"loaded="<<m_local->isDirectoryLoaded(m_state.directory)
        <<"watched="<<m_local->watchedDirectory()<<"cached="<<!m_state.tabCacheToken.isEmpty()<<"stale="<<m_state.tabCacheStale
        <<"model="<<m_view->model()->metaObject()->className();
    }
  }
  if(event->type()==QEvent::Paint&&m_tabScreenDirty&&!m_tabScreenGeometryTransient&&!m_restoring&&!m_pendingRestoration&&!m_navigationInFlight&&!m_presentationInFlight){m_tabScreenDirty=false;FRAME_SCREEN_MARK(Ready);emit tabScreenReady();}
}

FileBrowser::State FileBrowser::state() const {
  auto result = m_state;
  result.searchResults=m_queryLease;
  if(!m_pendingRestoration&&!m_navigationInFlight&&!(m_local&&m_local->hasDirectoryLoadError(m_state.directory)&&!m_local->isDirectoryLoaded(m_state.directory)))result.selection=selectedIds();
  if (m_view&&!m_preserveUnavailableViewport&&(!m_local||!m_local->hasDirectoryLoadError(m_state.directory)||m_local->isDirectoryLoaded(m_state.directory))&&(!m_retainedPresentation||m_retainedFrameSeen)&&!m_presentationInFlight&&!m_pendingRestoration&&!m_navigationInFlight&&isVisible()&&!window()->isMinimized()) {
    captureScrollPosition(result);
  }
  if (auto *table = qobject_cast<FileTable *>(m_view)) {
    (m_local&&result.directory.isEmpty()?result.computerDetailsHeader:result.detailsHeader)=FileTable::saveColumns(table->horizontalHeader());
    auto *proxy = static_cast<QSortFilterProxyModel *>(table->model()); result.sortColumn = proxy->sortColumn(); result.sortOrder = proxy->sortOrder();
  }
  if(auto *tree=qobject_cast<FileTree *>(m_view))(m_local&&result.directory.isEmpty()?result.computerTreeHeader:result.treeHeader)=FileTable::saveColumns(tree->header());
  return result;
}
void FileBrowser::captureScrollPosition(State &result)const{
  if(!m_view||!m_view->viewport()||m_view->viewport()->width()<=0||m_view->viewport()->height()<=0||!m_view->isVisible())return;
  result.scroll={m_view->horizontalScrollBar()->value(),m_view->verticalScrollBar()->value()};
  result.scrollIdentity.clear();result.scrollOffset=0;const int x=qMax(0,m_view->viewport()->width()/2);
  for(int y=0;y<qMin(m_view->viewport()->height(),Theme::dp(128));y+=qMax(1,Theme::dp(4))){
    // An anchor belongs to the layout cell, including the gap around artwork.
    // Pointer hit testing deliberately excludes that gap in tiled views.
    const auto *list=qobject_cast<const QListView *>(m_view);
    const auto index=list?list->QListView::indexAt(QPoint(x,y)):m_view->indexAt(QPoint(x,y));if(!index.isValid())continue;
    result.scrollIdentity=index.data(FileModel::IdentityRole).toString();result.scrollOffset=m_view->visualRect(index).top();break;
  }
}
void FileBrowser::State::normalizeExpanded(){
  const auto inside=[](const QString &root,const QString &path){if(root.isEmpty())return true;const auto scope=LocalFiles::pathIdentity(root),item=LocalFiles::pathIdentity(path);return item==scope||item.startsWith(scope.endsWith('/')?scope:scope+'/');};
  for(auto &entry:history)for(auto it=entry.expanded.begin();it!=entry.expanded.end();)if(!inside(entry.directory,*it))it=entry.expanded.erase(it);else ++it;
  expanded.unite(otherExpanded);otherExpanded.clear();
  if(directory.isEmpty())for(const auto &path:std::as_const(expanded)){int best=-1,length=0;for(int i=0;i<history.size();++i)if(!history[i].expandedKnown&&!history[i].directory.isEmpty()&&inside(history[i].directory,path)&&history[i].directory.size()>length){best=i;length=history[i].directory.size();}if(best>=0)history[best].expanded.insert(path);}
  for(auto it=expanded.begin();it!=expanded.end();){if(inside(directory,*it)){++it;continue;}int best=-1,length=-1;for(int i=0;i<history.size();++i)if(!history[i].expandedKnown&&inside(history[i].directory,*it)&&history[i].directory.size()>length){best=i;length=history[i].directory.size();}if(best>=0)history[best].expanded.insert(*it);else otherExpanded.insert(*it);it=expanded.erase(it);}
  for(auto &entry:history)entry.expandedKnown=true;
}
void FileBrowser::State::forgetExpandedUnder(const QString &directory){
  const auto root=LocalFiles::pathIdentity(directory);const auto remove=[&](QSet<QString> &paths){for(auto it=paths.begin();it!=paths.end();){const auto identity=LocalFiles::pathIdentity(*it);if(root.isEmpty()||identity==root||identity.startsWith(root.endsWith('/')?root:root+'/'))it=paths.erase(it);else ++it;}};
  remove(expanded);remove(otherExpanded);for(auto &entry:history)remove(entry.expanded);
}
FileBrowser::State FileBrowser::State::forDirectory(const QString &directory)const{
  auto prepared=*this;prepared.directory=directory;prepared.rows.reset();prepared.tabProjection.clear();prepared.tabProjectionFresh=false;prepared.tabProjectionProvisional=false;prepared.retainedRowsPrepared=false;prepared.searchResults.reset();prepared.tabPresentation.clear();prepared.tabCacheToken.clear();prepared.tabCacheStale=false;prepared.tabRootRemoved=false;prepared.runtimeTabId=0;prepared.expanded.clear();prepared.otherExpanded.clear();prepared.selection.clear();
  prepared.scroll={};prepared.scrollIdentity.clear();prepared.scrollOffset=0;prepared.query.clear();prepared.regex=false;prepared.filterType=0;
  prepared.dateFrom.clear();prepared.dateTo.clear();prepared.starredOnly=false;prepared.history={{directory,{},{}}};prepared.historyIndex=0;
  return prepared;
}
FileBrowser::State FileBrowser::newTabState(const QString &directory)const{return state().forDirectory(directory);}

void FileBrowser::setRetainedSnapshotPending(bool pending){
  if(m_retainedSnapshotPending==pending)return;m_retainedSnapshotPending=pending;
  if(!pending){if(m_presentationInFlight)connect(this,&FileBrowser::presentationPrepared,this,&FileBrowser::verifyStartupPreview,Qt::SingleShotConnection);verifyStartupPreview();}
}
bool FileBrowser::retainedTreeVerificationPending()const{
  if(m_state.mode!=Mode::Tree||!m_retainedPresentation)return false;
  if(m_startupVerificationDirectories.contains(LocalFiles::pathIdentity(m_state.directory)))return true;
  for(const auto &path:m_state.expanded)
    if(m_startupVerificationDirectories.contains(LocalFiles::pathIdentity(path)))return true;
  return false;
}
bool FileBrowser::adoptRetainedSnapshot(const QString &directory,const LocalFileSnapshot::Rows &rows){
  if(!m_retainedSnapshotPending||m_startupVerificationStarted||!m_retainedFrameSeen||!m_local||!rows||!sameLocation(directory,m_state.directory))return false;
  const QPointer<FileBrowser> owner(this);m_local->restoreRows(rows);if(!owner)return false;
  setRetainedSnapshotPending(false);return true;
}

bool FileBrowser::tabPreparationMatches(const QString &directory,const State &state)const{
  const auto key=LocalFiles::pathIdentity(directory);const auto found=m_tabPreparations.constFind(key);if(found==m_tabPreparations.cend())return false;
  const auto &prepared=found.value();return prepared.mode==state.mode&&prepared.sortColumn==state.sortColumn&&prepared.sortOrder==state.sortOrder&&
    prepared.tileZoom==state.tileZoom&&prepared.treeZoom==state.treeZoom&&prepared.query==state.query&&prepared.filterType==state.filterType&&
    prepared.dateFrom==state.dateFrom&&prepared.dateTo==state.dateTo&&prepared.starredOnly==state.starredOnly;
}

void FileBrowser::prepareNewTab(const QString &directory,QObject *lifetime,std::function<void(bool)> complete){
  if(!m_local||!lifetime){complete(false);return;}
  const QPointer<FileBrowser> browser=this;const QPointer<QObject> owner=lifetime;
  auto finish=[browser,owner,directory,complete=std::move(complete)](const QString &accepted)mutable{
    if(!browser||!owner)return;
    if((accepted.isEmpty()&&!directory.isEmpty())||!browser->m_local->isDirectoryLoaded(accepted)){complete(false);return;}
    browser->prepareTabState(browser->newTabState(accepted),owner,[complete=std::move(complete)](TabPreparation result){complete(result==TabPreparation::Ready);});
  };
  if(m_local->isDirectoryLoaded(directory))finish(directory);else m_local->prepareLocation(directory,lifetime,finish,false);
}
void FileBrowser::setTabRootRemoved(bool removed){m_state.tabRootRemoved=removed;m_filter->setSuppressedChildrenRoot(removed?m_state.directory:QString());if(auto *table=qobject_cast<FileTable *>(m_view))table->setSuppressedChildrenRoot(removed?m_state.directory:QString());}
QVariant FileBrowser::selectedMetadata(int role)const{
  if(!m_view||!m_view->selectionModel())return {};const auto rows=m_view->selectionModel()->selectedRows(nameColumn());return rows.isEmpty()?QVariant():rows.first().data(role);
}
void FileBrowser::scheduleProjectionRootRecovery(QAbstractItemView *view){
  if(!view||view!=m_view||!m_tabProjectionActive||!m_local||m_starResults||m_navigationInFlight||m_state.directory.isEmpty()||m_projectionRootRecoveryQueued)return;
  const auto root=view->rootIndex();if(root.isValid()&&sameLocation(root.data(FileModel::IdentityRole).toString(),m_state.directory))return;
  const auto navigation=m_navigationRequest;const QPointer<QAbstractItemView> guardedView=view;const QPointer<LocalFileSnapshot> projection=m_snapshot;m_projectionRootRecoveryQueued=true;
  QMetaObject::invokeMethod(this,[this,guardedView,projection,navigation]{
    m_projectionRootRecoveryQueued=false;
    if(!guardedView||guardedView!=m_view||!projection||projection!=m_snapshot||navigation!=m_navigationRequest){scheduleProjectionRootRecovery(m_view);return;}
    if(m_navigationInFlight)return;
    // A valid retained model can temporarily lose its view root on rebinding.
    // Reattach it before falling back to a native path that may be offline.
    if(projection->indexForPath(m_state.directory).isValid())refresh(false);
    if(!guardedView||guardedView!=m_view)return;
    const auto root=guardedView->rootIndex();if(root.isValid()&&sameLocation(root.data(FileModel::IdentityRole).toString(),m_state.directory))return;
    m_pendingRestoration=true;if(settleRestoration())emit restorationReady();
  },Qt::QueuedConnection);
}
bool FileBrowser::settleTabProjection(){
  if(m_local&&!m_starResults&&!m_state.directory.isEmpty()){
    const auto matches=[this]{const auto root=m_view->rootIndex();return root.isValid()&&sameLocation(root.data(FileModel::IdentityRole).toString(),m_state.directory);};
    if(!matches()&&m_snapshot&&m_snapshot->indexForPath(m_state.directory).isValid()){
      const QPointer<FileBrowser> owner=this;
      refresh(false);
      if(!owner||!m_view)return false;
    }
    if(!matches()){
      const auto target=m_state.directory;auto receipt=std::exchange(m_earlyVerificationReceipt,std::function<void()>{});
      m_earlyVerificationPending=false;m_retainedSnapshotPending=false;m_retainedPresentation=false;m_startupPreview=false;
      m_startupVerificationStarted=false;m_startupVerificationDirectories.clear();
      const QPointer<FileBrowser> owner=this;restoreNavigationPresentation();if(!owner)return false;
      QMetaObject::invokeMethod(this,[owner,target,receipt=std::move(receipt)]()mutable{
        if(receipt)receipt();if(!owner||!owner->m_local||!owner->sameLocation(target,owner->m_state.directory))return;
        if(!owner->m_local->isDirectoryLoaded(target)&&!owner->m_local->hasDirectoryLoadError(target))owner->m_local->prepareLocation(target,owner);
        if(owner&&owner->m_pendingRestoration&&owner->settleRestoration())emit owner->restorationReady();
      },Qt::QueuedConnection);
      return false;
    }
  }
  if(auto *tree=qobject_cast<FileTree *>(m_view)){
    for(const auto &id:m_state.expanded)if(!m_pendingTreeDisclosures.contains(LocalFiles::pathIdentity(id)))tree->restoreItemExpanded(viewIndex(id).siblingAtColumn(0),true);
  }
  m_view->doItemsLayout();restoreSelection();restoreScrollPosition();m_pendingRestoration=false;m_failedRestorationBranches.clear();
  if(auto *delegate=dynamic_cast<FileDelegate *>(m_view->itemDelegate()))delegate->prepareVisibleArtwork();
  return true;
}

void FileBrowser::prefetchRetainedArtwork(const State &state,const State &filterState){
  if(!state.rows||!m_local||!m_filter||m_filter->sourceModel()!=m_local||
     !sameLocation(state.rows->directory,state.directory)||state.query!=filterState.query||
     state.regex!=filterState.regex||state.filterType!=filterState.filterType||state.dateFrom!=filterState.dateFrom||
     state.dateTo!=filterState.dateTo||state.starredOnly!=filterState.starredOnly||
     state.sortColumn!=filterState.sortColumn||state.sortOrder!=filterState.sortOrder)return;
  const auto sourceRoot=state.directory.isEmpty()?QModelIndex():m_local->index(state.directory);
  const auto root=m_filter->mapFromSource(sourceRoot);
  if(!state.directory.isEmpty()&&!root.isValid())return;
  const auto anchor=state.scrollIdentity.isEmpty()?QModelIndex():m_filter->mapFromSource(m_local->index(state.scrollIdentity));
  const auto viewport=m_view?(m_view->isVisible()?m_view->viewport()->size():m_view->maximumViewportSize()):size();
  const auto expanded=state.mode==Mode::Tree?state.expanded:QSet<QString>{};
  const auto candidates=FilePresentationCandidates::selectVisibleTree(m_filter,root,anchor,expanded,viewport.height());
  const int logicalSide=state.mode==Mode::Tiles?FileDelegate::tileMetrics(state.tileZoom).artwork:
      Theme::dp((state.mode==Mode::Details?36:22)*state.treeZoom/100.);
  const int side=qCeil(logicalSide*devicePixelRatioF());QVariantList artwork;
  for(const auto &value:candidates){auto item=value.toMap();const auto path=item.value("path").toString();
    if(item.value("modified").toLongLong()==0)continue;
    if(state.mode==Mode::Tiles&&(FileTypes::knownImageName(path)||FileTypes::knownVideoName(path)))continue;
    item.insert("side",side);artwork.append(std::move(item));}
  if(artwork.isEmpty())return;
  auto *icons=SystemFileIcons::instance();icons->cacheReady();
  const QPointer<FileBrowser> browser=this;const auto directory=state.directory;
  // Saturation drops only this speculative prewarm; the visible view issues
  // its own demand when it becomes active.
  (void)icons->preparePresentation(artwork,this,[browser,directory]{return browser&&
      (browser->sameLocation(directory,browser->m_state.directory)||
       (browser->m_navigationInFlight&&browser->sameLocation(directory,browser->m_navigationPending))||
       browser->m_tabPreparations.contains(LocalFiles::pathIdentity(directory)));},[]{},true);
}

void FileBrowser::prepareTabState(const State &state,QObject *lifetime,std::function<void(TabPreparation)> complete){
  if(!m_local||!lifetime){complete(TabPreparation::Rejected);return;}
  if(m_local->structuralChangeInProgress()){
    const QPointer<QObject> owner=lifetime;
    QMetaObject::invokeMethod(this,[this,state,owner,complete=std::move(complete)]()mutable{if(owner)prepareTabState(state,owner,std::move(complete));},Qt::QueuedConnection);return;
  }
  auto prepared=state;const auto canonical=FileLocations::localAddress(prepared.directory,{});const auto target=canonical.isEmpty()?prepared.directory:canonical;
  if(target.contains(QChar::Null)||(!target.isEmpty()&&!QDir::isAbsolutePath(target))){complete(TabPreparation::Rejected);return;}
  if(prepared.directory!=target)prepared.rebasePaths(prepared.directory,target);prepared.rows.reset();
  const auto key=LocalFiles::pathIdentity(target);
  const bool retained=prepared.retainedRowsPrepared&&state.rows&&
    (prepared.mode!=Mode::Tree||prepared.expanded.isEmpty()||LocalFileSnapshot::completeForPresentation(state.rows,target,prepared.expanded));
  const auto lease=retained?m_local->retainSnapshotDirectories(target,prepared.expanded,lifetime,false):0;
  if(retained&&!lease){
    if(prepared.expanded.size()>4096){complete(TabPreparation::Rejected);return;}
    const QPointer<QObject> owner=lifetime;const QPointer<FileBrowser> browser=this;
    connect(m_local,&LocalFiles::snapshotLeaseAvailable,lifetime,[browser,owner,state,complete=std::move(complete)]()mutable{
      if(browser&&owner)browser->prepareTabState(state,owner,std::move(complete));
    },Qt::ConnectionType(Qt::QueuedConnection|Qt::SingleShotConnection));
    return;
  }
  const bool firstPreparation=!m_tabPreparations.contains(key);if(firstPreparation)m_tabPreparations.insert(key,prepared);
  m_tabPreparationUsers.insert(key,m_tabPreparationUsers.value(key)+1);
  const QPointer<FileBrowser> browser=this;const QPointer<QObject> owner=lifetime;
  if(firstPreparation&&retained&&!state.tabProjection){
    auto paths=prepared.expanded.values();paths.append(prepared.directory);m_local->retainPendingDirectoryFailures(paths);
    m_local->restoreRows(state.rows);if(!browser)return;
    prefetchRetainedArtwork(state,m_state);
  }
  auto finish=[browser,owner,key,lease,complete=std::move(complete)](TabPreparation result)mutable{
    if(!browser)return;
    if(owner&&result==TabPreparation::Ready)browser->m_preparedTabs.insert(key);
    const int users=browser->m_tabPreparationUsers.value(key)-1;
    if(users>0)browser->m_tabPreparationUsers.insert(key,users);
    else browser->m_tabPreparationUsers.remove(key);
    // The restore callback may settle the prepared view synchronously. Retire
    // the preparation barrier first so that restoration cannot be deferred to
    // an unrelated later model signal and paint a stale tree anchor meanwhile.
    if(owner)complete(result);
    if(browser&&browser->m_local&&lease)browser->m_local->releaseSnapshotDirectories(lease);
    if(browser&&browser->m_tabPreparationUsers.value(key)==0){browser->m_preparedTabs.remove(key);browser->m_tabPreparations.remove(key);
      if(browser->m_local&&!browser->m_pendingRestoration&&!browser->m_navigationInFlight)browser->m_local->releaseUnreferencedDirectories(browser->retainedDirectories(),true);}
  };
  // Tab selection commits from the retained/native rows synchronously. Icon,
  // artwork and thumbnail preparation are decoration owned by restoreState;
  // they must never become an admission barrier for a selected tab.
  finish(TabPreparation::Ready);
}

FileBrowser::StateRestore FileBrowser::restoreState(const State &state) {
  if(m_mediaRestorePreparation&&(!state.rows||(state.filterType!=FileTypes::Images&&state.filterType!=FileTypes::Videos&&state.filterType!=FileTypes::Audio))){delete m_mediaRestorePreparation.data();m_mediaRestorePreparation.clear();}
  if(!m_mediaRestoreReady&&m_local&&state.rows&&(state.filterType==FileTypes::Images||state.filterType==FileTypes::Videos||state.filterType==FileTypes::Audio)){
    if(!prepareSnapshotMedia(state)){emit mediaRestorationFailed();return StateRestore::Rejected;}return StateRestore::Pending;
  }
  QByteArray restoreMedia;
  if(m_mediaRestoreReady){
    auto *service=MimeClassificationService::existingInstance();
    if(!service||service->providerGeneration()!=m_mediaRestoreProviderGeneration){m_mediaRestoreReady=false;m_mediaRestoreFlags.clear();
      if(!prepareSnapshotMedia(state)){emit mediaRestorationFailed();return StateRestore::Rejected;}return StateRestore::Pending;}
    restoreMedia=std::move(m_mediaRestoreFlags);m_mediaRestoreReady=false;
    if(state.retainedRowsPrepared&&m_local&&state.rows){
      const auto revision=m_local->mediaRevision();m_local->clearStagedMedia();bool okay=restoreMedia.size()==state.rows->rows.size();
      for(int i=0;okay&&i<restoreMedia.size();++i){const auto &row=state.rows->rows[i];if(row.folder||!row.visible)continue;
        const auto index=m_local->index(row.path);const auto value=quint8(restoreMedia.at(i));
        okay=index.isValid()&&index.data(Qt::DisplayRole).toString()==row.display[0]&&value>=1&&value<=8&&m_local->stageMedia(index,int(value)-1,revision);
      }
      if(!okay||!m_local->commitStagedMedia(revision)){m_local->clearStagedMedia();emit mediaRestorationFailed();return StateRestore::Rejected;}
    }
  }
  if(m_mediaFilterPreparation)delete m_mediaFilterPreparation.data();m_mediaFilterPreparation.clear();
  m_earlyVerificationPending=false;if(m_earlyVerificationReceipt){auto receipt=std::exchange(m_earlyVerificationReceipt,std::function<void()>{});receipt();}
  auto restored=state;
  const auto canonicalDirectory=FileLocations::localAddress(restored.directory,{});
  if(!restored.directory.isEmpty()&&!canonicalDirectory.isEmpty()&&restored.directory!=canonicalDirectory)
    restored.rebasePaths(restored.directory,canonicalDirectory);
  if(restored.tabProjection){const auto rows=restored.tabProjection->rows();
    if(!rows||!sameLocation(rows->directory,restored.directory)||(!restored.directory.isEmpty()&&!restored.tabProjection->indexForPath(restored.directory).isValid())){
      restored.tabProjection.clear();restored.tabProjectionFresh=false;restored.tabProjectionProvisional=false;
      if(restored.rows&&!sameLocation(restored.rows->directory,restored.directory))restored.rows.reset();
      restored.retainedRowsPrepared=false;m_retainedSnapshotPending=false;
    }
  }
  restored.normalizeExpanded();
  if(restored.mode==Mode::Tree&&!restored.expanded.isEmpty()&&restored.rows&&!restored.tabProjection&&
     !LocalFileSnapshot::completeForPresentation(restored.rows,restored.directory,restored.expanded)){
    restored.rows.reset();
    restored.retainedRowsPrepared=false;
  }
  m_filter->setSuppressedChildrenRoot(restored.tabRootRemoved?restored.directory:QString());
  if(auto *table=qobject_cast<FileTable *>(m_view))table->setSuppressedChildrenRoot(restored.tabRootRemoved?restored.directory:QString());
  noteViewportIntent();
  const bool completePreview=m_retainedSnapshotPending&&restored.rows&&restored.rows->completeStartupDirectory;
  const bool reusePreparedView=m_view&&m_local&&!m_starResults&&(!restored.rows||restored.tabProjection||restored.retainedRowsPrepared||completePreview)&&!FileDragSource::isNativeDragSource(m_view)&&
    restored.mode==m_state.mode&&restored.query.isEmpty()&&!restored.filterType&&restored.dateFrom.isEmpty()&&restored.dateTo.isEmpty()&&!restored.starredOnly&&
    (completePreview||restored.tabProjection||(m_preparedTabs.contains(LocalFiles::pathIdentity(restored.directory))&&tabPreparationMatches(restored.directory,restored)));
  m_reuseNavigationView=reusePreparedView;
  m_restorationAdmissionPending=false;
  // Seeding native rows emits directoryLoaded synchronously. The outgoing
  // view still has its old model until createView commits the new binding.
  m_presentationInFlight=true;
  m_userViewportIntent=false;
  ++m_navigationRequest;
  m_failedRestorationBranches.clear();
  if(m_navigationInFlight&&m_local)m_local->cancelLocationPreparation(m_navigationPending,this);
  m_navigationInFlight=false;m_navigationPending.clear();m_navigationOrigin={};
  m_startupPreview=restored.rows&&restored.rows->startupPreview;m_retainedPresentation=bool(restored.rows)||m_retainedSnapshotPending;m_startupVerificationStarted=false;m_retainedFrameSeen=false;
  m_startupVerificationDirectories.clear();
  if(m_retainedPresentation){
    m_startupVerificationDirectories.insert(LocalFiles::pathIdentity(restored.directory));
    if(restored.mode==Mode::Tree)for(const auto &path:restored.expanded)
      m_startupVerificationDirectories.insert(LocalFiles::pathIdentity(path));
  }
  const QScopedValueRollback<bool> restoring(m_restoring,true);
  if(reusePreparedView){
    m_middleFolder=QPersistentModelIndex();m_pendingTreeDisclosures.clear();
  }
  const auto artworkFilterState=m_state;
  if(m_local)m_local->setFallbackVisible(false);
  if(m_treeRestoreMasked)logTreeRestore("superseded");
  m_state = restored;m_pendingRestoration=true;
  // Switch tab identity immediately, but keep a cache-miss tree empty until
  // its saved branches can be shown in one complete presentation.
  m_treeRestoreMasked=m_local&&restored.mode==Mode::Tree&&!restored.expanded.isEmpty()&&!m_retainedPresentation&&!restored.searchResults;
  if(m_treeRestoreMasked)logTreeRestore("waiting");
  m_unavailableRestoration=m_local&&m_local->hasDirectoryLoadError(m_state.directory)&&!m_local->isDirectoryLoaded(m_state.directory);
  m_preserveUnavailableViewport=m_unavailableRestoration;
  m_hasUnavailableState=m_unavailableRestoration;if(m_hasUnavailableState)m_unavailableState=m_state;else m_unavailableState={};
  if ((!m_local&&!validDirectory(m_state.directory))||(m_local&&!m_state.directory.isEmpty()&&
      (!QDir::isAbsolutePath(m_state.directory)||m_state.directory.contains(QChar::Null)))) m_state.directory.clear();
  ensureHistoryOrigin();
  if(!reusePreparedView)releaseView();if(m_tabProjectionActive&&m_snapshot)m_snapshot->bindDisclosureGuard(nullptr);disconnect(m_tabProjectionBeforeReset);disconnect(m_tabProjectionAfterReset);disconnect(m_tabProjectionDestroyed);if(!m_tabProjectionActive)delete m_snapshot;m_snapshot=nullptr;m_tabProjectionActive=false;
  if(m_local&&m_state.tabProjection&&!m_state.tabRootRemoved){m_snapshot=m_state.tabProjection;m_snapshot->bindNative(m_local);m_tabProjectionActive=true;m_snapshot->bindDisclosureGuard(qobject_cast<FileTree *>(m_view));
    // A recreated page has a new LocalFiles owner. Seed its navigation
    // anchors from the same receipt so expanded children can be verified.
    if(!m_state.retainedRowsPrepared&&!m_local->isDirectoryLoaded(m_state.directory))
      m_local->restoreRows(m_snapshot->rows(),restoreMedia);
    m_tabProjectionBeforeReset=connect(m_snapshot,&QAbstractItemModel::modelAboutToBeReset,this,[this]{if(!m_tabProjectionResetPending)m_tabProjectionPriorRestoring=m_restoring;m_tabProjectionResetPending=true;captureMutationState();});
    m_tabProjectionAfterReset=connect(m_snapshot,&QAbstractItemModel::modelReset,this,[this]{const QPointer<FileBrowser> owner=this;const bool previous=m_tabProjectionPriorRestoring;if(m_tabProjectionActive&&m_view){refresh(false);if(!owner)return;restoreSelection();if(!owner)return;restoreScrollPosition();}if(owner){m_tabProjectionResetPending=false;m_restoring=previous;if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("disclosure-reset pending=%d previous-restoring=%d",int(m_pendingTreeDisclosures.size()),int(previous));if(!previous&&m_local&&m_snapshot){const auto pending=m_pendingTreeDisclosures;for(const auto &path:pending){const bool loaded=m_local->isDirectoryLoaded(path),complete=LocalFileSnapshot::completeForPresentation(m_snapshot->rows(),m_state.directory,{path},{});if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("disclosure-reset loaded=%d complete=%d",int(loaded),int(complete));if(loaded&&complete)QMetaObject::invokeMethod(this,[owner,path]{if(owner&&owner->m_pendingTreeDisclosures.contains(path)&&owner->m_local&&owner->m_snapshot&&!owner->m_restoring&&owner->m_local->isDirectoryLoaded(path)&&LocalFileSnapshot::completeForPresentation(owner->m_snapshot->rows(),owner->m_state.directory,{path},{}))owner->completeTreeDisclosureIntent(path);},Qt::QueuedConnection);}}}});
    m_tabProjectionDestroyed=connect(m_snapshot,&QObject::destroyed,this,[this]{if(m_tabProjectionResetPending){m_restoring=m_tabProjectionPriorRestoring;m_tabProjectionResetPending=false;}m_snapshot=nullptr;m_tabProjectionActive=false;});}
  if(m_local&&!m_tabProjectionActive&&m_state.rows&&sameLocation(m_state.rows->directory,m_state.directory)){
    if(!m_state.retainedRowsPrepared){m_local->restoreRows(m_state.rows,restoreMedia);prefetchRetainedArtwork(restored,artworkFilterState);}
    m_state.rows.reset();m_state.retainedRowsPrepared=false;
  }
  if(m_local&&!m_state.directory.isEmpty())m_local->setRootPath(m_state.directory);
  m_projection=m_snapshot?static_cast<QAbstractItemModel *>(m_snapshot):m_local?static_cast<QAbstractItemModel *>(m_local):m_records?m_records.data():m_hierarchy;
  if(!reusePreparedView)m_filter->setSourceModel(nullptr);
  if(m_search){ QSignalBlocker block(m_search); m_search->setText(restored.query); }
  createView();
  if(m_local&&m_retainedPresentation&&isVisible()){m_earlyVerificationPending=true;m_local->reloadDirectory(m_state.directory,false,true,true);}
  else if(!m_retainedPresentation)verifyEnteredDirectory();
  emit directoryChanged(m_state.directory);
  return StateRestore::Committed;
}

void FileBrowser::restoreViewport(const State &state){
  if(!m_view)return;
  const QScopedValueRollback<bool> restoring(m_restoring,true);
  m_state.scroll=state.scroll;m_state.scrollIdentity=state.scrollIdentity;m_state.scrollOffset=state.scrollOffset;
  m_view->doItemsLayout();restoreScrollPosition();
  if(Theme::frameDiagnosticsEnabled())qInfo()<<"browser-restored-anchor"<<int(m_state.mode)<<m_state.scroll<<m_state.scrollIdentity<<m_state.scrollOffset<<m_view->size()<<m_view->verticalScrollBar()->value();
}
void FileBrowser::restoreScrollPosition(){
  m_view->verticalScrollBar()->setValue(m_state.scroll.y());
  if(!m_state.scrollIdentity.isEmpty()){
    const auto anchor=viewIndex(m_state.scrollIdentity);
    if(qEnvironmentVariableIsSet("FRAME_PROFILE_PRESENTATION_STAGES"))qInfo()<<"retained-anchor-debug"<<m_state.scrollIdentity<<anchor.isValid()<<m_state.scroll<<m_state.scrollOffset<<m_view->verticalScrollBar()->value()<<m_view->verticalScrollBar()->maximum()<<(anchor.isValid()?m_view->visualRect(anchor):QRect());
    if(anchor.isValid()){
      // Native revalidation may insert siblings ahead of the retained rows.
      // Preserve the visible identity, not its old absolute pixel ordinal.
      const auto bounds=m_view->visualRect(anchor);
      if(!bounds.isEmpty()){
        const int before=m_view->verticalScrollBar()->value();
        m_view->verticalScrollBar()->setValue(before+bounds.top()-m_state.scrollOffset);
        if(Theme::frameDiagnosticsEnabled())qInfo()<<"browser-anchor-restoration"<<m_state.scrollIdentity<<m_state.scroll.y()<<m_state.scrollOffset
          <<before<<bounds.top()<<m_view->verticalScrollBar()->value()<<m_view->verticalScrollBar()->maximum()<<m_view->viewport()->size();
      }
    }
  }
  m_view->horizontalScrollBar()->setValue(m_state.scroll.x());
}
void FileBrowser::recordRestorationFailure(const QString &path,const QVariantMap &receipt){
  if(!m_pendingRestoration||m_navigationInFlight||m_state.mode!=Mode::Tree||
     sameLocation(path,m_state.directory)||m_local->isDirectoryLoaded(path))return;
  const auto identity=LocalFiles::pathIdentity(path);
  const auto &expanded=m_state.expanded;
  if(std::none_of(expanded.cbegin(),expanded.cend(),[&](const QString &branch){return LocalFiles::pathIdentity(branch)==identity;}))return;
  // The model may already have retired the provisional node. Keep the terminal
  // outcome for this restoration without turning an outage into a deletion.
  m_failedRestorationBranches.insert(identity);
  if(m_local->isConfirmedLocalMissing(path,receipt))m_state.forgetExpandedUnder(path);
}

bool FileBrowser::restorationBranchFailed(const QString &path) const{
  const auto root=LocalFiles::pathIdentity(m_state.directory);
  auto identity=LocalFiles::pathIdentity(path);
  while(!identity.isEmpty()&&identity!=root){
    if(!m_local->isDirectoryLoaded(identity)&&
       (m_failedRestorationBranches.contains(identity)||m_local->hasDirectoryLoadError(identity)))return true;
    const auto slash=identity.lastIndexOf('/');
    if(slash<0)break;
    identity.truncate(slash);
  }
  return false;
}

void FileBrowser::publishRefreshSuccess(){
  if(!m_refreshSuccessPending)return;
  const auto key=QStringLiteral("directory:")+LocalFiles::pathIdentity(m_state.directory);
  if(m_refreshSuccessNavigation!=m_navigationRequest||!isVisible()){
    m_refreshSuccessPending=false;
    return;
  }
  if(m_pendingRestoration||m_presentationInFlight||m_treeRestoreMasked||!m_view){
    AppToast::dismiss(this,key);
    return;
  }
  m_refreshSuccessPending=false;
  AppToast::showOrReplace(this,key,QString::fromUtf16(u"\u5237\u65b0\u6210\u529f"),AppToast::Level::Success);
}

bool FileBrowser::prepareRestorationDirectories(){
  if(m_state.searchResults&&m_state.searchResults->flatResults()&&m_state.searchResults->complete())return true;
  if(!m_local||!m_pendingRestoration||m_retainedPresentation||m_state.mode!=Mode::Tree||m_state.expanded.isEmpty())return true;
  if(m_unavailableRestoration&&!m_local->isDirectoryLoaded(m_state.directory))return true;
  if(m_local->hasDirectoryLoadError(m_state.directory)&&!m_local->isDirectoryLoaded(m_state.directory))return true;
  QStringList directories=m_state.expanded.values();directories.prepend(m_state.directory);
  std::sort(directories.begin(),directories.end(),[](const QString &a,const QString &b){return a.size()<b.size();});
  bool pending=false;
  for(const auto &directory:directories){
    const bool root=sameLocation(directory,m_state.directory);
    if(!root&&!m_state.expanded.contains(directory))continue;
    if(!root&&restorationBranchFailed(directory))continue;
    if(m_local->isDirectoryLoaded(directory))continue;
    const auto source=m_local->index(directory);
    if(directory.isEmpty()){if(m_local->canFetchMore(source))m_local->fetchMore(source);pending=true;continue;}
    const auto parent=QFileInfo(directory).absolutePath();
    if(!root&&!sameLocation(parent,directory)&&m_state.expanded.contains(parent)&&!m_local->isDirectoryLoaded(parent)){pending=true;continue;}
    // An enumerated parent can be stale. Admit a saved child through the
    // native reader even when the current cache has no corresponding row.
    if(root){if(source.isValid()){if(m_local->canFetchMore(source))m_local->fetchMore(source);}else m_local->prepareLocation(directory,this);return false;}
    else {m_local->prepareLocation(directory,this,{},true);m_local->retainPendingDirectoryFailures({directory});}
    pending=true;
  }
  return !pending;
}
void FileBrowser::logTreeRestore(const char *stage) const{
  qInfo("tab-tree-restore tab=%llu request=%llu stage=%s expanded=%lld",
        static_cast<unsigned long long>(m_state.runtimeTabId),static_cast<unsigned long long>(m_navigationRequest),
        stage,static_cast<long long>(m_state.expanded.size()));
}
void FileBrowser::restoreNavigationPresentation(){
  m_treeRestoreMasked=false;
  m_failedRestorationBranches.clear();
  m_retainedPresentation=false;m_startupPreview=false;m_startupVerificationStarted=false;
  m_retainedSnapshotPending=false;m_startupVerificationDirectories.clear();m_earlyVerificationPending=false;
  if(m_earlyVerificationReceipt)QMetaObject::invokeMethod(this,std::exchange(m_earlyVerificationReceipt,{}),Qt::QueuedConnection);
  if(m_tabProjectionActive){if(m_snapshot)m_snapshot->bindDisclosureGuard(nullptr);disconnect(m_tabProjectionBeforeReset);disconnect(m_tabProjectionAfterReset);disconnect(m_tabProjectionDestroyed);m_snapshot=nullptr;m_tabProjectionActive=false;m_state.tabProjection.clear();m_projection=m_local;m_filter->setSourceModel(m_projection);if(auto *table=qobject_cast<FileTable *>(m_view))static_cast<QSortFilterProxyModel *>(table->model())->setSourceModel(m_projection);}
  m_state.rows.reset();m_pendingRestoration=true;m_reuseNavigationView=m_view&&!m_starResults;createView();
}
void FileBrowser::verifyEnteredDirectory(){
  if(m_local&&!m_retainedPresentation&&!m_state.tabRootRemoved&&m_local->isDirectoryLoaded(m_state.directory))
    m_local->revalidateEnteredDirectory(m_state.directory);
}
void FileBrowser::bindSystemDirectoryCommand(){
  connect(m_path,&PathBar::openInSystemFileManagerRequested,this,[this](const QString &path){
    FileShellCommands::openInSystemFileManager(path,this,[this](bool okay){
      if(!okay)AppToast::show(this,QString::fromUtf16(u"\u65e0\u6cd5\u5728\u7cfb\u7edf\u6587\u4ef6\u7ba1\u7406\u5668\u4e2d\u6253\u5f00"),AppToast::Level::Error);
    });
  });
}
void FileBrowser::useLiveDirectoryIfReady(LocalFileSnapshot *expected){
  if(!expected||expected!=activeTabProjection()||!m_local||m_navigationInFlight||m_tabPreparationPending||
      !m_local->isDirectoryLoaded(m_state.directory)||m_local->hasDirectoryLoadError(m_state.directory))return;
  if(m_state.mode==Mode::Tree)for(const auto &path:m_state.expanded)
    if(!m_local->isDirectoryLoaded(path)&&!m_local->hasDirectoryLoadError(path))return;
  if(!m_pendingRestoration){captureScrollPosition(m_state);m_state.selection=selectedIds();}
  restoreNavigationPresentation();
}
