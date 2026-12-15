#pragma once
#include "ui/windows/child_window_host.h"

inline void verifyIndependentRenameKeepsTree(const std::function<bool(WindowFolderTabs *,LocalFileSnapshot::Rows)> &retain){
    QTemporaryDir files;
    QDir root(files.path());
    QVERIFY(root.mkpath("Branch"));
    const auto branch=files.filePath("Branch"),before=files.filePath("Branch/old.txt"),after=files.filePath("Branch/new.txt");
    QFile item(before);QVERIFY(item.open(QIODevice::WriteOnly));item.close();
    TemplateWindow window;window.restoreNavigation();window.resize(900,600);window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));
    QTRY_VERIFY(browser->settleRestoration());
    auto *local=browser->localFiles();local->setWatchingEnabled(false);
    auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={branch};
    browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
    auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
    auto rows=LocalFileSnapshot::capture(local,files.path(),{branch});QVERIFY(rows);
    QVERIFY(retain(tabs,rows));
    auto prepared=tabs->stateAt(tabs->currentIndex());QVERIFY(prepared.tabProjection);
    prepared.retainedRowsPrepared=true;
    prepared.mode=FileBrowser::Mode::Tree;prepared.expanded={branch};
    browser->restoreState(prepared);QTRY_VERIFY(browser->settleRestoration());
    QCOMPARE(browser->activeTabProjection(),prepared.tabProjection.data());
    auto *tree=qobject_cast<FileTree *>(browser->activeView());QVERIFY(tree);
    FileBrowser *child=nullptr;
    auto *host=ChildWindowHost::forOwner(&window)->open("rename-probe","Rename",[&]{child=new FileBrowser;return child;});
    QVERIFY(host&&child&&child->navigate(branch));QTRY_VERIFY(child->settleRestoration());
    child->localFiles()->setWatchingEnabled(false);
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
    QPersistentModelIndex folder=projectionProbeIndex(tree,branch);
    QPersistentModelIndex row=projectionProbeIndex(tree,before);
    QVERIFY(folder.isValid()&&row.isValid()&&tree->isExpanded(folder));
    browser->selectIds({before});
    QSignalSpy resets(tree->model(),&QAbstractItemModel::modelReset);
    QSignalSpy reload(local,&LocalFiles::directoryReloaded);
    QSignalSpy renamed(local,&LocalFiles::fileRenamed);
    QVERIFY(child->localFiles()->renamePath(before,"old.txt","new.txt"));
    QTRY_COMPARE(renamed.size(),1);
    QCOMPARE(resets.size(),0);
    QVERIFY(row.isValid());
    QCOMPARE(LocalFiles::pathIdentity(row.data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(after));
    QTRY_VERIFY(!reload.isEmpty());
    bool synchronized=false;
    QVERIFY(local->whenSynchronized(browser,[&]{synchronized=true;}));QTRY_VERIFY(synchronized);
    QCOMPARE(browser->activeView(),tree);
    QCOMPARE(resets.size(),0);
    QVERIFY(tree->isExpanded(folder));
    QCOMPARE(browser->selectedIds(),QStringList{after});
}
inline void verifyRenameReceiptWithoutNativeRow(){
    QTemporaryDir directory;QVERIFY(directory.isValid());const auto before=directory.filePath("before.txt"),after=directory.filePath("after.txt");
    LocalFiles model;model.setWatchingEnabled(false);QVERIFY(!model.index(before).isValid());QSignalSpy receipt(&model,&LocalFiles::fileRenamed);
    emit FileOperations::instance()->renamed(before,after);QCOMPARE(receipt.size(),1);const auto arguments=receipt.takeFirst();
    QCOMPARE(LocalFiles::pathIdentity(arguments[0].toString()),LocalFiles::pathIdentity(directory.path()));QCOMPARE(arguments[1].toString(),QStringLiteral("before.txt"));QCOMPARE(arguments[2].toString(),QStringLiteral("after.txt"));
}
inline void verifyInactiveTabParentRename(bool closeDuringReset=false){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkpath("Parent/Child"));QVERIFY(root.mkdir("Other"));
    QFile entry(root.filePath("Parent/Child/item.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));entry.close();
    TemplateWindow window;window.restoreNavigation();window.resize(900,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Parent/Child")));QTRY_VERIFY(browser->settleRestoration());
    auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);const int target=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),target+1);
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);tabs->activate(target);QTRY_COMPARE(tabs->currentIndex(),target);QTRY_VERIFY(browser->settleRestoration());
    tabs->activate(target+1);QTRY_COMPARE(tabs->currentIndex(),target+1);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
    if(closeDuringReset){auto projection=tabs->stateAt(target).tabProjection;QVERIFY(projection);QObject::connect(projection,&QAbstractItemModel::modelAboutToBeReset,tabs,[tabs,target]{tabs->close(target);},Qt::SingleShotConnection);}
    const auto before=root.filePath("Parent"),after=root.filePath("Renamed");QVERIFY(root.rename("Parent","Renamed"));emit FileOperations::instance()->renamed(before,after);
    if(closeDuringReset){QCOMPARE(tabs->count(),1);return;}
    const auto expected=root.filePath("Renamed/Child/item.txt");QCOMPARE(LocalFiles::pathIdentity(tabs->stateAt(target).directory),LocalFiles::pathIdentity(root.filePath("Renamed/Child")));
    tabs->activate(target);QTRY_COMPARE(tabs->currentIndex(),target);auto *view=browser->activeView();QVERIFY(view&&view->model());
    QTRY_VERIFY_WITH_TIMEOUT(!view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,expected,1,Qt::MatchExactly|Qt::MatchRecursive).isEmpty(),10000);
}
