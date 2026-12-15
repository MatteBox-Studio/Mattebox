#include <QtTest>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QLabel>
#include <QRegularExpression>
#include <QLockFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QContextMenuEvent>
#include <QMenu>
#include <QAction>
#include <QTimer>
#include <QEventLoop>
#include <QVariantAnimation>
#include <QClipboard>
#include <QMimeData>
#include <QLineEdit>
#include <QSemaphore>
#include <QThreadPool>
#include <QElapsedTimer>
#include <QTreeView>
#include <QStandardItemModel>
#include <QScrollBar>
#include "helpers/tab_snapshot_probe.h"
#include "helpers/first_screen_scroll_benchmark.h"
#include "helpers/first_screen_ab_benchmark.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/file_tree.h"
#include "ui/delegates/file_delegate.h"
#include "ui/controls/file_startup_snapshot.h"
#include "ui/controls/title_tab_bar.h"
#include "ui/controls/navigation_splitter.h"
#include "ui/models/file_model.h"
#include "ui/models/local_files.h"
#include "ui/models/local_file_snapshot.h"
#include "ui/models/file_hierarchy.h"
#include <QAbstractItemView>
#include "runtime/folder_tab_cache.h"
#include "runtime/file_operations.h"
#include "ui/controls/item_attention.h"
#include "runtime/file_directory_snapshot.h"
#include "runtime/runtime_paths.h"
#include "runtime/runtime_log.h"
#include "runtime/directory_monitor.h"
#include "runtime/tab_manifest_store.h"
#include "helpers/tab_projection_failure_probe.h"
#include "helpers/tab_projection_window_lifecycle_probe.h"
#include "helpers/tab_projection_parent_rename_probe.h"
#include "helpers/tab_legacy_expansion_probe.h"
#include "helpers/directory_history_expansion_probe.h"
#include "helpers/tab_atomic_restore_probe.h"

class FolderTabRecoveryTests final:public QObject {
    Q_OBJECT
private slots:
    void resultAttentionWaitsForLiveProjection(){
        QTemporaryDir files;QVERIFY(files.isValid());
        FileBrowser browser;browser.resize(800,500);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *local=browser.localFiles();
        // Publish the native receipt first, but give the visible tab the
        // preceding snapshot to make the ordering race deterministic.
        const auto before=LocalFileSnapshot::capture(local,files.path(),{});QVERIFY(before);
        const auto path=files.filePath("new-result.txt");QFile output(path);QVERIFY(output.open(QIODevice::WriteOnly));output.close();
        local->reloadDirectory(files.path(),true);QTRY_VERIFY(local->index(path).isValid());
        const auto after=LocalFileSnapshot::capture(local,files.path(),{});QVERIFY(after);
        auto *projection=new LocalFileSnapshot(before,local,&browser);auto state=browser.state();
        state.rows=before;state.tabProjection=projection;state.tabProjectionFresh=true;
        QCOMPARE(browser.restoreState(state),FileBrowser::StateRestore::Committed);
        QTRY_VERIFY(browser.activeTabProjection()==projection&&!browser.presentationPending());
        auto *view=browser.activeView();QVERIFY(view);QVERIFY(!browser.viewIndex(path).isValid());
        bool completed=false;QVERIFY(browser.revealChangedItems({path},[&]{completed=true;}));
        QTRY_VERIFY(completed);QVERIFY(view->findChild<QObject *>("pendingResultAttention"));
        projection->replaceRows(after);
        QTRY_VERIFY(ItemAttention::opacity(view,browser.viewIndex(path))>0);
        auto *motion=view->findChild<QObject *>("itemAttention")->findChild<QVariantAnimation *>();
        QVERIFY(motion);QCOMPARE(motion->loopCount(),2);
        QTRY_VERIFY(!view->findChild<QObject *>("pendingResultAttention"));
    }
    void expandedDropWaitsForChildAndSurvivesProjectionReset(){verifyExpandedDropAttention();}
    void pageReentryPaintsRetainedExpansionAndNames(){verifyPageReentryPaint();}
    void coldTreeDoesNotPaintPartialReceipts();
    void retainedTreePublishesMetadataOnlyWithRows(){verifyRetainedTreeMetadataCommit();}
    void pageRetirementCaptureStopsAtBudget(){verifyPageRetirementCaptureBudget();}
    void snapshotPublicationCoalescesAndCancelsOnViewRetirement(){
        FileModel model;while(model.rowCount())model.removeRow(0);const auto parent=model.addFolder("parent");model.addFolder("child",parent);
        FileHierarchy hierarchy(&model);FileTree tree(&hierarchy);tree.resize(500,400);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
        const auto index=hierarchy.index(0,0);tree.setExpanded(index,true);QTRY_VERIFY(!tree.disclosureAnimationRunning());
        auto initial=std::make_shared<LocalFileRows>();LocalFileSnapshot snapshot(initial,nullptr,nullptr);snapshot.bindDisclosureGuard(&tree);
        QSignalSpy resets(&snapshot,&QAbstractItemModel::modelReset);tree.setExpanded(index,false);QVERIFY(tree.disclosureAnimationRunning());
        auto first=std::make_shared<LocalFileRows>(),latest=std::make_shared<LocalFileRows>();snapshot.replaceRows(first);snapshot.replaceRows(latest);
        QCOMPARE(resets.size(),0);QCOMPARE(snapshot.rows(),LocalFileSnapshot::Rows(initial));QTRY_COMPARE(resets.size(),1);QCOMPARE(snapshot.rows(),LocalFileSnapshot::Rows(latest));
        tree.setExpanded(index,true);QVERIFY(tree.disclosureAnimationRunning());snapshot.replaceRows(first);snapshot.bindDisclosureGuard(nullptr);
        QTRY_VERIFY(!tree.disclosureAnimationRunning());QCOMPARE(resets.size(),1);QCOMPARE(snapshot.rows(),LocalFileSnapshot::Rows(latest));
    }
    void projectionRecoveryTransfersToReplacementView(){
        QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(RuntimePaths::initialize(previous,false));});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
        auto *local=browser->localFiles();const auto rows=LocalFileSnapshot::capture(local,files.path(),{});QVERIFY(rows);auto *first=new LocalFileSnapshot(rows,local,&window);auto state=browser->state();state.rows=rows;state.tabProjection=first;state.tabProjectionFresh=true;
        QCOMPARE(browser->restoreState(state),FileBrowser::StateRestore::Committed);QTRY_VERIFY_WITH_TIMEOUT(browser->activeTabProjection()==first&&!browser->presentationPending(),15000);
        auto *view=browser->activeView();QVERIFY(view&&view->rootIndex().isValid());view->setRootIndex({});browser->scheduleProjectionRootRecovery(view);QVERIFY(browser->m_projectionRootRecoveryQueued);
        auto *replacement=new LocalFileSnapshot(rows,local,&window);browser->m_snapshot=replacement;browser->m_state.tabProjection=replacement;browser->m_projection=replacement;browser->m_filter->setSourceModel(replacement);view->setRootIndex({});browser->scheduleProjectionRootRecovery(view);
        QTRY_VERIFY_WITH_TIMEOUT(browser->activeTabProjection()==replacement&&browser->activeView()&&browser->activeView()->rootIndex().isValid()&&LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(files.path()),15000);
    }
    void retainedProjectionRecoversRootLostDuringModelReset(){
        QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(RuntimePaths::initialize(previous,false));});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QFile expected(files.filePath("expected.txt"));QVERIFY(expected.open(QIODevice::WriteOnly));expected.close();TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);auto *local=browser->localFiles();QVERIFY(local);
        const auto rows=LocalFileSnapshot::capture(local,files.path(),{});QVERIFY(rows);auto *projection=new LocalFileSnapshot(rows,local,&window);auto state=browser->state();state.rows=rows;state.tabProjection=projection;state.tabProjectionFresh=true;
        QCOMPARE(browser->restoreState(state),FileBrowser::StateRestore::Committed);QTRY_VERIFY_WITH_TIMEOUT(browser->activeTabProjection()==projection&&!browser->presentationPending(),15000);
        struct PaintProbe final:QObject{FileBrowser *browser=nullptr;QString target;bool wrong=false;int frames=0;
          bool eventFilter(QObject *object,QEvent *event)override{auto *view=browser->activeView();if(event->type()!=QEvent::Paint||!view||object!=view->viewport()||!view->model())return false;++frames;const auto root=view->rootIndex();if(view->model()->rowCount(root)>0&&(!root.isValid()||LocalFiles::pathIdentity(root.data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(target)))wrong=true;return false;}} paint;
        paint.browser=browser;paint.target=files.path();qApp->installEventFilter(&paint);const auto removePaint=qScopeGuard([&]{qApp->removeEventFilter(&paint);});
        auto broken=std::make_shared<LocalFileRows>(*rows);broken->paths.remove(LocalFiles::pathIdentity(files.path()));projection->replaceRows(broken);
        QTRY_VERIFY_WITH_TIMEOUT(!browser->activeTabProjection()&&browser->activeView()&&browser->activeView()->rootIndex().isValid()&&LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(files.path()),5000);
        browser->activeView()->viewport()->update();QTRY_VERIFY_WITH_TIMEOUT(paint.frames>0,5000);QVERIFY2(!paint.wrong,"A model reset painted a different directory root");QVERIFY(local->index(expected.fileName()).isValid());
    }
    void retainedProjectionRecoverySurvivesOwnerDeletion(){
        QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(RuntimePaths::initialize(previous,false));});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto window=std::make_unique<TemplateWindow>();window->restoreNavigation();window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));auto *browser=window->findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
        const auto rows=LocalFileSnapshot::capture(browser->localFiles(),files.path(),{});QVERIFY(rows);auto *projection=new LocalFileSnapshot(rows,browser->localFiles(),window.get());auto state=browser->state();state.rows=rows;state.tabProjection=projection;state.tabProjectionFresh=true;
        QCOMPARE(browser->restoreState(state),FileBrowser::StateRestore::Committed);QTRY_VERIFY_WITH_TIMEOUT(browser->activeTabProjection()==projection&&!browser->presentationPending(),15000);
        const QPointer<FileBrowser> guard=browser;browser->m_earlyVerificationReceipt=[&window]{window.reset();};browser->beginStructureChange();browser->activeView()->setRootIndex({});browser->endStructureChange();
        QTRY_VERIFY_WITH_TIMEOUT(!guard,15000);
    }
    void retainedProjectionRecoversLostViewRoot_data(){QTest::addColumn<int>("mode");QTest::newRow("tree")<<int(FileBrowser::Mode::Tree);QTest::newRow("details")<<int(FileBrowser::Mode::Details);QTest::newRow("tiles")<<int(FileBrowser::Mode::Tiles);}
    void retainedProjectionRecoversLostViewRoot(){
        QFETCH(int,mode);QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(RuntimePaths::initialize(previous,false));});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QFile expected(files.filePath("expected.txt"));QVERIFY(expected.open(QIODevice::WriteOnly));expected.close();TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);auto *local=browser->localFiles();QVERIFY(local);
        const auto rows=LocalFileSnapshot::capture(local,files.path(),{});QVERIFY(rows);auto *projection=new LocalFileSnapshot(rows,local,&window);auto state=browser->state();state.mode=static_cast<FileBrowser::Mode>(mode);state.rows=rows;state.tabProjection=projection;state.tabProjectionFresh=true;
        QCOMPARE(browser->restoreState(state),FileBrowser::StateRestore::Committed);QTRY_VERIFY_WITH_TIMEOUT(browser->activeTabProjection()==projection&&!browser->presentationPending(),15000);
        auto *view=browser->activeView();QVERIFY(view&&view->rootIndex().isValid());browser->beginStructureChange();view->setRootIndex({});browser->endStructureChange();
        QTRY_VERIFY_WITH_TIMEOUT(browser->activeTabProjection()==projection&&browser->activeView()&&browser->activeView()->rootIndex().isValid()&&LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(files.path()),15000);
        const auto entry=browser->viewIndex(expected.fileName());QVERIFY(entry.isValid());QCOMPARE(entry.data(Qt::ToolTipRole).toString(),entry.data(FileModel::PathRole).toString());
        QVERIFY(local->index(expected.fileName()).isValid());
    }
    void mismatchedRetainedProjectionRecoversTargetDirectory(){
        QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(RuntimePaths::initialize(previous,false));});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));QFile expected(root.filePath("Target/expected.txt"));QVERIFY(expected.open(QIODevice::WriteOnly));expected.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Other")));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
        auto rows=std::make_shared<LocalFileRows>();rows->directory=root.filePath("Other");LocalFileRows::Row wrong;wrong.path=rows->directory;wrong.editName=QStringLiteral("Other");wrong.folder=true;wrong.visible=true;wrong.childrenComplete=true;wrong.children.append(1);
        LocalFileRows::Row child;child.path=root.filePath("Other/child");child.parentPath=wrong.path;child.editName=QStringLiteral("child");child.parent=0;child.folder=true;child.visible=true;
        rows->rows={wrong,child};rows->roots={0};rows->paths.insert(LocalFiles::pathIdentity(wrong.path),0);rows->paths.insert(LocalFiles::pathIdentity(child.path),1);
        auto *projection=new LocalFileSnapshot(rows,browser->localFiles(),&window);auto state=browser->state();state.directory=root.filePath("Target");state.mode=FileBrowser::Mode::Tree;state.expanded.clear();state.rows=rows;state.tabProjection=projection;state.tabProjectionFresh=true;
        QCOMPARE(browser->restoreState(state),FileBrowser::StateRestore::Committed);
        QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(state.directory),15000);
        QTRY_VERIFY_WITH_TIMEOUT(browser->activeView()&&browser->activeView()->rootIndex().isValid()&&LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(state.directory),15000);
        QVERIFY(browser->localFiles()->index(expected.fileName()).isValid());
    }
    void unavailableRootDoesNotReadmitDescendants(){
        QStandardItemModel source;auto *drive=new QStandardItem(QStringLiteral("E:"));auto *child=new QStandardItem(QStringLiteral("child"));drive->appendRow(child);source.appendRow(drive);
        drive->setData(QStringLiteral("E:/"),FileModel::IdentityRole);drive->setData(true,FileModel::FolderRole);child->setData(QStringLiteral("E:/child"),FileModel::IdentityRole);child->setData(true,FileModel::FolderRole);
        FileViewFilter filter;filter.setSourceModel(&source);QCOMPARE(filter.rowCount(),1);QVERIFY(filter.isRecursiveFilteringEnabled());filter.setRootUnavailable(true);
        QCOMPARE(filter.rowCount(),0);QVERIFY(!filter.isRecursiveFilteringEnabled());filter.setRootUnavailable(false);QCOMPARE(filter.rowCount(),1);QVERIFY(filter.isRecursiveFilteringEnabled());
        filter.setRecursiveFilteringEnabled(false);filter.setRootUnavailable(true);filter.setRootUnavailable(false);QVERIFY(!filter.isRecursiveFilteringEnabled());
    }
    void mismatchedRootReportsOncePerView(){
        QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(RuntimePaths::initialize(previous,false));});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
        browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);auto *view=browser->activeView();QVERIFY(view&&view->model());QVERIFY(view->rootIndex().isValid());
        view->setRootIndex({});QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount({})>0,10000);browser->m_tabScreenDirty=true;QEvent paint(QEvent::Paint);browser->trackTabScreenEvent(view->viewport(),&paint);
        QVERIFY(view->property("fileRootMismatchReported").toBool());browser->refresh(false);
    }
    void retainedSnapshotKeepsUnlistedDriveAncestor(){
#ifndef Q_OS_WIN
        QSKIP("Windows drive identity normalization");
#else
        auto rows=std::make_shared<LocalFileRows>();rows->directory=QStringLiteral("B:/Shared");
        LocalFileRows::Row drive;drive.path=QStringLiteral("B:/");drive.editName=drive.path;drive.folder=true;drive.visible=false;drive.children.append(1);
        LocalFileRows::Row child;child.path=rows->directory;child.parentPath=drive.path;child.editName=QStringLiteral("Shared");child.parent=0;child.folder=true;child.visible=true;
        rows->rows={drive,child};rows->roots={0};rows->paths.insert(LocalFiles::pathIdentity(drive.path),0);rows->paths.insert(LocalFiles::pathIdentity(child.path),1);
        LocalFileSnapshot snapshot(rows,nullptr,nullptr);FileViewFilter filter;filter.setSourceModel(&snapshot);filter.keepAncestors({drive.path,child.path});QVERIFY(filter.setQuery(QStringLiteral("unmatched-filter"),false));
        QVERIFY2(filter.mapFromSource(snapshot.indexForPath(child.path)).isValid(),"The selected directory must retain its unlisted drive ancestor in a snapshot");
#endif
    }
    void browsingRuntimeLogDirectoryDoesNotTriggerReadFeedback(){
        QTemporaryDir directory;QVERIFY(directory.isValid());QVERIFY(RuntimeLog::initialize(directory.path()));
        const auto stopLog=qScopeGuard([]{RuntimeLog::shutdown();});
        LocalFiles files;QSignalSpy loaded(&files,&FileDirectoryModel::directoryLoaded);
        files.watchDirectory(directory.path(),{});files.prepareLocation(directory.path(),&files);
        QTRY_VERIFY_WITH_TIMEOUT(files.isDirectoryLoaded(directory.path()),15000);
        QTest::qWait(300);if(auto *monitor=files.findChild<DirectoryMonitor *>()){QTRY_VERIFY_WITH_TIMEOUT(monitor->isSettled(),10000);QVERIFY(!monitor->registeredPaths().contains(directory.path()));}const int before=loaded.count();qInfo("runtime-log-watch-feedback-test");QTest::qWait(1200);
        QCOMPARE(loaded.count(),before);
        const auto missing=directory.filePath(QString::fromUtf16(u"\u5171\u4eab-\u4e0d\u5b58\u5728"));bool complete=false;
        files.prepareLocation(missing,&files,[&](const QString &){complete=true;});QTRY_VERIFY_WITH_TIMEOUT(complete,15000);
        RuntimeLog::shutdown();const auto names=QDir(directory.path()).entryList({QStringLiteral("runtime-*.log")},QDir::Files);QVERIFY(!names.isEmpty());
        QFile log(directory.filePath(names.first()));QVERIFY(log.open(QIODevice::ReadOnly));QVERIFY(log.readAll().contains(missing.toUtf8()));
    }
    void closeDuringPendingTabHandoff_data(){
        QTest::addColumn<int>("closedIndex");QTest::addColumn<int>("expectedIndex");QTest::addColumn<bool>("targetRestored");
        QTest::newRow("close-target")<<1<<0<<true;
        QTest::newRow("close-unrelated-after")<<2<<1<<true;
        QTest::newRow("close-outgoing-before")<<0<<0<<true;
        QTest::newRow("close-target-before-restore")<<1<<0<<false;
        QTest::newRow("close-unrelated-before-restore")<<2<<1<<false;
    }
    void closeDuringPendingTabHandoff(){
        QFETCH(int,closedIndex);QFETCH(int,expectedIndex);QFETCH(bool,targetRestored);
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);auto *manifestPool=qApp->findChild<QThreadPool *>("tabManifestWorker",Qt::FindDirectChildrenOnly);QTRY_VERIFY_WITH_TIMEOUT(!manifestPool||manifestPool->waitForDone(0),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());for(const auto *name:{"A","B","C"})QVERIFY(root.mkdir(name));
        TemplateWindow window;window.restoreNavigation();window.resize(900,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(root.filePath("B")));QTRY_COMPARE(tabs->currentIndex(),1);QVERIFY(tabs->open(root.filePath("C")));QTRY_COMPARE(tabs->currentIndex(),2);
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(browser->settleRestoration());
        const auto targetId=tabs->m_states[1].runtimeTabId;const auto state=tabs->m_states[1];
        // Recreate the owner handoff after the target view is restored but
        // before its tab identity has been published.
        if(targetRestored){tabs->m_switching=true;const auto restored=browser->restoreState(state);tabs->m_switching=false;
            QVERIFY(restored!=FileBrowser::StateRestore::Rejected);QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("B")),10000);}
        QCOMPARE(tabs->m_viewIndex,0);QCOMPARE(tabs->currentIndex(),0);tabs->m_activationTargetId=targetId;
        tabs->close(closedIndex);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),expectedIndex,10000);
        const auto expected=root.filePath(closedIndex==1?"A":"B");QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(expected),10000);
        QCOMPARE(LocalFiles::pathIdentity(tabs->stateAt(tabs->currentIndex()).directory),LocalFiles::pathIdentity(expected));
    }
    void closeDuringActualPendingPresentation_data(){
        QTest::addColumn<int>("closedIndex");
        QTest::newRow("close-target")<<1;
        QTest::newRow("close-unrelated")<<2;
    }
    void closeDuringActualPendingPresentation(){
        QFETCH(int,closedIndex);QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);auto *manifestPool=qApp->findChild<QThreadPool *>("tabManifestWorker",Qt::FindDirectChildrenOnly);QTRY_VERIFY_WITH_TIMEOUT(!manifestPool||manifestPool->waitForDone(0),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());for(const auto *name:{"A","B","C"})QVERIFY(root.mkdir(name));
        TemplateWindow window;window.restoreNavigation();window.resize(900,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(root.filePath("B")));QTRY_COMPARE(tabs->currentIndex(),1);QVERIFY(tabs->open(root.filePath("C")));QTRY_COMPARE(tabs->currentIndex(),2);
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(browser->settleRestoration());
        bool held=false;const auto connection=connect(browser,&FileBrowser::directoryChanged,&window,[&](const QString &path){if(!held&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(root.filePath("B"))){held=true;browser->m_presentationInFlight=true;}});
        tabs->activate(1);QTRY_VERIFY_WITH_TIMEOUT(held,10000);QCOMPARE(tabs->currentIndex(),0);QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("B")));
        emit browser->presentationPrepared();
        QCOMPARE(tabs->currentIndex(),0);
        disconnect(connection);tabs->close(closedIndex);browser->m_presentationInFlight=false;emit browser->presentationPrepared();
        const auto expected=root.filePath(closedIndex==1?"A":"B");QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(expected),10000);
        QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(tabs->stateAt(tabs->currentIndex()).directory),LocalFiles::pathIdentity(expected),10000);
    }
    void directoryScopedExpansionSurvivesHistoryAndRestart(){verifyDirectoryScopedExpansionHistory();}
    void computerRootHistoryRestoresExpansion(){verifyComputerRootHistoryRestoresExpansion();}
    void addressEntryRefreshesAndCreationSelects(){verifyAddressEntryAndCreation();}
    void snapshotRejectsIndexesFromReplacedRows(){verifyRetiredSnapshotIndexes();}
    void legacyExpandedPathsStayWithinTheirDirectory(){verifyLegacyExpandedScope();}
    void snapshotMergePreservesGlobalExpansionWithoutInvalidCount(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto prior=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(prior,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs);auto state=tabs->stateAt(0);state.directory.clear();state.expanded={QStringLiteral("C:/new")};state.otherExpanded.clear();state.history.clear();state.tabCacheToken=QString(16,QLatin1Char('a'));state.tabCacheStale=false;tabs->m_states={state};tabs->m_current=0;
        tabs->m_committedSnapshotStates.insert(state.tabCacheToken,QVariantMap{{"directory",QString()},{"expanded",QStringList{QStringLiteral("C:/old")}},{"cacheToken",state.tabCacheToken},{"firstScreen",QStringLiteral("c2NyZWVu")}});
        auto record=tabs->encoded().value("tabs").toList().first().toMap();QCOMPARE(record.value("expanded").toStringList(),QStringList{QStringLiteral("C:/new")});QVERIFY(record.value("cacheStale").toBool());QVERIFY(!record.contains("firstScreen"));
        state.directory=QStringLiteral("/A");state.expanded.clear();state.otherExpanded.clear();QStringList old;for(int i=0;i<3000;++i){old.append(QString("/A/%1").arg(i));state.otherExpanded.insert(QString("/B/%1").arg(i));}tabs->m_states={state};tabs->m_committedSnapshotStates[state.tabCacheToken]=QVariantMap{{"directory",state.directory},{"expanded",old},{"cacheToken",state.tabCacheToken},{"firstScreen",QStringLiteral("c2NyZWVu")}};
        record=tabs->encoded().value("tabs").toList().first().toMap();QCOMPARE(record.value("expanded").toStringList().size(),3000);QVERIFY(record.value("cacheStale").toBool());QVERIFY(!record.contains("firstScreen"));
        state.otherExpanded.clear();for(int i=0;i<4097;++i)state.otherExpanded.insert(QString("/B/%1").arg(i));tabs->m_states={state};QVERIFY(tabs->m_manifest);const auto previous=tabs->m_manifest->current();QVERIFY(!tabs->persist());QCOMPARE(tabs->m_manifest->current(),previous);
    }
    void legacyCrossRootExpansionCannotReturnAfterRestart(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkpath("A/Child"));QVERIFY(root.mkpath("B/Child"));
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("B")));QTRY_COMPARE(tabs->currentIndex(),1);bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,10000);}
        QTRY_VERIFY(FolderTabCache::idle());bool okay=false;auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);auto entries=manifest.value("tabs").toList();auto entry=entries.first().toMap();const auto legacyToken=entry.value("cacheToken").toString();QVERIFY(!legacyToken.isEmpty());entry.remove("expandedGlobal");entry.insert("expanded",QStringList{root.filePath("B/Child")});entries[0]=entry;manifest.insert("tabs",entries);QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",manifest));
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs);const auto restored=tabs->stateAt(0);QVERIFY(restored.expanded.isEmpty());QVERIFY(restored.tabCacheStale);QVERIFY(tabs->persist());QTRY_VERIFY_WITH_TIMEOUT(tabs->m_manifest->idle(),10000);}
        QTRY_VERIFY(FolderTabCache::idle());manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);entry=manifest.value("tabs").toList().first().toMap();QVERIFY(entry.value("expanded").toStringList().contains(root.filePath("B/Child")));const auto updatedToken=entry.value("cacheToken").toString();if(!entry.value("cacheStale").toBool()){QVERIFY(updatedToken!=legacyToken);LocalFileSnapshot::Rows refreshed;QVERIFY(readTabSnapshot(updatedToken,root.filePath("A"),&refreshed));QVERIFY(!refreshed->paths.contains(LocalFiles::pathIdentity(root.filePath("B/Child"))));}
    }
    void repeatedHistoryExpansionUsesOneStoredSet(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto prior=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(prior,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);auto state=tabs->stateAt(0);state.history.clear();state.historyIndex=3;
        for(int i=0;i<7;++i){FileBrowser::Location location;location.directory=QStringLiteral("/root");for(int n=0;n<120;++n)location.expanded.insert(location.directory+"/"+QString(1200,QLatin1Char('a'))+QString::number(n));state.history.append(std::move(location));}
        tabs->m_states={state,state};tabs->m_current=0;const auto encoded=tabs->encoded();QVERIFY(QJsonDocument::fromVariant(encoded).toJson(QJsonDocument::Compact).size()<1024*1024);
        const auto entries=encoded.value("tabs").toList();QCOMPARE(entries.size(),2);for(const auto &entry:entries)QCOMPARE(entry.toMap().value("expanded").toStringList().size(),120);
        QVERIFY(tabs->m_manifest);QVERIFY(tabs->persist());QTRY_VERIFY_WITH_TIMEOUT(tabs->m_manifest->idle(),10000);bool okay=false;const auto persisted=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);QCOMPARE(persisted.value("tabs").toList().size(),2);
    }
    void existingExpandedLimitAcceptsDeduplicatedHistory(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto prior=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(prior,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs);auto state=tabs->stateAt(0);state.expanded.clear();state.otherExpanded.clear();state.history.clear();
        FileBrowser::Location old;old.directory=QStringLiteral("/root");for(int i=0;i<4095;++i)old.expanded.insert(QString("/root/path-%1").arg(i));for(int i=0;i<8;++i)state.history.append(old);state.historyIndex=7;tabs->m_states={state};tabs->m_current=0;
        const auto encoded=tabs->encoded();QCOMPARE(encoded.value("tabs").toList().first().toMap().value("expanded").toStringList().size(),4095);QVERIFY(QJsonDocument::fromVariant(encoded).toJson(QJsonDocument::Compact).size()<1024*1024);QVERIFY(tabs->persist());QTRY_VERIFY_WITH_TIMEOUT(tabs->m_manifest->idle(),15000);bool okay=false;const auto persisted=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);QCOMPARE(persisted.value("tabs").toList().first().toMap().value("expanded").toStringList().size(),4095);
    }
    void expansionIdentityDeduplicatesWithoutChangingDisplayedSpelling(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto prior=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(prior,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs);auto state=tabs->stateAt(0);state.tabCacheToken.clear();state.expanded={QStringLiteral("C:/Root/Child"),QStringLiteral("//Server/Share/Item")};state.otherExpanded={QStringLiteral("c:\\root\\child"),QStringLiteral("//server/share/item")};state.history.clear();tabs->m_states={state};tabs->m_current=0;
        const auto paths=tabs->encoded().value("tabs").toList().first().toMap().value("expanded").toStringList();QVERIFY(paths.contains(QStringLiteral("C:/Root/Child")));QVERIFY(paths.contains(QStringLiteral("//Server/Share/Item")));
#ifdef Q_OS_WIN
        QCOMPARE(paths.size(),2);
#else
        QCOMPARE(paths.size(),4);
#endif
    }
    void expansionIdentityBudgetUsesNormalizedIdentities(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto prior=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(prior,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs);auto state=tabs->stateAt(0);state.tabCacheToken.clear();state.expanded.clear();state.otherExpanded.clear();state.history.clear();
        for(int mask=0;mask<4097;++mask){QString name=QStringLiteral("abcdefghijklm");for(int bit=0;bit<13;++bit)if(mask&(1<<bit))name[bit]=name[bit].toUpper();state.otherExpanded.insert(QStringLiteral("/root/")+name);}tabs->m_states={state};tabs->m_current=0;
#ifdef Q_OS_WIN
        QCOMPARE(tabs->encoded().value("tabs").toList().first().toMap().value("expanded").toStringList().size(),1);QVERIFY(tabs->persist());QTRY_VERIFY_WITH_TIMEOUT(tabs->m_manifest->idle(),10000);
#else
        QCOMPARE(tabs->encoded().value("tabs").toList().first().toMap().value("expanded").toStringList().size(),4097);QVERIFY(!tabs->persist());
#endif
    }
    void legacyExpansionRecapturedOnline(){verifyLegacyExpansionRecapturedOnline();}
    void legacyForeignExpansionRecapturedOnline(){verifyLegacyExpansionRecapturedOnline(true);}
    void legacyForeignExpansionRecapturedBeforeActivation(){verifyLegacyExpansionRecapturedOnline(true,true);}
    void speculativeLegacyRecoveryDoesNotGateAndCancels_data(){QTest::addColumn<int>("action");QTest::newRow("activate")<<0;QTest::newRow("close")<<1;QTest::newRow("destroy")<<2;QTest::newRow("activate-other")<<3;QTest::newRow("close-unrelated")<<4;}
    void speculativeLegacyRecoveryDoesNotGateAndCancels(){
        QFETCH(int,action);QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Active"));QVERIFY(root.mkdir("Delayed"));QVERIFY(root.mkdir("Independent"));const auto delayed=root.filePath("Delayed"),independent=root.filePath("Independent");
        auto window=std::make_unique<TemplateWindow>();window->restoreNavigation();window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));auto *browser=window->findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Active")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);tabs->cancelLegacyRecovery();
        auto target=tabs->stateAt(tabs->currentIndex()).forDirectory(delayed);target.tabCacheToken=FolderTabCache::createToken();const auto originalToken=target.tabCacheToken;target.tabCacheStale=true;tabs->m_states.append(target);tabs->ensureTabIds();std::function<void()> held;
        auto *model=browser->localFiles();model->m_directoryAdmission.deferReceipt=[&](const QString &path,std::function<void()> resume){if(!held&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(delayed)){held=std::move(resume);return true;}return false;};tabs->startLegacyRecovery();QTRY_VERIFY_WITH_TIMEOUT(bool(held),10000);QVERIFY(tabs->m_legacyRecovery);
        bool independentDone=false;model->prepareLocation(independent,window.get(),[&](const QString &path){independentDone=LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(independent);},false);QTRY_VERIFY_WITH_TIMEOUT(independentDone,10000);
        if(action==0||action==4){if(action==4){auto other=target.forDirectory(independent);tabs->m_states.append(other);tabs->ensureTabIds();}tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,1000);QVERIFY2(tabs->m_legacyRecovery,"Activating a recovering tab discarded its in-flight recovery");if(action==4){QPointer<QObject> recovery=tabs->m_legacyRecovery;tabs->close(2);QVERIFY2(recovery&&tabs->m_legacyRecovery==recovery,"Closing an unrelated tab discarded target recovery");}}
        else if(action==1){tabs->close(1);QVERIFY(!tabs->m_legacyRecovery);QCOMPARE(tabs->count(),1);}
        else if(action==2){QPointer<QObject> recovery=tabs->m_legacyRecovery;window.reset();QVERIFY(!recovery);}
        else {auto other=target.forDirectory(independent);tabs->m_states.append(other);tabs->ensureTabIds();tabs->activate(2);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),2,1000);QVERIFY(!tabs->m_legacyRecovery);}
        held();if(window){QCoreApplication::processEvents();if(action==0||action==4){QCOMPARE(tabs->currentIndex(),1);QTRY_VERIFY_WITH_TIMEOUT(model->isDirectoryLoaded(delayed),10000);QTRY_VERIFY_WITH_TIMEOUT(!tabs->m_legacyRecovery,10000);QTRY_VERIFY_WITH_TIMEOUT(tabs->stateAt(1).tabCacheToken!=originalToken,15000);}if(action==3)QCOMPARE(tabs->currentIndex(),2);}
    }
    void speculativeLegacyRecoveryAcceptsComputerRoot(){
        QTemporaryDir data;QVERIFY(data.isValid());const auto previous=RuntimePaths::applicationRoot();
        QString initError;QVERIFY2(RuntimePaths::initialize(data.path(),false,&initError),qPrintable(initError));
        const auto restore=qScopeGuard([&]{
            QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
            auto *manifestPool=qApp->findChild<QThreadPool *>("tabManifestWorker",Qt::FindDirectChildrenOnly);
            QTRY_VERIFY_WITH_TIMEOUT(!manifestPool||manifestPool->waitForDone(0),15000);
            QString error;const bool restored=RuntimePaths::initialize(previous,false,&error);
            QVERIFY2(restored,qPrintable(error));
        });
        TemplateWindow window;window.restoreNavigation();auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs);tabs->cancelLegacyRecovery();auto state=tabs->stateAt(0);state.directory.clear();
