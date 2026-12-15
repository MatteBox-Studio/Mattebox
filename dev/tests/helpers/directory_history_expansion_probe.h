#pragma once
#include <QAbstractButton>
#include "runtime/file_creation.h"
#include "ui/controls/path_bar.h"

inline void verifyAddressEntryAndCreation(){
    QTemporaryDir files;QVERIFY(files.isValid());
    const auto parent=files.path(),child=files.filePath("Child");
    QVERIFY(QDir().mkdir(child));
    FileBrowser browser;browser.resize(1000,650);browser.show();
    QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto *local=browser.localFiles();local->setWatchingEnabled(false);
    QVERIFY(browser.navigate(parent));QTRY_VERIFY(browser.settleRestoration());
    QVERIFY(browser.navigate(child));QTRY_VERIFY(browser.settleRestoration());
    const auto createdOutside=files.filePath("outside.txt");
    QFile outside(createdOutside);QVERIFY(outside.open(QIODevice::WriteOnly));outside.close();
    auto *segment=browser.findChild<QAbstractButton *>("pathSegment-"+parent);QVERIFY(segment);
    QTest::mouseClick(segment,Qt::LeftButton);
    QTRY_COMPARE(browser.directory(),parent);
    QTRY_VERIFY(projectionProbeIndex(browser.activeView(),createdOutside).isValid());
    for(const auto &type:FileCreation::defaults()){
        const auto name=QStringLiteral("new-entry")+type.suffix;
        QVERIFY(local->createEntry(type,parent,name));
        QTRY_COMPARE(browser.selectedIds(),QStringList{files.filePath(name)});
    }
    QSignalSpy reloaded(local,&LocalFiles::directoryReloaded);
    auto *computer=browser.findChild<QAbstractButton *>("pathSegment-");QVERIFY(computer);
    auto *bar=browser.findChild<PathBar *>();QVERIFY(bar);
    QSignalSpy system(bar,&PathBar::openInSystemFileManagerRequested);
    // Verify the menu's identity without invoking a real external window.
    QObject::disconnect(bar,&PathBar::openInSystemFileManagerRequested,&browser,nullptr);
    QContextMenuEvent context(QContextMenuEvent::Mouse,computer->rect().center(),computer->mapToGlobal(computer->rect().center()));
    QCoreApplication::sendEvent(computer,&context);
    auto *popup=browser.findChild<QMenu *>("breadcrumbContextMenu");QVERIFY(popup);
    auto *command=popup->findChild<QAction *>("breadcrumbOpenInSystemFileManager");QVERIFY(command);
    command->trigger();QCOMPARE(system.size(),1);QVERIFY(system.first().first().toString().isEmpty());
    popup->close();QTest::mouseClick(computer,Qt::LeftButton);
    QTRY_VERIFY(browser.directory().isEmpty());
    const auto computerReloaded=[&]{for(const auto &entry:reloaded)if(entry.at(0).toString().isEmpty()&&entry.at(1).toBool())return true;return false;};
    QTRY_VERIFY(computerReloaded());
}

