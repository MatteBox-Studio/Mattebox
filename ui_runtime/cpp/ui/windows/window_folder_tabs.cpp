#include "window_folder_tabs.h"
#include "application_window_policy.h"
#include "../controls/title_tab_bar.h"
#include "../controls/navigation_splitter.h"
#include "../controls/file_startup_snapshot.h"
#include "../controls/app_toast.h"
#include "../controls/surface.h"
#include "../theme/theme.h"
#include "../../windowing/frameless_window.h"
#include "../../windowing/title_bar.h"
#include "runtime/runtime_paths.h"
#include "runtime/file_locations.h"
#include "runtime/folder_tab_cache.h"
#include "ui/models/live_snapshot_capture.h"
#include "runtime/tab_manifest_store.h"
#include "runtime/tab_snapshot_manifest.h"
#include "runtime/file_operations.h"
#include "../delegates/file_delegate.h"
#include "../models/local_files.h"
#include "../models/file_star_results.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QRegularExpression>
#include <QEvent>
#include <QAction>
#include <QContextMenuEvent>
#include <QApplication>
#include <QCryptographicHash>
#include <atomic>
#include <utility>
#include "../controls/app_menu.h"

struct FolderTabRecoveryBackup {
    QVariantMap manifest;QStringList tokens;int next=0;quint64 generation=0;bool protectedForWrite=false;
    ~FolderTabRecoveryBackup(){if(!protectedForWrite&&!tokens.isEmpty())FolderTabCache::releaseRecoveryTokens(tokens);}
};
struct FolderTabRecoveryImport {QString id;QVariantMap manifest;int next=0;};
struct TabCompactSnapshot {
    explicit TabCompactSnapshot(const QString &directory):decoder(std::make_unique<LocalFileSnapshotChunkDecoder>(directory)){}
    std::unique_ptr<LocalFileSnapshotChunkDecoder> decoder;LocalFileSnapshot::Rows rows;QByteArray bytes;qint64 inputBytes=0;bool oversized=false,invalid=false,finished=false;
    bool append(const QByteArray &chunk){inputBytes+=chunk.size();if(inputBytes>FileStartupSnapshot::snapshotByteLimit){oversized=true;decoder.reset();return false;}
        if(!decoder->append(chunk)){invalid=true;return false;}return true;}
};
namespace {
std::atomic<quint64> detachTraceSequence{0};
constexpr int maximumTabs=256;
constexpr int metadataBytes=1024*1024;
constexpr int tabPresentationBytes=32*1024;
constexpr int totalPresentationBytes=256*1024;
constexpr qint64 decodedSnapshotBudget=4*1024*1024;
quint64 nextRuntimeTabId(){static quint64 next=0;return ++next;}
QByteArray presentationKey(const FileBrowser::State &state){
    auto expanded=state.expanded.values();for(auto &path:expanded)path=LocalFiles::pathIdentity(path);expanded.sort();
    const QVariantMap value{{"directory",LocalFiles::pathIdentity(state.directory)},{"expanded",expanded},{"mode",int(state.mode)},
        {"sort",state.sortColumn},{"order",int(state.sortOrder)},{"query",state.query},{"filter",state.filterType},
        {"from",state.dateFrom},{"to",state.dateTo},{"regex",state.regex},{"starred",state.starredOnly},
        {"treeZoom",state.treeZoom},{"tileZoom",state.tileZoom},{"scroll",state.scrollIdentity},{"offset",state.scrollOffset},
        {"x",state.scroll.x()},{"y",state.scroll.y()}};
    return QCryptographicHash::hash(QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex();
}
bool fullyLoaded(LocalFiles *files,const FileBrowser::State &state){
    if(!files||!files->isDirectoryLoaded(state.directory))return false;
    for(const auto &path:state.expanded)if(!files->isDirectoryLoaded(path))return false;
    return true;
}
QStringList uniqueExpansionPaths(const FileBrowser::State &state){
    QHash<QString,QString> identities;const auto add=[&](const QSet<QString> &paths){auto ordered=paths.values();ordered.sort();for(const auto &path:ordered){const auto identity=LocalFiles::pathIdentity(path);if(!identities.contains(identity))identities.insert(identity,path);}};
    add(state.expanded);add(state.otherExpanded);for(const auto &entry:state.history)add(entry.expanded);auto result=identities.values();result.sort();return result;
}
bool historyExpansionWithinLimits(const QVector<FileBrowser::State> &states){
    for(const auto &state:states){const auto paths=uniqueExpansionPaths(state);if(paths.size()>4096)return false;for(const auto &path:paths)if(path.size()>32768)return false;}
    return true;
}
QVariantMap encode(const FileBrowser::State &state){
    const auto expanded=uniqueExpansionPaths(state);QVariantList history;
    for(const auto &item:state.history)history.append(QVariantMap{{"directory",item.directory},{"selection",item.selection},{"x",item.scroll.x()},{"y",item.scroll.y()},{"anchor",item.scrollIdentity},{"offset",item.scrollOffset}});
    return {{"directory",state.directory},{"mode",int(state.mode)},{"treeZoom",state.treeZoom},{"tileZoom",state.tileZoom},{"sort",state.sortColumn},{"descending",state.sortOrder==Qt::DescendingOrder},
        {"expanded",expanded},{"expandedGlobal",true},{"selection",state.selection},{"x",state.scroll.x()},{"y",state.scroll.y()},{"anchor",state.scrollIdentity},{"offset",state.scrollOffset},
        {"treeHeader",QString::fromLatin1(state.treeHeader.toBase64())},{"detailsHeader",QString::fromLatin1(state.detailsHeader.toBase64())},{"history",history},{"historyIndex",state.historyIndex},
        {"firstScreen",QString::fromLatin1(state.tabPresentation.toBase64())},{"cacheToken",state.tabCacheToken},{"cacheStale",state.tabCacheStale},{"rootRemoved",state.tabRootRemoved}};
}
bool decode(const QVariantMap &map,FileBrowser::State &state){
    const auto path=map.value("directory").toString();if(path.size()>32768||(!path.isEmpty()&&!FileLocations::browserLocation(path).valid))return false;
    state.directory=path;state.query.clear();state.regex=false;state.filterType=0;state.dateFrom.clear();state.dateTo.clear();state.starredOnly=false;
    state.tabCacheToken=map.value("cacheToken").toString();
    state.tabCacheStale=map.value("cacheStale",false).toBool();
    state.tabRootRemoved=map.value("rootRemoved",false).toBool();
    static const QRegularExpression tokenPattern(QStringLiteral("\\A[0-9a-v]{16}\\z"));
    if(!state.tabCacheToken.isEmpty()&&!tokenPattern.match(state.tabCacheToken).hasMatch())return false;
    const int mode=map.value("mode").toInt();if(mode<0||mode>2)return false;state.mode=FileBrowser::Mode(mode);
    state.treeZoom=qBound(80,map.value("treeZoom",100).toInt(),160);state.tileZoom=qBound(FileDelegate::TileMinimumZoom,map.value("tileZoom",100).toInt(),FileDelegate::TileMaximumZoom);
    state.sortColumn=qBound(-1,map.value("sort",-1).toInt(),3);state.sortOrder=map.value("descending").toBool()?Qt::DescendingOrder:Qt::AscendingOrder;
    const auto expanded=map.value("expanded").toStringList();state.selection=map.value("selection").toStringList();
    if(expanded.size()>4096||state.selection.size()>4096)return false;
    for(const auto &entry:expanded){if(entry.size()>32768)return false;state.expanded.insert(entry);}
    for(const auto &entry:state.selection)if(entry.size()>32768)return false;
    state.scroll={qMax(0,map.value("x").toInt()),qMax(0,map.value("y").toInt())};state.scrollIdentity=map.value("anchor").toString();state.scrollOffset=map.value("offset").toInt();
    const auto tree=map.value("treeHeader").toString(),details=map.value("detailsHeader").toString();if(tree.size()>65536||details.size()>65536||state.scrollIdentity.size()>32768)return false;
    state.treeHeader=QByteArray::fromBase64(tree.toLatin1());state.detailsHeader=QByteArray::fromBase64(details.toLatin1());
    const auto screen=map.value("firstScreen").toString();if(screen.size()<=((tabPresentationBytes+2)/3)*4)
        state.tabPresentation=QByteArray::fromBase64(screen.toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    if(state.tabPresentation.size()>tabPresentationBytes)state.tabPresentation.clear();
    const auto history=map.value("history").toList();if(history.size()>256)return false;
    int historyExpandedTotal=state.expanded.size();for(const auto &value:history){const auto item=value.toMap();const auto directory=item.value("directory").toString();const auto selection=item.value("selection").toStringList();
        const auto anchor=item.value("anchor").toString();if(directory.size()>32768||selection.size()>4096||anchor.size()>32768)return false;for(const auto &entry:selection)if(entry.size()>32768)return false;
        const auto expanded=item.value("expanded").toStringList();historyExpandedTotal+=expanded.size();if(historyExpandedTotal>4096)return false;QSet<QString> paths;for(const auto &entry:expanded){if(entry.size()>32768)return false;paths.insert(entry);}state.history.append({directory,selection,{qMax(0,item.value("x").toInt()),qMax(0,item.value("y").toInt())},anchor,item.value("offset").toInt(),paths,item.contains("expanded")});}
    state.historyIndex=qBound(-1,map.value("historyIndex",-1).toInt(),int(state.history.size())-1);
    const auto canonical=FileLocations::localAddress(state.directory,{});
    if(!state.directory.isEmpty()&&!canonical.isEmpty()&&state.directory!=canonical)state.rebasePaths(state.directory,canonical);const auto originalExpanded=state.expanded;state.normalizeExpanded();if(state.expanded!=originalExpanded&&!map.value("expandedGlobal").toBool()){state.tabPresentation.clear();if(!state.tabCacheToken.isEmpty())state.tabCacheStale=true;}
    return true;
}
QVariantMap encodeTabs(const QVector<FileBrowser::State> &states,int current){
    QVariantList tabs;for(const auto &state:states)tabs.append(encode(state));
    QVariantMap result{{"schema",1},{"current",current},{"tabs",tabs}};
    if(QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact).size()>metadataBytes){
        for(auto &value:tabs){auto tab=value.toMap();tab.remove("firstScreen");value=tab;}result.insert("tabs",tabs);
    }
    return result;
}
QVariantMap encodeTabsWithSnapshots(const QVector<FileBrowser::State> &states,int current,const QHash<QString,QVariantMap> &local,const QHash<QString,QVariantMap> &other={}){
    auto result=encodeTabs(states,current);auto tabs=result.value("tabs").toList();
    for(int i=0;i<tabs.size()&&i<states.size();++i){const auto &token=states[i].tabCacheToken;if(token.isEmpty())continue;
        QVariantMap snapshot;const auto found=local.constFind(token);if(found!=local.cend())snapshot=*found;else {const auto external=other.constFind(token);if(external!=other.cend())snapshot=*external;}
        if(!snapshot.isEmpty()&&!states[i].tabCacheStale){const auto live=tabs[i].toMap();auto merged=TabSnapshotManifest::merge(live,snapshot);const auto root=LocalFiles::pathIdentity(merged.value("directory").toString());
            if(!root.isEmpty()){const auto prefix=root.endsWith('/')?root:root+'/';QHash<QString,QString> paths;for(const auto &path:merged.value("expanded").toStringList()){const auto identity=LocalFiles::pathIdentity(path);if(identity==root||identity.startsWith(prefix))paths.insert(identity,path);}
                for(const auto &path:live.value("expanded").toStringList()){const auto identity=LocalFiles::pathIdentity(path);if(identity!=root&&!identity.startsWith(prefix))paths.insert(identity,path);}auto expanded=paths.values();expanded.sort();merged.insert("expanded",expanded);}
            const auto liveExpanded=live.value("expanded").toStringList();const auto mergedExpanded=merged.value("expanded").toStringList();
            if((root.isEmpty()&&mergedExpanded!=liveExpanded)||mergedExpanded.size()>4096){merged.insert("expanded",liveExpanded);merged.insert("cacheStale",true);merged.remove("firstScreen");}
            tabs[i]=merged;}}
    result.insert("tabs",tabs);
    return TabSnapshotManifest::trimScreens(std::move(result),metadataBytes);
}
}
WindowFolderTabs::WindowFolderTabs(FramelessWindow *window,std::function<FileBrowser *()> activateBrowser,bool preserveCaption)
    :QObject(window),m_window(window),m_activateBrowser(std::move(activateBrowser)),m_bar(new TitleTabBar(window->titleBar())),m_preserveCaption(preserveCaption){
    setObjectName("windowFolderTabs");window->titleBar()->setPageTabs(m_bar);
    m_bar->setFileDropHandler([this](int index,const QMimeData *data,Qt::DropAction action,bool commit){
        if(index<0||index>=m_states.size()||!m_browser||!m_browser->localFiles())return false;
        auto *files=m_browser->localFiles();const auto directory=m_states[index].directory;
        if(!commit)return files->canDropToDirectory(data,action,directory);
        ensureTabIds();const auto tabId=m_states[index].runtimeTabId;
        quint64 job=0;if(!files->dropToDirectory(data,action,directory,&job))return false;
        const QPointer<WindowFolderTabs> owner=this;
        auto present=index==m_viewIndex?m_browser->captureChangedItemsPresenter():FileBrowser::ChangedItemsPresenter{};
        m_browser->routeTransferResult(job,[owner,tabId,present=std::move(present)](const QStringList &paths,std::function<void()> done){
            if(!owner)return false;
            const auto tab=std::find_if(owner->m_states.cbegin(),owner->m_states.cend(),[tabId](const auto &state){return state.runtimeTabId==tabId;});
            if(tab==owner->m_states.cend())return false;
            const auto index=tab-owner->m_states.cbegin();
            if(present&&index==owner->m_viewIndex&&index==owner->m_current&&owner->m_browser&&
               LocalFiles::pathIdentity(owner->m_browser->directory())==LocalFiles::pathIdentity(tab->directory)&&present(paths,done))return true;
            owner->m_pendingTransferTab=tabId;owner->m_pendingTransferPaths=paths.mid(0,64);
            owner->revealPendingTransfer();if(done)done();return true;
        });
        return true;
    });
    FolderTabCache::cleanupAbandonedAsync();
    connect(FileOperations::instance(),&FileOperations::renamed,this,[this](const QString &before,const QString &after){
        if(!m_browser)rebaseTabPaths(before,after);
    });
    connect(FileOperations::instance(),&FileOperations::sourceRootsChanged,this,[this](quint64,const QStringList &roots,bool incomplete){
        bool invalidated=false;quint64 recoveryAffected=0;for(auto &state:m_states){const auto location=LocalFiles::pathIdentity(state.directory);if(location.isEmpty())continue;
            for(const auto &source:roots){const auto identity=LocalFiles::pathIdentity(source);if(identity.isEmpty())continue;
                if(location!=identity&&!location.startsWith(identity.endsWith('/')?identity:identity+'/'))continue;
                ++m_contentRevisions[state.runtimeTabId];m_legacyRecoveryAttempted.remove(state.runtimeTabId);if(state.runtimeTabId==m_legacyRecoveryId)recoveryAffected=state.runtimeTabId;state.tabRootRemoved=true;state.tabPresentation.clear();state.tabCacheStale=true;state.tabProjectionFresh=false;state.tabProjectionProvisional=false;if(!state.tabCacheToken.isEmpty())invalidateSnapshot(state.tabCacheToken);invalidated=true;break;}}
        const QPointer<WindowFolderTabs> owner=this;if(recoveryAffected)invalidateLegacyRecoveryForId(recoveryAffected);if(!owner)return;
        if(incomplete)qWarning("folder-tab-source-receipt-incomplete");if(invalidated){if(m_browser){if(m_current>=0&&m_current<m_states.size()&&m_states[m_current].tabRootRemoved)m_browser->setTabRootRemoved(true);refreshLiveTabRetention(m_browser->localFiles());}++m_detachGeneration;persist();}
    });
    connect(FileOperations::instance(),&FileOperations::directoryContentsChanged,this,[this](quint64,const QStringList &paths){
        bool invalidated=false;quint64 recoveryAffected=0;
        for(auto &state:m_states){
            const auto root=LocalFiles::pathIdentity(state.directory);
            bool affected=false;
            for(const auto &path:paths){const auto changed=LocalFiles::pathIdentity(path);
                if(root==changed||(!root.isEmpty()&&changed.startsWith(root.endsWith('/')?root:root+'/'))){affected=true;break;}}
            if(!affected)continue;
            ++m_contentRevisions[state.runtimeTabId];m_legacyRecoveryAttempted.remove(state.runtimeTabId);if(state.runtimeTabId==m_legacyRecoveryId)recoveryAffected=state.runtimeTabId;
            invalidated=true;
            state.tabPresentation.clear();state.tabCacheStale=true;state.tabProjectionFresh=false;state.tabProjectionProvisional=false;
            if(!state.tabCacheToken.isEmpty())invalidateSnapshot(state.tabCacheToken);
        }
        const QPointer<WindowFolderTabs> owner=this;if(recoveryAffected)invalidateLegacyRecoveryForId(recoveryAffected);if(!owner)return;
        if(invalidated){if(m_browser)refreshLiveTabRetention(m_browser->localFiles());++m_detachGeneration;persist();}
    });
    m_captionAction=new QAction(this);
    m_bar->setCloseByMiddle(RuntimePaths::settings().value("fileBrowser/tabCloseByMiddle",true).toBool());
    connect(m_bar,&TitleTabBar::currentChanged,this,&WindowFolderTabs::activate);connect(m_bar,&TitleTabBar::closeRequested,this,&WindowFolderTabs::close);
    connect(m_bar,&TitleTabBar::tabMoved,this,&WindowFolderTabs::move);connect(m_bar,&TitleTabBar::windowMoveRequested,window,&FramelessWindow::beginTitleCommandMove);
    connect(m_bar,&TitleTabBar::detachRequested,this,&WindowFolderTabs::detach);
    connect(m_bar,&TitleTabBar::windowMaximizeRequested,window,&FramelessWindow::toggleMaximized);connect(m_bar,&TitleTabBar::windowSystemMenuRequested,window,&FramelessWindow::showTitleSystemMenu);
    connect(window->titleBar(),&TitleBar::pointerPositionChanged,m_bar,&TitleTabBar::reconcilePointer);
    connect(window->titleBar(),&TitleBar::nativeInteractionChanged,m_bar,&TitleTabBar::setNativeInteractionActive);
    m_bar->installEventFilter(this);
    connect(m_bar,&TitleTabBar::layoutChanged,this,&WindowFolderTabs::synchronizeConnection);
}
WindowFolderTabs::~WindowFolderTabs(){
    if(m_bar)m_bar->setFileDropHandler({});cancelActivation();unbind();
    if(!m_persistent){
        for(const auto &state:m_states)if(!state.tabCacheToken.isEmpty())m_retiredTokens.insert(state.tabCacheToken);
        if(m_mergePending&&m_mergeTarget)m_mergeTarget->m_retiredTokens.unite(m_retiredTokens);
        else for(const auto &token:std::as_const(m_retiredTokens))FolderTabCache::removeAsync(token);
    }
}
TitleTabBar *WindowFolderTabs::bar()const{return m_bar.data();}
WindowFolderTabs *WindowFolderTabs::forBrowser(FileBrowser *browser){
    if(!browser)return nullptr;auto *window=qobject_cast<FramelessWindow *>(browser->window());if(!window)return nullptr;
    auto *tabs=window->findChild<WindowFolderTabs *>("windowFolderTabs",Qt::FindDirectChildrenOnly);
    if(!tabs){const QPointer<FileBrowser> owner=browser;tabs=new WindowFolderTabs(window,[owner]{return owner.data();});}
    tabs->bind(browser);return tabs;
}
void WindowFolderTabs::ensureTabIds(){
    QSet<quint64> used;for(auto &state:m_states){if(!state.runtimeTabId||used.contains(state.runtimeTabId))state.runtimeTabId=nextRuntimeTabId();used.insert(state.runtimeTabId);}
}
bool WindowFolderTabs::queueSnapshotCapture(const FileBrowser::State &state,LocalFiles *source){
    if(!source||!state.runtimeTabId||(!source->snapshotCaptureSlotsFull()&&m_liveCaptures<4)||!fullyLoaded(source,state))return false;
    auto pendingState=state;pendingState.rows.reset();
    const auto overflow=[&]{if(!m_overflowCaptures.contains(state.runtimeTabId))m_overflowCaptureOrder.append(state.runtimeTabId);
        m_overflowCaptures.insert(state.runtimeTabId,source);m_overflowKeys.insert(state.runtimeTabId,presentationKey(state));watchPendingCaptureModel(source);return true;};
    if(m_overflowCaptures.contains(state.runtimeTabId)){
        if(m_overflowCaptures.value(state.runtimeTabId)==source&&m_overflowKeys.value(state.runtimeTabId)==presentationKey(state))return true;
        discardQueuedCapture(state.runtimeTabId);
    }
    auto found=m_pendingCaptures.find(state.runtimeTabId);
    if(found!=m_pendingCaptures.end()){
        if(found->source==source&&LocalFiles::pathIdentity(found->state.directory)==LocalFiles::pathIdentity(state.directory)&&found->state.expanded==state.expanded){found->state=pendingState;return true;}
        const auto replacement=m_pendingCaptures.size()<4&&m_overflowPins.isEmpty()?source->retainPendingSnapshotDirectories(state.directory,state.expanded,this):0;
        if(!replacement){discardQueuedCapture(state.runtimeTabId);return overflow();}
        discardQueuedCapture(state.runtimeTabId);m_pendingCaptures.insert(state.runtimeTabId,{pendingState,source,replacement});m_pendingCaptureOrder.append(state.runtimeTabId);return true;
    }
    const auto lease=m_pendingCaptures.size()<4&&m_overflowPins.isEmpty()?source->retainPendingSnapshotDirectories(state.directory,state.expanded,this):0;
    if(!lease){if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-overflow queued id=%llu live=%d pinned=%d",state.runtimeTabId,m_liveCaptures,int(m_pendingCaptures.size()));return overflow();}
    m_pendingCaptures.insert(state.runtimeTabId,{pendingState,source,lease});m_pendingCaptureOrder.append(state.runtimeTabId);
    watchPendingCaptureModel(source);return true;
}
void WindowFolderTabs::watchPendingCaptureModel(LocalFiles *source){
    if(!source)return;
    const QPointer<WindowFolderTabs> owner=this;const QPointer<LocalFiles> model=source;
    if(!m_pendingMonitoredModels.contains(source)){
        m_pendingMonitoredModels.insert(source);const auto changed=[owner,model]{if(!owner||!model||owner->m_pendingRecheckQueued.contains(model))return;
            owner->m_pendingRecheckQueued.insert(model);QMetaObject::invokeMethod(owner,[owner,model]{if(!owner)return;if(model)owner->m_pendingRecheckQueued.remove(model);if(model)owner->drainSnapshotCaptures(model);},Qt::QueuedConnection);};
        connect(source,&LocalFiles::snapshotLeaseAvailable,this,changed);
        connect(source,&QAbstractItemModel::rowsInserted,this,changed);
        connect(source,&QAbstractItemModel::rowsRemoved,this,changed);
        connect(source,&QAbstractItemModel::modelReset,this,changed);
        connect(source,&FileDirectoryModel::directoryLoaded,this,[changed](const QString &){changed();});
        connect(source,&QObject::destroyed,this,[owner,source]{if(owner){owner->m_pendingMonitoredModels.remove(source);owner->m_pendingRecheckQueued.remove(source);
            if(owner->m_browser)owner->adoptUnboundOverflow(owner->m_browser->localFiles());}});
    }
}
void WindowFolderTabs::adoptUnboundOverflow(LocalFiles *source){
    if(!source)return;bool adopted=false;for(auto it=m_overflowCaptures.begin();it!=m_overflowCaptures.end();++it)if(!it.value()){
        disconnect(m_overflowReadConnections.take(it.key()));m_overflowReadGenerations.remove(it.key());m_overflowReads.remove(it.key());m_overflowPins.remove(it.key());it.value()=source;adopted=true;}
    if(adopted){watchPendingCaptureModel(source);const QPointer<WindowFolderTabs> owner=this;const QPointer<LocalFiles> model=source;
        QMetaObject::invokeMethod(this,[owner,model]{if(owner&&model)owner->drainSnapshotCaptures(model);},Qt::QueuedConnection);}
}
void WindowFolderTabs::discardQueuedCapture(quint64 tabId){
    const auto model=m_overflowCaptures.take(tabId);const auto pin=m_overflowPins.take(tabId);
    m_overflowVerified.remove(tabId);
    disconnect(m_overflowReadConnections.take(tabId));m_overflowReadGenerations.remove(tabId);m_overflowKeys.remove(tabId);
    m_overflowReads.remove(tabId);m_overflowCaptureOrder.removeAll(tabId);if(model&&pin){model->releasePendingSnapshotDirectories(pin);
        const QPointer<WindowFolderTabs> owner=this;const auto models=m_pendingMonitoredModels;for(auto *candidate:models){const QPointer<LocalFiles> guard=candidate;
            QMetaObject::invokeMethod(this,[owner,guard]{if(owner&&guard)owner->drainSnapshotCaptures(guard);},Qt::QueuedConnection);}}
    auto found=m_pendingCaptures.find(tabId);if(found==m_pendingCaptures.end())return;
    const auto pending=*found;m_pendingCaptures.erase(found);m_pendingCaptureOrder.removeAll(tabId);
    if(pending.source)pending.source->releasePendingSnapshotDirectories(pending.lease);
}
void WindowFolderTabs::deferSnapshotCapture(quint64 tabId,LocalFiles *source){
    if(!tabId||!source||m_retryingTabCaptures.contains(tabId))return;
    m_retryingTabCaptures.insert(tabId);const QPointer<WindowFolderTabs> owner=this;const QPointer<LocalFiles> model=source;
    QMetaObject::invokeMethod(this,[owner,model,tabId]{if(!owner)return;owner->m_retryingTabCaptures.remove(tabId);
        if(model)for(const auto &state:owner->m_states)if(state.runtimeTabId==tabId){
            if(!owner->startSnapshotCapture(state,model)&&!owner->queueSnapshotCapture(state,model)&&fullyLoaded(model,state)){
                qWarning("folder-tab-snapshot-failed stage=deferred-admission");owner->m_failedTabCaptures.insert(tabId);}
            break;}
        if(owner->m_exitPreparing&&owner->m_snapshotCaptures.isEmpty()&&owner->m_snapshotChecks.isEmpty())owner->finishExitPreparation();
    },Qt::QueuedConnection);
}
void WindowFolderTabs::drainSnapshotCaptures(LocalFiles *source){
    if(!source||source->structuralChangeInProgress())return;
    if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-overflow drain live=%d pinned=%d overflow=%d full=%d",m_liveCaptures,int(m_pendingCaptures.size()),int(m_overflowCaptures.size()),int(source->snapshotCaptureSlotsFull()));
    bool rejected=false;const auto pendingOrder=m_pendingCaptureOrder;for(const auto id:pendingOrder){const auto found=m_pendingCaptures.constFind(id);
        if(found!=m_pendingCaptures.cend()&&found->source==source&&!source->pendingSnapshotLeaseValid(found->lease)){discardQueuedCapture(id);m_failedTabCaptures.insert(id);rejected=true;}}
    while(!source->pendingSnapshotBudgetValid()){
        quint64 victim=0;for(auto it=m_pendingCaptureOrder.crbegin();it!=m_pendingCaptureOrder.crend();++it){const auto found=m_pendingCaptures.constFind(*it);if(found!=m_pendingCaptures.cend()&&found->source==source){victim=*it;break;}}
        if(!victim)break;discardQueuedCapture(victim);m_failedTabCaptures.insert(victim);rejected=true;
    }
    if(rejected){qWarning("folder-tab-snapshot-failed stage=pending-budget");
        if(m_window&&!m_exitPreparing)AppToast::show(m_window,QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25"),AppToast::Level::Error);}
    const auto order=m_pendingCaptureOrder;for(const auto id:order){if(source->snapshotCaptureSlotsFull()||m_liveCaptures>=4)break;
        const auto found=m_pendingCaptures.constFind(id);if(found==m_pendingCaptures.cend()||found->source!=source)continue;
        FileBrowser::State latest;bool exists=false;for(const auto &state:m_states)if(state.runtimeTabId==id){latest=state;exists=true;break;}
        if(!exists){discardQueuedCapture(id);continue;}
        if(LocalFiles::pathIdentity(latest.directory)!=LocalFiles::pathIdentity(found->state.directory)||latest.expanded!=found->state.expanded){discardQueuedCapture(id);m_failedTabCaptures.insert(id);continue;}
        const bool admitted=startSnapshotCapture(latest,source);discardQueuedCapture(id);if(!admitted)m_failedTabCaptures.insert(id);
    }
    const auto overflow=m_overflowCaptureOrder;for(const auto id:overflow){if(source->snapshotCaptureSlotsFull()||m_liveCaptures>=4)break;
        if(m_overflowCaptures.value(id)!=source)continue;FileBrowser::State latest;bool exists=false;
        for(const auto &state:m_states)if(state.runtimeTabId==id){latest=state;exists=true;break;}
        if(!exists){discardQueuedCapture(id);continue;}
        if(fullyLoaded(source,latest)&&m_overflowVerified.contains(id)){const bool admitted=startSnapshotCapture(latest,source);if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-overflow admitted id=%llu result=%d",id,int(admitted));if(!admitted)m_unsavedSnapshotCaptures.insert(id);discardQueuedCapture(id);}
        else if(!m_overflowReads.contains(id)){
            if(!m_overflowPins.contains(id)){if(!m_pendingCaptures.isEmpty()||!m_overflowPins.isEmpty())continue;const auto pin=source->retainPendingSnapshotDirectories(latest.directory,latest.expanded,this,false);if(!pin)continue;m_overflowPins.insert(id,pin);}
            QString missing=latest.directory;if(m_overflowVerified.contains(id)&&source->isDirectoryLoaded(missing)){auto expanded=latest.expanded.values();std::sort(expanded.begin(),expanded.end(),[](const QString &a,const QString &b){return a.size()==b.size()?a<b:a.size()<b.size();});
                for(const auto &path:expanded)if(!source->isDirectoryLoaded(path)){missing=path;break;}}
            if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-overflow reload id=%llu",id);m_overflowReads.insert(id,missing);
            const auto generation=++m_nextOverflowReadGeneration;m_overflowReadGenerations.insert(id,generation);const QPointer<WindowFolderTabs> owner=this;const QPointer<LocalFiles> model=source;
            m_overflowReadConnections.insert(id,connect(source,&LocalFiles::directoryReloaded,this,[owner,model,id,generation,missing](const QString &path,bool success,int){
                if(!owner||!model||owner->m_overflowCaptures.value(id)!=model||owner->m_overflowReadGenerations.value(id)!=generation||
                   LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(missing))return;
                disconnect(owner->m_overflowReadConnections.take(id));owner->m_overflowReadGenerations.remove(id);owner->m_overflowReads.remove(id);
                if(!success){owner->m_unsavedSnapshotCaptures.insert(id);owner->discardQueuedCapture(id);}
                else {owner->m_overflowVerified.insert(id);owner->drainSnapshotCaptures(model);}
            }));source->reloadDirectory(missing,false,true,false);}
    }
    releaseRetiredSnapshotModel();if(m_exitPreparing&&m_pendingCaptures.isEmpty()&&m_snapshotCaptures.isEmpty()&&m_snapshotChecks.isEmpty())finishExitPreparation();
}
bool WindowFolderTabs::startSnapshotCapture(const FileBrowser::State &state,LocalFiles *source,const char **reason,bool allowRetry){
    if(reason)*reason="invalid-state";if(!source||!state.runtimeTabId)return false;
    if(!source->snapshotReconciliationReady(state.directory,state.expanded)){if(reason)*reason="reconciliation-pending";return false;}
    int captureIndex=-1;for(int i=0;i<m_states.size();++i)if(m_states[i].runtimeTabId==state.runtimeTabId){captureIndex=i;break;}
    if(captureIndex<0)return false;
            const auto tabId=state.runtimeTabId;const auto previousCapture=m_captureById.take(tabId);
            if(!previousCapture.isEmpty()){if(auto old=m_snapshotCaptures.take(previousCapture))delete old.data();FolderTabCache::removeAsync(previousCapture);releaseSnapshotMetadata(previousCapture);releaseRetiredSnapshotModel();}
            if(m_liveCaptures>=4){if(reason)*reason="owner-capture-limit";return false;}
            if(auto *capture=LocalFileSnapshotCapture::create(source,state.directory,state.expanded,this,reason)){
                ++m_liveCaptures;const QPointer<WindowFolderTabs> captureOwner=this;
                connect(capture,&QObject::destroyed,this,[captureOwner]{if(!captureOwner)return;--captureOwner->m_liveCaptures;
                    const auto models=captureOwner->m_pendingMonitoredModels;for(auto *model:models){const QPointer<LocalFiles> guard=model;
                        QMetaObject::invokeMethod(captureOwner,[captureOwner,guard]{if(captureOwner&&guard)captureOwner->drainSnapshotCaptures(guard);},Qt::QueuedConnection);}});
                const auto tabRevision=++m_captureRevisions[tabId];const auto contentRevision=m_contentRevisions.value(tabId);
                const auto previousToken=state.tabCacheToken;
                const auto token=FolderTabCache::createToken();if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-capture admitted token=%s",qPrintable(token));
                m_captureById.insert(tabId,token);
                invalidateSnapshot(token);const auto captureRevision=m_snapshotRevisions.value(token);
                m_snapshotChecks.remove(token);
                m_snapshotCaptures.insert(token,capture);const QPointer<LocalFileSnapshotCapture> producer=capture;const QPointer<WindowFolderTabs> owner=this;
                const auto finish=[owner,producer,token,tabId,tabRevision](bool usable,bool deferRelease=false){
                    if(owner&&owner->m_snapshotCaptures.value(token)==producer){
                        if(usable)owner->m_failedSnapshotTokens.remove(token);else qWarning("folder-tab-snapshot-failed stage=capture-or-fallback invalidated=%d",producer&&producer->invalidated());
                        if(owner->m_captureRevisions.value(tabId)==tabRevision){if(usable){owner->m_failedTabCaptures.remove(tabId);owner->m_unsavedSnapshotCaptures.remove(tabId);}else owner->m_failedTabCaptures.insert(tabId);}
                        owner->m_snapshotCaptures.remove(token);
                        if(owner->m_captureById.value(tabId)==token)owner->m_captureById.remove(tabId);
                        if(!usable)owner->releaseSnapshotMetadata(token);
                        if(!deferRelease)owner->releaseRetiredSnapshotModel();
                        if(!deferRelease&&owner->m_exitPreparing&&owner->m_snapshotCaptures.isEmpty()&&owner->m_snapshotChecks.isEmpty())owner->finishExitPreparation();
                    }
                    if(producer)producer->deleteLater();
                };
                const auto expectedState=presentationKey(state);auto snapshotState=state;snapshotState.tabPresentation.clear();snapshotState.rows.reset();
                int otherPresentationBytes=0;for(int i=0;i<m_states.size();++i)if(i!=captureIndex)otherPresentationBytes+=m_states[i].tabPresentation.size();
                const int screenBudget=qMax(0,qMin(tabPresentationBytes,totalPresentationBytes-otherPresentationBytes));
                const auto compact=std::make_shared<TabCompactSnapshot>(state.directory);
                FolderTabCache::WriteObserver observer;
                observer.chunk=[compact](const QByteArray &chunk){return compact->append(chunk);};
                observer.failed=[compact]{if(!compact->oversized)compact->invalid=true;};
                observer.finished=[compact,directory=state.directory,expanded=state.mode==FileBrowser::Mode::Tree?state.expanded:QSet<QString>{},anchor=state.scrollIdentity,token,expectedState,screenBudget]{
                    const auto rows=compact->decoder->finish();compact->decoder.reset();if(!rows){compact->invalid=true;return;}compact->rows=rows;
                    compact->bytes=FileStartupSnapshot::compactFromRows(rows,directory,expanded,anchor,token,expectedState,screenBudget);compact->finished=true;
                };
                const QPointer<LocalFiles> captureSource=source;
                const auto writer=m_snapshotWriter?m_snapshotWriter:SnapshotWriter(FolderTabCache::writeChunksAsync);
                writer(token,producer,[producer](QByteArray *chunk){return producer?producer->next(chunk):FolderTabCache::ChunkResult::Error;},
                     [owner,producer,captureSource,token,previousToken,tabId,tabRevision,contentRevision,expectedState,snapshotState,directory=state.directory,finish,captureRevision,compact,allowRetry](bool success)mutable{
                        if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-capture write-result token=%s success=%d valid-producer=%d invalidated=%d",qPrintable(token),int(success),int(bool(producer)),int(producer&&producer->invalidated()));
                        if(success&&producer&&!producer->invalidated()&&!compact->invalid&&(compact->finished||compact->oversized)){
                            snapshotState.tabPresentation=compact->bytes;
                            int matching=-1;if(owner&&owner->m_captureRevisions.value(tabId)==tabRevision&&owner->m_contentRevisions.value(tabId)==contentRevision)for(int i=0;i<owner->m_states.size();++i)
                                if(owner->m_states[i].runtimeTabId==tabId&&owner->m_states[i].tabCacheToken==previousToken&&presentationKey(owner->m_states[i])==expectedState){matching=i;break;}
                            const bool current=matching>=0;
                            if(current){int used=0;for(int i=0;i<owner->m_states.size();++i)if(i!=matching)used+=owner->m_states[i].tabPresentation.size();
                                if(snapshotState.tabPresentation.size()>totalPresentationBytes-used)snapshotState.tabPresentation.clear();
                                auto &state=owner->m_states[matching];const bool wasStale=state.tabCacheStale;const auto previousPresentation=state.tabPresentation;state.tabCacheToken=token;state.tabCacheStale=false;state.tabPresentation=snapshotState.tabPresentation;snapshotState.tabCacheStale=false;
                                auto committed=encode(snapshotState);committed.insert("cacheToken",token);owner->m_committedSnapshotStates.insert(token,committed);
                                if(!owner->persist()){state.tabCacheToken=previousToken;state.tabCacheStale=wasStale;state.tabPresentation=previousPresentation;owner->m_committedSnapshotStates.remove(token);FolderTabCache::removeAsync(token);finish(false);return;}
                                if(!previousToken.isEmpty())owner->retireToken(previousToken);
                            }else FolderTabCache::removeAsync(token);
                            finish(current);if(current&&owner&&owner->m_snapshotRevisions.value(token)==captureRevision){owner->m_snapshotUnavailable.remove(token);if(compact->rows)owner->retainTabRows(token,compact->rows,compact->inputBytes,captureRevision);else owner->preloadSnapshot(token,directory,captureRevision);}return;
                        }
                        if(owner)owner->m_snapshotUnavailable.insert(token,captureRevision);
                        FolderTabCache::removeAsync(token);
                        // An invalidated capture must not pair its old compact
                        // frame with a restarted producer's newer rows.
                        bool retry=false;
                         if(allowRetry&&owner&&producer&&producer->invalidated()&&captureSource&&owner->m_captureRevisions.value(tabId)==tabRevision)
                            for(const auto &candidate:owner->m_states)if(candidate.runtimeTabId==tabId&&candidate.tabCacheToken==previousToken){retry=true;break;}
                        if(retry){owner->m_retryingTabCaptures.insert(tabId);QObject::connect(producer,&QObject::destroyed,owner,[owner,captureSource,previousToken,tabId,tabRevision]{
                            if(!owner)return;bool restarted=false;
                            if(captureSource&&owner->m_captureRevisions.value(tabId)==tabRevision)
                                 for(const auto &candidate:owner->m_states)if(candidate.runtimeTabId==tabId&&candidate.tabCacheToken==previousToken){restarted=owner->startSnapshotCapture(candidate,captureSource,nullptr,false);break;}
                            owner->m_retryingTabCaptures.remove(tabId);
                            owner->releaseRetiredSnapshotModel();if(!restarted&&owner->m_exitPreparing&&owner->m_snapshotCaptures.isEmpty()&&owner->m_snapshotChecks.isEmpty())owner->finishExitPreparation();
                        });}
                        finish(false,retry);
                    },std::move(observer));
                return true;
            }
    return false;
}
void WindowFolderTabs::capture(bool retainQuery,quint64 protectedRecoveryId){
    if(m_exitPreparing||m_exitPrepared)protectedRecoveryId=0;
    const auto recoveryId=m_legacyRecovery?m_legacyRecoveryId:m_legacyRecoveryResumeId;
    if(!protectedRecoveryId&&!m_exitPreparing&&!m_exitPrepared&&recoveryId&&m_current>=0&&m_current<m_states.size()&&m_browser&&
       m_states[m_current].runtimeTabId==recoveryId&&
       LocalFiles::pathIdentity(m_browser->directory())==LocalFiles::pathIdentity(m_states[m_current].directory))
        protectedRecoveryId=recoveryId;
    if(!protectedRecoveryId||recoveryId!=protectedRecoveryId)cancelLegacyRecovery(true);
    ensureTabIds();
    const int captureIndex=m_viewIndex>=0?m_viewIndex:m_current;
    if(m_exitPrepared||!m_browser||captureIndex<0||captureIndex>=m_states.size())return;
    auto state=m_browser->retainedState();state.rows.reset();state.tabProjection.clear();state.tabProjectionFresh=false;state.tabProjectionProvisional=false;state.runtimeTabId=m_states[captureIndex].runtimeTabId;
    const auto &previous=m_states[captureIndex];
    const bool same=LocalFiles::pathIdentity(state.directory)==LocalFiles::pathIdentity(previous.directory);
    // A hidden browser returns its last checkpoint, including the checkpoint
    // taken immediately before tray hide. Do not replace it with the tab record.
    if(!same&&m_activationContext)return;
    if(!same&&!previous.tabCacheToken.isEmpty())retireToken(previous.tabCacheToken);
    state.tabCacheToken=same?previous.tabCacheToken:QString();
    state.tabCacheStale=same&&previous.tabCacheStale;
    state.tabRootRemoved=same&&previous.tabRootRemoved;
    if(same&&previous.rows&&(!state.tabCacheStale||previous.tabProjectionFresh||previous.tabProjectionProvisional)){
        const auto key=(previous.tabProjectionFresh||previous.tabProjectionProvisional)?m_tabProjectionTokens.value(state.runtimeTabId):state.tabCacheToken;const auto retained=m_decodedSnapshots.constFind(key);
        if(retained!=m_decodedSnapshots.cend()&&(previous.tabProjectionFresh||previous.tabProjectionProvisional||retained->revision==m_snapshotRevisions.value(state.tabCacheToken))&&retained->rows==previous.rows&&
           LocalFileSnapshot::completeForPresentation(previous.rows,state.directory,state.expanded,state.scrollIdentity)){state.rows=previous.rows;state.tabProjection=previous.tabProjection;state.tabProjectionFresh=previous.tabProjectionFresh;state.tabProjectionProvisional=previous.tabProjectionProvisional;}
    }
    if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-capture current=%d same-state=%d token=%s captures=%d view=%d same-root=%d loaded=%d pending=%d",captureIndex,int(same),qPrintable(state.tabCacheToken),int(m_snapshotCaptures.size()),int(bool(m_browser->activeView())),int(m_browser->activeView()&&LocalFiles::pathIdentity(m_browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(state.directory)),int(m_browser->localFiles()&&m_browser->localFiles()->isDirectoryLoaded(state.directory)),int(m_browser->presentationPending()));
    if(state.query.isEmpty()&&!state.starredOnly&&state.filterType==0&&state.dateFrom.isEmpty()&&state.dateTo.isEmpty()){
        if(m_browser->localFiles()&&m_browser->activeView()&&
           LocalFiles::pathIdentity(m_browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(state.directory)){
            const bool structural=m_browser->localFiles()->structuralChangeInProgress();
            if(structural)deferSnapshotCapture(state.runtimeTabId,m_browser->localFiles());
            const char *reason=structural?"structural-change":"unknown";const bool admitted=!structural&&startSnapshotCapture(state,m_browser->localFiles(),&reason);
            const bool queued=structural||(!admitted&&queueSnapshotCapture(state,m_browser->localFiles()));
            if(!admitted&&!queued&&fullyLoaded(m_browser->localFiles(),state)){
                qWarning("folder-tab-snapshot-failed stage=admission reason=%s slots-full=%d has-fallback=%d",reason,int(m_browser->localFiles()->snapshotCaptureSlotsFull()),int(!state.tabCacheToken.isEmpty()));m_failedTabCaptures.insert(state.runtimeTabId);}
            if(!admitted&&(!queued||m_exitPreparing)&&!state.tabCacheToken.isEmpty()&&!m_snapshotCaptures.value(state.tabCacheToken)){
                const auto token=state.tabCacheToken;
                if(!token.isEmpty()&&!m_snapshotChecks.contains(token)){
                    m_snapshotChecks.insert(token);auto decoder=std::make_shared<LocalFileSnapshotChunkDecoder>(state.directory);const QPointer<WindowFolderTabs> owner=this;
                    FolderTabCache::readChunksAsync(token,this,[decoder](const QByteArray &chunk){return decoder->append(chunk);},[owner,token,decoder](bool okay){
                        if(!owner)return;const bool usable=okay&&bool(decoder->finish());
                        const auto finish=[owner,token](bool usable,bool missing){
                            if(!owner||!owner->m_snapshotChecks.remove(token))return;
                            const bool referenced=std::any_of(owner->m_states.cbegin(),owner->m_states.cend(),[&](const FileBrowser::State &state){return state.tabCacheToken==token;});
                            if(!referenced){owner->m_failedSnapshotTokens.remove(token);if(owner->m_exitPreparing&&owner->m_snapshotCaptures.isEmpty()&&owner->m_snapshotChecks.isEmpty())owner->finishExitPreparation();return;}
                            if(usable||missing){
                                owner->m_failedSnapshotTokens.remove(token);
                                if(usable){auto record=owner->m_committedSnapshotStates.constFind(token);FileBrowser::State committed;
                                    const bool known=record!=owner->m_committedSnapshotStates.cend()&&decode(*record,committed);
                                    for(const auto &state:owner->m_states)if(state.tabCacheToken==token&&owner->m_failedTabCaptures.contains(state.runtimeTabId)){
                                        owner->m_failedTabCaptures.remove(state.runtimeTabId);
                                        if(state.tabCacheStale||!known||presentationKey(committed)!=presentationKey(state))owner->m_unsavedSnapshotCaptures.insert(state.runtimeTabId);
                                        else owner->m_unsavedSnapshotCaptures.remove(state.runtimeTabId);}}
                                if(missing){
                                    for(const auto &state:std::as_const(owner->m_states))if(state.tabCacheToken==token){owner->discardQueuedCapture(state.runtimeTabId);owner->m_unsavedSnapshotCaptures.insert(state.runtimeTabId);}
                                    QList<int> cleared;for(int i=0;i<owner->m_states.size();++i)if(owner->m_states[i].tabCacheToken==token){cleared.append(i);owner->m_states[i].tabCacheToken.clear();}
                                    if(!owner->persist()){
                                        for(int i:cleared)owner->m_states[i].tabCacheToken=token;owner->m_failedSnapshotTokens.insert(token);
                                        if(owner->m_exitPreparing)owner->abortExitPreparation();
                                        else if(owner->m_window)AppToast::show(owner->m_window,QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25"),AppToast::Level::Error);
                                        return;
                                    }
                                    FolderTabCache::removeAsync(token);
                                }
                            }else{
                                qWarning("folder-tab-snapshot-failed stage=existing-fallback-unreadable");owner->m_failedSnapshotTokens.insert(token);
                                if(owner->m_exitPreparing){owner->abortExitPreparation();return;}
                                if(owner->m_window&&!owner->m_exitPreparing)AppToast::show(owner->m_window,QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25"),AppToast::Level::Error);
                            }
                            if(owner->m_exitPreparing&&owner->m_snapshotCaptures.isEmpty()&&owner->m_snapshotChecks.isEmpty())owner->finishExitPreparation();
                        };
                        if(usable)QMetaObject::invokeMethod(owner,[finish]{finish(true,false);},Qt::QueuedConnection);
                        else FolderTabCache::isMissingAsync(token,owner,[finish](bool missing){finish(false,missing);});
                    });
                }
            }
        }
    }
    state.tabPresentation=LocalFiles::pathIdentity(state.directory)==LocalFiles::pathIdentity(m_states[captureIndex].directory)?m_states[captureIndex].tabPresentation:QByteArray();
    if(!state.tabPresentation.isEmpty()){
        const auto saved=FileStartupSnapshot::decodeTabSnapshot(state.tabPresentation).value("tabViewKey").toByteArray();
        if((saved.isEmpty()?presentationKey(previous):saved)!=presentationKey(state))state.tabPresentation.clear();
    }
    if(state.tabCacheToken.isEmpty()&&m_browser->localFiles()&&m_browser->activeView()&&!m_browser->presentationPending()&&
       LocalFiles::pathIdentity(m_browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(state.directory)&&
       state.query.isEmpty()&&!state.starredOnly&&state.filterType==0&&state.dateFrom.isEmpty()&&state.dateTo.isEmpty()){
        auto snapshot=FileStartupSnapshot::capture(m_browser->localFiles(),m_browser->activeView(),state.directory,state.tileZoom,true);
        if(!snapshot.isEmpty()){
            snapshot.insert("tabViewKey",QString::fromLatin1(presentationKey(state)));
            const auto bytes=FileStartupSnapshot::encodeTabSnapshot(snapshot);int other=0;
            for(int i=0;i<m_states.size();++i)if(i!=captureIndex)other+=m_states[i].tabPresentation.size();
            if(!bytes.isEmpty()&&bytes.size()<=tabPresentationBytes&&bytes.size()<=totalPresentationBytes-other)state.tabPresentation=bytes;
        }
    }
    if(!retainQuery)state.searchResults.reset();
    m_states[captureIndex]=std::move(state);
    const auto id=m_states[captureIndex].runtimeTabId;m_liveTabRetentionOrder.removeAll(id);m_liveTabRetentionOrder.append(id);refreshLiveTabRetention(m_browser->localFiles());
}
void WindowFolderTabs::queueActivePresentation(){
    FRAME_SCREEN_MARK(Signal);
#ifdef FRAME_FIRST_SCREEN_PROFILE
    if(FirstScreenProfile::suppressActiveCapture){FRAME_SCREEN_MARK(Suppressed);return;}
#endif
    if(m_screenQueued){FRAME_SCREEN_MARK(Coalesced);m_screenAgain=true;return;}
    if(!m_browser||m_switching||m_viewIndex<0||m_viewIndex!=m_current||m_viewIndex>=m_states.size())return;
    const int index=m_viewIndex;const auto generation=m_activationGeneration;const QPointer<FileBrowser> browser=m_browser;
    const QPointer<QAbstractItemView> view=browser->activeView();if(!view)return;m_screenQueued=true;
    QMetaObject::invokeMethod(this,[this,browser,view,index,generation]{
        FRAME_SCREEN_SCOPE(profileQueue,Queue);
        m_screenQueued=false;if(std::exchange(m_screenAgain,false)){FRAME_SCREEN_MARK(Followup);QMetaObject::invokeMethod(this,&WindowFolderTabs::queueActivePresentation,Qt::QueuedConnection);}
        if(!browser||browser!=m_browser||!view||view!=browser->activeView()||m_switching||m_exitPrepared||
           generation!=m_activationGeneration||index!=m_viewIndex||index!=m_current||index<0||index>=m_states.size()||
           browser->presentationPending()||browser->tabScreenGeometryTransient()||!browser->localFiles())return;
        const auto state=[&]{FRAME_SCREEN_SCOPE(profileState,State);return browser->retainedState();}();
        if(LocalFiles::pathIdentity(state.directory)!=LocalFiles::pathIdentity(m_states[index].directory)||
           LocalFiles::pathIdentity(view->rootIndex().data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(state.directory)||
           !state.query.isEmpty()||state.starredOnly||state.filterType||!state.dateFrom.isEmpty()||!state.dateTo.isEmpty())return;
        if(!m_states[index].tabCacheToken.isEmpty())return;
        auto snapshot=FileStartupSnapshot::capture(browser->localFiles(),view,state.directory,state.tileZoom,true);if(snapshot.isEmpty())return;
        snapshot.insert("tabViewKey",QString::fromLatin1(presentationKey(state)));const auto bytes=FileStartupSnapshot::encodeTabSnapshot(snapshot);
        int other=0;for(int i=0;i<m_states.size();++i)if(i!=index)other+=m_states[i].tabPresentation.size();
        if(!bytes.isEmpty()&&bytes.size()<=tabPresentationBytes&&bytes.size()<=totalPresentationBytes-other){
            m_states[index].tabPresentation=bytes;m_states[index].scroll=state.scroll;
            m_states[index].scrollIdentity=state.scrollIdentity;m_states[index].scrollOffset=state.scrollOffset;
        }
    },Qt::QueuedConnection);
}
void WindowFolderTabs::prepareExit(std::function<void()> complete){
    if(complete)m_exitWaiters.append(std::move(complete));
    if(m_exitPrepared){auto waiters=std::move(m_exitWaiters);m_exitWaiters.clear();for(auto &ready:waiters)if(ready)ready();return;}
    if(m_exitPreparing)return;m_exitPreparing=true;++m_exitGeneration;
    if(!m_browser||m_current<0||m_current>=m_states.size()){if(m_snapshotCaptures.isEmpty())finishExitPreparation();return;}
    auto token=m_states[m_current].tabCacheToken;
    if(token.isEmpty()||!m_snapshotCaptures.value(token)){
        capture();if(m_current>=0&&m_current<m_states.size())token=m_states[m_current].tabCacheToken;
    }
    if(!persist()){qWarning("folder-tab-exit-failed stage=submit");abortExitPreparation();return;}
    if(m_snapshotCaptures.isEmpty())finishExitPreparation();
}
void WindowFolderTabs::finishExitPreparation(){
    if(!m_exitPreparing||!m_snapshotCaptures.isEmpty()||!m_pendingCaptures.isEmpty()||!m_retryingTabCaptures.isEmpty()||!m_snapshotChecks.isEmpty()||m_manifestFlushing||m_recoveryImportActive)return;
    for(const auto &state:m_states){
        if(!m_failedSnapshotTokens.contains(state.tabCacheToken)&&!m_failedTabCaptures.contains(state.runtimeTabId))continue;
        const auto id=state.runtimeTabId;const auto token=state.tabCacheToken;
        if(token.isEmpty()){m_failedTabCaptures.remove(id);m_unsavedSnapshotCaptures.insert(id);continue;}
        if(m_exitSnapshotChecks.contains(token))continue;
        const auto generation=m_exitGeneration;m_exitSnapshotChecks.insert(token,generation);
        auto decoder=std::make_shared<LocalFileSnapshotChunkDecoder>(state.directory);const QPointer<WindowFolderTabs> owner=this;
        const auto reader=m_exitSnapshotReader?m_exitSnapshotReader:SnapshotReader(FolderTabCache::readChunksAsync);
        reader(token,this,[decoder](const QByteArray &chunk){return decoder->append(chunk);},[owner,decoder,token,generation](bool okay){
            if(!owner||owner->m_exitSnapshotChecks.value(token)!=generation)return;
            owner->m_exitSnapshotChecks.remove(token);
            if(!owner->m_exitPreparing||owner->m_exitGeneration!=generation)return;
            const bool valid=okay&&bool(decoder->finish());
            for(const auto &current:owner->m_states)if(current.tabCacheToken==token&&
                    (owner->m_failedTabCaptures.contains(current.runtimeTabId)||owner->m_failedSnapshotTokens.contains(token))){
                // An authenticated old snapshot does not prove directory contents are current.
                owner->m_unsavedSnapshotCaptures.insert(current.runtimeTabId);
                owner->m_failedTabCaptures.remove(current.runtimeTabId);
            }
            Q_UNUSED(valid);owner->m_failedSnapshotTokens.remove(token);owner->finishExitPreparation();
        },{});
    }
    if(!m_exitSnapshotChecks.isEmpty())return;
    const auto overflow=m_overflowCaptureOrder;for(const auto id:overflow){m_unsavedSnapshotCaptures.insert(id);discardQueuedCapture(id);}
    if(!m_unsavedSnapshotCaptures.isEmpty()){qWarning("folder-tab-snapshot-failed stage=overflow-unavailable count=%d",int(m_unsavedSnapshotCaptures.size()));
        if(m_window)AppToast::show(m_window,QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25"),AppToast::Level::Error);m_unsavedSnapshotCaptures.clear();}
    for(const auto &state:m_states)if(m_failedSnapshotTokens.contains(state.tabCacheToken)||m_failedTabCaptures.contains(state.runtimeTabId)){qWarning("folder-tab-exit-failed stage=snapshot token-failed=%d capture-failed=%d has-fallback=%d",int(m_failedSnapshotTokens.contains(state.tabCacheToken)),int(m_failedTabCaptures.contains(state.runtimeTabId)),int(!state.tabCacheToken.isEmpty()));abortExitPreparation();return;}
    const auto finish=[owner=QPointer<WindowFolderTabs>(this),generation=m_exitGeneration](bool success){
        if(!owner||!owner->m_exitPreparing||owner->m_exitGeneration!=generation)return;owner->m_manifestFlushing=false;
        if(!success){qWarning("folder-tab-exit-failed stage=manifest-flush conflict=%d",owner->m_manifest&&owner->m_manifest->lastConflict());if(owner->m_manifest&&owner->m_manifest->lastConflict())owner->saveConflictRecovery();else owner->abortExitPreparation();return;}
        if(!owner->m_snapshotCaptures.isEmpty()||!owner->m_snapshotChecks.isEmpty()||(owner->m_manifest&&!owner->m_manifest->idle())){owner->finishExitPreparation();return;}
        owner->m_exitPreparing=false;owner->m_exitPrepared=true;auto waiters=std::move(owner->m_exitWaiters);owner->m_exitWaiters.clear();
        for(auto &ready:waiters){if(ready)ready();if(!owner)return;}
    };
    if(!m_manifest){finish(true);return;}
    m_manifestFlushing=true;if(!m_manifest->flush(this,finish)){m_manifestFlushing=false;finish(false);}
}
void WindowFolderTabs::abortExitPreparation(bool conflict){
    cancelExitPreparation();const QPointer<WindowFolderTabs> owner=this;
    if(m_window)m_window->show();
    if(owner&&owner->m_window)AppToast::show(owner->m_window,conflict?QString::fromUtf16(u"\u6062\u590d\u8bb0\u5f55\u4fdd\u5b58\u5931\u8d25\uff0c\u8bf7\u7a0d\u540e\u91cd\u8bd5"):QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25"),AppToast::Level::Error);
}
void WindowFolderTabs::saveConflictRecovery(){
    if(!m_exitPreparing||!m_manifest){abortExitPreparation(true);return;}
    auto backup=std::make_shared<FolderTabRecoveryBackup>();backup->manifest=RuntimePaths::mergeTabManifest(m_manifest->current(),encoded());backup->generation=m_exitGeneration;
    m_manifestFlushing=true;continueConflictRecovery(backup);
}
void WindowFolderTabs::continueConflictRecovery(const std::shared_ptr<FolderTabRecoveryBackup> &backup){
    if(!m_exitPreparing||m_exitGeneration!=backup->generation)return;
    auto tabs=backup->manifest.value("tabs").toList();
    while(backup->next<tabs.size()){
        const int index=backup->next++;const auto token=tabs.at(index).toMap().value("cacheToken").toString();if(token.isEmpty())continue;
        const QPointer<WindowFolderTabs> owner=this;
        FolderTabCache::copyForRecoveryAsync(token,this,[owner,backup,index,token](bool okay,QString target){
            if(!owner||!owner->m_exitPreparing||owner->m_exitGeneration!=backup->generation){if(okay&&!target.isEmpty())FolderTabCache::releaseRecoveryTokens({target});return;}
            if(!okay||target.isEmpty()){owner->abortExitPreparation(true);return;}
            backup->tokens.append(target);auto entries=backup->manifest.value("tabs").toList();auto tab=entries.at(index).toMap();
            FileBrowser::State state;if(!decode(tab,state)){owner->abortExitPreparation(true);return;}
            if(!state.tabPresentation.isEmpty()){
                auto screen=FileStartupSnapshot::decodeTabSnapshot(state.tabPresentation);const auto key=presentationKey(state);
                if(FileStartupSnapshot::decodeBound(screen,state.directory,token,key,state.mode==FileBrowser::Mode::Tree?state.expanded:QSet<QString>{},state.scrollIdentity)){
                    screen.insert("snapshotToken",target);const auto rebound=FileStartupSnapshot::encodeTabSnapshot(screen);
                    if(!rebound.isEmpty()&&rebound.size()<=tabPresentationBytes)tab.insert("firstScreen",QString::fromLatin1(rebound.toBase64()));else tab.remove("firstScreen");
                }else tab.remove("firstScreen");
            }
            tab.insert("cacheToken",target);entries[index]=tab;backup->manifest.insert("tabs",entries);
            owner->continueConflictRecovery(backup);
        });return;
    }
    const QPointer<WindowFolderTabs> owner=this;
    FolderTabCache::protectRecoveryTokens(backup->tokens);backup->protectedForWrite=true;
    if(!m_manifest->writeRecovery(backup->manifest,this,[owner,backup](bool okay,QString){
        if(okay){FolderTabCache::retainRecoveryTokens(backup->tokens);backup->tokens.clear();}
        else {FolderTabCache::releaseRecoveryTokens(backup->tokens);backup->tokens.clear();}
        if(!owner||!owner->m_exitPreparing||owner->m_exitGeneration!=backup->generation)return;
        owner->m_manifestFlushing=false;if(!okay){owner->abortExitPreparation(true);return;}
        owner->m_exitPreparing=false;owner->m_exitPrepared=true;
        auto waiters=std::move(owner->m_exitWaiters);owner->m_exitWaiters.clear();for(auto &ready:waiters){if(ready)ready();if(!owner)return;}
    })){FolderTabCache::releaseRecoveryTokens(backup->tokens);backup->tokens.clear();m_manifestFlushing=false;abortExitPreparation(true);}
}
void WindowFolderTabs::cancelExitPreparation(){
    ++m_exitGeneration;m_exitSnapshotChecks.clear();m_manifestFlushing=false;m_exitPreparing=false;m_exitPrepared=false;m_exitWaiters.clear();
}
FileBrowser::State WindowFolderTabs::preparedState(int index)const{
    auto state=m_states[index];if(state.tabCacheStale&&!state.tabProjectionFresh&&!state.tabProjectionProvisional){state.tabPresentation.clear();state.rows.reset();state.tabProjection.clear();}if(!state.rows&&!state.tabPresentation.isEmpty()&&state.query.isEmpty()&&!state.starredOnly&&state.filterType==0&&state.dateFrom.isEmpty()&&state.dateTo.isEmpty()){
        const auto document=FileStartupSnapshot::decodeTabSnapshot(state.tabPresentation);
        const auto saved=document.value("tabViewKey").toByteArray();
        const bool legacy=state.tabCacheToken.isEmpty()&&(saved.isEmpty()||saved==presentationKey(state));
        if(!document.isEmpty()&&legacy)state.rows=FileStartupSnapshot::decode(document,state.directory);
        else if(!document.isEmpty()&&!state.tabCacheToken.isEmpty())state.rows=FileStartupSnapshot::decodeBound(document,state.directory,state.tabCacheToken,presentationKey(state),state.mode==FileBrowser::Mode::Tree?state.expanded:QSet<QString>{},state.scrollIdentity);
    }return state;
}
FileBrowser::State WindowFolderTabs::browserPageState()const{
    return m_current>=0&&m_current<m_states.size()?preparedState(m_current):FileBrowser::State{};
}
void WindowFolderTabs::retireBrowserPage(){
    const QPointer<LocalFiles> source=m_browser?m_browser->localFiles():nullptr;
    const auto visible=m_browser?m_browser->retirementState(decodedSnapshotBudget):FileBrowser::State{};
    const int index=m_viewIndex;
    unbind();
    if(index<0||index>=m_states.size())return;
    const auto &saved=m_states[index];
    if(saved.tabProjection||saved.tabRootRemoved||!source||
       !source->snapshotReconciliationReady(saved.directory,saved.expanded)||
       !LocalFileSnapshot::completeForPresentation(visible.rows,saved.directory,saved.expanded))return;
    // Reuse the same decoded snapshot budget and tab identity on page reentry.
    qint64 textBytes=0;
    for(const auto &row:visible.rows->rows)textBytes+=LocalFileSnapshot::captureTextBytes(row);
    retainLiveTabRows(saved.runtimeTabId,visible.rows,textBytes);
}
void WindowFolderTabs::bind(FileBrowser *browser){
    if(m_browser==browser)return;unbind();m_browser=browser;if(!browser)return;
    if(m_bar)for(auto *parent=browser->parentWidget();parent;parent=parent->parentWidget())if(auto *surface=dynamic_cast<Surface *>(parent)){m_surface=surface;surface->installEventFilter(this);m_bar->setConnectionTarget(surface);break;}
    if(m_states.isEmpty()){auto state=browser->state();state.rows.reset();m_states.append(std::move(state));m_current=0;}
    else if(m_states.size()==1&&!m_restoreOnBind&&!m_switching){
        auto state=browser->state();state.rows.reset();const auto previous=m_states[0];state.runtimeTabId=previous.runtimeTabId;
        if(LocalFiles::pathIdentity(state.directory)==LocalFiles::pathIdentity(previous.directory)){
            state.tabCacheToken=previous.tabCacheToken;state.tabCacheStale=previous.tabCacheStale;state.tabRootRemoved=previous.tabRootRemoved;state.tabPresentation=previous.tabPresentation;
            if(browser->activeTabProjection()&&browser->activeTabProjection()==previous.tabProjection){
                state.rows=previous.rows;state.tabProjection=previous.tabProjection;
                state.tabProjectionFresh=previous.tabProjectionFresh;state.tabProjectionProvisional=previous.tabProjectionProvisional;
            }
        }else if(!previous.tabCacheToken.isEmpty()){
            if(auto capture=m_snapshotCaptures.take(previous.tabCacheToken)){delete capture.data();releaseRetiredSnapshotModel();}
            retireToken(previous.tabCacheToken);
        }
        m_states[0]=std::move(state);
    }
    if(!m_switching){m_restoreOnBind=false;if(browser->directory()!=m_states[m_current].directory)browser->restoreState(preparedState(m_current));m_viewIndex=m_current;}
    adoptUnboundOverflow(browser->localFiles());
    m_navigationConnection=connect(browser,&FileBrowser::navigationRequested,this,[this]{if(!m_switching){cancelLegacyRecovery(true);cancelActivation();}});
    if(browser->localFiles())m_directoryReceiptConnection=connect(browser->localFiles(),&LocalFiles::directoryReloaded,this,[this,browser](const QString &path,bool success,int requests,bool reconciled){
        if(m_browser!=browser||m_switching||m_exitPreparing)return;
        auto *source=browser->localFiles();const auto changed=LocalFiles::pathIdentity(path);
        const QPointer<WindowFolderTabs> owner=this;
        bool restored=false;
        if(success)for(auto &state:m_states)if(state.tabRootRemoved&&LocalFiles::pathIdentity(state.directory)==changed){state.tabRootRemoved=false;restored=true;}
        if(restored&&m_current>=0&&m_current<m_states.size()&&!m_states[m_current].tabRootRemoved)browser->setTabRootRemoved(false);
        if(!owner)return;
        if(restored)persist();
        for(int i=0;i<m_states.size();++i){
            auto state=m_states[i];const auto root=LocalFiles::pathIdentity(state.directory);
            if(state.tabRootRemoved||(changed!=root&&(root.isEmpty()||!changed.startsWith(root.endsWith('/')?root:root+'/'))))continue;
            const bool active=i==m_current&&i==m_viewIndex&&browser->activeTabProjection()&&LocalFiles::pathIdentity(browser->directory())==root;
            if(!success&&(!active||changed==root))continue;
            if(active){
                const auto live=browser->retainedState();
                if(state.expanded!=live.expanded){
                    state.expanded=m_states[i].expanded=live.expanded;
                    state.otherExpanded=m_states[i].otherExpanded=live.otherExpanded;
                    ++m_contentRevisions[state.runtimeTabId];
                }
            }
            if(!state.tabCacheStale&&!active)continue;
            if(success)requestLiveTabRefresh(state.runtimeTabId,source);
            else fallbackToLiveTab(state.runtimeTabId,source);
            if(!owner)return;
            const bool disclosure=active&&success&&requests&&changed!=root;
            if(((reconciled&&state.tabCacheStale)||disclosure)&&source->snapshotReconciliationReady(state.directory,state.expanded)){
                if(i==m_current)capture();
                else if(!m_captureById.contains(state.runtimeTabId)&&!startSnapshotCapture(state,source))queueSnapshotCapture(state,source);
            }
        }
    });
    if(browser->localFiles())m_renameConnection=connect(browser->localFiles(),&LocalFiles::fileRenamed,this,[this](const QString &parent,const QString &before,const QString &after){
        rebaseTabPaths(QDir(parent).filePath(before),QDir(parent).filePath(after));
    });
    m_screenConnection=connect(browser,&FileBrowser::tabScreenReady,this,&WindowFolderTabs::queueActivePresentation);
    m_lateIntentConnection=connect(browser,&FileBrowser::viewportIntentChanged,this,[this,browser]{if(m_browser==browser&&m_lateSnapshot.published)cancelLateSnapshot();});
    m_lateSelectionConnection=connect(browser,&FileBrowser::selectionCountChanged,this,[this,browser](int){if(m_browser==browser&&m_lateSnapshot.published&&browser->selectedIds()!=m_lateSnapshot.selection)cancelLateSnapshot();});
    m_treeDisclosureConnection=connect(browser,&FileBrowser::tabTreeDisclosureChanged,this,[this,browser](const QString &path){
        if(m_browser!=browser||m_switching||m_exitPreparing||m_viewIndex!=m_current||m_current<0||m_current>=m_states.size()||!browser->activeTabProjection())return;
        auto &active=m_states[m_current];const auto live=browser->retainedState();if(active.tabRootRemoved||LocalFiles::pathIdentity(active.directory)!=LocalFiles::pathIdentity(live.directory))return;
        if(active.expanded!=live.expanded){active.expanded=live.expanded;active.otherExpanded=live.otherExpanded;++m_contentRevisions[active.runtimeTabId];}
        auto *source=browser->localFiles();if(source&&source->isDirectoryLoaded(path)&&source->snapshotReconciliationReady(active.directory,active.expanded)){requestLiveTabRefresh(active.runtimeTabId,source);capture();}
    });
    for(auto *ancestor=browser->parentWidget();ancestor;ancestor=ancestor->parentWidget())if(auto *splitter=qobject_cast<NavigationSplitter *>(ancestor)){
        browser->setTabScreenGeometryTransient(splitter->navigationTransitioning());
        m_sidebarTransitionConnection=connect(splitter,&NavigationSplitter::navigationTransitionChanged,browser,&FileBrowser::setTabScreenGeometryTransient);break;
    }
    if(browser->localFiles())m_contentConnection=connect(browser->localFiles(),&FileDirectoryModel::confirmedDirectoryContentChanged,this,[this](const QString &path){
        if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection mutation states=%d",int(m_states.size()));
        const auto changed=LocalFiles::pathIdentity(path);bool invalidated=false;quint64 recoveryAffected=0;
        for(auto &state:m_states){const auto root=LocalFiles::pathIdentity(state.directory);
            if(root!=changed&&(root.isEmpty()||!changed.startsWith(root.endsWith('/')?root:root+'/')))continue;
            ++m_contentRevisions[state.runtimeTabId];m_legacyRecoveryAttempted.remove(state.runtimeTabId);if(state.runtimeTabId==m_legacyRecoveryId)recoveryAffected=state.runtimeTabId;
            if(state.tabPresentation.isEmpty()&&state.tabCacheToken.isEmpty()&&!state.tabProjection)continue;
            state.tabPresentation.clear();state.tabCacheStale=true;state.tabProjectionFresh=false;state.tabProjectionProvisional=false;if(!state.tabCacheToken.isEmpty()){
                const auto token=state.tabCacheToken;state.tabCacheStale=true;invalidateSnapshot(token);
                if(auto capture=m_snapshotCaptures.take(token)){delete capture.data();releaseRetiredSnapshotModel();}
                m_snapshotChecks.remove(token);m_failedSnapshotTokens.remove(token);
            }invalidated=true;
        }
        const QPointer<WindowFolderTabs> owner=this;if(recoveryAffected)invalidateLegacyRecoveryForId(recoveryAffected);if(!owner)return;
        if(invalidated){if(m_browser)refreshLiveTabRetention(m_browser->localFiles());++m_detachGeneration;persist();}
    });
    m_locationConnection=connect(browser,&FileBrowser::directoryChanged,this,[this]{if(!m_switching){
        // A direct navigation supersedes any older asynchronous tab restore.
        // Its completion must not restore the old location over this intent.
        // Navigation history belongs to the selected tab. A history entry may
        // name a directory also open in another tab, but must never transfer
        // tab identity or make Back/Forward behave like a tab switch.
        cancelActivation();
        m_viewIndex=m_current;++m_detachGeneration;capture(false);present();
    }});
    if(m_current>=0&&m_current<m_states.size())m_states[m_current].searchResults.reset();
    bindLocationPersistence();
    present();if(m_persistent&&!m_recoveryScanStarted)startRecoveryImport();
}
void WindowFolderTabs::bindLocationPersistence(){
    if(!m_browser||!m_manifest)return;const QPointer<TabManifestStore> store=m_manifest;const QPointer<WindowFolderTabs> owner=this;
    m_browser->setLocationPersistence([store](bool *okay)->QVariant{if(okay)*okay=bool(store);return store?QVariant(store->location()):QVariant();},
        [store,owner](const QVariantMap &location){return owner&&owner->m_exitPrepared?true:store&&store->updateLocation(location);});
}
void WindowFolderTabs::invalidateSnapshot(const QString &token){
    if(token.isEmpty())return;if(m_lateSnapshot.token==token)cancelLateSnapshot();m_snapshotRevisions[token]=++m_nextSnapshotRevision;m_snapshotUnavailable.remove(token);m_snapshotAttempted.remove(token);
    bool owned=m_tabProjectionTokens.values().contains(token);for(auto &state:m_states)if(state.tabCacheToken==token){state.rows.reset();state.tabProjection.clear();state.tabProjectionFresh=false;}
    if(owned)return;
    auto found=m_decodedSnapshots.find(token);if(found!=m_decodedSnapshots.end()){m_decodedSnapshotBytes-=found->bytes;m_decodedSnapshots.erase(found);}
    m_snapshotLru.removeAll(token);
}
void WindowFolderTabs::releaseSnapshotMetadata(const QString &token){
    if(token.isEmpty()||m_snapshotPreloads.contains(token)||m_snapshotCaptures.contains(token)||m_snapshotChecks.contains(token)||m_exitSnapshotChecks.contains(token)||m_retiredTokens.contains(token)||m_committedTokens.contains(token)||m_tabProjectionTokens.values().contains(token)||m_deferredProjectionRetirement.values().contains(token))return;
    if(std::any_of(m_states.cbegin(),m_states.cend(),[&](const FileBrowser::State &state){return state.tabCacheToken==token;}))return;
    m_snapshotRevisions.remove(token);m_snapshotUnavailable.remove(token);m_snapshotAttempted.remove(token);m_failedSnapshotTokens.remove(token);
}
void WindowFolderTabs::retireTabCapture(quint64 tabId){
    if(m_pendingTransferTab==tabId){m_pendingTransferTab=0;m_pendingTransferPaths.clear();}
    if(m_lateSnapshot.tabId==tabId)cancelLateSnapshot();
    if(auto capture=m_liveProjectionCaptures.take(tabId))delete capture.data();m_liveProjectionCaptureRevisions.remove(tabId);m_liveProjectionPending.remove(tabId);const auto projectionKey=m_tabProjectionTokens.take(tabId);
    if(auto projection=m_tabProjections.take(tabId)){if(m_browser&&m_browser->activeTabProjection()==projection)m_deferredProjectionRetirement.insert(projection,projectionKey);else {
        if(projectionKey.startsWith("live:"))connect(projection,&QObject::destroyed,this,[this,projectionKey]{invalidateSnapshot(projectionKey);releaseSnapshotMetadata(projectionKey);});
        projection->deleteLater();}}
    m_liveTabRetentionOrder.removeAll(tabId);if(m_browser)refreshLiveTabRetention(m_browser->localFiles());
    discardQueuedCapture(tabId);m_legacyRecoveryAttempted.remove(tabId);m_unsavedSnapshotCaptures.remove(tabId);m_failedTabCaptures.remove(tabId);m_captureRevisions.remove(tabId);m_contentRevisions.remove(tabId);const auto pending=m_captureById.take(tabId);
    if(pending.isEmpty()){releaseRetiredSnapshotModel();return;}if(auto producer=m_snapshotCaptures.take(pending))delete producer.data();FolderTabCache::removeAsync(pending);releaseSnapshotMetadata(pending);releaseRetiredSnapshotModel();
}
void WindowFolderTabs::rebaseTabPaths(const QString &oldPath,const QString &newPath){
    QList<quint64> ids;
    for(const auto &state:m_states)ids.append(state.runtimeTabId);
    const QPointer<WindowFolderTabs> owner=this;
    quint64 recoveryAffected=0;
    const auto findTab=[this](quint64 id){return std::find_if(m_states.begin(),m_states.end(),[id](const auto &state){return state.runtimeTabId==id;});};
    for(const auto id:ids){
        auto state=findTab(id);
        if(state==m_states.end())continue;
        const auto oldDirectory=state->directory,anchor=state->scrollIdentity;
        const auto projection=m_tabProjections.value(id);
        const auto rows=projection?projection->rows():state->rows;
        state->rows.reset();
        state->rebasePaths(oldPath,newPath);
        const auto rebased=LocalFileSnapshot::rebaseRows(rows,oldPath,newPath);
        if(rebased!=rows||oldDirectory!=state->directory||anchor!=state->scrollIdentity||FileLocations::rebasePath(state->directory,newPath,oldPath)!=state->directory){
            ++m_contentRevisions[id];
            if(id==m_legacyRecoveryId)recoveryAffected=id;
        }
        if(!rebased||rebased==rows){state->rows=rows;continue;}
        qint64 raw=0;
        for(const auto &row:rebased->rows){
            raw+=2*qint64(row.path.size()+row.parentPath.size()+row.editName.size());
            for(const auto &value:row.display)raw+=2*qint64(value.size());
        }
        state->tabCacheStale=true;
        state->tabProjectionFresh=false;
        state->tabProjectionProvisional=false;
        const bool retained=retainLiveTabRows(id,rebased,raw,oldPath,newPath);
        if(!owner)return;
        state=findTab(id);
        if(state==m_states.end())continue;
        if(retained){state->tabProjectionFresh=false;state->tabProjectionProvisional=true;}
        else {state->rows.reset();state->tabProjection.clear();}
    }
    if(recoveryAffected)invalidateLegacyRecoveryForId(recoveryAffected);
}
void WindowFolderTabs::refreshLiveTabRetention(LocalFiles *source){
    if(!source)return;QSet<QString> retained,identities;qint64 used=0;const auto budget=qMax<qint64>(0,decodedSnapshotBudget-m_decodedSnapshotBytes);
    QHash<quint64,int> indexes;indexes.reserve(m_states.size());for(int i=0;i<m_states.size();++i)indexes.insert(m_states[i].runtimeTabId,i);
    constexpr int maximumPathChecks=8192;int checks=0;
    for(auto it=m_liveTabRetentionOrder.crbegin();it!=m_liveTabRetentionOrder.crend();++it){
        if(used>=budget||checks>=maximumPathChecks)break;const auto index=indexes.constFind(*it);if(index==indexes.cend())continue;const auto &state=m_states[*index];if(state.tabRootRemoved)continue;
        QSet<QString> additions,paths;qint64 cost=0;bool complete=true;
        const auto consider=[&](const QString &path){if(!complete)return;if(++checks>maximumPathChecks){complete=false;return;}
            const auto identity=LocalFiles::pathIdentity(path);if(identities.contains(identity)||additions.contains(identity))return;
            if(!source->isDirectoryLoaded(path)){complete=false;return;}
            const auto modelIndex=path.isEmpty()?QModelIndex():source->index(path);if(!path.isEmpty()&&!modelIndex.isValid()){complete=false;return;}
            cost+=512+qint64(source->rowCount(modelIndex))*1024;if(cost>budget-used){complete=false;return;}additions.insert(identity);paths.insert(path);};
        consider(state.directory);for(auto path=state.expanded.cbegin();complete&&path!=state.expanded.cend();++path)consider(*path);
        if(!complete)continue;used+=cost;identities.unite(additions);retained.unite(paths);
    }
    source->setTabRetainedDirectories(std::move(retained));
}
bool WindowFolderTabs::retainLiveTabRows(quint64 tabId,LocalFileSnapshot::Rows rows,qint64 rawBytes,const QString &renamedFrom,const QString &renamedTo){
    if(!rows)return false;int index=-1;for(int i=0;i<m_states.size();++i)if(m_states[i].runtimeTabId==tabId){index=i;break;}if(index<0)return false;
    const auto state=m_states[index];if(state.tabRootRemoved||!LocalFileSnapshot::completeForPresentation(rows,state.directory,state.expanded))return false;
    const qint64 bytes=LocalFileSnapshot::captureCost(rows->rows.size(),rawBytes);if(bytes>decodedSnapshotBudget){if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection retain rejected budget bytes=%lld",static_cast<long long>(bytes));return false;}
    const auto key=QStringLiteral("live:")+QString::number(tabId);const auto old=m_decodedSnapshots.constFind(key);const qint64 previous=old==m_decodedSnapshots.cend()?0:old->bytes;
    while(m_decodedSnapshotBytes-previous+bytes>decodedSnapshotBudget){int candidate=-1;
        for(int i=0;i<m_snapshotLru.size();++i){const auto &candidateKey=m_snapshotLru[i];if(candidateKey==key)continue;bool active=m_browser&&m_deferredProjectionRetirement.value(m_browser->activeTabProjection())==candidateKey;
            for(auto it=m_tabProjectionTokens.cbegin();it!=m_tabProjectionTokens.cend();++it)if(it.value()==candidateKey&&m_browser&&m_browser->activeTabProjection()==m_tabProjections.value(it.key())){active=true;break;}
            if(!active){candidate=i;break;}}
        if(candidate<0){if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection retain rejected active-budget");return false;}const auto evicted=m_snapshotLru.takeAt(candidate);auto found=m_decodedSnapshots.find(evicted);if(found==m_decodedSnapshots.end())continue;
        const auto owners=m_tabProjectionTokens.keys(evicted);for(const auto id:owners){auto model=m_tabProjections.take(id);m_tabProjectionTokens.remove(id);for(auto &entry:m_states)if(entry.runtimeTabId==id){entry.rows.reset();entry.tabProjection.clear();entry.tabProjectionFresh=false;break;}if(model)delete model.data();}
        for(auto &entry:m_states)if(entry.tabCacheToken==evicted&&!entry.tabProjectionFresh){entry.rows.reset();entry.tabProjection.clear();}
        m_decodedSnapshotBytes-=found->bytes;m_decodedSnapshots.erase(found);
    }
    if(previous){m_decodedSnapshots.remove(key);m_decodedSnapshotBytes-=previous;m_snapshotLru.removeAll(key);}
    m_decodedSnapshots.insert(key,{rows,m_contentRevisions.value(tabId),bytes});m_decodedSnapshotBytes+=bytes;m_snapshotLru.append(key);
    auto projection=m_tabProjections.value(tabId);if(!projection){projection=new LocalFileSnapshot(rows,m_browser?m_browser->localFiles():nullptr,this);m_tabProjections.insert(tabId,projection);}
    m_tabProjectionTokens.insert(tabId,key);m_states[index].rows=rows;m_states[index].tabProjection=projection;m_states[index].tabProjectionFresh=true;m_states[index].tabProjectionProvisional=false;
    if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection publish owner=%p projection=%p active=%p",static_cast<void *>(this),static_cast<void *>(projection.data()),m_browser?static_cast<void *>(m_browser->activeTabProjection()):nullptr);
    const QPointer<WindowFolderTabs> owner=this;projection->bindNative(m_browser?m_browser->localFiles():nullptr);
    if(m_browser&&m_browser->activeTabProjection()==projection)projection->replaceRenamedRows(rows,renamedFrom,renamedTo);
    else projection->replaceRows(rows);
    if(!owner)return true;
    if(m_browser)refreshLiveTabRetention(m_browser->localFiles());retireCommittedTokens();return true;
}
void WindowFolderTabs::requestLiveTabRefresh(quint64 tabId,LocalFiles *source){
    if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection request tab=%llu",static_cast<unsigned long long>(tabId));
    if(!source||!tabId)return;
    int index=-1;for(int i=0;i<m_states.size();++i)if(m_states[i].runtimeTabId==tabId){index=i;break;}if(index<0)return;
    const auto state=m_states[index];
    if(state.tabRootRemoved)return;
    const bool active=m_browser&&source==m_browser->localFiles()&&index==m_current&&index==m_viewIndex&&
        m_browser->activeTabProjection()&&LocalFiles::pathIdentity(m_browser->directory())==LocalFiles::pathIdentity(state.directory);
    if(active&&m_browser->retainedTreeVerificationPending())return;
    // Pending reconciliation is not proof that the visible frame is unusable.
    // A terminal directory receipt will re-enter publication or fall back.
    if(!source->snapshotReconciliationReady(state.directory,state.expanded))return;
    if(m_liveProjectionCaptures.contains(tabId)){
        if(m_liveProjectionCaptureRevisions.value(tabId)!=m_contentRevisions.value(tabId))m_liveProjectionPending.insert(tabId,source);
        return;
    }
    if(source->structuralChangeInProgress()){
        m_liveProjectionPending.insert(tabId,source);
        if(!m_liveProjectionStructureWakeSources.contains(source)){
            m_liveProjectionStructureWakeSources.insert(source);const QPointer<WindowFolderTabs> owner=this;
            connect(source,&FileDirectoryModel::structuralChangeFinished,this,[owner,source]{if(owner){owner->m_liveProjectionStructureWakeSources.remove(source);disconnect(owner->m_liveProjectionStructureDestroyConnections.take(source));owner->drainLiveTabRefreshes();}},Qt::SingleShotConnection);
            m_liveProjectionStructureDestroyConnections.insert(source,connect(source,&QObject::destroyed,this,[owner,source]{if(owner){owner->m_liveProjectionStructureWakeSources.remove(source);owner->m_liveProjectionStructureDestroyConnections.remove(source);}},Qt::SingleShotConnection));
        }
        return;
    }
    const auto generation=m_contentRevisions.value(tabId);const QPointer<WindowFolderTabs> owner=this;const QPointer<LocalFiles> sourceGuard=source;const char *reason=nullptr;
    auto *capture=LiveSnapshotCapture::start(source,state.directory,state.expanded,this,512*1024,[owner,sourceGuard,tabId,generation](bool okay,LocalFileSnapshot::Rows rows,qint64 raw){
        if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection complete tab=%llu okay=%d rows=%d",static_cast<unsigned long long>(tabId),int(okay),rows?int(rows->rows.size()):-1);
        if(!owner)return;
        owner->m_liveProjectionCaptures.remove(tabId);owner->m_liveProjectionCaptureRevisions.remove(tabId);
        if(owner->m_contentRevisions.value(tabId)!=generation){
            if(sourceGuard)owner->m_liveProjectionPending.insert(tabId,sourceGuard);
        }else if(!okay||!owner->retainLiveTabRows(tabId,std::move(rows),raw)){
            if(owner)owner->fallbackToLiveTab(tabId,sourceGuard);
        }
        if(!owner)return;
        owner->releaseRetiredSnapshotModel();owner->drainLiveTabRefreshes();
    },&reason);
    if(capture){m_liveProjectionPending.remove(tabId);m_liveProjectionCaptures.insert(tabId,capture);m_liveProjectionCaptureRevisions.insert(tabId,generation);return;}
    if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection rejected tab=%llu reason=%s",static_cast<unsigned long long>(tabId),reason?reason:"unknown");
    if(reason&&QByteArray(reason)=="lease-refused"){
        m_liveProjectionPending.insert(tabId,source);
        if(!m_liveProjectionLeaseWakeSources.contains(source)){
            m_liveProjectionLeaseWakeSources.insert(source);const QPointer<WindowFolderTabs> owner=this;
            connect(source,&LocalFiles::snapshotLeaseAvailable,this,[owner,source]{if(owner){owner->m_liveProjectionLeaseWakeSources.remove(source);disconnect(owner->m_liveProjectionLeaseDestroyConnections.take(source));owner->drainLiveTabRefreshes();}},Qt::SingleShotConnection);
            m_liveProjectionLeaseDestroyConnections.insert(source,connect(source,&QObject::destroyed,this,[owner,source]{if(owner){owner->m_liveProjectionLeaseWakeSources.remove(source);owner->m_liveProjectionLeaseDestroyConnections.remove(source);}},Qt::SingleShotConnection));
        }
    }
    if(reason&&QByteArray(reason)=="capacity"){m_liveProjectionPending.insert(tabId,source);if(!m_liveProjectionWakeRegistered){m_liveProjectionWakeRegistered=LiveSnapshotCapture::whenAvailable(this,[owner]{if(owner){owner->m_liveProjectionWakeRegistered=false;owner->drainLiveTabRefreshes();}});}}
    else if(!reason||QByteArray(reason)!="lease-refused")fallbackToLiveTab(tabId,source);
}
void WindowFolderTabs::fallbackToLiveTab(quint64 tabId,LocalFiles *source){
    if(!m_browser||!source||m_browser->localFiles()!=source||m_current<0||m_current>=m_states.size()||m_current!=m_viewIndex)return;
    const auto &active=m_states[m_current];
    if(active.runtimeTabId!=tabId||LocalFiles::pathIdentity(active.directory)!=LocalFiles::pathIdentity(m_browser->directory()))return;
    m_browser->useLiveDirectoryIfReady(m_tabProjections.value(tabId));
}
void WindowFolderTabs::drainLiveTabRefreshes(){
    const auto pending=m_liveProjectionPending;m_liveProjectionPending.clear();for(auto it=pending.cbegin();it!=pending.cend();++it)if(it.value())requestLiveTabRefresh(it.key(),it.value());
}
void WindowFolderTabs::retainTabRows(const QString &token,LocalFileSnapshot::Rows rows,qint64 rawBytes,quint64 revision){
    if(!rows||m_snapshotRevisions.value(token)!=revision)return;
    const qint64 bytes=LocalFileSnapshot::captureCost(rows->rows.size(),rawBytes);
    if(bytes>decodedSnapshotBudget){m_snapshotUnavailable.insert(token,revision);return;}
    auto existing=m_decodedSnapshots.find(token);if(existing!=m_decodedSnapshots.end()){
        if(m_browser&&m_deferredProjectionRetirement.value(m_browser->activeTabProjection())==token)return;
        for(auto it=m_tabProjectionTokens.cbegin();it!=m_tabProjectionTokens.cend();++it)if(it.value()==token&&m_browser&&m_browser->activeTabProjection()==m_tabProjections.value(it.key()))return;
        m_decodedSnapshotBytes-=existing->bytes;m_decodedSnapshots.erase(existing);m_snapshotLru.removeAll(token);}
    while(!m_snapshotLru.isEmpty()&&m_decodedSnapshotBytes+bytes>decodedSnapshotBudget){int candidate=-1;for(int i=0;i<m_snapshotLru.size();++i){bool active=m_browser&&m_deferredProjectionRetirement.value(m_browser->activeTabProjection())==m_snapshotLru[i];for(auto it=m_tabProjectionTokens.cbegin();it!=m_tabProjectionTokens.cend();++it)if(it.value()==m_snapshotLru[i]&&m_browser&&m_browser->activeTabProjection()==m_tabProjections.value(it.key())){active=true;break;}if(!active){candidate=i;break;}}if(candidate<0)return;
        const auto old=m_snapshotLru.takeAt(candidate);auto found=m_decodedSnapshots.find(old);if(found!=m_decodedSnapshots.end()){const auto owners=m_tabProjectionTokens.keys(old);for(const auto id:owners){auto model=m_tabProjections.take(id);m_tabProjectionTokens.remove(id);for(auto &state:m_states)if(state.runtimeTabId==id){state.rows.reset();state.tabProjection.clear();state.tabProjectionFresh=false;break;}if(model)delete model.data();}for(auto &state:m_states)if(state.tabCacheToken==old&&!state.tabProjectionFresh){state.rows.reset();state.tabProjection.clear();}m_decodedSnapshotBytes-=found->bytes;m_decodedSnapshots.erase(found);}}
    m_snapshotLru.append(token);m_decodedSnapshots.insert(token,{rows,revision,bytes});m_decodedSnapshotBytes+=bytes;
    for(auto &state:m_states)if(state.tabCacheToken==token&&!state.tabCacheStale&&LocalFileSnapshot::completeForPresentation(rows,state.directory,state.expanded,state.scrollIdentity)){const auto oldKey=m_tabProjectionTokens.value(state.runtimeTabId);state.rows=rows;auto projection=m_tabProjections.value(state.runtimeTabId);if(!projection){projection=new LocalFileSnapshot(rows,m_browser?m_browser->localFiles():nullptr,this);m_tabProjections.insert(state.runtimeTabId,projection);}else{projection->bindNative(m_browser?m_browser->localFiles():nullptr);if(m_browser&&m_browser->activeTabProjection()==projection)projection->replaceRenamedRows(rows,{},{});else projection->replaceRows(rows);}m_tabProjectionTokens.insert(state.runtimeTabId,token);state.tabProjection=projection;state.tabProjectionFresh=false;if(oldKey.startsWith("live:")){auto old=m_decodedSnapshots.find(oldKey);if(old!=m_decodedSnapshots.end()){m_decodedSnapshotBytes-=old->bytes;m_decodedSnapshots.erase(old);}m_snapshotLru.removeAll(oldKey);}}
    retireCommittedTokens();
    if(m_browser)refreshLiveTabRetention(m_browser->localFiles());
}
void WindowFolderTabs::preloadSnapshot(const QString &token,const QString &directory,quint64 revision){
    if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-preload admission token-present=%d revision-known=%d active=%d cached=%d",int(!token.isEmpty()),int(m_snapshotRevisions.contains(token)),int(m_snapshotPreloads.size()),int(m_decodedSnapshots.contains(token)));
    if(!token.isEmpty()&&!m_snapshotRevisions.contains(token)){revision=++m_nextSnapshotRevision;m_snapshotRevisions.insert(token,revision);}
    if(token.isEmpty()||m_snapshotRevisions.value(token)!=revision||m_snapshotCaptures.contains(token)||m_snapshotPreloads.contains(token)||m_snapshotPreloads.size()>=2||
       (m_decodedSnapshots.contains(token)&&m_decodedSnapshots.value(token).revision==revision)||
       (m_snapshotUnavailable.contains(token)&&m_snapshotUnavailable.value(token)==revision))return;
    struct MigrationFrame{quint64 id=0;QByteArray key;QString directory,anchor;QSet<QString> expanded;QByteArray frame;};
    struct ReadResult{LocalFileSnapshot::Rows rows;QList<MigrationFrame> frames;};auto result=std::make_shared<ReadResult>();
    const auto tokenUsers=std::count_if(m_states.cbegin(),m_states.cend(),[&](const FileBrowser::State &state){return state.tabCacheToken==token;});
    for(const auto &state:m_states)if(tokenUsers==1&&state.tabCacheToken==token&&!state.tabCacheStale&&state.tabPresentation.isEmpty())
        result->frames.append({state.runtimeTabId,presentationKey(state),state.directory,state.scrollIdentity,state.mode==FileBrowser::Mode::Tree?state.expanded:QSet<QString>{},{}});
    m_snapshotPreloads.insert(token,revision);m_snapshotAttempted.insert(token,revision);auto decoder=std::make_shared<LocalFileSnapshotChunkDecoder>(directory);auto rawBytes=std::make_shared<qint64>(0);const QPointer<WindowFolderTabs> owner=this;
    FolderTabCache::readChunksAsync(token,this,[decoder,rawBytes](const QByteArray &chunk){*rawBytes+=chunk.size();return *rawBytes<=512*1024&&decoder->append(chunk);},[owner,token,revision,result,rawBytes](bool okay){
        if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-preload result success=%d decoded=%d bytes=%lld",int(okay),int(bool(result->rows)),static_cast<long long>(*rawBytes));
        if(!owner)return;if(owner->m_snapshotPreloads.value(token)!=revision)return;owner->m_snapshotPreloads.remove(token);
        const auto continuePreloads=qScopeGuard([owner,token]{if(owner){owner->releaseSnapshotMetadata(token);QMetaObject::invokeMethod(owner,[owner]{if(owner)owner->preloadInactiveSnapshots();},Qt::QueuedConnection);}});
        if(owner->m_snapshotRevisions.value(token)!=revision)return;
        if(!okay){if(owner->m_lateSnapshot.token==token&&owner->m_lateSnapshot.snapshotRevision==revision)owner->m_lateSnapshot={};if(*rawBytes>512*1024)owner->m_snapshotUnavailable.insert(token,revision);return;}
        const auto rows=result->rows;if(!rows){if(owner->m_lateSnapshot.token==token&&owner->m_lateSnapshot.snapshotRevision==revision)owner->m_lateSnapshot={};return;}
        const auto oldRecord=owner->m_committedSnapshotStates.constFind(token);const bool hadRecord=oldRecord!=owner->m_committedSnapshotStates.cend();const auto savedRecord=hadRecord?*oldRecord:QVariantMap{};
        bool migrated=false;for(const auto &frame:result->frames){if(frame.frame.isEmpty())continue;
            for(auto &state:owner->m_states)if(state.runtimeTabId==frame.id&&state.tabCacheToken==token&&!state.tabCacheStale&&state.tabPresentation.isEmpty()&&presentationKey(state)==frame.key){
                int used=0;for(const auto &other:owner->m_states)if(other.runtimeTabId!=state.runtimeTabId)used+=other.tabPresentation.size();
                if(frame.frame.size()>totalPresentationBytes-used)break;
                state.tabPresentation=frame.frame;owner->m_committedSnapshotStates.insert(token,encode(state));migrated=true;break;}}
        if(migrated&&!owner->persist()){for(const auto &frame:result->frames)for(auto &state:owner->m_states)if(state.runtimeTabId==frame.id&&state.tabCacheToken==token&&state.tabPresentation==frame.frame)state.tabPresentation.clear();
            if(hadRecord)owner->m_committedSnapshotStates.insert(token,savedRecord);else owner->m_committedSnapshotStates.remove(token);}
        owner->retainTabRows(token,rows,*rawBytes,revision);if(owner)owner->deliverLateSnapshot();
    },[decoder,result,token]{result->rows=decoder->finish();if(!result->rows)return;for(auto &frame:result->frames)
        frame.frame=FileStartupSnapshot::compactFromRows(result->rows,frame.directory,frame.expanded,frame.anchor,token,frame.key,tabPresentationBytes);});
}
void WindowFolderTabs::preloadInactiveSnapshots(){
    if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-preload candidates tabs=%d current=%d active=%d",int(m_states.size()),m_current,int(m_snapshotPreloads.size()));
    for(int offset=1;offset<m_states.size()&&m_snapshotPreloads.size()<2;++offset){const int index=(m_current+offset)%m_states.size();const auto &state=m_states[index];const auto &token=state.tabCacheToken;
        if(token.isEmpty()||state.tabCacheStale||(m_snapshotAttempted.contains(token)&&m_snapshotAttempted.value(token)==m_snapshotRevisions.value(token)))continue;
        preloadSnapshot(token,state.directory,m_snapshotRevisions.value(token));}
}
void WindowFolderTabs::cancelLegacyRecovery(bool retry){
    auto context=m_legacyRecovery;auto source=m_legacyRecoverySource;const auto path=m_legacyRecoveryPath;const bool active=m_legacyRecoveryRequestActive;
    m_legacyRecoveryResumeId=0;m_legacyRecoveryResumeGeneration=0;
    if(retry)m_legacyRecoveryAttempted.remove(m_legacyRecoveryId);m_legacyRecoveryId=0;m_legacyRecovery.clear();m_legacyRecoverySource.clear();m_legacyRecoveryPath.clear();m_legacyRecoveryRequestActive=false;
    if(source&&context&&active)source->cancelLocationPreparation(path,context);if(context)delete context.data();
}
void WindowFolderTabs::invalidateLegacyRecoveryForId(quint64 id){
    if(!id||m_legacyRecoveryId!=id)return;
    const auto generation=m_activationGeneration;const QPointer<WindowFolderTabs> owner=this;
    bool active=false;for(const auto &state:m_states)if(state.runtimeTabId==id){active=!state.tabRootRemoved&&m_browser&&
        LocalFiles::pathIdentity(m_browser->directory())==LocalFiles::pathIdentity(state.directory)&&
        ((m_current>=0&&m_current<m_states.size()&&m_states[m_current].runtimeTabId==id)||m_activationContext);break;}
    cancelLegacyRecovery(true);if(!owner)return;
    if(active){m_legacyRecoveryResumeId=id;m_legacyRecoveryResumeGeneration=generation;QMetaObject::invokeMethod(this,[owner]{if(owner)owner->resumeLegacyRecovery();},Qt::QueuedConnection);}
    else QMetaObject::invokeMethod(this,[owner]{if(owner)owner->startLegacyRecovery();},Qt::QueuedConnection);
}
void WindowFolderTabs::resumeLegacyRecovery(){
    if(!m_legacyRecoveryResumeId)return;
    const auto id=m_legacyRecoveryResumeId,generation=m_legacyRecoveryResumeGeneration;
    if(generation!=m_activationGeneration||m_exitPreparing||m_exitPrepared){m_legacyRecoveryResumeId=0;m_legacyRecoveryResumeGeneration=0;return;}
    if(m_switching||!m_browser||m_browser->presentationPending()||m_current<0||m_current>=m_states.size()||m_viewIndex!=m_current||m_states[m_current].runtimeTabId!=id)return;
    if(LocalFiles::pathIdentity(m_browser->directory())!=LocalFiles::pathIdentity(m_states[m_current].directory)){m_legacyRecoveryResumeId=0;m_legacyRecoveryResumeGeneration=0;return;}
    m_legacyRecoveryResumeId=0;m_legacyRecoveryResumeGeneration=0;
    const QPointer<WindowFolderTabs> owner=this;capture();if(!owner)return;
    if(!m_captureById.contains(id)&&!m_pendingCaptures.contains(id)&&!m_overflowCaptures.contains(id))startLegacyRecovery(id);
}
void WindowFolderTabs::startLegacyRecovery(quint64 activeTabId){
    if(m_legacyRecovery||!m_browser||!m_browser->localFiles()||m_exitPreparing||m_exitPrepared||m_switching)return;
    ensureTabIds();int index=-1;for(int i=0;i<m_states.size();++i){const auto &state=m_states[i];if((activeTabId?state.runtimeTabId==activeTabId:i!=m_current)&&state.tabCacheStale&&!state.tabRootRemoved&&!state.tabCacheToken.isEmpty()&&!m_legacyRecoveryAttempted.contains(state.runtimeTabId)){index=i;break;}}
    if(index<0)return;const auto state=m_states[index];m_legacyRecoveryAttempted.insert(state.runtimeTabId);auto *source=m_browser->localFiles();
    QStringList paths{state.directory};QSet<QString> seen{LocalFiles::pathIdentity(state.directory)};const auto root=LocalFiles::pathIdentity(state.directory),prefix=root.endsWith('/')?root:root+'/';
    constexpr qint64 maximumPathBytes=2*1024*1024;qint64 pathBytes=2*(qint64(state.directory.size())+root.size())+128;
    for(const auto &expanded:state.expanded){auto current=QDir::cleanPath(QDir::fromNativeSeparators(expanded));int depth=0;while(LocalFiles::pathIdentity(current)!=root){const auto identity=LocalFiles::pathIdentity(current);if((!state.directory.isEmpty()&&!identity.startsWith(prefix))||++depth>64)return;if(seen.contains(identity))break;pathBytes+=2*(qint64(current.size())+identity.size())+128;if(paths.size()>=8192||pathBytes>maximumPathBytes){qWarning("legacy-tab-recovery skipped reason=path-budget");return;}seen.insert(identity);paths.append(current);const auto slash=current.lastIndexOf('/');if(state.directory.isEmpty()&&(current==QStringLiteral("/")||(current.size()==3&&current[1]==':'&&current[2]=='/')||(current.startsWith("//")&&slash<=1)))break;if(slash<0)return;const auto next=slash==0?QStringLiteral("/"):(slash==2&&current.size()>2&&current[1]==':'?current.left(3):current.left(slash));if(next==current)return;current=next;}}
    std::sort(paths.begin(),paths.end(),[](const QString &a,const QString &b){return a.size()==b.size()?a<b:a.size()<b.size();});
    auto *context=new QObject(this);m_legacyRecovery=context;m_legacyRecoverySource=source;m_legacyRecoveryId=state.runtimeTabId;const QPointer<WindowFolderTabs> owner=this;const QPointer<LocalFiles> model=source;const QPointer<QObject> lifetime=context;
    const auto id=state.runtimeTabId,revision=m_contentRevisions.value(id);const auto token=state.tabCacheToken;const auto key=presentationKey(state);auto position=std::make_shared<int>(0);auto advance=std::make_shared<std::function<void()>>();const std::weak_ptr<std::function<void()>> weak=advance;
    *advance=[owner,model,lifetime,id,revision,token,key,paths,position,weak]{
        if(!owner||!model||!lifetime||owner->m_legacyRecovery!=lifetime)return;int index=-1;for(int i=0;i<owner->m_states.size();++i)if(owner->m_states[i].runtimeTabId==id){index=i;break;}
        if(index<0||owner->m_exitPreparing||owner->m_contentRevisions.value(id)!=revision||owner->m_states[index].tabCacheToken!=token){owner->cancelLegacyRecovery(true);return;}
        const auto &state=owner->m_states[index];const bool browserAtTarget=owner->m_browser&&LocalFiles::pathIdentity(owner->m_browser->directory())==LocalFiles::pathIdentity(state.directory);
        const bool intentChanged=presentationKey(state)!=key||(browserAtTarget&&presentationKey(owner->m_browser->presentationIntent())!=key);
        if(intentChanged){const auto generation=owner->m_activationGeneration;owner->cancelLegacyRecovery(true);if(!owner)return;
            if(browserAtTarget&&generation==owner->m_activationGeneration){owner->m_legacyRecoveryResumeId=id;owner->m_legacyRecoveryResumeGeneration=generation;QMetaObject::invokeMethod(owner,[owner]{if(owner)owner->resumeLegacyRecovery();},Qt::QueuedConnection);}return;}
        if(*position>=paths.size()){const auto state=owner->m_states[index];if(fullyLoaded(model,state)&&!owner->m_captureById.contains(id)&&(model->snapshotCaptureSlotsFull()||owner->m_liveCaptures>=4)){const auto next=weak.lock();if(next)QObject::connect(model,&LocalFiles::snapshotLeaseAvailable,lifetime,[next]{(*next)();},Qt::SingleShotConnection);return;}
            owner->m_legacyRecoveryId=0;owner->m_legacyRecovery.clear();owner->m_legacyRecoverySource.clear();owner->m_legacyRecoveryPath.clear();owner->m_legacyRecoveryRequestActive=false;lifetime->deleteLater();if(fullyLoaded(model,state)&&!owner->m_captureById.contains(id)){if(model->structuralChangeInProgress())owner->deferSnapshotCapture(id,model);else if(!owner->startSnapshotCapture(state,model)&&!owner->queueSnapshotCapture(state,model)){qWarning("folder-tab-snapshot-failed stage=legacy-recovery-admission");owner->m_unsavedSnapshotCaptures.insert(id);}}QMetaObject::invokeMethod(owner,[owner]{if(owner)owner->startLegacyRecovery();},Qt::QueuedConnection);return;}
        const auto path=paths.at((*position)++);const auto next=weak.lock();if(!next){owner->cancelLegacyRecovery();return;}
        if(model->isDirectoryLoaded(path)){QMetaObject::invokeMethod(lifetime,[next]{(*next)();},Qt::QueuedConnection);return;}
        owner->m_legacyRecoveryPath=path;owner->m_legacyRecoveryRequestActive=true;model->prepareLocation(path,lifetime,[owner,model,lifetime,path,next](const QString &accepted){
            if(!owner||!model||!lifetime||owner->m_legacyRecovery!=lifetime)return;owner->m_legacyRecoveryPath.clear();owner->m_legacyRecoveryRequestActive=false;if((accepted.isEmpty()&&!path.isEmpty())||LocalFiles::pathIdentity(accepted)!=LocalFiles::pathIdentity(path)||!model->isDirectoryLoaded(path)){owner->cancelLegacyRecovery();QMetaObject::invokeMethod(owner,[owner]{if(owner)owner->startLegacyRecovery();},Qt::QueuedConnection);return;}
            QMetaObject::invokeMethod(lifetime,[next]{(*next)();},Qt::QueuedConnection);
        },true);
    };
    QMetaObject::invokeMethod(context,[advance]{(*advance)();},Qt::QueuedConnection);
}
void WindowFolderTabs::retireToken(const QString &token){
    if(token.isEmpty())return;const bool referenced=std::any_of(m_states.cbegin(),m_states.cend(),[&](const FileBrowser::State &state){return state.tabCacheToken==token;});
    if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-capture retire token=%s",qPrintable(token));if(referenced||(m_persistent&&m_manifest)||m_mergePending)m_retiredTokens.insert(token);else {invalidateSnapshot(token);m_committedSnapshotStates.remove(token);FolderTabCache::removeAsync(token);releaseSnapshotMetadata(token);}
}
void WindowFolderTabs::retireCommittedTokens(){
    QSet<QString> desired;for(const auto &state:m_states)if(!state.tabCacheToken.isEmpty())desired.insert(state.tabCacheToken);
    for(auto it=m_retiredTokens.begin();it!=m_retiredTokens.end();){
        if(m_committedTokens.contains(*it)||desired.contains(*it)||m_deferredProjectionRetirement.values().contains(*it)||m_tabProjectionTokens.values().contains(*it)){++it;continue;}const auto token=*it;invalidateSnapshot(token);m_committedSnapshotStates.remove(token);FolderTabCache::removeAsync(token);it=m_retiredTokens.erase(it);releaseSnapshotMetadata(token);
    }
}
void WindowFolderTabs::manifestCommitted(const QVariantMap &manifest,bool success){
    if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_CAPTURE"))qInfo("tab-manifest completed success=%d count=%d",int(success),int(manifest.value("tabs").toList().size()));
    if(!success){qWarning("folder-tab-manifest-failed conflict=%d",m_manifest&&m_manifest->lastConflict());if(m_window&&!m_exitPreparing)AppToast::show(m_window,m_manifest&&m_manifest->lastConflict()?QString::fromUtf16(u"\u6807\u7b7e\u5df2\u5728\u5176\u4ed6\u8fdb\u7a0b\u4e2d\u66f4\u6539\uff0c\u9000\u51fa\u65f6\u5c06\u4fdd\u5b58\u6062\u590d\u8bb0\u5f55"):QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25"),AppToast::Level::Error);return;}
    QStringList tokens;m_committedTokens.clear();
    for(const auto &value:manifest.value("tabs").toList()){const auto token=value.toMap().value("cacheToken").toString();if(!token.isEmpty()){tokens.append(token);m_committedTokens.insert(token);}}
    FolderTabCache::setPersistentTokens(tokens);retireCommittedTokens();
}
void WindowFolderTabs::unbind(){
    cancelLegacyRecovery(true);
    if(!m_switching)cancelActivation();
    if(m_bar){m_bar->setConnectionTarget(nullptr);if(m_window)m_window->titleBar()->setPageTabsVisible(false);}
    if(m_surface){m_surface->removeEventFilter(this);m_surface.clear();}
    if(m_browser){
        capture();auto *model=m_browser->localFiles();bool pending=false;
        for(const auto &producer:std::as_const(m_snapshotCaptures))if(producer&&producer->uses(model)){pending=true;break;}
        if(!pending)for(const auto &producer:std::as_const(m_liveProjectionCaptures))if(producer&&producer->uses(model)){pending=true;break;}
        if(!pending)for(const auto &source:std::as_const(m_liveProjectionPending))if(source==model){pending=true;break;}
        if(!pending)for(const auto &queued:std::as_const(m_pendingCaptures))if(queued.source==model){pending=true;break;}
        if(!pending)for(auto it=m_overflowPins.cbegin();it!=m_overflowPins.cend();++it)if(m_overflowCaptures.value(it.key())==model){pending=true;break;}
        if(pending&&model){
            if(!m_retiredSnapshotModels.contains(model)){model->retireForSnapshot();model->setParent(this);m_retiredSnapshotModels.append(model);}
        }
        disconnect(m_navigationConnection);disconnect(m_locationConnection);disconnect(m_screenConnection);disconnect(m_lateIntentConnection);disconnect(m_lateSelectionConnection);disconnect(m_treeDisclosureConnection);disconnect(m_sidebarTransitionConnection);disconnect(m_contentConnection);disconnect(m_directoryReceiptConnection);disconnect(m_renameConnection);m_browser.clear();persist();
    }
}
void WindowFolderTabs::releaseRetiredSnapshotModel(){
    for(auto it=m_retiredSnapshotModels.begin();it!=m_retiredSnapshotModels.end();){
        auto retired=*it;if(!retired){it=m_retiredSnapshotModels.erase(it);continue;}
        bool inUse=false;for(const auto &producer:std::as_const(m_snapshotCaptures))if(producer&&producer->uses(retired)){inUse=true;break;}
        if(!inUse)for(const auto &producer:std::as_const(m_liveProjectionCaptures))if(producer&&producer->uses(retired)){inUse=true;break;}
        if(!inUse)for(const auto &source:std::as_const(m_liveProjectionPending))if(source==retired){inUse=true;break;}
        if(!inUse)for(const auto &queued:std::as_const(m_pendingCaptures))if(queued.source==retired){inUse=true;break;}
        if(!inUse)for(auto pin=m_overflowPins.cbegin();pin!=m_overflowPins.cend();++pin)if(m_overflowCaptures.value(pin.key())==retired){inUse=true;break;}
        if(inUse){++it;continue;}it=m_retiredSnapshotModels.erase(it);retired->deleteLater();
    }
}
void WindowFolderTabs::synchronizeConnection(){
    if(m_bar)m_bar->synchronizeConnection();
}
bool WindowFolderTabs::eventFilter(QObject *object,QEvent *event){
    if(object==m_bar&&event->type()==QEvent::ContextMenu){
        auto *context=static_cast<QContextMenuEvent *>(event);
        int index=-1;
        for(int item=0;item<count();++item)if(m_bar->tabRect(item).contains(context->pos())){index=item;break;}
        showTabMenu(index<0?m_current:index,context->globalPos());
        return true;
    }
    if(event->type()==QEvent::Move||event->type()==QEvent::Resize||event->type()==QEvent::Show||event->type()==QEvent::Hide)synchronizeConnection();
    return QObject::eventFilter(object,event);
}
void WindowFolderTabs::setMergeTarget(WindowFolderTabs *target){
    if(!target||target==this||m_mergeTarget==target)return;
    m_mergeTarget=target;
    if(!m_mergeAction){
        m_mergeAction=new QAction(QString::fromUtf16(u"\u5408\u5e76\u5230\u4e3b\u7a97\u53e3"),this);
        connect(m_mergeAction,&QAction::triggered,this,[this]{
            if(!mergeToMain())AppToast::show(m_window,tr("Unable to merge tabs"),AppToast::Level::Error);
        });
    }
    connect(target,&QObject::destroyed,m_mergeAction,[action=m_mergeAction]{if(action)action->setEnabled(false);});
    present();
}
QMenu *WindowFolderTabs::showTabMenu(int index,QPoint position){
    auto *menu=new AppMenu(m_window);menu->setObjectName("folderTabMenu");menu->setAttribute(Qt::WA_DeleteOnClose);
    if(count()>1){
        auto *lock=menu->addAction(QString::fromUtf16(u"\u9501\u5b9a\u5206\u9875"));lock->setObjectName("lockFolderTabs");lock->setCheckable(true);lock->setChecked(m_bar->isLocked());
        connect(lock,&QAction::triggered,m_bar,&TitleTabBar::setLocked);menu->addSeparator();
    }
    const auto generation=m_detachGeneration;
    if(m_mergeAction){auto *merge=menu->addAction(m_mergeAction->text());merge->setObjectName("mergeFolderTab");merge->setEnabled(m_mergeAction->isEnabled());
        connect(merge,&QAction::triggered,this,[this,index,generation]{if(generation==m_detachGeneration&&!mergeToMain(count()>1?index:-1))AppToast::show(m_window,tr("Unable to merge tabs"),AppToast::Level::Error);});}
    if(count()>1){
        auto *open=menu->addAction(QString::fromUtf16(u"\u62c6\u5206\u5230\u72ec\u7acb\u7a97\u53e3"));open->setObjectName("detachFolderTab");open->setEnabled(bool(m_detachHandler)&&index>=0&&index<count());
        connect(open,&QAction::triggered,this,[this,index,generation]{
            if(generation==m_detachGeneration)detach(index);
            else qWarning("folder-tab-detach id=%llu stage=menu result=stale index=%d count=%d generation=%llu current-generation=%llu",static_cast<unsigned long long>(++detachTraceSequence),index,count(),static_cast<unsigned long long>(generation),static_cast<unsigned long long>(m_detachGeneration));
        });
        auto *others=menu->addAction(QString::fromUtf16(u"\u5173\u95ed\u5176\u4ed6\u5206\u9875"));others->setObjectName("closeOtherFolderTabs");
        connect(others,&QAction::triggered,this,[this,index,generation]{if(generation==m_detachGeneration)closeOthers(index);});menu->addSeparator();
        for(bool middle:{false,true}){auto *action=menu->addAction(QString::fromUtf16(middle?u"\u901a\u8fc7\u4e2d\u952e\u5173\u95ed":u"\u901a\u8fc7\u53c9\u53f7\u5173\u95ed"));
            action->setObjectName(middle?"closeTabsByMiddle":"closeTabsByCross");action->setCheckable(true);action->setChecked(m_bar->closeByMiddle()==middle);
            connect(action,&QAction::triggered,this,[middle]{auto settings=RuntimePaths::settings();settings.setValue("fileBrowser/tabCloseByMiddle",middle);settings.sync();
                for(auto *widget:QApplication::allWidgets())if(auto *bar=qobject_cast<TitleTabBar *>(widget))bar->setCloseByMiddle(middle);});}
    }
    menu->popup(position);return menu;
}
void WindowFolderTabs::closeOthers(int index){
    if(index<0||index>=count()||count()<2)return;
    if(deferCloseDuringModelChange(index,true))return;
    capture();const bool change=index!=m_current;auto retained=m_states[index];
    for(int i=0;i<m_states.size();++i)if(i!=index){retireTabCapture(m_states[i].runtimeTabId);if(!m_states[i].tabCacheToken.isEmpty())retireToken(m_states[i].tabCacheToken);}
    ++m_detachGeneration;cancelActivation();m_states={std::move(retained)};m_current=0;m_viewIndex=0;
    if(change)activateRetained(0,false);
    present();persist();
}
bool WindowFolderTabs::mergeToMain(int index){
    auto *target=m_mergeTarget.data();
    if(!target||target==this||!m_window||!target->m_window||m_switching||target->m_switching||m_mergePending||
       m_states.isEmpty()||index< -1||index>=m_states.size())return false;
    capture();target->capture();
    const int added=index<0?m_states.size():1;
    if(target->m_states.size()+added>maximumTabs)return false;
    const int previousCurrent=target->m_current;
    const int destination=target->m_states.size()+(index<0?m_current:0);
    auto proposed=target->m_states;if(index<0)proposed+=m_states;else proposed.append(m_states[index]);
    for(int i=target->m_states.size();i<proposed.size();++i){proposed[i].tabProjection.clear();proposed[i].rows.reset();proposed[i].tabProjectionFresh=false;proposed[i].tabProjectionProvisional=false;}
    int retainedPresentationBytes=0;for(auto &state:proposed){retainedPresentationBytes+=state.tabPresentation.size();
        if(retainedPresentationBytes>totalPresentationBytes)state.tabPresentation.clear();}
    if(!historyExpansionWithinLimits(proposed))return false;const auto manifest=encodeTabsWithSnapshots(proposed,destination,target->m_committedSnapshotStates,m_committedSnapshotStates);if(QJsonDocument::fromVariant(manifest).toJson(QJsonDocument::Compact).size()>metadataBytes)return false;
    const QPointer<WindowFolderTabs> source=this,receiver=target;const auto sourceGeneration=m_detachGeneration,targetGeneration=target->m_detachGeneration;
    const int sourceCurrent=m_current;const bool retire=index<0||m_states.size()==1;m_mergePending=true;
    const auto destructionConnection=std::make_shared<QMetaObject::Connection>();
    const auto finish=[source,receiver,sourceGeneration,targetGeneration,sourceCurrent,previousCurrent,destination,index,retire,proposed,destructionConnection](bool success){
        QObject::disconnect(*destructionConnection);
        if(source)source->m_mergePending=false;
        if(!receiver){if(source){for(const auto &token:std::as_const(source->m_retiredTokens))FolderTabCache::removeAsync(token);source->m_retiredTokens.clear();}return;}
        if(source){receiver->m_retiredTokens.unite(source->m_retiredTokens);source->m_retiredTokens.clear();}
        if(!success){if(receiver->m_manifest)receiver->m_manifest->resetIdle(receiver->encoded());receiver->retireCommittedTokens();return;}
        if(receiver->m_manifest&&!receiver->m_manifest->idle()){
            receiver->persist();if(source&&source->m_window)AppToast::show(source->m_window,source->tr("Unable to merge tabs"),AppToast::Level::Error);return;
        }
        if(!source||source->m_detachGeneration!=sourceGeneration||receiver->m_detachGeneration!=targetGeneration||
           source->m_current!=sourceCurrent||receiver->m_current!=previousCurrent){
            receiver->persist();if(source&&source->m_window)AppToast::show(source->m_window,source->tr("Unable to merge tabs"),AppToast::Level::Error);return;
        }
        for(const auto &state:proposed){const auto found=source->m_committedSnapshotStates.constFind(state.tabCacheToken);if(!state.tabCacheToken.isEmpty()&&found!=source->m_committedSnapshotStates.cend())receiver->m_committedSnapshotStates.insert(state.tabCacheToken,*found);}
        receiver->m_states=proposed;receiver->ensureTabIds();
        const int first=destination-(index<0?sourceCurrent:0);
        for(int i=first;i<receiver->m_states.size();++i){auto &state=receiver->m_states[i];const int sourceIndex=index<0?i-first:index;const auto sourceId=source->m_states[sourceIndex].runtimeTabId;
            const auto key=source->m_tabProjectionTokens.value(sourceId,state.tabCacheToken);const auto cached=source->m_decodedSnapshots.constFind(key);
            if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection merge source=%p receiver=%p source-id=%llu target-id=%llu cache=%d rows=%d stale=%d fresh=%d",static_cast<void *>(source.data()),static_cast<void *>(receiver.data()),static_cast<unsigned long long>(sourceId),static_cast<unsigned long long>(state.runtimeTabId),int(cached!=source->m_decodedSnapshots.cend()),int(cached!=source->m_decodedSnapshots.cend()&&bool(cached->rows)),int(state.tabCacheStale),int(state.tabProjectionFresh));
            if(cached==source->m_decodedSnapshots.cend()||!cached->rows)continue;
            const qint64 raw=qMax<qint64>(0,(cached->bytes-qint64(sizeof(LocalFileRows))-qint64(cached->rows->rows.size())*1024)/8);
            const bool sourceFresh=source->m_states[sourceIndex].tabProjectionFresh;
            if(state.tabCacheStale&&!sourceFresh){auto projection=source->m_tabProjections.value(sourceId);if(!projection||state.tabRootRemoved)continue;const auto rows=projection->rows();if(receiver->retainLiveTabRows(state.runtimeTabId,rows,raw)){state.tabProjectionFresh=false;state.tabProjectionProvisional=true;}continue;}
            if(sourceFresh){const bool retained=receiver->retainLiveTabRows(state.runtimeTabId,cached->rows,raw);if(qEnvironmentVariableIsSet("FRAME_DIAG_LIVE_PROJECTION"))qInfo("live-projection merge retained=%d projection=%p",int(retained),static_cast<void *>(receiver->m_tabProjections.value(state.runtimeTabId).data()));continue;}
            if(!receiver->m_snapshotRevisions.contains(state.tabCacheToken))receiver->m_snapshotRevisions.insert(state.tabCacheToken,++receiver->m_nextSnapshotRevision);
            receiver->retainTabRows(state.tabCacheToken,cached->rows,raw,receiver->m_snapshotRevisions.value(state.tabCacheToken));}
        ++source->m_detachGeneration;++receiver->m_detachGeneration;source->cancelActivation();if(!receiver||!source)return;receiver->cancelActivation();if(!receiver||!source)return;
        if(retire){source->m_states.clear();source->m_current=-1;source->m_viewIndex=-1;}
        else {source->m_states[index].tabCacheToken.clear();source->close(index);}
        if(!receiver)return;receiver->m_current=previousCurrent;receiver->m_viewIndex=previousCurrent;receiver->activate(destination);if(!receiver)return;
        if(receiver->m_revealWindow)receiver->m_revealWindow();
        else ApplicationWindowPolicy::reveal(receiver->m_window);
        if(source&&retire&&source->m_window)source->m_window->close();
    };
    if(!target->m_persistent){finish(true);return true;}
    if(!target->m_storageOkay||!target->m_manifest||!target->m_manifest->submit(manifest,target,finish)){m_mergePending=false;return false;}
    *destructionConnection=connect(target,&QObject::destroyed,this,[source]{if(source&&source->m_mergePending&&source->m_mergeTarget.isNull()){
        source->m_mergePending=false;for(const auto &token:std::as_const(source->m_retiredTokens))FolderTabCache::removeAsync(token);source->m_retiredTokens.clear();}},Qt::SingleShotConnection);
    return true;
}
QVariantMap WindowFolderTabs::encoded()const{
    return encodeTabsWithSnapshots(m_states,m_current,m_committedSnapshotStates);
}
bool WindowFolderTabs::persist(){
    if(!m_persistent||m_exitPrepared)return true;if(!m_storageOkay)return false;
    const auto failCapacity=[this]{if(m_window)AppToast::show(m_window,QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25"),AppToast::Level::Error);return false;};
    if(!historyExpansionWithinLimits(m_states))return failCapacity();const auto value=encoded();if(QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact).size()>metadataBytes)return failCapacity();
    return m_manifest&&m_manifest->submit(value);
}
bool WindowFolderTabs::enablePersistence(){
    if(m_persistent)return m_storageOkay;m_persistent=true;const auto baseline=RuntimePaths::tabManifestSnapshot(&m_storageOkay);if(!m_storageOkay)return false;
    auto value=baseline;value.remove("_location");value.remove("volumeLabels");if(!value.contains("schema"))value.clear();
    auto initial=value.isEmpty()?encoded():value;const auto location=RuntimePaths::tabManifestLocation(baseline);if(!location.isEmpty())RuntimePaths::updateTabManifestLocation(&initial,location);
    m_manifest=new TabManifestStore(initial,this,{},baseline);const QPointer<WindowFolderTabs> owner=this;
    m_manifest->setCommitObserver([owner](const QVariantMap &manifest,bool success){if(owner)owner->manifestCommitted(manifest,success);});
    bindLocationPersistence();
    if(value.isEmpty()){startRecoveryImport();return true;}
    const auto tabs=value.value("tabs").toList();const int current=value.value("current").toInt();
    if(value.value("schema").toInt()!=1||tabs.isEmpty()||tabs.size()>maximumTabs||current<0||current>=tabs.size()||QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact).size()>metadataBytes){m_storageOkay=false;return false;}
    QVector<FileBrowser::State> states;int presentationBytes=0;for(const auto &item:tabs){FileBrowser::State state;if(!decode(item.toMap(),state)){m_storageOkay=false;return false;}
        if(state.tabPresentation.size()>totalPresentationBytes-presentationBytes)state.tabPresentation.clear();else presentationBytes+=state.tabPresentation.size();
        if(!state.tabCacheToken.isEmpty())m_committedSnapshotStates.insert(state.tabCacheToken,encode(state));
        states.append(std::move(state));}
    m_states=std::move(states);m_current=current;m_restoreOnBind=true;
    QStringList tokens;for(const auto &state:m_states)if(!state.tabCacheToken.isEmpty()){tokens.append(state.tabCacheToken);m_committedTokens.insert(state.tabCacheToken);}FolderTabCache::setPersistentTokens(tokens);
    if(!m_states[current].tabCacheToken.isEmpty()&&!m_states[current].tabCacheStale)preloadSnapshot(m_states[current].tabCacheToken,m_states[current].directory,m_snapshotRevisions.value(m_states[current].tabCacheToken));
    if(m_browser){
        if(!m_states[m_current].tabCacheToken.isEmpty()&&(!fullyLoaded(m_browser->localFiles(),m_states[m_current])||m_browser->hasStartupPreview())){activateRetained(m_current,false);present();startRecoveryImport();return true;}
        m_restoreOnBind=false;auto state=preparedState(m_current);
        auto current=m_browser->state(),comparison=state;current.tabPresentation.clear();comparison.tabPresentation.clear();
        if(encode(current)!=encode(comparison)){
            const auto saved=m_manifest->location();
            if(!state.tabCacheStale&&saved.value("directory").toString()==state.directory)state.rows=FileStartupSnapshot::decode(saved.value("firstScreen").toMap(),state.directory);
            m_browser->restoreState(state);
        }
        m_viewIndex=m_current;
    }
    present();startRecoveryImport();return true;
}
void WindowFolderTabs::startRecoveryImport(){
    if(!m_manifest||m_recoveryImportActive||m_recoveryScanStarted||m_current<0||m_current>=m_states.size())return;m_recoveryScanStarted=true;m_recoveryImportActive=true;const QPointer<WindowFolderTabs> owner=this;
    if(!m_manifest->listRecoveries(this,[owner](bool okay,QStringList ids){if(!owner)return;if(!okay){owner->reportRecoveryImportFailure();owner->finishRecoveryImport();return;}owner->m_recoveryQueue=std::move(ids);owner->nextRecoveryImport();})){reportRecoveryImportFailure();finishRecoveryImport();}
}
void WindowFolderTabs::reportRecoveryImportFailure(bool capacity){
    if(m_window)AppToast::show(m_window,capacity?QString::fromUtf16(u"\u6062\u590d\u6807\u7b7e\u8d85\u51fa\u5bb9\u91cf\uff0c\u8bf7\u5173\u95ed\u90e8\u5206\u6807\u7b7e\u540e\u91cd\u542f\u91cd\u8bd5"):QString::fromUtf16(u"\u6062\u590d\u6807\u7b7e\u5931\u8d25\uff0c\u8bf7\u68c0\u67e5\u540e\u91cd\u542f\u91cd\u8bd5"),AppToast::Level::Error);
}
void WindowFolderTabs::finishRecoveryImport(){
    m_recoveryQueue.clear();m_recoveryImportActive=false;if(m_exitPreparing)finishExitPreparation();
}
void WindowFolderTabs::nextRecoveryImport(){
    if(!m_manifest||m_recoveryQueue.isEmpty()||m_exitPreparing){finishRecoveryImport();return;}
    const auto id=m_recoveryQueue.takeFirst();const QPointer<WindowFolderTabs> owner=this;
    const auto remove=[owner,id]{if(!owner||!owner->m_manifest)return;
        if(!owner->m_manifest->removeRecovery(id,owner,[owner](bool okay){if(owner){if(!okay){owner->reportRecoveryImportFailure();owner->finishRecoveryImport();}else owner->nextRecoveryImport();}})){owner->reportRecoveryImportFailure();owner->finishRecoveryImport();}};
    if(m_manifest->current().value("recoveryImports").toMap().contains(id)){remove();return;}
    if(!m_manifest->readRecovery(id,this,[owner,id,remove](bool okay,QVariantMap saved){
        if(!owner)return;if(!okay){owner->reportRecoveryImportFailure();owner->finishRecoveryImport();return;}if(owner->m_exitPreparing){owner->finishRecoveryImport();return;}
        const auto entries=saved.value("tabs").toList();const int selected=saved.value("current",-1).toInt();
        if(entries.isEmpty()||selected<0||selected>=entries.size()||owner->m_states.size()+entries.size()>maximumTabs){
            owner->reportRecoveryImportFailure(owner->m_states.size()+entries.size()>maximumTabs);owner->finishRecoveryImport();return;}
        auto recovery=std::make_shared<FolderTabRecoveryImport>();recovery->id=id;recovery->manifest=std::move(saved);owner->verifyRecoveryImport(recovery);
    })){reportRecoveryImportFailure();finishRecoveryImport();}
}
void WindowFolderTabs::verifyRecoveryImport(const std::shared_ptr<FolderTabRecoveryImport> &recovery){
    if(m_exitPreparing){finishRecoveryImport();return;}const auto entries=recovery->manifest.value("tabs").toList();
    while(recovery->next<entries.size()){
        FileBrowser::State state;if(!decode(entries.at(recovery->next++).toMap(),state)){reportRecoveryImportFailure();finishRecoveryImport();return;}
        if(state.tabCacheToken.isEmpty())continue;
        auto decoder=std::make_shared<LocalFileSnapshotChunkDecoder>(state.directory);const QPointer<WindowFolderTabs> owner=this;
        FolderTabCache::readChunksAsync(state.tabCacheToken,this,[decoder](const QByteArray &chunk){return decoder->append(chunk);},[owner,recovery,decoder](bool okay){
            if(!owner)return;if(!okay||!decoder->finish()){owner->reportRecoveryImportFailure();owner->finishRecoveryImport();return;}owner->verifyRecoveryImport(recovery);
        });return;
    }
    commitRecoveryImport(recovery);
}
void WindowFolderTabs::commitRecoveryImport(const std::shared_ptr<FolderTabRecoveryImport> &recovery){
    if(m_exitPreparing){finishRecoveryImport();return;}const auto entries=recovery->manifest.value("tabs").toList();
    auto proposed=m_states;QHash<QString,QVariantMap> recoveredSnapshots;QSet<QString> identities;for(const auto &state:proposed)identities.insert(LocalFiles::pathIdentity(state.directory));
    for(const auto &entry:entries){FileBrowser::State state;if(!decode(entry.toMap(),state)){reportRecoveryImportFailure();finishRecoveryImport();return;}
        const auto identity=LocalFiles::pathIdentity(state.directory);if(identities.contains(identity))continue;
        if(proposed.size()>=maximumTabs){reportRecoveryImportFailure(true);finishRecoveryImport();return;}
        identities.insert(identity);if(!state.tabCacheToken.isEmpty())recoveredSnapshots.insert(state.tabCacheToken,entry.toMap());proposed.append(std::move(state));}
    if(!historyExpansionWithinLimits(proposed)){reportRecoveryImportFailure(true);finishRecoveryImport();return;}auto manifest=encodeTabsWithSnapshots(proposed,m_current,m_committedSnapshotStates,recoveredSnapshots);auto imports=m_manifest->current().value("recoveryImports").toMap();imports.insert(recovery->id,recovery->manifest.value("current"));manifest.insert("recoveryImports",imports);
    if(QJsonDocument::fromVariant(manifest).toJson(QJsonDocument::Compact).size()>metadataBytes){reportRecoveryImportFailure(true);finishRecoveryImport();return;}
    const auto previous=m_states;m_states=std::move(proposed);++m_detachGeneration;
    if(!m_manifest->submit(manifest)){m_states=previous;reportRecoveryImportFailure();finishRecoveryImport();return;}
    for(auto it=recoveredSnapshots.cbegin();it!=recoveredSnapshots.cend();++it)m_committedSnapshotStates.insert(it.key(),it.value());
    present();const QPointer<WindowFolderTabs> owner=this;
    if(!m_manifest->flush(this,[owner,recovery](bool success){if(!owner)return;if(!success){owner->reportRecoveryImportFailure();owner->finishRecoveryImport();return;}
        if(!owner->m_manifest->removeRecovery(recovery->id,owner,[owner](bool okay){if(!owner)return;if(!okay){owner->reportRecoveryImportFailure();owner->finishRecoveryImport();}else owner->nextRecoveryImport();})){owner->reportRecoveryImportFailure();owner->finishRecoveryImport();}
    })){reportRecoveryImportFailure();finishRecoveryImport();}
}
void WindowFolderTabs::revealPendingTransfer(){
    if(!m_pendingTransferTab||!m_browser||m_viewIndex!=m_current||m_current<0||m_current>=m_states.size())return;
    const auto &state=m_states[m_current];
    if(state.runtimeTabId!=m_pendingTransferTab||LocalFiles::pathIdentity(m_browser->directory())!=LocalFiles::pathIdentity(state.directory))return;
    m_pendingTransferTab=0;
    m_browser->revealOnPresentedDirectory(state.directory,std::exchange(m_pendingTransferPaths,{}));
}
void WindowFolderTabs::present(){
    if(!m_bar)return;
    QStringList labels,toolTips;for(const auto &state:m_states){const auto path=QDir::fromNativeSeparators(state.directory);auto label=QFileInfo(path).fileName();if(label.isEmpty())label=path;
        if(label.isEmpty())label=QString::fromUtf16(u"\u6b64\u7535\u8111");labels.append(label);toolTips.append(state.directory.isEmpty()?label:QDir::toNativeSeparators(state.directory));}
    if(m_states.size()>1&&m_bar->count()<=1)m_bar->setLocked(true);
    m_bar->setTabs(labels,m_current,toolTips);if(m_window){m_window->titleBar()->setPageTabsVisible(m_browser&&m_states.size()>1);
        auto *action=m_states.size()>1?m_captionAction:m_mergeAction.data();
        m_window->setTitleMenuAction(action,action?[this](QWidget *,QAction *,QPoint position)->QMenu *{int index=m_current;const auto point=m_bar->mapFromGlobal(position);
            for(int item=0;item<count();++item)if(m_bar->tabRect(item).contains(point)){index=item;break;}return showTabMenu(index,position);}:FramelessWindow::TitleMenuFactory{});
        if(!m_preserveCaption&&m_states.size()==1){const auto location=FileLocations::browserLocation(m_states.first().directory);m_window->titleBar()->setTitle(location.title);}}
    synchronizeConnection();emit changed();
    // Preload nearby inactive tabs without putting disk work on selection.
    // An evicted neighbour may be retried on a new presentation, not on each
    // preload completion; this avoids a self-sustaining LRU reload loop.
    if(m_states.size()>1){const auto &token=m_states[(m_current+1)%m_states.size()].tabCacheToken;
        if(!token.isEmpty()&&!m_decodedSnapshots.contains(token)&&!m_snapshotPreloads.contains(token)&&!m_snapshotUnavailable.contains(token))m_snapshotAttempted.remove(token);}
    preloadInactiveSnapshots();
    if(!m_legacyRecoveryStartQueued){m_legacyRecoveryStartQueued=true;const QPointer<WindowFolderTabs> owner=this;QMetaObject::invokeMethod(this,[owner]{if(owner){owner->m_legacyRecoveryStartQueued=false;owner->startLegacyRecovery();}},Qt::QueuedConnection);}
}
bool WindowFolderTabs::open(const QString &directory,const QStringList &selection){
    const auto location=FileLocations::browserLocation(directory);if(!location.valid)return false;capture();
    const auto reveal=[this,&selection](int index){
        if(selection.isEmpty())return;
        auto &state=m_states[index];state.selection=selection;
        if(state.historyIndex>=0&&state.historyIndex<state.history.size())state.history[state.historyIndex].selection=selection;
        if(index==m_current&&m_viewIndex==index&&m_browser)m_browser->revealSelection(selection,true);
    };
    if(!m_states.isEmpty()){const auto identity=LocalFiles::pathIdentity(location.directory);
        if(m_current>=0&&LocalFiles::pathIdentity(m_states[m_current].directory)==identity){reveal(m_current);activateRetained(m_current,false);return true;}
        for(int index=0;index<m_states.size();++index)if(LocalFiles::pathIdentity(m_states[index].directory)==identity){reveal(index);activateRetained(index,false);return true;}
    }
    if(m_states.size()>=maximumTabs)return false;
    auto state=(m_current>=0?m_states[m_current]:FileBrowser::State{}).forDirectory(location.directory);
    ++m_detachGeneration;m_states.append(std::move(state));reveal(m_states.size()-1);if(QJsonDocument::fromVariant(encoded()).toJson(QJsonDocument::Compact).size()>metadataBytes){m_states.removeLast();return false;}
    activateRetained(m_states.size()-1,false);return true;
}
void WindowFolderTabs::activate(int index){
    activateRetained(index,true,m_bar&&m_bar->pointerActivationActive());
}
void WindowFolderTabs::deliverLateSnapshot(){
    const auto request=m_lateSnapshot;if(!request.tabId||!request.published||m_lateSnapshotContext||!m_browser||m_switching||m_exitPreparing||m_current<0||m_current>=m_states.size()||m_viewIndex!=m_current)return;
    const auto state=m_states[m_current];auto *browser=m_browser.data();auto *source=browser->localFiles();
    const auto valid=[&]{return state.runtimeTabId==request.tabId&&m_activationGeneration==request.generation&&state.tabCacheToken==request.token&&!state.tabCacheStale&&!state.tabRootRemoved&&m_contentRevisions.value(request.tabId)==request.contentRevision&&m_snapshotRevisions.value(request.token)==request.snapshotRevision&&presentationKey(state)==request.key&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(state.directory)&&browser->viewportIntentGeneration()==request.viewportGeneration&&browser->selectedIds()==request.selection;};
    auto *view=browser->activeView();const auto root=view?view->rootIndex():QModelIndex();const bool matchingRoot=view&&view->model()&&(state.directory.isEmpty()?!root.isValid():root.isValid()?LocalFiles::pathIdentity(root.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(state.directory):view->model()->rowCount(root)==0);
    if(!valid()||!matchingRoot||!source||(source->isDirectoryLoaded(state.directory)&&!browser->treeRowsAwaitingRestoration())||!state.query.isEmpty()||state.starredOnly||state.filterType||!state.dateFrom.isEmpty()||!state.dateTo.isEmpty()){m_lateSnapshot={};return;}
    if(!state.rows||!state.tabProjection){if(!m_snapshotPreloads.contains(request.token))m_lateSnapshot={};return;}
    if(!LocalFileSnapshot::completeForPresentation(state.rows,state.directory,state.expanded,state.scrollIdentity)){m_lateSnapshot={};return;}
    const QPointer<WindowFolderTabs> owner=this;const QPointer<FileBrowser> guarded=browser;const QPointer<QObject> context=new QObject(this);m_lateSnapshotContext=context;auto target=state;target.retainedRowsPrepared=true;
    browser->prepareTabState(target,context,[owner,guarded,context,request,target](FileBrowser::TabPreparation result){
        if(!owner)return;const auto retire=qScopeGuard([owner,request]{if(owner&&owner->m_lateSnapshot.tabId==request.tabId&&owner->m_lateSnapshot.generation==request.generation)owner->m_lateSnapshot={};});if(!guarded||!context)return;owner->m_lateSnapshotContext.clear();context->deleteLater();if(result==FileBrowser::TabPreparation::Rejected)return;
        const int index=owner->m_current;if(index<0||index>=owner->m_states.size()||owner->m_viewIndex!=index||owner->m_browser!=guarded||owner->m_switching||owner->m_exitPreparing)return;
        const auto &current=owner->m_states[index];auto *source=guarded->localFiles();
         if(!source||(source->isDirectoryLoaded(current.directory)&&!guarded->treeRowsAwaitingRestoration()))return;
         if(owner->m_lateSnapshot.tabId!=request.tabId||owner->m_lateSnapshot.generation!=request.generation||current.runtimeTabId!=request.tabId||owner->m_activationGeneration!=request.generation||current.tabCacheToken!=request.token||current.tabCacheStale||current.tabRootRemoved||owner->m_contentRevisions.value(request.tabId)!=request.contentRevision||owner->m_snapshotRevisions.value(request.token)!=request.snapshotRevision||presentationKey(current)!=request.key||LocalFiles::pathIdentity(guarded->directory())!=LocalFiles::pathIdentity(current.directory)||guarded->viewportIntentGeneration()!=request.viewportGeneration||guarded->selectedIds()!=request.selection||!target.tabProjection||current.tabProjection!=target.tabProjection||current.rows!=target.rows||!LocalFileSnapshot::completeForPresentation(target.rows,target.directory,target.expanded,target.scrollIdentity))return;
        auto *view=guarded->activeView();const auto root=view?view->rootIndex():QModelIndex();if(!view||!view->model()||(!current.directory.isEmpty()&&(root.isValid()?LocalFiles::pathIdentity(root.data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(current.directory):view->model()->rowCount(root)>0)))return;
        owner->m_lateSnapshot={};const QScopedValueRollback<bool> switching(owner->m_switching,true);guarded->restoreState(target);
    });
}
void WindowFolderTabs::cancelLateSnapshot(){m_lateSnapshot={};delete m_lateSnapshotContext.data();m_lateSnapshotContext.clear();}
quint64 WindowFolderTabs::cancelActivation(){cancelLateSnapshot();m_activationTargetId=0;m_structuralTargetId=0;disconnect(m_activationReady);m_activationReady={};delete m_activationContext.data();m_activationContext.clear();if(m_browser){m_browser->setTabPreparationPending(false);m_browser->setRetainedSnapshotPending(false);}return ++m_activationGeneration;}
void WindowFolderTabs::activateRetained(int index,bool captureCurrent,bool focusFromPointer){
    ensureTabIds();
    if(index<0||index>=m_states.size())return;
    const auto recoveryId=m_legacyRecovery?m_legacyRecoveryId:m_legacyRecoveryResumeId;
    const auto protectedRecoveryId=recoveryId&&recoveryId==m_states[index].runtimeTabId?recoveryId:0;
    if(!protectedRecoveryId)cancelLegacyRecovery(true);
    if(m_switching){m_deferredActivation=index;m_deferredCapture=captureCurrent;m_deferredPointerFocus=focusFromPointer;m_deferredDetachGeneration=m_detachGeneration;return;}
    if(captureCurrent&&m_browser&&m_browser->localFiles()&&m_browser->localFiles()->structuralChangeInProgress()){
        m_structuralTargetId=m_states[index].runtimeTabId;m_structuralCapture=captureCurrent;m_structuralPointerFocus=focusFromPointer;
        if(!m_structuralActivationQueued){m_structuralActivationQueued=true;const QPointer<WindowFolderTabs> owner=this;
            QMetaObject::invokeMethod(this,[owner]{if(!owner)return;owner->m_structuralActivationQueued=false;
                const auto id=std::exchange(owner->m_structuralTargetId,quint64(0));if(!id)return;
                for(int i=0;i<owner->m_states.size();++i)if(owner->m_states[i].runtimeTabId==id){owner->activateRetained(i,owner->m_structuralCapture,owner->m_structuralPointerFocus);break;}
            },Qt::QueuedConnection);}
        return;
    }
    const QPointer<QWidget> focusAtRequest=QApplication::focusWidget();
    QElapsedTimer trace;if(qEnvironmentVariableIsSet("FRAME_PROFILE_PRESENTATION_STAGES"))trace.start();
    if(index==m_current&&m_viewIndex==index&&m_browser&&!m_restoreOnBind&&LocalFiles::pathIdentity(m_browser->directory())==LocalFiles::pathIdentity(m_states[index].directory)){if(!m_browser->retainedSnapshotPending())cancelActivation();present();if(focusFromPointer&&m_window&&m_window->isActiveWindow()&&m_browser->activeView())m_browser->activeView()->setFocus(Qt::MouseFocusReason);return;}
    if(captureCurrent)capture(true,protectedRecoveryId);auto target=m_states[index];
    const auto targetRowsKey=(target.tabProjectionFresh||target.tabProjectionProvisional)?m_tabProjectionTokens.value(target.runtimeTabId):target.tabCacheToken;
    if(target.rows&&(!target.tabCacheStale||target.tabProjectionFresh||target.tabProjectionProvisional)&&m_decodedSnapshots.contains(targetRowsKey)){m_snapshotLru.removeAll(targetRowsKey);m_snapshotLru.append(targetRowsKey);}
    // The live model already owns the complete presentation. Decoding and
    // allocating a first-screen snapshot only to discard it below adds work to
    // every warm tab switch, especially when many tree rows are visible.
    if(!m_browser||!fullyLoaded(m_browser->localFiles(),target)||m_browser->hasStartupPreview())target=preparedState(index);
    cancelActivation();
    if(trace.isValid())qInfo("tab-stage captured index=%d ms=%lld",index,trace.elapsed());
    auto *browser=m_browser.data();if(!browser&&m_activateBrowser)browser=m_activateBrowser();
    if(browser&&browser->localFiles()&&target.tabRootRemoved)browser->localFiles()->reconcileDirectory(target.directory);
    // Recreating the retired page binds its browser and unbind() advances the
    // activation generation. The new request starts after that rebinding.
    const auto generation=m_activationGeneration;m_activationTargetId=target.runtimeTabId;
    if(browser&&browser->localFiles())browser->localFiles()->beginDirectoryRetry(target.directory);
    // The serialized first-screen snapshot is a cold-entry bridge. Replaying it
    // over an already loaded shared model creates a second structural layout and
    // can overwrite the live tab's saved anchor during the verification swap.
    if(browser&&!target.tabProjection&&fullyLoaded(browser->localFiles(),target)&&!browser->hasStartupPreview())target.rows.reset();
    const QPointer<WindowFolderTabs> owner=this;const QPointer<FileBrowser> browserGuard=browser;const auto commit=[owner,browserGuard,index,generation,trace,focusFromPointer,focusAtRequest](FileBrowser::State target,bool ready,bool preview=false){
        if(!owner||generation!=owner->m_activationGeneration||index<0||index>=owner->m_states.size())return;
        auto *browser=browserGuard.data();if(!browser)return;browser->setTabPreparationPending(false);
        if(!ready){owner->m_activationTargetId=0;if(owner->m_current==index){owner->m_current=owner->m_viewIndex;owner->present();}return;}
        const auto replay=qScopeGuard([owner]{
            if(!owner||owner->m_deferredActivation<0)return;
            const int deferred=std::exchange(owner->m_deferredActivation,-1);
            const auto detach=owner->m_deferredDetachGeneration,activation=owner->m_activationGeneration;
            const bool capture=owner->m_deferredCapture,focus=owner->m_deferredPointerFocus;
            QMetaObject::invokeMethod(owner,[owner,deferred,detach,activation,capture,focus]{
                if(owner&&owner->m_detachGeneration==detach&&owner->m_activationGeneration==activation)owner->activateRetained(deferred,capture,focus);
            },Qt::QueuedConnection);
        });
        const QScopedValueRollback<bool> switching(owner->m_switching,true);
        if(trace.isValid())qInfo("tab-stage prepared index=%d ms=%lld",index,trace.elapsed());
        // Keep outgoing paints attributed to the outgoing tab while the new
        // view is constructed and positioned. Publish the tab identity only
        // after the browser transaction is complete.
        auto committed=target;
        committed.tabRootRemoved=owner->m_states[index].tabRootRemoved;
        if(!committed.tabProjection&&!committed.retainedRowsPrepared&&fullyLoaded(browser->localFiles(),committed))committed.rows.reset();
        owner->bind(browser);if(preview)browser->setRetainedSnapshotPending(true);
        const auto restored=browser->restoreState(committed);
        if(trace.isValid())qInfo("tab-stage restored index=%d ms=%lld",index,trace.elapsed());
        const auto publish=[owner,browserGuard,index,generation,trace,preview,focusFromPointer,focusAtRequest]{
            if(!owner||generation!=owner->m_activationGeneration||index<0||index>=owner->m_states.size())return;
            owner->m_activationReady={};owner->m_activationTargetId=0;
            owner->m_viewIndex=index;owner->m_current=index;owner->m_restoreOnBind=false;owner->m_states[index].searchResults.reset();owner->present();
            if(owner)owner->revealPendingTransfer();
            if(owner->m_lateSnapshot.tabId==owner->m_states[index].runtimeTabId&&owner->m_lateSnapshot.generation==generation&&browserGuard){owner->m_lateSnapshot.published=true;owner->m_lateSnapshot.viewportGeneration=browserGuard->viewportIntentGeneration();owner->m_lateSnapshot.selection=browserGuard->selectedIds();QMetaObject::invokeMethod(owner,&WindowFolderTabs::deliverLateSnapshot,Qt::QueuedConnection);}
            if(owner->m_legacyRecoveryResumeId)QMetaObject::invokeMethod(owner,[owner]{if(owner)owner->resumeLegacyRecovery();},Qt::QueuedConnection);
            const auto retired=owner->m_deferredProjectionRetirement;for(auto it=retired.cbegin();it!=retired.cend();++it)if(!browserGuard||browserGuard->activeTabProjection()!=it.key()){owner->m_deferredProjectionRetirement.remove(it.key());delete it.key();if(it.value().startsWith("live:")){owner->invalidateSnapshot(it.value());owner->releaseSnapshotMetadata(it.value());}}owner->retireCommittedTokens();
            if(focusFromPointer&&owner->m_window&&owner->m_window->isActiveWindow()&&browserGuard&&browserGuard->activeView()&&QApplication::focusWidget()==focusAtRequest.data())browserGuard->activeView()->setFocus(Qt::MouseFocusReason);
            if(trace.isValid())qInfo("tab-stage presented index=%d ms=%lld",index,trace.elapsed());
            owner->persist();if(trace.isValid())qInfo("tab-stage committed index=%d ms=%lld",index,trace.elapsed());
            if(!preview){delete owner->m_activationContext.data();owner->m_activationContext.clear();}
        };
        const auto publishCommitted=[owner,browserGuard,generation,publish]{
            if(!owner||!browserGuard||generation!=owner->m_activationGeneration)return;
            if(!browserGuard->presentationPending())publish();
            else owner->m_activationReady=QObject::connect(browserGuard,&FileBrowser::presentationPrepared,owner,[owner,browserGuard,publish]{
                if(!owner||!browserGuard||browserGuard->presentationPending())return;
                disconnect(owner->m_activationReady);publish();
            });
        };
        if(restored==FileBrowser::StateRestore::Rejected)return;
        if(restored==FileBrowser::StateRestore::Committed)publishCommitted();
        else owner->m_activationReady=QObject::connect(browser,&FileBrowser::directoryChanged,owner,
            [owner,browserGuard,generation,target=committed.directory,publishCommitted](const QString &directory){
                if(!owner||!browserGuard||generation!=owner->m_activationGeneration||
                   LocalFiles::pathIdentity(directory)!=LocalFiles::pathIdentity(target))return;
                disconnect(owner->m_activationReady);owner->m_activationReady={};publishCommitted();
            });
    };
    if(!browser)return;
    browser->setTabPreparationPending(true,target.directory);
    if(target.tabProjection&&target.rows&&(!target.tabCacheStale||target.tabProjectionFresh||target.tabProjectionProvisional)&&!target.tabRootRemoved){commit(target,true);return;}
    if(target.searchResults&&target.searchResults->flatResults()&&target.searchResults->complete()){commit(target,true);return;}
    const QPointer<QObject> context=new QObject(this);m_activationContext=context;
    QObject::connect(browser,&FileBrowser::mediaRestorationFailed,context,[owner,generation]{if(owner&&owner->m_activationGeneration==generation)owner->cancelActivation();});
    auto backgroundTarget=target;backgroundTarget.rows.reset();
    const auto prepare=[owner,browserGuard,context,target=backgroundTarget,generation,commit]{
        if(!owner||!browserGuard||!context||owner->m_activationGeneration!=generation)return;
        browserGuard->prepareTabState(target,context,[target,commit](FileBrowser::TabPreparation result){commit(target,result!=FileBrowser::TabPreparation::Rejected);});
    };
    if(!browser->localFiles()||(fullyLoaded(browser->localFiles(),target)&&!target.rows)){
        prepare();
        return;
    }
    const bool hydrateFromDisk=!target.tabCacheToken.isEmpty()&&!target.tabCacheStale;
    if(hydrateFromDisk){
        const auto found=m_decodedSnapshots.constFind(target.tabCacheToken);
        if(found!=m_decodedSnapshots.cend()&&found->revision==m_snapshotRevisions.value(target.tabCacheToken)&&
           LocalFileSnapshot::completeForPresentation(found->rows,target.directory,target.expanded,target.scrollIdentity)){
            target.rows=found->rows;m_snapshotLru.removeAll(target.tabCacheToken);m_snapshotLru.append(target.tabCacheToken);
        }
    }
    // A token-bound compact frame and its full snapshot are published in the
    // same manifest transaction; older unbound frames are legacy-only.
    if(target.rows){
        target.retainedRowsPrepared=true;
        browser->prepareTabState(target,context,[target,commit](FileBrowser::TabPreparation result){
            commit(target,result!=FileBrowser::TabPreparation::Rejected);
        });
        return;
    }
    if(hydrateFromDisk){preloadSnapshot(target.tabCacheToken,target.directory,m_snapshotRevisions.value(target.tabCacheToken));m_lateSnapshot={target.runtimeTabId,generation,m_contentRevisions.value(target.runtimeTabId),m_snapshotRevisions.value(target.tabCacheToken),0,target.tabCacheToken,presentationKey(target),{},false};}
    // A local cache read may itself stall. It never gates this tab request;
    // the later result is retained for a future activation.
    prepare();
}
bool WindowFolderTabs::deferCloseDuringModelChange(int index,bool others){
    // Model signals can reenter a close while Qt is changing rows.  Defer the
    // whole transaction until that change completes: removing the tab first
    // would publish its neighbour while the outgoing view is still visible.
    if(m_browser&&m_browser->localFiles()&&m_browser->localFiles()->structuralChangeInProgress()){
        const auto generation=m_detachGeneration;
        QMetaObject::invokeMethod(this,[this,index,others,generation]{if(generation==m_detachGeneration){if(others)closeOthers(index);else close(index);}},Qt::QueuedConnection);
        return true;
    }
    return false;
}
void WindowFolderTabs::close(int index){
    if(index<0||index>=m_states.size()||m_states.size()==1)return;
    // A target browser can already be restored while its tab is still waiting
    // for presentation. Never capture that target into the outgoing tab.
    const bool pendingView=m_browser&&m_viewIndex>=0&&m_viewIndex<m_states.size()&&
        LocalFiles::pathIdentity(m_browser->directory())!=LocalFiles::pathIdentity(m_states[m_viewIndex].directory);
    const auto pendingTargetId=m_activationTargetId;
    const auto closingId=m_states[index].runtimeTabId;
    const auto recoveryId=m_legacyRecovery?m_legacyRecoveryId:m_legacyRecoveryResumeId;
    const auto protectedRecoveryId=recoveryId&&recoveryId!=m_states[index].runtimeTabId?recoveryId:0;
    if(!protectedRecoveryId)cancelLegacyRecovery(true);
    if(deferCloseDuringModelChange(index,false))return;
    if(!pendingView)capture(true,protectedRecoveryId);const bool active=index==m_current;
    cancelActivation();retireTabCapture(m_states[index].runtimeTabId);if(!m_states[index].tabCacheToken.isEmpty())retireToken(m_states[index].tabCacheToken);
    ++m_detachGeneration;m_states.removeAt(index);if(m_states.size()==1)m_states.squeeze();if(index<m_current)--m_current;else if(active)m_current=qMin(index,int(m_states.size())-1);
    if(index<m_viewIndex)--m_viewIndex;else if(index==m_viewIndex)m_viewIndex=-1;
    if(pendingTargetId&&pendingTargetId!=closingId){
        int pendingIndex=-1;for(int i=0;i<m_states.size();++i)if(m_states[i].runtimeTabId==pendingTargetId){pendingIndex=i;break;}
        if(pendingIndex>=0)activateRetained(pendingIndex,false);else activateRetained(m_current,false);
    }else if(active||pendingView)activateRetained(m_current,false);
    present();persist();
}
void WindowFolderTabs::move(int from,int to){
    if(from<0||to<0||from>=m_states.size()||to>=m_states.size()||from==to)return;capture();m_states.move(from,to);
    ++m_detachGeneration;cancelActivation();if(m_current==from)m_current=to;else if(from<m_current&&to>=m_current)--m_current;else if(from>m_current&&to<=m_current)++m_current;
    if(m_viewIndex==from)m_viewIndex=to;else if(from<m_viewIndex&&to>=m_viewIndex)--m_viewIndex;else if(from>m_viewIndex&&to<=m_viewIndex)++m_viewIndex;present();persist();
}
void WindowFolderTabs::detach(int index){
    const quint64 trace=++detachTraceSequence;QElapsedTimer clock;clock.start();
    qInfo("folder-tab-detach id=%llu stage=admission index=%d count=%d current=%d handler=%d switching=%d",static_cast<unsigned long long>(trace),index,int(m_states.size()),m_current,int(bool(m_detachHandler)),int(m_switching));
    if(!m_detachHandler||index<0||index>=m_states.size()||m_states.size()<2){qWarning("folder-tab-detach id=%llu stage=admission result=rejected elapsed-ms=%lld",static_cast<unsigned long long>(trace),clock.elapsed());return;}
    const auto entry=m_states[index];const auto path=QDir::fromNativeSeparators(entry.directory);
    const char *kind=path.isEmpty()?"computer":path.startsWith("//")?"unc":path.size()>1&&path[1]==':'?"drive":"absolute";
    qInfo("folder-tab-detach id=%llu stage=source kind=%s cache=%d rows=%d stale=%d selection-count=%d",static_cast<unsigned long long>(trace),kind,int(!entry.tabCacheToken.isEmpty()),int(bool(entry.rows)),int(entry.tabCacheStale),int(entry.selection.size()));
    capture();qInfo("folder-tab-detach id=%llu stage=capture result=complete elapsed-ms=%lld",static_cast<unsigned long long>(trace),clock.elapsed());
    const auto generation=++m_detachGeneration;const auto directory=m_states[index].directory;const QPointer<WindowFolderTabs> owner=this;
    m_detachHandler(m_states[index],[owner,index,generation,directory,trace,clock](bool okay){
        const bool current=owner&&owner->m_detachGeneration==generation&&index<owner->m_states.size()&&owner->m_states[index].directory==directory;
        qInfo("folder-tab-detach id=%llu stage=receipt result=%s current=%d elapsed-ms=%lld",static_cast<unsigned long long>(trace),okay?"success":"failure",int(current),clock.elapsed());
        if(owner&&okay&&current){owner->m_states[index].tabCacheToken.clear();owner->close(index);qInfo("folder-tab-detach id=%llu stage=commit result=closed elapsed-ms=%lld",static_cast<unsigned long long>(trace),clock.elapsed());}
        else if(!current)qWarning("folder-tab-detach id=%llu stage=commit result=cancelled elapsed-ms=%lld",static_cast<unsigned long long>(trace),clock.elapsed());
    });
}
bool WindowFolderTabs::adoptTransferredRows(const FileBrowser::State &state){
    if(!m_browser||m_current<0||m_current>=m_states.size()||!state.rows||state.tabRootRemoved||(state.tabCacheStale&&!state.tabProjectionFresh))return false;
    if(LocalFiles::pathIdentity(m_states[m_current].directory)!=LocalFiles::pathIdentity(state.directory))return false;
    ensureTabIds();qint64 raw=0;
    for(const auto &row:state.rows->rows){raw+=qint64(row.path.size()+row.parentPath.size()+row.editName.size())*2;for(const auto &value:row.display)raw+=qint64(value.size())*2;}
    if(!retainLiveTabRows(m_states[m_current].runtimeTabId,state.rows,raw))return false;
    m_browser->restoreState(m_states[m_current]);return true;
}