#ifdef Q_OS_WIN
        state.expanded={QStringLiteral("C:/folder/child"),QStringLiteral("//server/share/child")};
#else
        state.expanded={QStringLiteral("/mount/folder/child")};
#endif
        state.tabCacheToken=FolderTabCache::createToken();state.tabCacheStale=true;tabs->m_states.append(state);tabs->ensureTabIds();tabs->startLegacyRecovery();QVERIFY(tabs->m_legacyRecovery);tabs->cancelLegacyRecovery();QVERIFY(!tabs->m_legacyRecovery);
    }
    void speculativeLegacyRecoveryWaitsForCaptureSlot(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Active"));QVERIFY(root.mkdir("Target"));QFile child(root.filePath("Target/child.txt"));QVERIFY(child.open(QIODevice::WriteOnly));child.close();TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Active")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);auto *model=browser->localFiles();QVERIFY(tabs&&model);tabs->cancelLegacyRecovery();
        QList<quint64> leases;const auto release=qScopeGuard([&]{for(const auto lease:leases)model->releaseSnapshotDirectories(lease);});for(int i=0;i<4;++i){const auto lease=model->retainSnapshotDirectories(root.filePath("Active"),{},&window);QVERIFY(lease);leases.append(lease);}
        auto target=tabs->stateAt(tabs->currentIndex()).forDirectory(root.filePath("Target"));target.tabCacheToken=FolderTabCache::createToken();const auto old=target.tabCacheToken;target.tabCacheStale=true;tabs->m_states.append(target);tabs->ensureTabIds();tabs->startLegacyRecovery();QTRY_VERIFY_WITH_TIMEOUT(model->isDirectoryLoaded(root.filePath("Target")),10000);QVERIFY(tabs->m_legacyRecovery);QCOMPARE(tabs->currentIndex(),0);
        model->releaseSnapshotDirectories(leases.takeFirst());QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(1).tabPresentation.isEmpty(),15000);QVERIFY(tabs->stateAt(1).tabCacheToken!=old);QCOMPARE(tabs->currentIndex(),0);
    }
    void speculativeLegacyRecoveryAdmissionIsBoundedForManyPaths(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs);tabs->cancelLegacyRecovery();auto target=tabs->stateAt(tabs->currentIndex()).forDirectory(QStringLiteral("/root"));for(int i=0;i<4095;++i)target.expanded.insert(QString("/root/parent-%1/child").arg(i));target.tabCacheToken=FolderTabCache::createToken();target.tabCacheStale=true;const int targetIndex=tabs->m_states.size();tabs->m_states.append(target);tabs->ensureTabIds();const auto targetId=tabs->m_states[targetIndex].runtimeTabId;
        QElapsedTimer elapsed;elapsed.start();tabs->startLegacyRecovery();const auto milliseconds=elapsed.elapsed();QVERIFY(tabs->m_legacyRecovery);QCOMPARE(tabs->m_legacyRecoveryId,targetId);QVERIFY2(milliseconds<250,"Speculative admission spent excessive time on the UI thread");tabs->cancelLegacyRecovery(true);tabs->m_states[targetIndex].expanded.insert(QStringLiteral("/root/parent-overflow/child"));elapsed.restart();tabs->startLegacyRecovery();QVERIFY(!tabs->m_legacyRecovery);QVERIFY2(elapsed.elapsed()<250,"Overflow admission spent excessive time on the UI thread");
    }
    void renameReceiptReachesViewsWithoutNativeRow(){verifyRenameReceiptWithoutNativeRow();}
    void inactiveTabParentRenameRebasesProjection(){verifyInactiveTabParentRename();}
    void inactiveTabClosedDuringParentRenameIsSafe(){verifyInactiveTabParentRename(true);}
    void independentRenameKeepsMainTree(){
        verifyIndependentRenameKeepsTree([](WindowFolderTabs *tabs,LocalFileSnapshot::Rows rows){
            return tabs->retainLiveTabRows(tabs->stateAt(tabs->currentIndex()).runtimeTabId,rows,4096);
        });
    }
    void renameInvalidatesInflightLiveCapture(){
        QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkpath("Parent/Child"));QVERIFY(root.mkdir("Other"));QFile item(root.filePath("Parent/Child/item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Parent/Child")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);tabs->ensureTabIds();const auto id=tabs->m_states[tabs->currentIndex()].runtimeTabId;
        auto *pool=QThreadPool::globalInstance();const int threads=pool->maxThreadCount();pool->setMaxThreadCount(1);QSemaphore entered,release;pool->start([&]{entered.release();release.acquire();});const auto cleanup=qScopeGuard([&]{release.release();pool->waitForDone(10000);pool->setMaxThreadCount(threads);});QVERIFY(entered.tryAcquire(1,10000));
        tabs->requestLiveTabRefresh(id,browser->localFiles());QVERIFY(tabs->m_liveProjectionCaptures.contains(id));const auto revision=tabs->m_contentRevisions.value(id);
        QVERIFY(root.rename("Parent","Renamed"));emit FileOperations::instance()->renamed(root.filePath("Parent"),root.filePath("Renamed"));QVERIFY(tabs->m_contentRevisions.value(id)>revision);release.release();
        QTRY_VERIFY_WITH_TIMEOUT(!tabs->m_liveProjectionCaptures.contains(id),10000);const auto state=tabs->stateAt(tabs->currentIndex());QCOMPARE(LocalFiles::pathIdentity(state.directory),LocalFiles::pathIdentity(root.filePath("Renamed/Child")));
        if(state.rows)QCOMPARE(LocalFiles::pathIdentity(state.rows->directory),LocalFiles::pathIdentity(state.directory));
    }
    void noTokenLiveProjectionInvalidatedByExternalOperation(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
        auto state=tabs->m_states.first();state.directory=files.path();state.tabCacheToken.clear();state.tabCacheStale=false;state.tabProjectionFresh=true;state.tabProjectionProvisional=true;tabs->m_states={state};
        emit FileOperations::instance()->directoryContentsChanged(1,{files.path()});
        QVERIFY(tabs->m_states.first().tabCacheStale);QVERIFY(!tabs->m_states.first().tabProjectionFresh);QVERIFY(!tabs->m_states.first().tabProjectionProvisional);
        tabs->m_states.first().tabCacheStale=false;tabs->m_states.first().tabProjectionFresh=true;tabs->m_states.first().tabProjectionProvisional=true;
        emit FileOperations::instance()->sourceRootsChanged(2,{files.path()},false);
        QVERIFY(tabs->m_states.first().tabRootRemoved);QVERIFY(tabs->m_states.first().tabCacheStale);QVERIFY(!tabs->m_states.first().tabProjectionFresh);QVERIFY(!tabs->m_states.first().tabProjectionProvisional);
    }
    void detachedAndMergedProjectionOutlivesSourceWindow(){verifyDetachedAndMergedTabOutlivesSourceWindow();}
    void activeProjectionUpdatesWhenSnapshotWriteFails(){
        verifyActiveProjectionUpdatesWhenSnapshotWriteFails([](WindowFolderTabs *tabs,const std::shared_ptr<std::atomic_bool> &failed){tabs->m_snapshotWriter=[failed](const QString &,QObject *owner,FolderTabCache::ChunkSource,std::function<void(bool)> complete,FolderTabCache::WriteObserver){QMetaObject::invokeMethod(owner,[failed,complete=std::move(complete)]{failed->store(true);complete(false);},Qt::QueuedConnection);};});
    }
    void pendingNavigationUsesVisibleSelectionAndKeepsTargetIntent(){
        QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));QFile old(root.filePath("A/old.txt"));QVERIFY(old.open(QIODevice::WriteOnly));old.close();QFile next(root.filePath("B/next.txt"));QVERIFY(next.open(QIODevice::WriteOnly));next.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());auto *model=browser->localFiles();QVERIFY(model);
        bool hold=true;std::function<void()> receipt;model->m_directoryAdmission.deferReceipt=[&](const QString &path,std::function<void()> resume){if(hold&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(root.filePath("B"))){hold=false;receipt=std::move(resume);return true;}return false;};
        QVERIFY(browser->requestNavigation(root.filePath("B"),{next.fileName()}));QTRY_VERIFY_WITH_TIMEOUT(bool(receipt),10000);QVERIFY(browser->m_navigationInFlight);auto *view=browser->activeView();QVERIFY(view&&view->model());const auto matches=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,old.fileName(),1,Qt::MatchExactly);QVERIFY(!matches.isEmpty());view->selectionModel()->select(matches.first(),QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        QCOMPARE(browser->selectedIds(),QStringList{old.fileName()});QCOMPARE(browser->state().selection,QStringList{next.fileName()});browser->cancelPendingNavigation();QCOMPARE(browser->selectedIds(),QStringList{old.fileName()});receipt();
    }
    void persistedSnapshotUsesSharedColumnsAndCapabilities(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Folder"));QFile first(root.filePath("first.txt"));QVERIFY(first.open(QIODevice::WriteOnly));first.write("content");first.close();QFile second(root.filePath("second.txt"));QVERIFY(second.open(QIODevice::WriteOnly));second.write("longer-content");second.close();
        LocalFiles model;model.setRootPath(files.path());QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(files.path()),10000);QObject owner;auto *producer=LocalFileSnapshotCapture::create(&model,files.path(),{},&owner);QVERIFY(producer);const auto token=FolderTabCache::createToken();QVERIFY(FolderTabCache::writeChunks(token,[producer](QByteArray *chunk){return producer->next(chunk);}));delete producer;
        LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(token,files.path(),&rows));LocalFileSnapshot snapshot(rows,&model,nullptr);const auto index=snapshot.indexForPath(first.fileName()),native=model.index(first.fileName());QVERIFY(index.isValid());QVERIFY(native.isValid());
        for(int column=0;column<4;++column){QCOMPARE(index.siblingAtColumn(column).data(Qt::DisplayRole),native.siblingAtColumn(column).data(Qt::DisplayRole));QCOMPARE(snapshot.headerData(column,Qt::Horizontal,Qt::DisplayRole),model.headerData(column,Qt::Horizontal,Qt::DisplayRole));QCOMPARE(snapshot.headerData(column,Qt::Horizontal,FileModel::ColumnKindRole),model.headerData(column,Qt::Horizontal,FileModel::ColumnKindRole));QCOMPARE(snapshot.flags(index.siblingAtColumn(column)),model.flags(native.siblingAtColumn(column)));}
        QVERIFY(index.data(FileModel::BytesRole).toLongLong()<snapshot.indexForPath(second.fileName()).data(FileModel::BytesRole).toLongLong());const auto folder=snapshot.indexForPath(root.filePath("Folder"));QVERIFY(folder.isValid());QVERIFY(snapshot.flags(folder).testFlag(Qt::ItemIsDropEnabled));
        const auto rootFlags=FileDirectoryModel::capabilities(true,true,false,false,false,0);QVERIFY(!rootFlags.testFlag(Qt::ItemIsEditable));const auto provisionalFlags=FileDirectoryModel::capabilities(true,true,true,true,false,0);QVERIFY(!provisionalFlags.testFlag(Qt::ItemIsEditable));QVERIFY(provisionalFlags.testFlag(Qt::ItemIsDropEnabled));
        std::unique_ptr<QMimeData> mime(snapshot.mimeData({index,index.siblingAtColumn(1)}));QCOMPARE(mime->urls().size(),1);model.setReadOnly(true);QVERIFY(!snapshot.flags(index).testFlag(Qt::ItemIsEditable));QVERIFY(!snapshot.flags(folder).testFlag(Qt::ItemIsDropEnabled));
    }
    void retainedSnapshotOperationsDoNotRequireLiveModelNodes(){
        QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkpath("Target/Drop"));QVERIFY(root.mkdir("Other"));const auto target=root.filePath("Target");
        QFile entry(root.filePath("Target/old.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));entry.close();QFile source(root.filePath("Other/source.txt"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("data");source.close();
        LocalFiles model;model.setRootPath(target);QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(target),10000);const auto rows=LocalFileSnapshot::capture(&model,target,{});QVERIFY(rows);LocalFileSnapshot snapshot(rows,&model,nullptr);
        const auto old=snapshot.indexForPath(entry.fileName());const auto drop=snapshot.indexForPath(root.filePath("Target/Drop"));QVERIFY(old.isValid());QVERIFY(drop.isValid());
        model.setRootPath(root.filePath("Other"));model.watchDirectory(root.filePath("Other"));QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(root.filePath("Other")),10000);model.releaseUnreferencedDirectories({});QVERIFY(!model.index(entry.fileName()).isValid());
        QVERIFY(snapshot.setData(old,"new.txt",Qt::EditRole));QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(root.filePath("Target/new.txt")),10000);
        QMimeData data;data.setUrls({QUrl::fromLocalFile(source.fileName())});QVERIFY(snapshot.canDropMimeData(&data,Qt::CopyAction,-1,0,drop));QVERIFY(snapshot.dropMimeData(&data,Qt::CopyAction,-1,0,drop));QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(root.filePath("Target/Drop/source.txt")),15000);
    }
    void retiredTabDirectoriesTrimWithoutFurtherUserAction(){
        QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));const auto a=root.filePath("A"),b=root.filePath("B");
        QFile item(QDir(a).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();LocalFiles model;model.setRootPath(a);QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(a),10000);
        QObject owner;const auto lease=model.retainSnapshotDirectories(a,{},&owner);QVERIFY(lease);model.setTabRetainedDirectories({a});model.setRootPath(b);model.watchDirectory(b);QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(b),10000);
        model.setTabRetainedDirectories({});QCoreApplication::processEvents();QVERIFY(model.isDirectoryLoaded(a));model.releaseSnapshotDirectories(lease);QTRY_VERIFY_WITH_TIMEOUT(!model.isDirectoryLoaded(a),10000);QVERIFY(model.isDirectoryLoaded(b));
    }
    void tabRetentionManyStatesReturnsToEventLoop(){
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        QTemporaryDir files;QVERIFY(files.isValid());TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
        const auto original=tabs->m_states;const auto originalOrder=tabs->m_liveTabRetentionOrder;const auto restore=qScopeGuard([&]{tabs->m_states=original;tabs->m_liveTabRetentionOrder=originalOrder;tabs->refreshLiveTabRetention(browser->localFiles());});
        QSet<QString> expanded;for(int i=0;i<4096;++i)expanded.insert(files.filePath(QString("missing-%1").arg(i)));tabs->m_states.clear();tabs->m_liveTabRetentionOrder.clear();for(int i=0;i<256;++i){auto state=original.first();state.runtimeTabId=quint64(i+1);state.directory=files.path();state.expanded=expanded;tabs->m_states.append(state);tabs->m_liveTabRetentionOrder.append(state.runtimeTabId);}
        bool heartbeat=false;QTimer::singleShot(0,&window,[&]{heartbeat=true;});QElapsedTimer elapsed;elapsed.start();tabs->refreshLiveTabRetention(browser->localFiles());const auto milliseconds=elapsed.elapsed();QCoreApplication::processEvents();QVERIFY(heartbeat);QVERIFY2(milliseconds<250,"Retention scanning blocked the UI event loop");
        tabs->m_states=original;tabs->m_liveTabRetentionOrder=originalOrder;tabs->refreshLiveTabRetention(browser->localFiles());
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
    }
    void snapshotRevisionCleanupRejectsOldEpoch(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
        const auto baseline=tabs->m_snapshotRevisions.size();quint64 oldRevision=0;const auto token=QString(16,'f');for(int i=0;i<1024;++i){tabs->invalidateSnapshot(token);const auto revision=tabs->m_snapshotRevisions.value(token);QVERIFY(revision>oldRevision);oldRevision=revision;tabs->releaseSnapshotMetadata(token);QVERIFY(!tabs->m_snapshotRevisions.contains(token));}
        tabs->invalidateSnapshot(token);QVERIFY(tabs->m_snapshotRevisions.value(token)>oldRevision);tabs->releaseSnapshotMetadata(token);QVERIFY(tabs->m_snapshotRevisions.size()<=baseline);
    }
    void repeatedTabSwitchFailuresKeepMetadataBounded(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));
        for(const auto &name:{"A","B"}){QFile item(root.filePath(QString::fromLatin1(name)+"/item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("B")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());
        tabs->m_snapshotWriter=[](const QString &,QObject *owner,FolderTabCache::ChunkSource,std::function<void(bool)> complete,FolderTabCache::WriteObserver){QMetaObject::invokeMethod(owner,[complete=std::move(complete)]{complete(false);},Qt::QueuedConnection);};
        for(int i=0;i<1000;++i){const int target=i%2;tabs->activate(target);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),target,5000);}
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),30000);QTRY_VERIFY_WITH_TIMEOUT(tabs->m_snapshotCaptures.isEmpty(),30000);QVERIFY2(tabs->m_snapshotRevisions.size()<=16,"Retired candidate revisions grew with repeated failures");QVERIFY(tabs->m_failedSnapshotTokens.size()<=2);QVERIFY(tabs->m_decodedSnapshotBytes<=4*1024*1024);
    }
    void staleLegacyTokenDoesNotMigrateOldRows(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));QFile old(root.filePath("Target/old.txt"));QVERIFY(old.open(QIODevice::WriteOnly));old.close();
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,10000);}
        QTRY_VERIFY(FolderTabCache::idle());bool okay=false;auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);auto entries=manifest.value("tabs").toList();auto first=entries.first().toMap();const auto token=first.value("cacheToken").toString();QVERIFY(!token.isEmpty());first.remove("firstScreen");first.insert("cacheStale",true);entries[0]=first;manifest.insert("tabs",entries);manifest.insert("current",1);QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",manifest));QVERIFY(QFile::remove(old.fileName()));QFile newer(root.filePath("Target/new.txt"));QVERIFY(newer.open(QIODevice::WriteOnly));newer.close();
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QVERIFY(tabs->stateAt(0).tabCacheStale);QVERIFY(tabs->stateAt(0).tabPresentation.isEmpty());QCOMPARE(tabs->stateAt(0).tabCacheToken,token);}
    }
    void sharedLegacyTokenIsNotBoundToEitherView(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));QFile item(root.filePath("Target/item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,10000);}
        QTRY_VERIFY(FolderTabCache::idle());bool okay=false;auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);auto entries=manifest.value("tabs").toList();auto first=entries.first().toMap();const auto token=first.value("cacheToken").toString();QVERIFY(!token.isEmpty());first.remove("firstScreen");auto second=first;second.insert("mode",1);entries={first,second};manifest.insert("tabs",entries);manifest.insert("current",1);QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",manifest));
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QVERIFY(tabs->stateAt(0).tabPresentation.isEmpty());QVERIFY(tabs->stateAt(1).tabPresentation.isEmpty());
            LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(token,root.filePath("Target"),&rows));tabs->retainTabRows(token,rows,1024,tabs->m_snapshotRevisions.value(token));QVERIFY(tabs->stateAt(1).rows);
            tabs->m_states[0].tabCacheToken=FolderTabCache::createToken();tabs->retireToken(token);QVERIFY(tabs->stateAt(1).rows);QCOMPARE(tabs->stateAt(1).tabCacheToken,token);}
    }
    void legacyTokenMigratesBoundFirstFrameWithoutChangingToken(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));QFile item(root.filePath("Target/item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,10000);}
        QTRY_VERIFY(FolderTabCache::idle());bool okay=false;auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);auto entries=manifest.value("tabs").toList();QCOMPARE(entries.size(),2);auto target=entries[0].toMap();const auto token=target.value("cacheToken").toString();QVERIFY(!token.isEmpty());target.remove("firstScreen");entries[0]=target;manifest.insert("tabs",entries);manifest.insert("current",1);QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",manifest));
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
            QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabPresentation.isEmpty(),10000);QCOMPARE(tabs->stateAt(0).tabCacheToken,token);const auto frame=FileStartupSnapshot::decodeTabSnapshot(tabs->stateAt(0).tabPresentation);QCOMPARE(frame.value("snapshotToken").toString(),token);
            QTRY_VERIFY(FolderTabCache::idle());tabs->m_states[0].tabPresentation.clear();const auto originalRecord=tabs->m_committedSnapshotStates.value(token);tabs->m_storageOkay=false;tabs->invalidateSnapshot(token);tabs->preloadSnapshot(token,tabs->m_states[0].directory,tabs->m_snapshotRevisions.value(token));QTRY_VERIFY_WITH_TIMEOUT(!tabs->m_snapshotPreloads.contains(token),10000);QVERIFY(tabs->stateAt(0).tabPresentation.isEmpty());QCOMPARE(tabs->m_committedSnapshotStates.value(token),originalRecord);tabs->m_storageOkay=true;
            tabs->invalidateSnapshot(token);tabs->preloadSnapshot(token,tabs->m_states[0].directory,tabs->m_snapshotRevisions.value(token));QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabPresentation.isEmpty(),10000);
            bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,10000);}
        QTRY_VERIFY(FolderTabCache::idle());manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);target=manifest.value("tabs").toList().first().toMap();QCOMPARE(target.value("cacheToken").toString(),token);QVERIFY(!target.value("firstScreen").toString().isEmpty());
    }
    void reconciliationRequiresLatestSuccessfulReceipt(){
        QTemporaryDir files;QVERIFY(files.isValid());QList<std::function<void()>> held;bool defer=false;LocalFiles::DirectoryAdmission admission;
        admission.deferReceipt=[&](const QString &path,std::function<void()> resume){if(defer&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(files.path())){defer=false;held.append(std::move(resume));return true;}return false;};
        LocalFiles model(nullptr,admission);model.setRootPath(files.path());QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(files.path()),10000);
        defer=true;FileOperations::instance()->notifyChangedDirectories({files.path()},101);QTRY_COMPARE_WITH_TIMEOUT(held.size(),1,10000);QVERIFY(!model.snapshotReconciliationReady(files.path(),{}));
        FileOperations::instance()->notifyChangedDirectories({files.path()},102);QVERIFY(!model.snapshotReconciliationReady(files.path(),{}));auto first=held.takeFirst();first();defer=true;QTRY_COMPARE_WITH_TIMEOUT(held.size(),1,10000);QVERIFY(!model.snapshotReconciliationReady(files.path(),{}));
        auto second=held.takeFirst();second();QTRY_VERIFY_WITH_TIMEOUT(model.snapshotReconciliationReady(files.path(),{}),10000);
    }
    void failedReconciliationDoesNotCertifySnapshot(){
        QTemporaryDir files;QVERIFY(files.isValid());const auto directory=files.filePath("missing-later");QVERIFY(QDir().mkdir(directory));
        LocalFiles model;model.setRootPath(directory);QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(directory),10000);QVERIFY(QDir().rmdir(directory));
        bool finished=false,success=true;connect(&model,&LocalFiles::directoryReconciled,&model,[&](const QString &path,quint64,bool okay){if(LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(directory)){finished=true;success=okay;}});
        FileOperations::instance()->notifyChangedDirectories({directory},103);QTRY_VERIFY_WITH_TIMEOUT(finished,10000);QVERIFY(!success);QVERIFY(!model.snapshotReconciliationReady(directory,{}));
        QVERIFY(QDir().mkdir(directory));
        model.reloadDirectory(directory,true);
        QTRY_VERIFY_WITH_TIMEOUT(model.snapshotReconciliationReady(directory,{}),10000);
    }
    void completedSourceInvalidatesOnlyDescendantTabs(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
        auto first=tabs->m_states.first();first.directory=files.filePath("parent/removed/child");first.tabCacheToken=QString(16,'a');first.runtimeTabId=101;
        auto second=first;second.directory=files.filePath("parent/sibling");second.tabCacheToken=QString(16,'b');second.runtimeTabId=102;tabs->m_states={first,second};
        emit FileOperations::instance()->sourceRootsChanged(1,{files.filePath("parent/removed")},false);
        QVERIFY(tabs->m_states[0].tabCacheStale);QVERIFY(tabs->m_states[0].tabRootRemoved);QVERIFY(!tabs->m_states[1].tabCacheStale);QVERIFY(!tabs->m_states[1].tabRootRemoved);QCOMPARE(tabs->m_states[0].tabCacheToken,QString(16,'a'));
    }
    void staleTabDoesNotRestoreLegacyLocationScreen(){
        const QString directory=QDir::temp().filePath("stale-snapshot-directory");
        const QVariantMap legacy{{"schema",1},{"directory",directory},{"firstScreen",QVariantMap{{"rows",QVariantList{QVariantMap{{"name","old-entry"}}}}}}};
        const QVariantMap tab{{"directory",directory},{"cacheToken",QString(16,'a')},{"cacheStale",true}};
        const QVariantMap manifest{{"schema",1},{"current",0},{"tabs",QVariantList{tab}},{"_location",legacy}};
        const auto location=RuntimePaths::tabManifestLocation(manifest);QVERIFY(location.value("cacheStale").toBool());QVERIFY(!location.contains("firstScreen"));
        auto merged=manifest;RuntimePaths::updateTabManifestLocation(&merged,legacy);const auto saved=merged.value("tabs").toList().first().toMap();QVERIFY(saved.value("cacheStale").toBool());QVERIFY(!saved.contains("firstScreen"));
        FileBrowser::State stale;stale.directory=directory;stale.tabCacheToken=QString(16,'a');stale.tabCacheStale=true;const auto next=stale.forDirectory(directory+"-other");QVERIFY(next.tabCacheToken.isEmpty());QVERIFY(!next.tabCacheStale);
    }
    void cancelledFallbackReadCannotCompleteNewExit(){
        QTemporaryDir preferences;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);tabs->ensureTabIds();QVERIFY(!tabs->m_states.isEmpty());auto &state=tabs->m_states[0];state.tabCacheToken=QString(16,'a');const auto id=state.runtimeTabId;
        QList<std::function<void(bool)>> completions;tabs->m_exitSnapshotReader=[&](const QString &,QObject *,FolderTabCache::ChunkSink,std::function<void(bool)> complete,std::function<void()>){completions.append(std::move(complete));};
        tabs->m_failedTabCaptures.insert(id);tabs->m_exitPreparing=true;++tabs->m_exitGeneration;tabs->finishExitPreparation();QCOMPARE(completions.size(),1);
        tabs->cancelExitPreparation();tabs->m_exitPreparing=true;++tabs->m_exitGeneration;tabs->finishExitPreparation();QCOMPARE(completions.size(),2);
        completions[0](false);QVERIFY(tabs->m_exitPreparing);QVERIFY(tabs->m_exitSnapshotChecks.contains(QString(16,'a')));QVERIFY(tabs->m_failedTabCaptures.contains(id));
        completions[1](false);QVERIFY(!tabs->m_exitSnapshotChecks.contains(QString(16,'a')));QVERIFY(!tabs->m_failedTabCaptures.contains(id));
        tabs->cancelExitPreparation();
    }
    void missingExpandedParentIsCapturedAndCanExit(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());QVERIFY(root.mkpath("Target/Parent/Nested"));QVERIFY(root.mkdir("Other"));const auto target=root.filePath("Target");
        const auto parentPath=root.filePath("Target/Parent"),nested=root.filePath("Target/Parent/Nested");QFile item(QDir(nested).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser&&browser->navigate(target));QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());
        auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);QModelIndex parent;
        QTRY_VERIFY_WITH_TIMEOUT([&]{const auto hits=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,parentPath,1,Qt::MatchExactly);if(hits.isEmpty())return false;parent=hits.first();return true;}(),10000);
        tree->setExpanded(parent,true);QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(parentPath),10000);
        browser->localFiles()->reloadDirectory(nested,true);QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(nested),10000);
        QObject retained;const auto retainedLease=browser->localFiles()->retainSnapshotDirectories(target,{parentPath,nested},&retained);QVERIFY(retainedLease);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(FolderTabCache::idle());
        const auto token=tabs->stateAt(0).tabCacheToken;QVERIFY(!token.isEmpty());tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(browser->settleRestoration());
        QVERIFY(browser->localFiles()->isDirectoryLoaded(nested));
        auto state=browser->state();state.expanded={nested};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
        QVERIFY(browser->localFiles()->isDirectoryLoaded(nested));QVERIFY(!browser->localFiles()->snapshotCaptureSlotsFull());
        const char *reason=nullptr;auto *capture=LocalFileSnapshotCapture::create(browser->localFiles(),target,state.expanded,&window,&reason);QVERIFY2(capture,reason);delete capture;
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,10000);
        const auto saved=tabs->stateAt(0).tabCacheToken;QVERIFY(!saved.isEmpty());QVERIFY(saved!=token);LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(saved,target,&rows));
        QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(item.fileName())));
    }
    void differentModelsSamePathCannotStealOverflowReceipt(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));const auto target=root.filePath("Target");
        QFile item(QDir(target).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        std::function<void()> heldReceipt;bool hold=false;LocalFiles::DirectoryAdmission admission;
        admission.deferReceipt=[&](const QString &path,std::function<void()> resume){if(hold&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(target)){hold=false;heldReceipt=std::move(resume);return true;}return false;};
        LocalFiles modelA;LocalFiles modelB(nullptr,admission);modelA.setRootPath(target);modelB.setRootPath(target);
        QTRY_VERIFY_WITH_TIMEOUT(modelA.isDirectoryLoaded(target)&&modelB.isDirectoryLoaded(target),10000);
        modelB.setRootPath(files.path());QTRY_VERIFY(modelB.isDirectoryLoaded(files.path()));modelB.releaseUnreferencedDirectories({});QVERIFY(!modelB.isDirectoryLoaded(target));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QTRY_VERIFY(FolderTabCache::idle());tabs->ensureTabIds();
        auto state=tabs->m_states[0];state.directory=target;state.expanded.clear();state.tabCacheToken.clear();state.tabPresentation.clear();tabs->m_states[0]=state;const auto id=state.runtimeTabId;
        tabs->m_overflowCaptures.insert(id,&modelB);tabs->m_overflowCaptureOrder.append(id);tabs->watchPendingCaptureModel(&modelA);tabs->watchPendingCaptureModel(&modelB);
        hold=true;tabs->drainSnapshotCaptures(&modelB);QTRY_VERIFY_WITH_TIMEOUT(bool(heldReceipt),10000);const auto oldPin=tabs->m_overflowPins.value(id);QVERIFY(oldPin);
        emit modelA.directoryReloaded(target,false,0);QCoreApplication::processEvents();QVERIFY(tabs->m_overflowCaptures.value(id)==&modelB);QCOMPARE(tabs->m_overflowPins.value(id),oldPin);
        tabs->m_liveCaptures=4;QVERIFY(tabs->queueSnapshotCapture(state,&modelA));tabs->m_liveCaptures=0;
        QVERIFY(!modelB.pendingSnapshotLeaseValid(oldPin));QVERIFY(tabs->m_pendingCaptures.contains(id));QVERIFY(tabs->m_pendingCaptures.value(id).source==&modelA);
        tabs->drainSnapshotCaptures(&modelA);QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabCacheToken.isEmpty(),10000);const auto token=tabs->stateAt(0).tabCacheToken;
        heldReceipt();QCoreApplication::processEvents();QTRY_VERIFY(FolderTabCache::idle());QCOMPARE(tabs->stateAt(0).tabCacheToken,token);
        LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(token,target,&rows));QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(item.fileName())));
    }
    void overflowUnavailablePreservesOldTokenAndReportsUnsavedState_data(){QTest::addColumn<bool>("expanded");QTest::newRow("scroll")<<false;QTest::newRow("expanded")<<true;}
    void overflowUnavailablePreservesOldTokenAndReportsUnsavedState(){
        QFETCH(bool,expanded);
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QStringList paths;for(int i=0;i<9;++i){const auto name=QString("Directory-%1").arg(i);QVERIFY(root.mkdir(name));paths.append(root.filePath(name));
            QFile item(QDir(paths.last()).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));}
        for(int i=0;i<120;++i){QFile extra(QDir(paths[8]).filePath(QString("extra-%1.txt").arg(i)));QVERIFY(extra.open(QIODevice::WriteOnly));}
        if(expanded){QVERIFY(QDir(paths[8]).mkpath("Parent"));QFile child(QDir(paths[8]).filePath("Parent/child.txt"));QVERIFY(child.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser&&browser->navigate(paths[0]));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
        for(int i=1;i<9;++i){QVERIFY(tabs->open(paths[i]));QTRY_COMPARE(tabs->currentIndex(),i);QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(FolderTabCache::idle());}
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(FolderTabCache::idle());const auto oldToken=tabs->stateAt(8).tabCacheToken;QVERIFY(!oldToken.isEmpty());
        browser->localFiles()->setWatchingEnabled(false);QObject blocker;QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});bool done=false;FolderTabCache::WriteObserver observer;
        observer.chunk=[&](const QByteArray &){entered.release();release.acquire();return true;};
        FolderTabCache::writeChunksAsync(FolderTabCache::createToken(),&blocker,[sent=false](QByteArray *chunk)mutable{
            if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="blocked";return FolderTabCache::ChunkResult::Data;
        },[&](bool okay){done=okay;},std::move(observer));QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);
        for(int i=1;i<9;++i){tabs->activate(i);QTRY_COMPARE(tabs->currentIndex(),i);QTRY_VERIFY(browser->settleRestoration());}
        if(expanded){browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);
            const auto parentPath=QDir(paths[8]).filePath("Parent");QModelIndex parent;QTRY_VERIFY_WITH_TIMEOUT([&]{const auto hits=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,parentPath,1,Qt::MatchExactly);if(hits.isEmpty())return false;parent=hits.first();return true;}(),10000);
            tree->setExpanded(parent,true);QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(parentPath),10000);
        }else{auto *view=browser->activeView();QVERIFY(view);QTRY_VERIFY_WITH_TIMEOUT(view->verticalScrollBar()->maximum()>0,10000);
            view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());QVERIFY(view->verticalScrollBar()->value()>0);}
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
        QVERIFY(root.rename("Directory-8","Offline-8"));release.release();QTRY_VERIFY_WITH_TIMEOUT(done,10000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);const auto state=tabs->stateAt(8);QCOMPARE(state.tabCacheToken,oldToken);
        LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(oldToken,paths[8],&rows));
        const auto message=QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25");
        QTRY_VERIFY_WITH_TIMEOUT([&]{for(auto *label:window.findChildren<QLabel *>("sharedToastText"))if(label->text()==message)return true;return false;}(),5000);
    }
    void retiredModelsStayBoundedDuringSaturatedCapture(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QStringList paths;for(int i=0;i<9;++i){const auto name=QString("Directory-%1").arg(i);QVERIFY(root.mkdir(name));paths.append(root.filePath(name));
            QFile item(QDir(paths.last()).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser&&browser->navigate(paths[0]));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QTRY_VERIFY(FolderTabCache::idle());
        QObject blocker;QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});bool done=false;FolderTabCache::WriteObserver observer;
        observer.chunk=[&](const QByteArray &){entered.release();release.acquire();return true;};
        FolderTabCache::writeChunksAsync(FolderTabCache::createToken(),&blocker,[sent=false](QByteArray *chunk)mutable{
            if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="blocked";return FolderTabCache::ChunkResult::Data;
        },[&](bool okay){done=okay;},std::move(observer));QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);
        for(int i=1;i<9;++i){QVERIFY(tabs->open(paths[i]));QTRY_COMPARE(tabs->currentIndex(),i);QTRY_VERIFY(browser->settleRestoration());
            window.showPage(SideNavigation::LayoutPage);QVERIFY(!window.findChild<FileBrowser *>());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            QVERIFY2(tabs->findChildren<LocalFiles *>().size()<=8,"retired model count exceeded owner capture and pin limits");
            window.showPage(SideNavigation::FilesPage);browser=window.findChild<FileBrowser *>();QVERIFY(browser);QTRY_VERIFY(browser->settleRestoration());}
        release.release();QTRY_VERIFY_WITH_TIMEOUT(done,10000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);
        bool okay=false;const auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);QCOMPARE(manifest.value("tabs").toList().size(),9);
    }
    void ninthTabRetriesAfterSaturatedCapturesDrain_data(){QTest::addColumn<bool>("offline");QTest::addColumn<bool>("expanded");QTest::addColumn<bool>("pendingChanged");QTest::newRow("available")<<false<<false<<false;QTest::newRow("offline")<<true<<false<<false;QTest::newRow("expanded")<<false<<true<<false;QTest::newRow("pending-expanded")<<false<<false<<true;}
    void ninthTabRetriesAfterSaturatedCapturesDrain(){
        QFETCH(bool,offline);QFETCH(bool,expanded);QFETCH(bool,pendingChanged);
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QStringList paths;for(int i=0;i<9;++i){const auto name=QString("Directory-%1").arg(i);QVERIFY(root.mkdir(name));
            const auto path=root.filePath(name);paths.append(path);QFile item(QDir(path).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));}
        if(expanded){QVERIFY(QDir(paths[8]).mkpath("Parent"));QFile child(QDir(paths[8]).filePath("Parent/child.txt"));QVERIFY(child.open(QIODevice::WriteOnly));}
        if(pendingChanged){QVERIFY(QDir(paths[4]).mkpath("Parent"));QFile child(QDir(paths[4]).filePath("Parent/child.txt"));QVERIFY(child.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser&&browser->navigate(paths[0]));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QTRY_VERIFY(FolderTabCache::idle());
        QObject blocker;QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});bool done=false;FolderTabCache::WriteObserver observer;
        observer.chunk=[&](const QByteArray &){entered.release();release.acquire();return true;};
        FolderTabCache::writeChunksAsync(FolderTabCache::createToken(),&blocker,[sent=false](QByteArray *chunk)mutable{
            if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="blocked";return FolderTabCache::ChunkResult::Data;
        },[&](bool okay){done=okay;},std::move(observer));QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);
        for(int i=1;i<9;++i){QVERIFY(tabs->open(paths[i]));QTRY_COMPARE(tabs->currentIndex(),i);QTRY_VERIFY(browser->settleRestoration());}
        if(expanded){browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);
            const auto parentPath=QDir(paths[8]).filePath("Parent");QModelIndex parent;
            QTRY_VERIFY_WITH_TIMEOUT([&]{const auto matches=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,parentPath,1,Qt::MatchExactly);if(matches.isEmpty())return false;parent=matches.first();return true;}(),10000);
            tree->setExpanded(parent,true);QTRY_VERIFY_WITH_TIMEOUT(tree->model()->rowCount(parent)>0,10000);}
        if(pendingChanged){tabs->activate(4);QTRY_COMPARE(tabs->currentIndex(),4);QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());
            auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);const auto parentPath=QDir(paths[4]).filePath("Parent");QModelIndex parent;
            QTRY_VERIFY_WITH_TIMEOUT([&]{const auto hits=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,parentPath,1,Qt::MatchExactly);if(hits.isEmpty())return false;parent=hits.first();return true;}(),10000);
            tree->setExpanded(parent,true);QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(parentPath),10000);}
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QVERIFY(tabs->m_decodedSnapshotBytes<=4*1024*1024);for(const auto &pending:std::as_const(tabs->m_pendingCaptures))QVERIFY(!pending.state.rows);
        if(offline)QVERIFY(root.rename("Directory-8","Offline-8"));release.release();QTRY_VERIFY_WITH_TIMEOUT(done,10000);
        if(!offline)QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(8).tabCacheToken.isEmpty(),15000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);
        if(offline){bool okay=false;const auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);const auto entry=manifest.value("tabs").toList().at(8).toMap();
            QCOMPARE(LocalFiles::pathIdentity(entry.value("directory").toString()),LocalFiles::pathIdentity(paths[8]));QVERIFY(entry.value("cacheToken").toString().isEmpty());
            const auto message=QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25");
            QTRY_VERIFY_WITH_TIMEOUT([&]{for(auto *label:window.findChildren<QLabel *>("sharedToastText"))if(label->text()==message)return true;return false;}(),5000);return;}
        const auto state=tabs->stateAt(8);QVERIFY(!state.tabCacheToken.isEmpty());LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(state.tabCacheToken,paths[8],&rows));
        QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(QDir(paths[8]).filePath("item.txt"))));
        if(expanded)QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(QDir(paths[8]).filePath("Parent/child.txt"))));
        if(pendingChanged){LocalFileSnapshot::Rows changed;QVERIFY(readTabSnapshot(tabs->stateAt(4).tabCacheToken,paths[4],&changed));
            QVERIFY(changed->paths.contains(LocalFiles::pathIdentity(QDir(paths[4]).filePath("Parent/child.txt"))));}
    }
    void switchOfflineAndAvailableTabsThenExitImmediately(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());QStringList dirs;for(int i=0;i<3;++i){const auto name=QString("Directory-%1").arg(i);QVERIFY(root.mkdir(name));dirs.append(root.filePath(name));
            QFile item(QDir(dirs.last()).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser&&browser->navigate(dirs[0]));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
        for(int i=1;i<3;++i){QVERIFY(tabs->open(dirs[i]));QTRY_COMPARE(tabs->currentIndex(),i);QTRY_VERIFY(browser->settleRestoration());}
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);const auto oldToken=tabs->stateAt(0).tabCacheToken;QVERIFY(!oldToken.isEmpty());
        browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->releaseUnreferencedDirectories({});QVERIFY(root.rename("Directory-0","Offline-0"));
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);tabs->activate(1);QTRY_COMPARE(tabs->currentIndex(),1);tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);
        bool okay=false;const auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);const auto saved=manifest.value("tabs").toList();QCOMPARE(saved.size(),3);
        const auto token=saved[0].toMap().value("cacheToken").toString();QVERIFY(!token.isEmpty());LocalFileSnapshot::Rows rows;
        QVERIFY(readTabSnapshot(token,dirs[0],&rows));QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(QDir(dirs[0]).filePath("item.txt"))));
    }
    void tabSwitchDuringDirectoryInsertCanStillSaveAndExit(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));const auto target=root.filePath("Target");
        QFile file(QDir(target).filePath("before.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser&&browser->navigate(target));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
        QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
        auto *model=browser->localFiles();QVERIFY(model);QTRY_VERIFY(model->isDirectoryLoaded(target));bool fired=false;
        QFile added(QDir(target).filePath("after.txt"));QVERIFY(added.open(QIODevice::WriteOnly));added.close();
        const auto connection=connect(model,&QAbstractItemModel::rowsAboutToBeInserted,&window,[&](const QModelIndex &,int,int){if(!fired){fired=true;tabs->activate(1);}});
        const auto row=[&](const QString &name){return QVariantMap{{"name",name},{"path",QDir(target).filePath(name)},{"folder",false}};};
        model->adoptSearchEntries(target,{row("before.txt"),row("after.txt")},true);disconnect(connection);QVERIFY(fired);QTRY_COMPARE(tabs->currentIndex(),1);
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);
        LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(tabs->stateAt(0).tabCacheToken,target,&rows));QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(QDir(target).filePath("after.txt"))));
    }
    void legacySnapshotIsReplacedOnlyAfterLiveDirectoryCapture(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        const auto oldPath=files.filePath("before.txt"),newPath=files.filePath("after.txt");{QFile old(oldPath);QVERIFY(old.open(QIODevice::WriteOnly));}
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
            QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);}
        QTRY_VERIFY(FolderTabCache::idle());bool okay=false;auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);
        auto tabs=manifest.value("tabs").toList();QVERIFY(!tabs.isEmpty());auto tab=tabs[0].toMap();const auto oldToken=tab.value("cacheToken").toString();QVERIFY(!oldToken.isEmpty());
        auto screen=FileStartupSnapshot::decodeTabSnapshot(QByteArray::fromBase64(tab.value("firstScreen").toByteArray()));QVERIFY(!screen.isEmpty());screen.remove("snapshotToken");
        tab.insert("firstScreen",QString::fromLatin1(FileStartupSnapshot::encodeTabSnapshot(screen).toBase64()));tabs[0]=tab;manifest.insert("tabs",tabs);
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",manifest));QVERIFY(QFile::rename(oldPath,newPath));{QFile item(files.filePath("new.txt"));QVERIFY(item.open(QIODevice::WriteOnly));}
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            auto *model=browser->localFiles();QVERIFY(model);model->reloadDirectory(files.path(),true);QTRY_VERIFY_WITH_TIMEOUT(model->index(newPath).isValid(),10000);
            QTRY_VERIFY_WITH_TIMEOUT(model->index(files.filePath("new.txt")).isValid(),10000);bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);}
        QTRY_VERIFY(FolderTabCache::idle());manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);tab=manifest.value("tabs").toList().first().toMap();
        const auto newToken=tab.value("cacheToken").toString();QVERIFY(!newToken.isEmpty());QVERIFY(newToken!=oldToken);LocalFileSnapshot::Rows rows;
        QVERIFY(readTabSnapshot(newToken,files.path(),&rows));QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(newPath)));
        QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(files.filePath("new.txt"))));QVERIFY(!rows->paths.contains(LocalFiles::pathIdentity(oldPath)));
        screen=FileStartupSnapshot::decodeTabSnapshot(QByteArray::fromBase64(tab.value("firstScreen").toByteArray()));QCOMPARE(screen.value("snapshotToken").toString(),newToken);
    }
    void fiveTabsSurviveSaturatedCaptureAndRestart(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QStringList paths;for(int i=0;i<5;++i){const auto name=QString("Target-%1").arg(i);QVERIFY(root.mkdir(name));
            const auto path=root.filePath(name);paths.append(path);QFile entry(QDir(path).filePath("item.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));}
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(paths[0]));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QTRY_VERIFY(FolderTabCache::idle());QObject blocker;QSemaphore entered,release;
        const auto unblock=qScopeGuard([&]{release.release();});bool done=false;FolderTabCache::WriteObserver observer;
        observer.chunk=[&](const QByteArray &){entered.release();release.acquire();return true;};
        FolderTabCache::writeChunksAsync(FolderTabCache::createToken(),&blocker,[sent=false](QByteArray *chunk)mutable{
            if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="blocked";return FolderTabCache::ChunkResult::Data;
        },[&](bool okay){done=okay;},std::move(observer));QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);
        for(int i=1;i<5;++i){QVERIFY(tabs->open(paths[i]));QTRY_COMPARE(tabs->currentIndex(),i);QTRY_VERIFY(browser->settleRestoration());}
        QElapsedTimer latency;latency.start();tabs->activate(0);QVERIFY2(latency.elapsed()<500,"Tab activation blocked by pending cache writes");QTRY_COMPARE(tabs->currentIndex(),0);
        release.release();QTRY_VERIFY_WITH_TIMEOUT(done,10000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);}
        QTRY_VERIFY(FolderTabCache::idle());QVERIFY(root.rename("Target-4","Offline-4"));
        {TemplateWindow restored;restored.restoreNavigation();restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));auto *browser=restored.findChild<FileBrowser *>();QVERIFY(browser);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QCOMPARE(tabs->count(),5);tabs->activate(4);QTRY_COMPARE(tabs->currentIndex(),4);
        QTRY_COMPARE_WITH_TIMEOUT(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1,10000);}
    }
    void rapidTreeSwitchesCommitEveryTabOnExit(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());QStringList directories;for(int i=0;i<3;++i){const auto name=QString("directory-%1").arg(i);QVERIFY(root.mkdir(name));
            const auto directory=root.filePath(name);directories.append(directory);QFile entry(QDir(directory).filePath("item.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(directories[0]));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);browser->setMode(FileBrowser::Mode::Tree);
        for(int i=1;i<3;++i){QVERIFY(tabs->open(directories[i]));QTRY_COMPARE(tabs->currentIndex(),i);QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode::Tree);}
        for(int round=0;round<3;++round)for(int i=0;i<3;++i){tabs->activate(i);QTRY_COMPARE(tabs->currentIndex(),i);}
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        bool okay=false;const auto saved=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap().value("tabs").toList();QVERIFY(okay);QCOMPARE(saved.size(),3);
        for(int i=0;i<3;++i){const auto tab=saved[i].toMap();QCOMPARE(LocalFiles::pathIdentity(tab.value("directory").toString()),LocalFiles::pathIdentity(directories[i]));
            const auto token=tab.value("cacheToken").toString();QVERIFY(!token.isEmpty());LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(token,directories[i],&rows));
            QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(QDir(directories[i]).filePath("item.txt"))));}
    }
    void pointerTabSwitchRestoresViewFocusAndFileShortcuts(){
        QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *clipboard=QApplication::clipboard();auto saved=std::make_unique<QMimeData>();if(const auto *source=clipboard->mimeData())for(const auto &format:source->formats())saved->setData(format,source->data(format));
        const auto restoreClipboard=qScopeGuard([&]{clipboard->setMimeData(saved.release());});QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));const auto item=root.filePath("A/item.txt");{QFile file(item);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("owned"),qint64(5));}
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));window.activateWindow();QTRY_VERIFY(window.isActiveWindow());auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QVERIFY(browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);browser->selectIds({item});
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("B")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());auto *bar=tabs->bar();QVERIFY(bar);
        QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,bar->tabRect(0).center());QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(browser->activeView()->hasFocus());QTRY_VERIFY(browser->selectedIds().contains(item));
        QTest::keyClick(QApplication::focusWidget(),Qt::Key_C,Qt::ControlModifier);QTRY_VERIFY(clipboard->mimeData()->hasUrls());QVERIFY(clipboard->mimeData()->urls().contains(QUrl::fromLocalFile(item)));
        QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,bar->tabRect(1).center());QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->activeView()->hasFocus());
        QTest::keyClick(QApplication::focusWidget(),Qt::Key_V,Qt::ControlModifier);QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(root.filePath("B/item.txt")),15000);
        bar->setFocus();QTRY_VERIFY(bar->hasFocus());QTest::keyClick(bar,Qt::Key_Left);QTRY_COMPARE(tabs->currentIndex(),0);QVERIFY(bar->hasFocus());
    }
    void delayedPointerTabSwitchDoesNotStealNewEditorFocus(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));{QFile file(root.filePath("A/item.txt"));QVERIFY(file.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));window.activateWindow();QTRY_VERIFY(window.isActiveWindow());auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QVERIFY(browser->navigate(root.filePath("A")));QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
        QVERIFY(tabs->open(root.filePath("B")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(FolderTabCache::idle());QVERIFY(!tabs->stateAt(0).tabPresentation.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!browser->hasStartupPreview(),10000);browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->setTabRetainedDirectories({});browser->localFiles()->releaseUnreferencedDirectories({root.filePath("B")});QTRY_VERIFY(!browser->localFiles()->isDirectoryLoaded(root.filePath("A")));
        QObject owners[5];quint64 leases[5]{};for(int i=0;i<5;++i){leases[i]=browser->localFiles()->retainSnapshotDirectories(root.filePath("B"),{},&owners[i],i!=4);QVERIFY(leases[i]);}
        auto *bar=tabs->bar();QVERIFY(bar);bar->setFocus();QTRY_VERIFY(bar->hasFocus());QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,bar->tabRect(0).center());
        auto *editor=browser->findChild<QLineEdit *>("browserSearch");QVERIFY(editor);editor->setFocus();QTRY_VERIFY(editor->hasFocus());browser->localFiles()->releaseSnapshotDirectories(leases[4]);
        QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,10000);QVERIFY(editor->hasFocus());
    }
    void firstScreenScrollBenchmark(){runFirstScreenScrollBenchmark();}
    void firstScreenScrollAbBenchmark(){runFirstScreenScrollAbBenchmark();}
    void sidebarTransitionFirstScreenCaptureDiagnostic(){
#ifndef FRAME_FIRST_SCREEN_PROFILE
        QSKIP("Requires the explicitly enabled first-screen profiling build");
#else
        QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));for(const auto &folder:{"A","B"})for(int i=0;i<150;++i){QFile file(root.filePath(QString("%1/item-%2.txt").arg(folder).arg(i,3,10,QLatin1Char('0'))));QVERIFY(file.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QVERIFY(browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("B")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());
        auto *splitter=window.findChild<NavigationSplitter *>();auto *toggle=window.findChild<QAction *>("toggleSideNavigation");QVERIFY(splitter&&toggle);
        auto *motion=splitter->findChild<QVariantAnimation *>("sidebarWidthTransition");QVERIFY(motion);QTRY_COMPARE(motion->state(),QAbstractAnimation::Stopped);
        const auto count=[](FirstScreenProfile::Kind kind){return FirstScreenProfile::abCounts[static_cast<int>(kind)];};
        for(int cycle=0;cycle<6;++cycle){
            const bool switchTab=cycle>=2&&cycle<4,reverse=cycle>=4;bool switched=false,reversed=false;quint64 beforeSwitch=0;QEventLoop loop;QTimer deadline;deadline.setSingleShot(true);
            const auto end=connect(motion,&QVariantAnimation::finished,&loop,&QEventLoop::quit);const auto expiry=connect(&deadline,&QTimer::timeout,&loop,&QEventLoop::quit);
            const auto change=connect(motion,&QVariantAnimation::valueChanged,&window,[&](const QVariant &){if(motion->currentTime()<motion->duration()/2)return;if(switchTab&&!switched){beforeSwitch=count(FirstScreenProfile::Kind::Capture);switched=true;tabs->activate(1-tabs->currentIndex());}if(reverse&&!reversed){reversed=true;toggle->trigger();}});
            FirstScreenProfile::resetAb();FirstScreenProfile::abCounting=true;toggle->trigger();deadline.start(5000);if(motion->state()==QAbstractAnimation::Running)loop.exec();
            QVERIFY(deadline.isActive());QCOMPARE(motion->state(),QAbstractAnimation::Stopped);if(switchTab)QVERIFY(switched);if(reverse)QVERIFY(reversed);
            const auto during=count(FirstScreenProfile::Kind::Capture);if(switchTab){QCOMPARE(beforeSwitch,quint64(0));QVERIFY(during>=1);}else QCOMPARE(during,quint64(0));
            QTRY_VERIFY_WITH_TIMEOUT(count(FirstScreenProfile::Kind::Capture)>during,5000);FirstScreenProfile::abCounting=false;
            qInfo()<<"sidebar-first-screen-capture"<<"cycle"<<cycle<<"switch"<<switchTab<<"reverse"<<reverse<<"during"<<during<<"capture-count"<<count(FirstScreenProfile::Kind::Capture)<<"encode-count"<<count(FirstScreenProfile::Kind::Encode)<<"capture-before-switch"<<beforeSwitch;
            disconnect(end);disconnect(expiry);disconnect(change);QTRY_VERIFY(browser->settleRestoration());
        }
        FirstScreenProfile::resetAb();FirstScreenProfile::abCounting=true;window.resize(window.width()+40,window.height());QTRY_VERIFY_WITH_TIMEOUT(count(FirstScreenProfile::Kind::Capture)>0,5000);FirstScreenProfile::abCounting=false;
#endif
    }
    void missingDirectoryRequiresContinuousLocalMountEvidence(){
        QTemporaryDir files;QVERIFY(files.isValid());const auto path=files.filePath("removed");QVERIFY(QDir().mkpath(path));
        LocalFiles model;model.setRootPath(path);QTRY_VERIFY(model.isDirectoryLoaded(path));
        QVERIFY(QDir().rmdir(path));auto missing=FileDirectorySnapshot::read(path);QVERIFY(!missing.value("ok").toBool());
        QVERIFY(model.isConfirmedLocalMissing(path,missing));
        auto unknown=missing;unknown.remove("mountEvidence");QVERIFY(!model.isConfirmedLocalMissing(path,unknown));
        auto changed=missing;auto evidence=changed.value("mountEvidence").toMap();evidence.insert("identity","different-mount");changed.insert("mountEvidence",evidence);
        QVERIFY(!model.isConfirmedLocalMissing(path,changed));
        evidence=missing.value("mountEvidence").toMap();evidence.insert("local",false);changed.insert("mountEvidence",evidence);
        QVERIFY(!model.isConfirmedLocalMissing(path,changed));
        changed=missing;changed.insert("network",true);QVERIFY(!model.isConfirmedLocalMissing(path,changed));
        LocalFiles unseen;QVERIFY(!unseen.isConfirmedLocalMissing(path,missing));
    }
    void closeDuringModelChangeKeepsTabAndViewTogether_data(){
        QTest::addColumn<int>("operation");
        QTest::newRow("close-active")<<0;
        QTest::newRow("close-others")<<1;
        QTest::newRow("stale-close-after-move")<<2;
    }
    void closeDuringModelChangeKeepsTabAndViewTogether(){
        QFETCH(int,operation);
        QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});
        QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(data.path(),false),15000);QDir root(files.path());
        for(const auto &name:{"First","Second","Third"})QVERIFY(root.mkdir(name));
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(root.filePath("First")));
        QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
        QVERIFY(tabs->open(root.filePath("Second")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());
        QVERIFY(tabs->open(root.filePath("Third")));QTRY_COMPARE(tabs->currentIndex(),2);QTRY_VERIFY(browser->settleRestoration());
        auto *model=browser->localFiles();QVERIFY(model);auto *bar=tabs->bar();QVERIFY(bar);
        const auto outgoing=LocalFiles::pathIdentity(root.filePath("Third"));const auto incoming=LocalFiles::pathIdentity(root.filePath("Second"));
        QCOMPARE(LocalFiles::pathIdentity(browser->directory()),outgoing);QCOMPARE(bar->currentIndex(),2);
        QAction *closeOthers=nullptr;
        if(operation==1){const auto position=bar->tabRect(1).center();QContextMenuEvent event(QContextMenuEvent::Mouse,position,bar->mapToGlobal(position));
            QCoreApplication::sendEvent(bar,&event);auto *menu=window.findChild<QMenu *>("folderTabMenu");QVERIFY(menu);closeOthers=menu->findChild<QAction *>("closeOtherFolderTabs");QVERIFY(closeOthers);}
        bool invoked=false;int duringCount=-1,duringCurrent=-1,duringBar=-1;QString duringView;
        const auto connection=connect(model,&QAbstractItemModel::rowsAboutToBeInserted,&window,[&](const QModelIndex &,int,int){
            if(invoked)return;invoked=true;if(closeOthers)closeOthers->trigger();else tabs->close(2);if(operation==2)tabs->move(0,1);
            duringCount=tabs->count();duringCurrent=tabs->currentIndex();
            duringBar=bar->currentIndex();duringView=LocalFiles::pathIdentity(browser->directory());
        });
        const auto probe=root.filePath("NeverLoadedForTransition");QVERIFY(!model->index(probe).isValid());model->setRootPath(probe);disconnect(connection);
        QVERIFY(invoked);QCOMPARE(duringCount,3);QCOMPARE(duringCurrent,2);QCOMPARE(duringBar,2);QCOMPARE(duringView,outgoing);
        if(operation==2){QCoreApplication::processEvents();QCOMPARE(tabs->count(),3);QCOMPARE(tabs->currentIndex(),2);QCOMPARE(LocalFiles::pathIdentity(browser->directory()),outgoing);}
        else {const int count=operation==1?1:2,current=operation==1?0:1;
            QTRY_COMPARE_WITH_TIMEOUT(tabs->count(),count,10000);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),current,10000);
            QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->directory()),incoming,10000);QCOMPARE(bar->currentIndex(),current);}
    }
    void navigationHistoryNeverTransfersToAnotherTabIdentity(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Source"));QVERIFY(QDir(files.path()).mkdir("Target"));
        const auto source=files.filePath("Source"),target=files.filePath("Target");
        TemplateWindow window;window.resize(900,600);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(source));QTRY_VERIFY(browser->settleRestoration());
        QVERIFY(browser->navigate(target));QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(target));
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(source));QTRY_COMPARE(tabs->currentIndex(),1);
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(target));
        browser->back();QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(source));
        QCOMPARE(tabs->currentIndex(),0);QCOMPARE(tabs->count(),2);
        browser->forward();QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(target));
        QCOMPARE(tabs->currentIndex(),0);QCOMPARE(tabs->count(),2);
    }
    void changedDirectoryInvalidatesSmallSnapshot(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
        {QFile file(root.filePath("Target/one.txt"));QVERIFY(file.open(QIODevice::WriteOnly));}
        {
            TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(root.filePath("Other")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
            QVERIFY(tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);
            QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(FolderTabCache::idle());QVERIFY(!tabs->stateAt(1).tabCacheToken.isEmpty());
            browser->localFiles()->setWatchingEnabled(false);
            browser->localFiles()->releaseUnreferencedDirectories({root.filePath("Other")});
            {QFile file(root.filePath("Target/two.txt"));QVERIFY(file.open(QIODevice::WriteOnly));}
            emit FileOperations::instance()->directoryContentsChanged(0,{root.filePath("Target")});
            QVERIFY(tabs->stateAt(1).tabCacheStale);tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);
            QTRY_COMPARE_WITH_TIMEOUT(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),2,10000);
        }
        QTRY_VERIFY(FolderTabCache::idle());
    }
    void completeFirstScreenAppearsBeforeBlockedOfflineSnapshot(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
        for(int i=0;i<10;++i){QFile file(root.filePath(QString("Target/item-%1.txt").arg(i)));QVERIFY(file.open(QIODevice::WriteOnly));}
        {
            TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(root.filePath("Other")));QTRY_VERIFY(browser->settleRestoration());
            auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);
            QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),10);
            QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(!browser->presentationPending());
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(FolderTabCache::idle());
            const auto token=tabs->stateAt(1).tabCacheToken;QVERIFY(!token.isEmpty());
            const auto cache=QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin");
            QLockFile blocked(cache+".lock");blocked.setStaleLockTime(0);QVERIFY(blocked.tryLock(0));
            QTRY_VERIFY_WITH_TIMEOUT(!browser->hasStartupPreview(),10000);
            QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->localFiles()->watchedDirectory()),LocalFiles::pathIdentity(root.filePath("Other")),10000);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            browser->localFiles()->setWatchingEnabled(false);
            // The fixture needs an evicted live tab before testing its disk snapshot.
            browser->localFiles()->setTabRetainedDirectories({});
            browser->localFiles()->releaseUnreferencedDirectories({root.filePath("Other")});
            QTRY_VERIFY(!browser->localFiles()->isDirectoryLoaded(root.filePath("Target")));QVERIFY(root.rename("Target","Offline"));
            tabs->activate(1);QTRY_COMPARE(tabs->currentIndex(),1);
            QTRY_COMPARE_WITH_TIMEOUT(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),10,10000);
            QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Target")));
            QVERIFY(blocked.isLocked());blocked.unlock();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
            QVERIFY(root.rename("Offline","Target"));
        }
        QTRY_VERIFY(FolderTabCache::idle());
    }
    void expandedChildrenAppearInFirstRetainedFrame(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkpath("Target/Parent"));QVERIFY(root.mkdir("Other"));
        {QFile file(root.filePath("Target/Parent/child.txt"));QVERIFY(file.open(QIODevice::WriteOnly));}
        {
            TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(root.filePath("Other")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
            QVERIFY(tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);browser->setMode(FileBrowser::Mode::Tree);
            auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),1);
            auto parent=tree->model()->index(0,0,tree->rootIndex());tree->setExpanded(parent,true);
            QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Target/Parent")));QTRY_COMPARE(tree->model()->rowCount(parent),1);QTRY_VERIFY(!browser->presentationPending());
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(FolderTabCache::idle());const auto saved=tabs->stateAt(1);
            QVERIFY(!saved.tabPresentation.isEmpty());QVERIFY(!saved.tabCacheToken.isEmpty());
            QLockFile blocked(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(saved.tabCacheToken+".bin.lock"));blocked.setStaleLockTime(0);QVERIFY(blocked.tryLock(0));
            QTRY_VERIFY_WITH_TIMEOUT(!browser->hasStartupPreview(),10000);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->setTabRetainedDirectories({});browser->localFiles()->releaseUnreferencedDirectories({root.filePath("Other")});
            QTRY_VERIFY(!browser->localFiles()->isDirectoryLoaded(root.filePath("Target")));QVERIFY(root.rename("Target","Offline"));
            struct FirstPaint final:QObject {FileBrowser *browser;QString target;bool seen=false,expanded=false;int children=-1;
                bool eventFilter(QObject *object,QEvent *event)override{auto *tree=qobject_cast<QTreeView *>(browser->activeView());if(!seen&&tree&&object==tree->viewport()&&event->type()==QEvent::Paint&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(target)){seen=true;const auto parent=tree->model()->index(0,0,tree->rootIndex());expanded=tree->isExpanded(parent);children=tree->model()->rowCount(parent);}return false;}} paint;
            paint.browser=browser;paint.target=root.filePath("Target");qApp->installEventFilter(&paint);const auto removePaint=qScopeGuard([&]{qApp->removeEventFilter(&paint);});
            tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);
            QCOMPARE(tree->model()->rowCount(tree->rootIndex()),1);parent=tree->model()->index(0,0,tree->rootIndex());QVERIFY(tree->isExpanded(parent));QCOMPARE(tree->model()->rowCount(parent),1);
            QTRY_VERIFY_WITH_TIMEOUT(paint.seen,5000);QVERIFY(paint.expanded);QCOMPARE(paint.children,1);
            QVERIFY(blocked.isLocked());blocked.unlock();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QVERIFY(root.rename("Offline","Target"));
        }
        QTRY_VERIFY(FolderTabCache::idle());
    }
    void liveProjectionWaitsForLeaseReleaseWithoutSpinning(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QFile file(root.filePath("Target/item.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        auto window=std::make_unique<TemplateWindow>();window->restoreNavigation();window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));auto *browser=window->findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);auto *source=browser->localFiles();QVERIFY(tabs&&source);QTRY_VERIFY(FolderTabCache::idle());tabs->ensureTabIds();const auto id=tabs->m_states[tabs->currentIndex()].runtimeTabId;
        QObject leaseOwner;QList<quint64> leases;for(int i=0;i<4;++i){quint64 lease=0;const auto acquire=[&]{if(!lease)lease=source->retainSnapshotDirectories(root.filePath("Target"),{},&leaseOwner,false);return lease!=0;};QTRY_VERIFY_WITH_TIMEOUT(acquire(),10000);leases.append(lease);}QVERIFY(source->snapshotCaptureSlotsFull());QSignalSpy released(source,&LocalFiles::snapshotLeaseAvailable);
        tabs->requestLiveTabRefresh(id,source);QVERIFY(tabs->m_liveProjectionPending.contains(id));QCOMPARE(tabs->m_liveProjectionLeaseWakeSources.size(),1);QTest::qWait(100);QVERIFY(tabs->m_liveProjectionPending.contains(id));QCOMPARE(released.size(),0);QCOMPARE(tabs->m_liveProjectionLeaseWakeSources.size(),1);
        source->releaseSnapshotDirectories(leases.takeFirst());QTRY_VERIFY_WITH_TIMEOUT(!tabs->m_liveProjectionPending.contains(id),10000);QTRY_VERIFY_WITH_TIMEOUT(tabs->m_tabProjections.contains(id),10000);for(const auto lease:std::as_const(leases))source->releaseSnapshotDirectories(lease);QTRY_VERIFY(FolderTabCache::idle());
        QPointer<WindowFolderTabs> guard=tabs;window.reset();QVERIFY(!guard);QTRY_VERIFY(FolderTabCache::idle());
    }
    void liveProjectionLeaseSourceDestructionRetiresWake(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));auto window=std::make_unique<TemplateWindow>();window->restoreNavigation();window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));auto *browser=window->findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);auto *source=browser->localFiles();QVERIFY(tabs&&source);QTRY_VERIFY(FolderTabCache::idle());tabs->ensureTabIds();const auto id=tabs->m_states[tabs->currentIndex()].runtimeTabId;
        QObject leaseOwner;for(int i=0;i<4;++i){quint64 lease=0;const auto acquire=[&]{if(!lease)lease=source->retainSnapshotDirectories(root.filePath("Target"),{},&leaseOwner,false);return lease!=0;};QTRY_VERIFY_WITH_TIMEOUT(acquire(),10000);}tabs->requestLiveTabRefresh(id,source);QVERIFY(tabs->m_liveProjectionPending.contains(id));QCOMPARE(tabs->m_liveProjectionLeaseWakeSources.size(),1);QPointer<LocalFiles> model=source;QPointer<WindowFolderTabs> guard=tabs;window.reset();QVERIFY(!guard);QVERIFY(!model);QTRY_VERIFY(FolderTabCache::idle());
    }
    void projectionResetRestoresPriorDisclosureGuard(){
        QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkpath("Target/Child"));TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());auto *source=browser->localFiles();QTRY_VERIFY(source->isDirectoryLoaded(root.filePath("Target")));
        const auto rows=LocalFileSnapshot::capture(source,root.filePath("Target"),{});QVERIFY(rows);auto *projection=new LocalFileSnapshot(rows,source,&window);auto state=browser->state();state.rows=rows;state.tabProjection=projection;state.retainedRowsPrepared=true;browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());QCOMPARE(browser->activeTabProjection(),projection);QVERIFY(!browser->m_restoring);
        browser->m_restoring=true;projection->replaceRows(std::make_shared<LocalFileRows>(*rows));QVERIFY(browser->m_restoring);browser->m_restoring=false;projection->replaceRows(std::make_shared<LocalFileRows>(*rows));QVERIFY(!browser->m_restoring);
        auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);const auto hits=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,root.filePath("Target/Child"),1,Qt::MatchExactly);QVERIFY(!hits.isEmpty());QSignalSpy disclosure(browser,&FileBrowser::tabTreeDisclosureChanged);tree->setExpanded(hits.first(),true);QCOMPARE(disclosure.size(),1);
    }
    void manualDisclosureKeepsAnimationDuringProjectionRefresh(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkpath("Target/Parent/Child"));QVERIFY(root.mkdir("Other"));TemplateWindow window;window.restoreNavigation();window.resize(1000,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode::Tree);auto state=browser->state();state.expanded={root.filePath("Target/Parent")};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);const int target=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_VERIFY(tabs->currentIndex()!=target);QTRY_VERIFY(FolderTabCache::idle());tabs->activate(target);QTRY_COMPARE(tabs->currentIndex(),target);QTRY_VERIFY(browser->settleRestoration());auto *tree=qobject_cast<FileTree *>(browser->activeView());QVERIFY(tree);QTRY_VERIFY(browser->activeTabProjection());QModelIndex parent;const auto findParent=[&]{const auto hits=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,root.filePath("Target/Parent"),1,Qt::MatchExactly);if(hits.isEmpty())return false;parent=hits.first();return true;};QTRY_VERIFY(findParent()&&tree->isExpanded(parent)&&tree->model()->rowCount(parent)>0);struct PaintProbe final:QObject{FileTree *tree=nullptr;int frames=0;bool eventFilter(QObject *object,QEvent *event)override{if(object==tree->viewport()&&event->type()==QEvent::Paint&&tree->disclosureAnimationRunning())++frames;return false;}} probe;probe.tree=tree;tree->viewport()->installEventFilter(&probe);const auto cleanup=qScopeGuard([&]{tree->viewport()->removeEventFilter(&probe);});tree->doItemsLayout();auto point=FileDelegate::disclosureRect(tree,parent).center();QVERIFY(tree->viewport()->rect().contains(point));QSignalSpy finished(tree,&FileTree::disclosureAnimationFinished),started(tree,&FileTree::disclosureAnimationStarted);QElapsedTimer elapsed;QObject timingOwner;connect(tree,&FileTree::disclosureAnimationStarted,&timingOwner,[&elapsed]{elapsed.restart();});elapsed.start();QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,point);QVERIFY2(tree->disclosureAnimationRunning(),"Manual collapse must start its normal animated transition");QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(),1500);QVERIFY2(elapsed.elapsed()>=qMax(1,tree->disclosureAnimationDuration()-20),"Projection replacement must not cut short the disclosure animation");QVERIFY2(probe.frames>=2,"Collapse animation must paint intermediate frames");
        QTRY_VERIFY(findParent()&&!tree->isExpanded(parent));finished.clear();started.clear();probe.frames=0;tree->doItemsLayout();point=FileDelegate::disclosureRect(tree,parent).center();elapsed.restart();QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::NoModifier,point);if(started.isEmpty())QVERIFY(started.wait(3000));QVERIFY2(tree->disclosureAnimationRunning(),"Expansion animation was interrupted before receipt");bool receiptDuringAnimation=false,resetDuringAnimation=false;auto *source=browser->localFiles();const auto child=root.filePath("Target/Parent");auto *projection=browser->activeTabProjection();QSignalSpy resets(projection,&QAbstractItemModel::modelReset);connect(projection,&QAbstractItemModel::modelAboutToBeReset,&timingOwner,[&]{resetDuringAnimation|=tree->disclosureAnimationRunning();});auto replacement=std::make_shared<LocalFileRows>(*projection->rows());auto newest=std::make_shared<LocalFileRows>(*replacement);bool newestPublished=false;connect(projection,&QAbstractItemModel::modelReset,&timingOwner,[&]{newestPublished|=projection->rows()==newest;});QMetaObject::invokeMethod(source,[source,tree,child,projection,replacement,newest,&receiptDuringAnimation]{receiptDuringAnimation=tree->disclosureAnimationRunning();emit source->directoryReloaded(child,true,0);projection->replaceRows(replacement);projection->replaceRows(newest);},Qt::QueuedConnection);QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(),1500);QVERIFY2(receiptDuringAnimation,"Controlled directory receipt must arrive during animation");QVERIFY2(probe.frames>=2,"Expansion animation must paint intermediate frames");QVERIFY2(elapsed.elapsed()>=qMax(1,tree->disclosureAnimationDuration()-20),"Projection replacement must not cut short the expansion animation");QTRY_VERIFY(!resets.isEmpty());QVERIFY2(!resetDuringAnimation,"A live projection reset must not interrupt a disclosure animation");
    }
    void computerTabFirstPaintPreservesCommittedOrder(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        TemplateWindow window;window.restoreNavigation();window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate({}));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);auto *view=browser->activeView();QVERIFY(view);QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex())>0,10000);
        const auto order=[](QAbstractItemView *view){QStringList result;for(int row=0;row<view->model()->rowCount(view->rootIndex());++row)result.append(LocalFiles::pathIdentity(view->model()->index(row,0,view->rootIndex()).data(FileModel::IdentityRole).toString()));return result;};const auto committed=order(view);QVERIFY(!committed.isEmpty());const int computer=tabs->currentIndex();QVERIFY(tabs->open(files.path()));QTRY_VERIFY(tabs->currentIndex()!=computer);QTRY_VERIFY(FolderTabCache::idle());
        struct FirstPaint final:QObject{FileBrowser *browser=nullptr;QStringList paths;bool seen=false;bool eventFilter(QObject *object,QEvent *event)override{auto *view=browser->activeView();if(!seen&&view&&object==view->viewport()&&event->type()==QEvent::Paint&&browser->directory().isEmpty()){seen=true;for(int row=0;row<view->model()->rowCount(view->rootIndex());++row)paths.append(LocalFiles::pathIdentity(view->model()->index(row,0,view->rootIndex()).data(FileModel::IdentityRole).toString()));}return false;}} paint;paint.browser=browser;qApp->installEventFilter(&paint);const auto cleanup=qScopeGuard([&]{qApp->removeEventFilter(&paint);});tabs->activate(computer);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),computer,10000);QTRY_VERIFY_WITH_TIMEOUT(paint.seen,5000);QCOMPARE(paint.paths,committed);
    }
    void computerAndVolumeTabsNeverExchangeRoots_data(){QTest::addColumn<int>("mode");QTest::addColumn<int>("kind");for(const auto &mode:{qMakePair("tree",int(FileBrowser::Mode::Tree)),qMakePair("details",int(FileBrowser::Mode::Details)),qMakePair("tiles",int(FileBrowser::Mode::Tiles))})for(int kind=0;kind<3;++kind)QTest::newRow(qPrintable(QString::fromLatin1(mode.first)+QString("-%1").arg(kind)))<<mode.second<<kind;}
    void computerAndVolumeTabsNeverExchangeRoots(){
        QFETCH(int,mode);QFETCH(int,kind);QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,ordinary;QVERIFY(data.isValid()&&ordinary.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));QString volume=QDir::rootPath();