inline void verifyRetiredSnapshotIndexes(){
    LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
    const auto rows=LocalFileSnapshot::fromMetadata(&source,QDir::rootPath(),{
        QVariantMap{{"name","old"},{"folder",true}}});
    QVERIFY(rows);
    LocalFileSnapshot snapshot(rows,&source,nullptr);
    const auto stale=snapshot.index(0,0);QVERIFY(stale.isValid());
    snapshot.replaceRows(std::make_shared<LocalFileRows>());
    QVERIFY(!snapshot.parent(stale).isValid());QVERIFY(!snapshot.data(stale,Qt::DisplayRole).isValid());
    QVERIFY(!snapshot.index(0,0,stale).isValid());
    QCOMPARE(snapshot.rowCount(stale),0);QVERIFY(!snapshot.hasChildren(stale));
    snapshot.replaceRows(rows);
    QVERIFY(!snapshot.index(0,0,stale).isValid());
    QVERIFY(!snapshot.data(stale,Qt::DisplayRole).isValid());
    QCOMPARE(snapshot.index(0,0).data().toString(),QStringLiteral("old"));
}
inline void verifyDirectoryScopedExpansionHistory(){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkpath("A/Expanded/Child"));QVERIFY(root.mkpath("B/Nested"));
    {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());
        browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());auto state=browser->state();state.expanded={root.filePath("A/Expanded")};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
        QVERIFY(browser->navigate(root.filePath("B")));QTRY_VERIFY(browser->settleRestoration());QVERIFY(browser->state().expanded.isEmpty());
        browser->back();QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());QVERIFY(browser->state().expanded.contains(root.filePath("A/Expanded")));
        browser->forward();QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("B")));QTRY_VERIFY(browser->settleRestoration());QVERIFY(browser->state().expanded.isEmpty());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("A")));QTRY_COMPARE(tabs->count(),2);tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);}
    QTRY_VERIFY(FolderTabCache::idle());{TemplateWindow restored;restored.restoreNavigation();restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));auto *browser=restored.findChild<FileBrowser *>();QVERIFY(browser);QTRY_VERIFY(browser->settleRestoration());QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("B")));QVERIFY(browser->state().expanded.isEmpty());browser->back();QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());QVERIFY(browser->state().expanded.contains(root.filePath("A/Expanded")));}
}
inline void verifyLegacyExpandedScope(){
    FileBrowser::State state;state.directory=QStringLiteral("C:/Root");state.expanded={QStringLiteral("C:/Root/Child"),QStringLiteral("C:/Other/Child"),QStringLiteral("C:/Rooted/Child"),QStringLiteral("//server/share/Child")};state.history={{QStringLiteral("C:/Other")},{QStringLiteral("//server/share")}};for(auto &entry:state.history)entry.expandedKnown=false;state.normalizeExpanded();
#ifdef Q_OS_WIN
    QVERIFY(state.expanded.contains(QStringLiteral("C:/Root/Child")));QCOMPARE(state.expanded.size(),1);QVERIFY(state.history[0].expanded.contains(QStringLiteral("C:/Other/Child")));QVERIFY(state.history[1].expanded.contains(QStringLiteral("//server/share/Child")));
#endif
    FileBrowser::State computer;computer.directory.clear();computer.expanded={QStringLiteral("C:/One"),QStringLiteral("//server/share")};computer.normalizeExpanded();QCOMPARE(computer.expanded.size(),2);
    FileBrowser::State collapsed;collapsed.directory=QStringLiteral("C:/Root");collapsed.expanded={QStringLiteral("C:/Other/Child")};collapsed.history={{QStringLiteral("C:/Other")}};collapsed.normalizeExpanded();QVERIFY(collapsed.history.first().expanded.isEmpty());
    FileBrowser::State folded;folded.directory=QStringLiteral("C:/Root");folded.expanded={QStringLiteral("C:/Root/Parent"),QStringLiteral("C:/Root/Parent/Child")};folded.otherExpanded=folded.expanded;folded.history={{QStringLiteral("C:/Root")}};folded.history.first().expanded=folded.expanded;folded.forgetExpandedUnder(QStringLiteral("C:/Root/Parent"));QVERIFY(folded.expanded.isEmpty());QVERIFY(folded.otherExpanded.isEmpty());QVERIFY(folded.history.first().expanded.isEmpty());
}
inline void verifyComputerRootHistoryRestoresExpansion(){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previous,false),15000);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkpath("A/Expanded/Child"));QVERIFY(root.mkpath("B/Expanded/Child"));
    {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());auto state=browser->state();state.expanded={root.filePath("A/Expanded")};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
        QVERIFY(browser->navigate(root.filePath("B")));QTRY_VERIFY(browser->settleRestoration());state=browser->state();state.expanded.insert(root.filePath("B/Expanded"));browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());QVERIFY(browser->navigate(QString()));QTRY_VERIFY(browser->settleRestoration());bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);}
    QTRY_VERIFY(FolderTabCache::idle());{TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QTRY_VERIFY(browser->settleRestoration());QVERIFY(browser->directory().isEmpty());browser->back();QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("B")));QTRY_VERIFY(browser->settleRestoration());QVERIFY(browser->state().expanded.contains(root.filePath("B/Expanded")));browser->back();QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());QVERIFY(browser->state().expanded.contains(root.filePath("A/Expanded")));}
}