#ifdef Q_OS_WIN
        const auto working=QDir::fromNativeSeparators(QDir::currentPath());if(kind==0&&working.size()>=3&&working.at(1)==':'&&working.at(2)=='/')volume=working.left(3);
#endif
        if(kind==2)volume=ordinary.path();
        QVERIFY(!volume.isEmpty());
        TemplateWindow window;window.restoreNavigation();window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate({}));QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);const int computer=tabs->currentIndex();QVERIFY(tabs->open(volume));QTRY_VERIFY(tabs->currentIndex()!=computer);QTRY_VERIFY(browser->settleRestoration());const int target=tabs->currentIndex();
        struct RootPaint final:QObject{FileBrowser *browser=nullptr;QString target;bool seen=false,wrong=false;bool eventFilter(QObject *object,QEvent *event)override{auto *view=browser->activeView();if(view&&view->model()&&object==view->viewport()&&event->type()==QEvent::Paint&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(target)){seen=true;const auto root=view->rootIndex();if(root.isValid())wrong|=LocalFiles::pathIdentity(root.data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(target);else wrong|=view->model()->rowCount(root)>0;}return false;}} paint;paint.browser=browser;paint.target=volume;qApp->installEventFilter(&paint);const auto cleanup=qScopeGuard([&]{qApp->removeEventFilter(&paint);});
        for(int pass=0;pass<3;++pass){tabs->activate(computer);QTRY_COMPARE(tabs->currentIndex(),computer);tabs->activate(target);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),target,10000);QTRY_VERIFY_WITH_TIMEOUT(paint.seen,5000);QVERIFY2(!paint.wrong,"A nonempty directory must never paint the computer root");paint.seen=false;}
    }
    void lateAuthenticatedSnapshotHonorsCurrentOwner_data(){QTest::addColumn<int>("action");QTest::newRow("unchanged")<<0;QTest::newRow("switch")<<1;QTest::newRow("close")<<2;QTest::newRow("user-intent")<<3;QTest::newRow("removed-root")<<4;QTest::newRow("read-cancelled")<<5;}
    void lateAuthenticatedSnapshotHonorsCurrentOwner(){
        QFETCH(int,action);QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkpath("Target/Parent/Child"));QVERIFY(root.mkdir("Other"));
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={root.filePath("Target/Parent")};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs&&tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);}
        QTRY_VERIFY(FolderTabCache::idle());bool okay=false;auto saved=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);auto entries=saved.value("tabs").toList();QCOMPARE(entries.size(),2);auto target=entries[0].toMap();const auto token=target.value("cacheToken").toString();QVERIFY(!token.isEmpty());target.remove("firstScreen");entries[0]=target;saved.insert("tabs",entries);saved.insert("current",1);QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",saved));QVERIFY(root.rename("Target","Offline"));
        QObject blocker;QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});FolderTabCache::readChunksAsync(token,&blocker,[&](const QByteArray &){entered.release();release.acquire();return true;},[](bool){});QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(browser&&tabs);
            struct PaintCheck final:QObject{FileBrowser *browser=nullptr;QString target;bool completePaint=false,wrongRoot=false;bool eventFilter(QObject *object,QEvent *event)override{auto *view=browser->activeView();if(view&&view->model()&&object==view->viewport()&&event->type()==QEvent::Paint&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(target)){const auto root=view->rootIndex();const int count=view->model()->rowCount(root);if(root.isValid())wrongRoot|=LocalFiles::pathIdentity(root.data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(target);else wrongRoot|=count>0;if(count>0&&root.isValid())completePaint=true;}return false;}} paint;paint.browser=browser;paint.target=root.filePath("Target");qApp->installEventFilter(&paint);const auto removePaint=qScopeGuard([&]{qApp->removeEventFilter(&paint);});tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,10000);QTRY_VERIFY(tabs->m_lateSnapshot.published);
            const auto oldOwner=tabs->m_lateSnapshot.tabId;if(action==1){tabs->activate(1);QTRY_COMPARE(tabs->currentIndex(),1);}else if(action==2){tabs->close(0);QTRY_COMPARE(tabs->count(),1);}else if(action==3)browser->noteViewportIntent();else if(action==4){emit FileOperations::instance()->sourceRootsChanged(1,{root.filePath("Target")},false);QVERIFY(tabs->stateAt(0).tabRootRemoved);}else if(action==5)FolderTabCache::removeAsync(token);if(action&&action!=5)QVERIFY(tabs->m_lateSnapshot.tabId!=oldOwner);
            release.release();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);if(action==0){QTRY_VERIFY_WITH_TIMEOUT(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex())>0,10000);browser->activeView()->viewport()->update();QTRY_VERIFY_WITH_TIMEOUT(paint.completePaint,5000);QVERIFY(!paint.wrongRoot);QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Target")));}else if(action==1||action==2)QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Other")));else {QVERIFY(!browser->activeTabProjection());if(action==5)QVERIFY(!tabs->m_lateSnapshot.tabId);}
        }
        QVERIFY(root.rename("Offline","Target"));QTRY_VERIFY(FolderTabCache::idle());
    }
    void changedExpansionSurvivesRestartFirstPaint_data(){QTest::addColumn<bool>("preloaded");QTest::addColumn<bool>("delayedCapture");QTest::newRow("new-read")<<false<<false;QTest::newRow("already-loaded")<<true<<false;QTest::newRow("superseded-capture")<<false<<true;}
    void changedExpansionSurvivesRestartFirstPaint(){
        QFETCH(bool,preloaded);QFETCH(bool,delayedCapture);
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        std::unique_ptr<QLockFile> blockedOld;
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkpath("Target/A"));QVERIFY(root.mkpath("Target/B"));QVERIFY(root.mkdir("Other"));
        for(const auto &name:{"Target/A/old.txt","Target/B/new.txt"}){QFile file(root.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));}
        {
            TemplateWindow window;window.restoreNavigation();window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Other")));QTRY_VERIFY(browser->settleRestoration());
            auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs&&tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);browser->setMode(FileBrowser::Mode::Tree);auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),2);
            const auto findFolder=[&](const QString &path){for(int row=0;row<tree->model()->rowCount(tree->rootIndex());++row){const auto item=tree->model()->index(row,0,tree->rootIndex());if(LocalFiles::pathIdentity(item.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(path))return item;}return QModelIndex();};
            auto first=findFolder(root.filePath("Target/A")),second=findFolder(root.filePath("Target/B"));QVERIFY(first.isValid()&&second.isValid());tree->setExpanded(first,true);QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Target/A")));QTRY_COMPARE(tree->model()->rowCount(first),1);
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(FolderTabCache::idle());const auto old=tabs->stateAt(1).tabPresentation;QVERIFY(!old.isEmpty());const auto oldToken=tabs->stateAt(1).tabCacheToken;QVERIFY(!oldToken.isEmpty());blockedOld=std::make_unique<QLockFile>(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(oldToken+".bin.lock"));blockedOld->setStaleLockTime(0);QVERIFY(blockedOld->tryLock(0));
            tabs->activate(1);QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);first=findFolder(root.filePath("Target/A"));second=findFolder(root.filePath("Target/B"));QVERIFY(first.isValid()&&second.isValid());
            quint64 preloadLease=0;int leasesAcquired=0,leasesReleased=0;
            if(preloaded){QTRY_VERIFY_WITH_TIMEOUT(!browser->m_retainedPresentation&&!browser->m_startupPreview,10000);const auto acquire=[&]{if(!preloadLease){preloadLease=browser->localFiles()->retainSnapshotDirectories(root.filePath("Target/B"),{},&window,false);if(preloadLease)++leasesAcquired;}return preloadLease!=0;};QTRY_VERIFY(acquire());QCOMPARE(leasesAcquired,1);browser->localFiles()->reloadDirectory(root.filePath("Target/B"),false,true);QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Target/B")));}
            std::function<void(bool)> delayed;
            if(delayedCapture){tabs->m_snapshotWriter=[&delayed](const QString &,QObject *,FolderTabCache::ChunkSource,std::function<void(bool)> complete,FolderTabCache::WriteObserver){delayed=std::move(complete);};tabs->capture();QTRY_VERIFY(bool(delayed));tabs->m_snapshotWriter={};}
            QSignalSpy disclosures(browser,&FileBrowser::tabTreeDisclosureChanged);first=findFolder(root.filePath("Target/A"));QVERIFY(first.isValid());tree->setExpanded(first,false);
            second=findFolder(root.filePath("Target/B"));QVERIFY(second.isValid());const auto beforeDisclosure=disclosures.size();qInfo()<<"disclosure-before"<<"expanded"<<tree->isExpanded(second)<<"has-children"<<tree->model()->hasChildren(second)<<"restoring"<<browser->m_restoring<<"pending"<<browser->presentationPending()<<"model"<<tree->model()->metaObject()->className();tree->setExpanded(second,true);qInfo()<<"disclosure-after"<<"expanded"<<tree->isExpanded(second)<<"count"<<disclosures.size()-beforeDisclosure<<"requested"<<browser->state().expanded.contains(root.filePath("Target/B"));QVERIFY2(disclosures.size()>beforeDisclosure,"An actual tree expansion must reach the shared disclosure owner");QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Target/B")));QTRY_VERIFY(findFolder(root.filePath("Target/B")).isValid());QTRY_COMPARE(tree->model()->rowCount(findFolder(root.filePath("Target/B"))),1);QTRY_VERIFY(browser->state().expanded.contains(root.filePath("Target/B")));
            if(preloadLease){browser->localFiles()->releaseSnapshotDirectories(preloadLease);preloadLease=0;++leasesReleased;QCOMPARE(leasesAcquired,leasesReleased);}
            if(delayed){auto oldCompletion=std::move(delayed);oldCompletion(false);}
            QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(1).tabPresentation.isEmpty()&&tabs->stateAt(1).tabPresentation!=old,10000);tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);QTRY_VERIFY(FolderTabCache::idle());
        }
        QVERIFY(blockedOld->isLocked());blockedOld->unlock();QVERIFY(root.rename("Target","Offline"));
        {
            TemplateWindow window;window.restoreNavigation();window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(browser&&tabs);QCOMPARE(tabs->count(),2);
            auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);
            struct FirstPaint final:QObject{FileBrowser *browser=nullptr;QTreeView *tree=nullptr;QString target;bool seen=false,expanded=false;QStringList children;bool eventFilter(QObject *,QEvent *event)override{if(!seen&&event->type()==QEvent::Paint&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(target)){seen=true;for(int row=0;row<tree->model()->rowCount(tree->rootIndex());++row){const auto item=tree->model()->index(row,0,tree->rootIndex());if(LocalFiles::pathIdentity(item.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(QDir(target).filePath("B"))){expanded=tree->isExpanded(item);for(int i=0;i<tree->model()->rowCount(item);++i)children.append(tree->model()->index(i,0,item).data(Qt::DisplayRole).toString());break;}}}return false;}} paint;
            paint.browser=browser;paint.tree=tree;paint.target=root.filePath("Target");tree->viewport()->installEventFilter(&paint);tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);QTRY_VERIFY_WITH_TIMEOUT(paint.seen,5000);QVERIFY(paint.expanded);QVERIFY(paint.children.contains("new.txt"));QVERIFY(!paint.children.contains("old.txt"));tree->viewport()->removeEventFilter(&paint);
        }
        QVERIFY(root.rename("Offline","Target"));QTRY_VERIFY(FolderTabCache::idle());
    }
    void failedFirstScreenCaptureCannotReuseAnOlderExpandedTree(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkpath("Target/A"));QVERIFY(root.mkpath("Target/B"));QVERIFY(root.mkdir("Other"));
        for(const auto &name:{"Target/A/old.txt","Target/B/new.txt"}){QFile file(root.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));}
        {TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(root.filePath("Other")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);
            browser->setMode(FileBrowser::Mode::Tree);auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),2);
            const auto findFolder=[&](const QString &path){for(int row=0;row<tree->model()->rowCount(tree->rootIndex());++row){const auto candidate=tree->model()->index(row,0,tree->rootIndex());if(LocalFiles::pathIdentity(candidate.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(path))return candidate;}return QModelIndex();};
            auto first=findFolder(root.filePath("Target/A"));auto second=findFolder(root.filePath("Target/B"));QVERIFY(first.isValid()&&second.isValid());tree->setExpanded(first,true);
            QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Target/A")));QTRY_COMPARE(tree->model()->rowCount(first),1);QTRY_VERIFY(!browser->presentationPending());
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(FolderTabCache::idle());const auto old=tabs->stateAt(1).tabPresentation;QVERIFY(!old.isEmpty());
            tabs->activate(1);QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);
            QSignalSpy contentChanges(browser->localFiles(),&FileDirectoryModel::confirmedDirectoryContentChanged);QPointer<QTreeView> guardedTree=tree;
            first=findFolder(root.filePath("Target/A"));second=findFolder(root.filePath("Target/B"));QVERIFY(first.isValid()&&second.isValid());tree->setExpanded(first,false);tree->setExpanded(second,true);
            QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Target/B")));QTRY_VERIFY(guardedTree&&findFolder(root.filePath("Target/B")).isValid());QTRY_COMPARE(guardedTree->model()->rowCount(findFolder(root.filePath("Target/B"))),1);QTRY_VERIFY(browser->state().expanded.contains(root.filePath("Target/B")));QTRY_VERIFY(!browser->presentationPending());
            const auto expandedBefore=browser->state().expanded;bool oldExpanded=false;for(const auto &entry:expandedBefore)oldExpanded|=LocalFiles::pathIdentity(entry)==LocalFiles::pathIdentity(root.filePath("Target/A"));
            qInfo()<<"first-screen-capture-precheck"<<"old-expanded"<<oldExpanded<<"new-expanded"<<expandedBefore.contains(root.filePath("Target/B"))<<"old-loaded"<<browser->localFiles()->isDirectoryLoaded(root.filePath("Target/A"))<<"new-loaded"<<browser->localFiles()->isDirectoryLoaded(root.filePath("Target/B"))<<"token-present"<<!tabs->stateAt(1).tabCacheToken.isEmpty()<<"content-changes"<<contentChanges.size();
            QVERIFY2(!oldExpanded,"Collapsing A must remove it from the retained expanded state");
            QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(1).tabPresentation.isEmpty()&&tabs->stateAt(1).tabPresentation!=old,10000);
            const auto visibleState=browser->state();QVERIFY(!visibleState.scrollIdentity.isEmpty());QPointer<QWidget> viewport=tree->viewport();const int oldMin=viewport->minimumHeight(),oldMax=viewport->maximumHeight();const auto restoreViewport=qScopeGuard([viewport,oldMin,oldMax]{if(viewport){viewport->setMinimumHeight(oldMin);viewport->setMaximumHeight(oldMax);}});
            viewport->setFixedHeight(0);QCOMPARE(viewport->height(),0);QVERIFY(FileStartupSnapshot::capture(browser->localFiles(),tree,root.filePath("Target"),browser->state().tileZoom,true).isEmpty());
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);if(viewport){viewport->setMinimumHeight(oldMin);viewport->setMaximumHeight(oldMax);}QTRY_VERIFY(FolderTabCache::idle());const auto saved=tabs->stateAt(1);qInfo()<<"first-screen-capture-after"<<"token-present"<<!saved.tabCacheToken.isEmpty()<<"content-changes"<<contentChanges.size();QVERIFY(saved.expanded.contains(root.filePath("Target/B")));QCOMPARE(saved.scrollIdentity,visibleState.scrollIdentity);QCOMPARE(saved.scrollOffset,visibleState.scrollOffset);QVERIFY(!saved.tabCacheToken.isEmpty());
            const bool staleRetained=saved.tabPresentation==old;
            QLockFile blocked(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(saved.tabCacheToken+".bin.lock"));blocked.setStaleLockTime(0);QVERIFY(blocked.tryLock(0));
            QTRY_VERIFY_WITH_TIMEOUT(!browser->hasStartupPreview(),10000);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->setTabRetainedDirectories({});browser->localFiles()->releaseUnreferencedDirectories({root.filePath("Other")});
            QTRY_VERIFY(!browser->localFiles()->isDirectoryLoaded(root.filePath("Target")));QVERIFY(root.rename("Target","Offline"));
            struct FirstPaint final:QObject {FileBrowser *browser;QString target;bool seen=false,rootMatches=false,parentFound=false;QStringList children;
                bool eventFilter(QObject *object,QEvent *event)override{auto *tree=qobject_cast<QTreeView *>(browser->activeView());if(!seen&&tree&&object==tree->viewport()&&event->type()==QEvent::Paint&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(target)){seen=true;const auto root=tree->rootIndex();rootMatches=LocalFiles::pathIdentity(root.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(target);QModelIndex parent;for(int row=0;row<tree->model()->rowCount(root);++row){const auto candidate=tree->model()->index(row,0,root);if(LocalFiles::pathIdentity(candidate.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(QDir(target).filePath("B"))){parent=candidate;break;}}parentFound=parent.isValid();if(parentFound)for(int row=0;row<tree->model()->rowCount(parent);++row)children.append(tree->model()->index(row,0,parent).data(Qt::DisplayRole).toString());}return false;}} paint;
            paint.browser=browser;paint.target=root.filePath("Target");qApp->installEventFilter(&paint);const auto removePaint=qScopeGuard([&]{qApp->removeEventFilter(&paint);});tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);QTRY_VERIFY_WITH_TIMEOUT(paint.seen,5000);
            qInfo()<<"expired-first-screen"<<"retained-old"<<staleRetained<<"root-matches"<<paint.rootMatches<<"parent-found"<<paint.parentFound<<"first-painted-B-children"<<paint.children.size()<<"contains-current-child"<<paint.children.contains("new.txt")<<"contains-old-child"<<paint.children.contains("old.txt");blocked.unlock();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QVERIFY(root.rename("Offline","Target"));
            QVERIFY2(!staleRetained,"A failed new screen capture must not retain a preview for an older expanded tree");
            QVERIFY2(paint.children.contains("new.txt"),"The matching updated tree must be visible on the first target paint");
        }
        QTRY_VERIFY(FolderTabCache::idle());
    }
    void externalMetadataChangeRefreshesTheOfflineFirstScreen(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
        const auto path=root.filePath("Target/item.txt");{QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("a"),qint64(1));}
        {TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(root.filePath("Other")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);
            QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);QTRY_VERIFY(!browser->presentationPending());tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
            const auto old=tabs->stateAt(1).tabPresentation;QVERIFY(!old.isEmpty());tabs->activate(1);QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());
            {QFile file(path);QVERIFY(file.open(QIODevice::Append));QCOMPARE(file.write("bcde"),qint64(4));}browser->localFiles()->reloadDirectory(root.filePath("Target"),false,true,false);
            QTRY_COMPARE_WITH_TIMEOUT(browser->localFiles()->index(path).data(FileModel::BytesRole).toLongLong(),qint64(5),10000);
            QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(1).tabPresentation.isEmpty()&&tabs->stateAt(1).tabPresentation!=old,10000);
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(FolderTabCache::idle());const auto token=tabs->stateAt(1).tabCacheToken;QVERIFY(!token.isEmpty());
            QLockFile blocked(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin.lock"));blocked.setStaleLockTime(0);QVERIFY(blocked.tryLock(0));
            QTRY_VERIFY_WITH_TIMEOUT(!browser->hasStartupPreview(),10000);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->setTabRetainedDirectories({});browser->localFiles()->releaseUnreferencedDirectories({root.filePath("Other")});
            QTRY_VERIFY(!browser->localFiles()->isDirectoryLoaded(root.filePath("Target")));QVERIFY(root.rename("Target","Offline"));
            struct FirstPaint final:QObject {FileBrowser *browser;QString target;qint64 bytes=-1;bool seen=false;
                bool eventFilter(QObject *object,QEvent *event)override{auto *view=browser->activeView();if(!seen&&view&&object==view->viewport()&&event->type()==QEvent::Paint&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(target)){seen=true;bytes=view->model()->index(0,0,view->rootIndex()).data(FileModel::BytesRole).toLongLong();}return false;}} paint;
            paint.browser=browser;paint.target=root.filePath("Target");qApp->installEventFilter(&paint);const auto removePaint=qScopeGuard([&]{qApp->removeEventFilter(&paint);});tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);
            QTRY_VERIFY_WITH_TIMEOUT(paint.seen,5000);QCOMPARE(paint.bytes,qint64(5));QVERIFY(blocked.isLocked());blocked.unlock();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QVERIFY(root.rename("Offline","Target"));}
        QTRY_VERIFY(FolderTabCache::idle());
    }
    void failedMetadataCaptureMustNotRestoreOlderBytesAfterRestart(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;QVERIFY(preferences.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
        const auto target=root.filePath("Target"),item=root.filePath("Target/item.txt");{QFile file(item);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("a"),qint64(1));}
        QString token;QByteArray original;bool staleRetained=false;std::unique_ptr<QLockFile> blocked;
        {
            TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(target));QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
            auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(FolderTabCache::idle());
            token=tabs->stateAt(0).tabCacheToken;original=tabs->stateAt(0).tabPresentation;QVERIFY(!token.isEmpty());QVERIFY(!original.isEmpty());
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(!browser->m_retainedPresentation&&!browser->m_startupPreview);auto *view=browser->activeView();QVERIFY(view);
            QSignalSpy confirmed(browser->localFiles(),&FileDirectoryModel::confirmedDirectoryContentChanged);
            blocked=std::make_unique<QLockFile>(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin.lock"));blocked->setStaleLockTime(0);QVERIFY(blocked->tryLock(0));
            QPointer<QWidget> viewport=view->viewport();const int oldMin=viewport->minimumHeight(),oldMax=viewport->maximumHeight();const auto restoreViewport=qScopeGuard([viewport,oldMin,oldMax]{if(viewport){viewport->setMinimumHeight(oldMin);viewport->setMaximumHeight(oldMax);}});viewport->setFixedHeight(0);QCOMPARE(viewport->height(),0);
            {QFile file(item);QVERIFY(file.open(QIODevice::Append));QCOMPARE(file.write("bcde"),qint64(4));}browser->localFiles()->reloadDirectory(target,false,true,false);
            QTRY_COMPARE_WITH_TIMEOUT(browser->localFiles()->index(item).data(FileModel::BytesRole).toLongLong(),qint64(5),10000);
            QTRY_VERIFY_WITH_TIMEOUT(!confirmed.isEmpty(),10000);
            QVERIFY(FileStartupSnapshot::capture(browser->localFiles(),view,target,browser->state().tileZoom,true).isEmpty());
            tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);if(viewport){viewport->setMinimumHeight(oldMin);viewport->setMaximumHeight(oldMax);}
            staleRetained=tabs->stateAt(0).tabPresentation==original;QVERIFY(blocked->isLocked());
        }
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(root.rename("Target","Offline"));
        bool saw=false;QVariant paintedBytes;
        {
            TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->count()>=2);
            const int targetIndex=LocalFiles::pathIdentity(tabs->stateAt(0).directory)==LocalFiles::pathIdentity(target)?0:1;
            if(tabs->currentIndex()==targetIndex)tabs->activate(1-targetIndex);QTRY_VERIFY(tabs->currentIndex()!=targetIndex);
            auto *view=browser->activeView();QVERIFY(view);
            struct FirstPaint final:QObject {FileBrowser *browser;QAbstractItemView *view;QString target;bool *seen;QVariant *bytes;
                bool eventFilter(QObject *,QEvent *event)override{if(!*seen&&event->type()==QEvent::Paint&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(target)){*seen=true;const auto root=view->rootIndex();if(LocalFiles::pathIdentity(root.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(target))*bytes=view->model()->index(0,0,root).data(FileModel::BytesRole);}return false;}} paint;
            paint.browser=browser;paint.view=view;paint.target=target;paint.seen=&saw;paint.bytes=&paintedBytes;view->viewport()->installEventFilter(&paint);tabs->activate(targetIndex);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),targetIndex,10000);QTRY_VERIFY_WITH_TIMEOUT(saw,5000);view->viewport()->removeEventFilter(&paint);
        }
        QVERIFY(blocked->isLocked());blocked->unlock();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(root.rename("Offline","Target"));qInfo()<<"failed-metadata-restart"<<"old-preview-retained"<<staleRetained<<"first-paint-has-metadata"<<paintedBytes.isValid()<<"first-paint-old-value"<<(paintedBytes.isValid()&&paintedBytes.toLongLong()==1);
        QVERIFY2(!staleRetained,"A confirmed metadata change must invalidate an older preview when new capture fails");
        QVERIFY2(!paintedBytes.isValid()||paintedBytes.toLongLong()!=1,"A superseded value must not be presented as the current first-frame metadata");
    }
    void partialFirstScreenStillRestoresCompleteOfflineDirectory(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
        for(int i=0;i<300;++i){QFile file(root.filePath(QString("Target/item-%1.txt").arg(i,3,10,QLatin1Char('0'))));QVERIFY(file.open(QIODevice::WriteOnly));}
        {
            TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(root.filePath("Other")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
            QVERIFY(tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);
            QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),300);
            QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(!browser->presentationPending());
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(FolderTabCache::idle());
            const auto saved=FileStartupSnapshot::decodeTabSnapshot(tabs->stateAt(1).tabPresentation);QVERIFY(!saved.isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(!browser->hasStartupPreview(),10000);
            QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->localFiles()->watchedDirectory()),LocalFiles::pathIdentity(root.filePath("Other")),10000);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->setTabRetainedDirectories({});browser->localFiles()->releaseUnreferencedDirectories({root.filePath("Other")});
            QTRY_VERIFY(!browser->localFiles()->isDirectoryLoaded(root.filePath("Target")));QVERIFY(root.rename("Target","Offline"));
            tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);
            QTRY_COMPARE_WITH_TIMEOUT(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),300,10000);
            // Merely selecting an offline tab restores its authenticated
            // snapshot silently. A receipt belongs to an explicit refresh or
            // expansion request, not to tab activation itself.
            QTest::qWait(1100);QVERIFY(!window.findChild<QLabel *>("sharedToastText"));
            QVERIFY(root.rename("Offline","Target"));
        }
        QTRY_VERIFY(FolderTabCache::idle());
    }
    void partialPreviewDoesNotTreatExistingOffscreenRowsAsNew(){
        QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());
        for(int i=0;i<200;++i){QFile file(root.filePath(QString("item-%1.txt").arg(i,3,10,QLatin1Char('0'))));QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("a"),qint64(1));}
        FileBrowser browser;browser.resize(800,400);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY_WITH_TIMEOUT(browser.activeView(),10000);
        QPointer<QAbstractItemView> initialView=browser.activeView();
        QTRY_VERIFY_WITH_TIMEOUT(initialView&&browser.activeView()==initialView&&initialView->model()&&initialView->model()->rowCount(initialView->rootIndex())==200,10000);
        QVERIFY2(initialView&&browser.activeView()==initialView,"The initially active file view must remain alive");QTRY_VERIFY(browser.settleRestoration());
        QVERIFY2(initialView&&browser.activeView()==initialView,"The file view must remain alive after restoration");
        const auto screen=FileStartupSnapshot::capture(browser.localFiles(),browser.activeView(),files.path(),browser.state().tileZoom,true);
        QVERIFY(!screen.isEmpty());QVERIFY(!screen.value("completeDirectory").toBool());const auto preview=FileStartupSnapshot::decode(screen,files.path());QVERIFY(preview&&preview->partialStartupPreview);
        LocalFiles restored(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);restored.restoreRows(preview);QVERIFY(restored.isDirectoryLoaded(files.path()));
        QSignalSpy changed(&restored,&FileDirectoryModel::confirmedDirectoryContentChanged);auto receipt=FileDirectorySnapshot::read(files.path());QVERIFY(receipt.value("ok").toBool());
        restored.adoptSearchEntries(files.path(),receipt.value("entries").toList(),true);QCOMPARE(changed.size(),0);QCOMPARE(restored.rowCount(restored.index(files.path())),200);
        const auto changedPath=root.filePath("item-000.txt");{QFile file(changedPath);QVERIFY(file.open(QIODevice::Append));QCOMPARE(file.write("bcde"),qint64(4));}
        receipt=FileDirectorySnapshot::read(files.path());QVERIFY(receipt.value("ok").toBool());restored.adoptSearchEntries(files.path(),receipt.value("entries").toList(),true);
        QCOMPARE(changed.size(),1);QCOMPARE(restored.index(changedPath).data(FileModel::BytesRole).toLongLong(),qint64(5));
    }
    void interruptedFirstScreenCannotRestoreOldTab(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;QVERIFY(data.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
        for(int i=0;i<10;++i){QFile file(root.filePath(QString("Target/item-%1.txt").arg(i)));QVERIFY(file.open(QIODevice::WriteOnly));}
        {
            TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(root.filePath("Other")));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
            QVERIFY(tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);
            QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),10);QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(!browser->presentationPending());
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(FolderTabCache::idle());
            const auto token=tabs->stateAt(1).tabCacheToken;QVERIFY(!token.isEmpty());const auto cache=QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin");
            QLockFile blocked(cache+".lock");blocked.setStaleLockTime(0);QVERIFY(blocked.tryLock(0));
            QTRY_VERIFY_WITH_TIMEOUT(!browser->hasStartupPreview(),10000);
            QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->localFiles()->watchedDirectory()),LocalFiles::pathIdentity(root.filePath("Other")),10000);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->setTabRetainedDirectories({});browser->localFiles()->releaseUnreferencedDirectories({root.filePath("Other")});
            QTRY_VERIFY(!browser->localFiles()->isDirectoryLoaded(root.filePath("Target")));QVERIFY(root.rename("Target","Offline"));
            tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);
            QTRY_COMPARE_WITH_TIMEOUT(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),10,10000);
            tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,10000);blocked.unlock();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
            QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Other")));
            QVERIFY(root.rename("Offline","Target"));
        }
        QTRY_VERIFY(FolderTabCache::idle());
    }

    void mainTabSnapshotSurvivesRestartWhenDirectoryIsUnavailable(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QFile entry(root.filePath("Target/item.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));entry.close();QString token;
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
            QVERIFY(browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
            auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(files.path()));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());
            QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabCacheToken.isEmpty(),10000);tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(browser->settleRestoration());
            bool ready=false;window.prepareExit([&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,10000);QTRY_VERIFY(FolderTabCache::idle());token=tabs->stateAt(0).tabCacheToken;QVERIFY(!token.isEmpty());}
        QTRY_VERIFY(FolderTabCache::idle());QVERIFY(tabSnapshotExists(token));QVERIFY(root.rename("Target","Offline"));
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();auto *tabs=WindowFolderTabs::forBrowser(browser);
            QCOMPARE(tabs->count(),2);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),5000);QCOMPARE(tabs->currentIndex(),0);
            QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Target")));
            QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
            tabs->close(0);QTRY_VERIFY_WITH_TIMEOUT(!tabSnapshotExists(token),10000);}
    }
    void missingFirstScreenDoesNotBlockOrCrashWhileDiskSnapshotIsLocked(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;QVERIFY(preferences.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());QVERIFY(root.mkpath("Target/Parent"));QVERIFY(root.mkdir("Other"));{QFile file(root.filePath("Target/Parent/child.txt"));QVERIFY(file.open(QIODevice::WriteOnly));}
        QString token;
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode::Tree);auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);
            QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),1);const auto parent=tree->model()->index(0,0,tree->rootIndex());tree->setExpanded(parent,true);
            QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Target/Parent")));QTRY_COMPARE(tree->model()->rowCount(parent),1);
            auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);
            bool ready=false;window.prepareExit([&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);QTRY_VERIFY(FolderTabCache::idle());token=tabs->stateAt(0).tabCacheToken;QVERIFY(!token.isEmpty());}
        bool okay=false;auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);auto entries=manifest.value("tabs").toList();QCOMPARE(entries.size(),2);
        auto target=entries[0].toMap();target.remove("firstScreen");entries[0]=target;manifest.insert("tabs",entries);manifest.insert("current",1);QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",manifest));
        QLockFile blocked(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin.lock"));blocked.setStaleLockTime(0);QVERIFY(blocked.tryLock(0));QVERIFY(root.rename("Target","Offline"));
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);
            QCOMPARE(tabs->count(),2);QVERIFY(tabs->stateAt(0).tabPresentation.isEmpty());QCOMPARE(tabs->stateAt(0).tabCacheToken,token);
            int heartbeats=0;QTimer heartbeat;heartbeat.setInterval(1);connect(&heartbeat,&QTimer::timeout,this,[&]{++heartbeats;});heartbeat.start();
            tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,5000);QTRY_VERIFY_WITH_TIMEOUT(heartbeats>=3,5000);QVERIFY(blocked.isLocked());
            QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Target")));
            blocked.unlock();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(!browser->retainedSnapshotPending(),15000);}
        QVERIFY(root.rename("Offline","Target"));
    }
    void leavingFilesPageCompletesPendingSnapshotWithoutRetainingWidgets(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());for(int i=0;i<300;++i){QFile file(root.filePath(QString("entry-%1.txt").arg(i,3,10,QLatin1Char('0'))));QVERIFY(file.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QVERIFY(browser->navigate(files.path()));QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),300);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QPointer<FileBrowser> retired=browser;window.showPage(SideNavigation::LayoutPage);QVERIFY(retired.isNull());
        QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabCacheToken.isEmpty(),15000);const auto token=tabs->stateAt(0).tabCacheToken;QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(token,files.path(),&rows));const auto directory=rows->paths.constFind(LocalFiles::pathIdentity(files.path()));
        QVERIFY(directory!=rows->paths.cend());QCOMPARE(rows->rows.at(*directory).children.size(),300);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCOMPARE(window.findChildren<LocalFiles *>().size(),0);
    }
    void pendingCaptureWaitsForAFreeLeaseBeforeExit_data(){QTest::addColumn<bool>("cancel");QTest::newRow("exit")<<false;QTest::newRow("cancel-exit")<<true;}
    void closingPendingTabNeverResurrectsIt(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QVERIFY(QDir(files.path()).mkdir("Other"));TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(files.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());
        QTRY_VERIFY(FolderTabCache::idle());auto *model=browser->localFiles();QObject owners[4];QList<quint64> leases;
        for(auto &owner:owners){const auto lease=model->retainSnapshotDirectories(files.filePath("Other"),{},&owner);QVERIFY(lease);leases.append(lease);}
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);tabs->close(1);QCOMPARE(tabs->count(),1);
        for(const auto lease:leases)model->releaseSnapshotDirectories(lease);QTRY_VERIFY(FolderTabCache::idle());
        bool completed=false;window.prepareExit([&]{completed=true;});QTRY_VERIFY_WITH_TIMEOUT(completed,15000);QCOMPARE(tabs->count(),1);
        bool okay=false;const auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);QCOMPARE(manifest.value("tabs").toList().size(),1);
    }
    void pendingGrowthReportsFailureAndCanRecover(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QFile file(files.filePath("item.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QPointer<LocalFiles> model=browser->localFiles();QObject owners[4];QList<quint64> leases;
        QTRY_VERIFY(FolderTabCache::idle());for(auto &owner:owners){auto lease=model->retainSnapshotDirectories(files.path(),{},&owner);QVERIFY(lease);leases.append(lease);}
        window.showPage(SideNavigation::LayoutPage);QVERIFY(!window.findChild<FileBrowser *>());QVERIFY(model);
        QVariantList entries;for(int i=0;i<8193;++i){const auto name=QString("entry-%1").arg(i);entries.append(QVariantMap{{"name",name},{"path",files.filePath(name)},{"folder",false}});}
        model->adoptSearchEntries(files.path(),entries,true);const auto failure=QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25");
        QTRY_VERIFY_WITH_TIMEOUT([&]{for(auto *label:window.findChildren<QLabel *>("sharedToastText"))if(label->text()==failure)return true;return false;}(),10000);
        if(model)for(const auto lease:leases)model->releaseSnapshotDirectories(lease);window.showPage(SideNavigation::FilesPage);
        browser=window.findChild<FileBrowser *>();QVERIFY(browser);QTRY_VERIFY(browser->settleRestoration());
        bool completed=false;window.prepareExit([&]{completed=true;});QTRY_VERIFY_WITH_TIMEOUT(completed,15000);
        LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(tabs->stateAt(0).tabCacheToken,files.path(),&rows));
        QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(file.fileName())));
    }
    void pendingCaptureWaitsForAFreeLeaseBeforeExit(){
        QFETCH(bool,cancel);
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QFile file(QDir(files.path()).filePath("item.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QVERIFY(browser->navigate(files.path()));QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(files.path()));QTRY_VERIFY(!browser->presentationPending());
        const auto noCaptures=[tabs]{for(auto *child:tabs->children())if(dynamic_cast<LocalFileSnapshotCapture *>(child))return false;return true;};
        QTRY_VERIFY(FolderTabCache::idle());QTRY_VERIFY(noCaptures());
        QPointer<LocalFiles> model=browser->localFiles();QObject owners[4];QList<quint64> leases;
        for(auto &owner:owners){const auto lease=model->retainSnapshotDirectories(files.path(),{},&owner);QVERIFY(lease);leases.append(lease);}
        window.showPage(SideNavigation::LayoutPage);QVERIFY(!window.findChild<FileBrowser *>());bool completed=false;window.prepareExit([&]{completed=true;});
        QVERIFY(!completed);if(cancel)tabs->cancelExitPreparation();QVERIFY(model);for(const auto lease:leases)model->releaseSnapshotDirectories(lease);
        if(cancel){QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabCacheToken.isEmpty(),10000);QVERIFY(!completed);window.prepareExit([&]{completed=true;});}
        QTRY_VERIFY_WITH_TIMEOUT(completed,10000);QVERIFY(!window.findChild<QObject *>("sharedCommandToast"));
        const auto token=tabs->stateAt(0).tabCacheToken;QVERIFY(!token.isEmpty());LocalFileSnapshot::Rows rows;
        QVERIFY(readTabSnapshot(token,files.path(),&rows));QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(file.fileName())));
        bool okay=false;const auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);
        QCOMPARE(manifest.value("tabs").toList().first().toMap().value("cacheToken").toString(),token);
    }
    void snapshotWriteFailureRetainsAuthenticatedFallback_data(){
        QTest::addColumn<bool>("oldSnapshot");QTest::addColumn<bool>("changed");QTest::addColumn<bool>("contentChanged");QTest::newRow("first-write")<<false<<false<<false;QTest::newRow("existing-snapshot")<<true<<false<<false;QTest::newRow("changed-view")<<true<<true<<false;QTest::newRow("changed-content")<<true<<false<<true;
    }
    void snapshotWriteFailureRetainsAuthenticatedFallback(){
        QFETCH(bool,oldSnapshot);QFETCH(bool,changed);QFETCH(bool,contentChanged);QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QDir root(files.path());QVERIFY(root.mkdir("Other"));
        QFile entry(root.filePath("item.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));entry.close();for(int i=0;i<120;++i){QFile item(root.filePath(QString("row-%1.txt").arg(i)));QVERIFY(item.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),122);auto *tabs=WindowFolderTabs::forBrowser(browser);
        QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(FolderTabCache::idle());
        const auto token=tabs->stateAt(0).tabCacheToken;QVERIFY(!token.isEmpty());QTRY_VERIFY_WITH_TIMEOUT(tabSnapshotExists(token),10000);
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(FolderTabCache::idle());
        if(contentChanged){QFile added(root.filePath("new-entry.txt"));QVERIFY(added.open(QIODevice::WriteOnly));added.close();browser->localFiles()->reloadDirectory(files.path(),false,true,false);QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),123);}
        if(changed){auto *view=browser->activeView();QVERIFY(view);QTRY_VERIFY(view->verticalScrollBar()->maximum()>0);view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());QVERIFY(view->verticalScrollBar()->value()>0);}
        const auto path=QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin");QVERIFY(QFileInfo::exists(path));
        if(!oldSnapshot){tabs->m_states[0].tabCacheToken.clear();tabs->m_states[0].tabPresentation.clear();}
        QString attempted;tabs->m_snapshotWriter=[&attempted](const QString &candidate,QObject *owner,FolderTabCache::ChunkSource,std::function<void(bool)> complete,FolderTabCache::WriteObserver){
            attempted=candidate;QMetaObject::invokeMethod(owner,[complete=std::move(complete)]{complete(false);},Qt::QueuedConnection);
        };
        bool completed=false;window.prepareExit([&]{completed=true;});QTRY_VERIFY_WITH_TIMEOUT(!attempted.isEmpty(),10000);QVERIFY(attempted!=token);
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
        QTRY_VERIFY_WITH_TIMEOUT(completed,10000);
        if(oldSnapshot){QCOMPARE(tabs->stateAt(0).tabCacheToken,token);LocalFileSnapshot::Rows rows;QVERIFY(readTabSnapshot(token,files.path(),&rows));}
        else QVERIFY(tabs->stateAt(0).tabCacheToken.isEmpty());
        bool okay=false;const auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);const auto saved=manifest.value("tabs").toList().first().toMap();
        QCOMPARE(saved.value("directory").toString(),files.path());QCOMPARE(saved.value("cacheToken").toString(),oldSnapshot?token:QString());
        if(contentChanged){QVERIFY(saved.value("cacheStale").toBool());QVERIFY(saved.value("firstScreen").toString().isEmpty());}
        const auto failure=QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25");bool warned=false;for(auto *label:window.findChildren<QLabel *>("sharedToastText"))warned|=label->text()==failure;
        QVERIFY(warned);
    }
    void invalidatedFirstSnapshotDoesNotBlockExit(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("Target"));
        const auto target=files.filePath("Target");QFile item(QDir(target).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);
        QVERIFY(tabs->open(target));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());
        auto *model=browser->localFiles();const auto root=model->index(target);QVERIFY(root.isValid());QTRY_COMPARE(model->rowCount(root),1);
        QTRY_VERIFY(FolderTabCache::idle());QVERIFY(tabs->stateAt(1).tabCacheToken.isEmpty());
        bool exited=false;window.prepareExit([&]{exited=true;});
        const auto row=model->index(0,0,root);QVERIFY(row.isValid());emit model->dataChanged(row,row,{Qt::DisplayRole});
        QTRY_VERIFY_WITH_TIMEOUT(exited,10000);const auto saved=tabs->stateAt(1).tabCacheToken;QVERIFY(!saved.isEmpty());
        LocalFileSnapshot::Rows recovered;QVERIFY(readTabSnapshot(saved,target,&recovered));QVERIFY(recovered->paths.contains(LocalFiles::pathIdentity(QDir(target).filePath("item.txt"))));
        bool okay=false;const auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);
        QCOMPARE(manifest.value("tabs").toList().at(1).toMap().value("directory").toString(),target);
        QCOMPARE(manifest.value("tabs").toList().at(1).toMap().value("cacheToken").toString(),saved);
    }
    void repeatedSnapshotInvalidationStopsAfterOneRetry(){
        QTemporaryDir files;
        const auto path=files.filePath("item.txt");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        FileBrowser browser;browser.show();QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.settleRestoration());
        auto *source=browser.localFiles();QTRY_VERIFY(source->index(path).isValid());
        TemplateWindow window;window.showPage(SideNavigation::ConsolePage);
        auto *tabs=window.findChild<WindowFolderTabs *>();QVERIFY(tabs);
        FileBrowser::State state;state.directory=files.path();state.runtimeTabId=1;
        tabs->m_states={state};
        int attempts=0;
        tabs->m_snapshotWriter=[&](const QString &,QObject *owner,FolderTabCache::ChunkSource,std::function<void(bool)> complete,FolderTabCache::WriteObserver){
            ++attempts;
            const auto row=source->index(path);
            emit source->dataChanged(row,row,{Qt::DisplayRole});
            QMetaObject::invokeMethod(owner,[complete=std::move(complete)]{complete(false);},Qt::QueuedConnection);
        };
        const char *reason=nullptr;
        const bool started=tabs->startSnapshotCapture(state,source,&reason);
        QVERIFY2(started,reason);
        QTRY_VERIFY(tabs->m_snapshotCaptures.isEmpty()&&tabs->m_retryingTabCaptures.isEmpty());
        QCOMPARE(attempts,2);
    }
    void missingPreviouslyRecordedSnapshotDoesNotPreventExit(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("Directory"));
        const auto directory=files.filePath("Directory"),token=QString(16,'a');
        const QVariantMap tab{{"directory",directory},{"mode",0},{"cacheToken",token}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",QVariantMap{{"schema",1},{"current",0},{"tabs",QVariantList{tab}}}));
        QVERIFY(!QFileInfo::exists(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin")));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *model=browser->localFiles();QVERIFY(model);
        QTRY_VERIFY_WITH_TIMEOUT(model->isDirectoryLoaded(directory),10000);
        QObject first,second,third,fourth;
        const auto a=model->retainSnapshotDirectories(directory,{},&first),b=model->retainSnapshotDirectories(directory,{},&second),c=model->retainSnapshotDirectories(directory,{},&third),d=model->retainSnapshotDirectories(directory,{},&fourth);
        QVERIFY(a&&b&&c&&d);bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,10000);
        bool okay=false;const auto manifest=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);
        QCOMPARE(manifest.value("tabs").toList().first().toMap().value("directory").toString(),directory);
    }
    void corruptSnapshotOnExitReportsOneFailure(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("Directory"));
        const auto directory=files.filePath("Directory"),token=QString(16,'a');
        const QVariantMap tab{{"directory",directory},{"mode",0},{"cacheToken",token}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",QVariantMap{{"schema",1},{"current",0},{"tabs",QVariantList{tab}}}));
        QVERIFY(QDir().mkpath(RuntimePaths::folderTabCacheDirectory()));QFile invalid(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin"));
        QVERIFY(invalid.open(QIODevice::WriteOnly));QCOMPARE(invalid.write("invalid"),qint64(7));invalid.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *model=browser->localFiles();QVERIFY(model);
        QTRY_VERIFY_WITH_TIMEOUT(model->isDirectoryLoaded(directory),10000);QTRY_VERIFY(FolderTabCache::idle());
        QObject first,second,third,fourth;QVERIFY(model->retainSnapshotDirectories(directory,{},&first));QVERIFY(model->retainSnapshotDirectories(directory,{},&second));
        QVERIFY(model->retainSnapshotDirectories(directory,{},&third));QVERIFY(model->retainSnapshotDirectories(directory,{},&fourth));
        bool exited=false;window.prepareExit([&]{exited=true;});const auto failure=QString::fromUtf16(u"\u6807\u7b7e\u72b6\u6001\u4fdd\u5b58\u5931\u8d25");
        QTRY_VERIFY_WITH_TIMEOUT([&]{for(auto *label:window.findChildren<QLabel *>("sharedToastText"))if(label->text()==failure)return true;return false;}(),10000);
        QVERIFY(!exited);QVERIFY(!window.findChild<QLabel *>("sharedToastRepeat"));QVERIFY(QFileInfo::exists(invalid.fileName()));
    }
    void closingActiveTabRestoresUnavailableNetworkNeighbor(){
        QTRY_VERIFY(FolderTabCache::idle());
        QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        {QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
        QFile item(root.filePath("Target/item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser->navigate(root.filePath("Target")));
        // The Linux Computer root can itself contain exactly one row.  Wait
        // for Target to be the displayed, loaded root before treating that
        // count as evidence that the tab has actually visited its contents.
        QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(root.filePath("Target")),10000);
        QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(root.filePath("Target")),10000);
        QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
        auto *tabs=WindowFolderTabs::forBrowser(browser);
        QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->releaseUnreferencedDirectories({});QVERIFY(root.rename("Target","Offline"));
        tabs->close(1);QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Target")),5000);
        QCOMPARE(tabs->count(),1);QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(root.filePath("Target")),5000);QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);}
        QTRY_VERIFY(FolderTabCache::idle());QVERIFY(QDir(RuntimePaths::folderTabCacheDirectory()).entryList({"*.bin"},QDir::Files).isEmpty());
    }
    void unavailableTabWithoutSnapshotKeepsItsOwnView(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("Source"));
        QFile item(files.filePath("Source/visible.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        for(int mode=0;mode<3;++mode){
            const auto source=files.filePath("Source"),missing=files.filePath("Missing");
            const QVariantMap first{{"directory",source},{"mode",mode}},second{{"directory",missing},{"mode",mode},{"expanded",QStringList{missing+"/Child"}},{"selection",QStringList{missing+"/Child/file.txt"}},{"anchor",missing+"/Child/file.txt"},{"offset",7}};
            QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",QVariantMap{{"schema",1},{"current",0},{"tabs",QVariantList{first,second}}}));
            TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QTRY_COMPARE(tabs->count(),2);
            QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(source),10000);
            tabs->activate(1);tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
            QCOMPARE(tabs->currentIndex(),0);QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(source));
            QVERIFY(!window.findChild<QLabel *>("sharedToastText"));
            tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);
            QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(missing));
            QTRY_VERIFY(browser->activeView());QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(missing),10000);
            QCOMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),0);
            QVERIFY(tabs->stateAt(1).expanded.contains(missing+"/Child"));QCOMPARE(tabs->stateAt(1).scrollIdentity,missing+"/Child/file.txt");
            QVERIFY(!window.findChild<QLabel *>("sharedToastText"));
            browser->requestRefresh();QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QLabel *>("sharedToastText"),10000);
            QVERIFY(browser->state().expanded.contains(missing+"/Child"));
            QVERIFY(QDir(files.path()).mkpath("Missing/Child"));QFile recovered(missing+"/Child/file.txt");QVERIFY(recovered.open(QIODevice::WriteOnly));recovered.close();
            browser->requestRefresh();QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(missing),10000);
            if(mode==int(FileBrowser::Mode::Tree))QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(missing+"/Child"),10000);
            QCOMPARE(browser->state().scrollIdentity,missing+"/Child/file.txt");
            tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,10000);
            QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(source));
            QVERIFY(QDir(missing).removeRecursively());
        }
    }
    void fullSessionPreservesRecoveryAndShowsCapacityToast(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVariantList full;
        for(int i=0;i<256;++i)full.append(QVariantMap{{"directory",files.path()},{"mode",0}});
        const QVariantMap initial{{"schema",1},{"current",0},{"tabs",full}};
        const QVariantMap recovered{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory",files.path()},{"mode",0}}}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",initial));QString id;QVERIFY(RuntimePaths::writeTabRecovery(preferences.path(),recovered,&id));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QCOMPARE(tabs->count(),256);
        const auto capacity=QString::fromUtf16(u"\u6062\u590d\u6807\u7b7e\u8d85\u51fa\u5bb9\u91cf");
        QTRY_VERIFY_WITH_TIMEOUT([&]{for(auto *label:window.findChildren<QLabel *>("sharedToastText"))if(label->text().contains(capacity))return true;return false;}(),10000);
        bool okay=false;QCOMPARE(RuntimePaths::tabRecoveryRecord(id,&okay),recovered);QVERIFY(okay);QCOMPARE(tabs->count(),256);
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,20000);
        QCOMPARE(RuntimePaths::tabRecoveryRecord(id,&okay),recovered);QVERIFY(okay);
    }
    void recoveredTabsImportOnceAfterRestart(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("Recovered"));
        const QVariantMap mainTab{{"directory",files.path()},{"mode",0}};
        const QVariantMap recoveredTab{{"directory",files.filePath("Recovered")},{"mode",0}};
        const QVariantMap initial{{"schema",1},{"current",0},{"tabs",QVariantList{mainTab}}};
        const QVariantMap recovered{{"schema",1},{"current",0},{"tabs",QVariantList{recoveredTab}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",initial));QString id;QVERIFY(RuntimePaths::writeTabRecovery(preferences.path(),recovered,&id));
        const auto path=QDir(RuntimePaths::folderTabCacheDirectory()).filePath(QStringLiteral("recovery-")+id+QStringLiteral(".bin"));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto record=file.readAll();file.close();
        {
            TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QTRY_COMPARE_WITH_TIMEOUT(tabs->count(),2,10000);
            QCOMPARE(tabs->currentIndex(),0);QCOMPARE(QDir::cleanPath(tabs->stateAt(1).directory),QDir::cleanPath(files.filePath("Recovered")));
            QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(path),10000);bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,10000);
        }
        QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(record),qint64(record.size()));file.close();
        {
            TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(path),10000);
            QCOMPARE(tabs->count(),2);QCOMPARE(tabs->currentIndex(),0);bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,10000);
        }
    }
    void conflictingExitBacksUpAndRestoresTabs(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("Local"));QVERIFY(QDir(files.path()).mkdir("External"));
        QFile child(files.filePath("Local/child.txt"));QVERIFY(child.open(QIODevice::WriteOnly));child.close();
        {
            TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
            QVERIFY(tabs->open(files.filePath("Local")));QTRY_COMPARE(tabs->currentIndex(),1);browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());auto *store=dynamic_cast<TabManifestStore *>(window.findChild<QObject *>("tabManifestStore"));QVERIFY(store);
            QTRY_VERIFY_WITH_TIMEOUT(store->idle(),10000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);bool okay=false;
            auto external=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);auto entries=external.value("tabs").toList();
            entries.append(QVariantMap{{"directory",files.filePath("External")},{"mode",0}});external.insert("tabs",entries);QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",external));
            bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,20000);
            QCOMPARE(RuntimePaths::userData("fileBrowser/tabs",&okay).toMap(),external);QVERIFY(okay);
            const auto ids=RuntimePaths::tabRecoveryRecords(&okay);QVERIFY(okay);QCOMPARE(ids.size(),1);
            const auto saved=RuntimePaths::tabRecoveryRecord(ids.first(),&okay);QVERIFY(okay);QVERIFY(saved.value("tabs").toList().size()>=2);
            bool checked=false;for(const auto &value:saved.value("tabs").toList()){const auto tab=value.toMap();if(LocalFiles::pathIdentity(tab.value("directory").toString())!=LocalFiles::pathIdentity(files.filePath("Local")))continue;
                const auto token=tab.value("cacheToken").toString();const auto screen=FileStartupSnapshot::decodeTabSnapshot(QByteArray::fromBase64(tab.value("firstScreen").toByteArray()));QVERIFY(!token.isEmpty());QVERIFY(!screen.isEmpty());
                const auto key=screen.value("tabViewKey").toByteArray();QVERIFY(FileStartupSnapshot::decodeBound(screen,files.filePath("Local"),token,key,{},tab.value("anchor").toString()));checked=true;}
            QVERIFY(checked);
        }
        {
            TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QTRY_COMPARE_WITH_TIMEOUT(tabs->count(),3,20000);bool okay=false;
            QSet<QString> identities;for(int index=0;index<tabs->count();++index)identities.insert(LocalFiles::pathIdentity(tabs->stateAt(index).directory));
            QCOMPARE(identities.size(),tabs->count());QVERIFY(identities.contains(LocalFiles::pathIdentity(files.filePath("Local"))));QVERIFY(identities.contains(LocalFiles::pathIdentity(files.filePath("External"))));
            QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::tabRecoveryRecords(&okay).isEmpty()&&okay,20000);bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,20000);
        }
    }
};
#include "helpers/widget_test_entry.h"
inline void FolderTabRecoveryTests::coldTreeDoesNotPaintPartialReceipts(){
    verifyColdTreePaint([](LocalFiles *model,auto defer){model->m_directoryAdmission.deferReceipt=std::move(defer);});
    if(!QTest::currentTestFailed())
        verifyRefreshWithDeletedSavedBranches([](LocalFiles *model,auto defer){model->m_directoryAdmission.deferReceipt=std::move(defer);});
}
FRAME_WIDGET_TEST_MAIN(FolderTabRecoveryTests)
#include "folder_tab_recovery_test.moc"
