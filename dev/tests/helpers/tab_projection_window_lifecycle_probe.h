#pragma once
#include <QAbstractProxyModel>
#include <QPointer>
#include "ui/pages/files_page.h"
#include "ui/windows/child_window_host.h"
#include "windowing/frameless_window.h"

inline QAbstractItemModel *windowProbeProjectionSource(QAbstractItemModel *model){
    while(auto *proxy=qobject_cast<QAbstractProxyModel *>(model))model=proxy->sourceModel();
    return model;
}

inline void verifyDetachedAndMergedTabOutlivesSourceWindow(){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));const auto a=root.filePath("A"),b=root.filePath("B");
    QFile first(QDir(a).filePath("first.txt"));QVERIFY(first.open(QIODevice::WriteOnly));first.write("first");first.close();
    QFile second(QDir(a).filePath("second.txt"));QVERIFY(second.open(QIODevice::WriteOnly));second.write("second");second.close();
    QFile other(QDir(b).filePath("other.txt"));QVERIFY(other.open(QIODevice::WriteOnly));other.close();
    TemplateWindow main;main.restoreNavigation();main.resize(950,650);main.show();QVERIFY(QTest::qWaitForWindowExposed(&main));
    auto *mainBrowser=main.findChild<FileBrowser *>();QVERIFY(mainBrowser);auto *mainTabs=WindowFolderTabs::forBrowser(mainBrowser);QVERIFY(mainTabs);const int mainCount=mainTabs->count();
    FileBrowser::State initial;initial.directory=a;FilesPage::openDirectory(&main,initial,{},true);auto *host=ChildWindowHost::forOwner(&main);QVERIFY(host);
    QPointer<FramelessWindow> source;QTRY_VERIFY_WITH_TIMEOUT([&]{for(auto *widget:QApplication::topLevelWidgets())if(widget->property("independentWindowHost").value<QObject *>()==host){auto *candidate=qobject_cast<FramelessWindow *>(widget);auto *browser=candidate?candidate->findChild<FileBrowser *>():nullptr;if(browser&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(a)){source=candidate;return true;}}return false;}(),10000);
    auto *sourceBrowser=source->findChild<FileBrowser *>();QVERIFY(sourceBrowser);QTRY_VERIFY_WITH_TIMEOUT(sourceBrowser->settleRestoration(),10000);auto *sourceTabs=WindowFolderTabs::forBrowser(sourceBrowser);QVERIFY(sourceTabs);
    QVERIFY(sourceTabs->open(b));QTRY_COMPARE_WITH_TIMEOUT(sourceTabs->currentIndex(),1,5000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);sourceTabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(sourceTabs->currentIndex(),0,5000);QTRY_VERIFY_WITH_TIMEOUT(sourceBrowser->settleRestoration(),10000);
    QPointer<LocalFileSnapshot> sourceProjection=dynamic_cast<LocalFileSnapshot *>(windowProbeProjectionSource(sourceBrowser->activeView()->model()));QVERIFY2(sourceProjection,"Source tab must own its data projection before detaching");
    sourceTabs->detach(0);QPointer<FramelessWindow> receiver;QTRY_VERIFY_WITH_TIMEOUT([&]{for(auto *widget:QApplication::topLevelWidgets())if(widget->property("independentWindowHost").value<QObject *>()==host&&widget!=source.data()){auto *candidate=qobject_cast<FramelessWindow *>(widget);auto *browser=candidate?candidate->findChild<FileBrowser *>():nullptr;if(browser&&LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(a)){receiver=candidate;return true;}}return false;}(),15000);
    QTRY_COMPARE_WITH_TIMEOUT(sourceTabs->count(),1,10000);auto *receiverBrowser=receiver->findChild<FileBrowser *>();QVERIFY(receiverBrowser);QTRY_VERIFY_WITH_TIMEOUT(receiverBrowser->settleRestoration(),10000);
    QPointer<LocalFileSnapshot> receiverProjection=dynamic_cast<LocalFileSnapshot *>(windowProbeProjectionSource(receiverBrowser->activeView()->model()));QVERIFY2(receiverProjection,"Detached window must own a usable projection");
    source->close();QTRY_VERIFY_WITH_TIMEOUT(source.isNull(),10000);QVERIFY(receiver);QVERIFY(receiverProjection);QCOMPARE(windowProbeProjectionSource(receiverBrowser->activeView()->model()),static_cast<QAbstractItemModel *>(receiverProjection.data()));
    const auto firstIndex=receiverProjection->indexForPath(first.fileName());QVERIFY(firstIndex.isValid());QVERIFY(receiverProjection->setData(firstIndex,"first-renamed.txt",Qt::EditRole));const auto firstRenamed=QDir(a).filePath("first-renamed.txt");QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(firstRenamed),15000);
    QTRY_VERIFY_WITH_TIMEOUT(receiverProjection&&receiverProjection->indexForPath(firstRenamed).isValid(),15000);
    auto *receiverTabs=WindowFolderTabs::forBrowser(receiverBrowser);QVERIFY(receiverTabs);QVERIFY(receiverTabs->mergeToMain());QTRY_VERIFY_WITH_TIMEOUT(receiver.isNull(),15000);QTRY_COMPARE_WITH_TIMEOUT(mainTabs->count(),mainCount+1,10000);
    QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(mainBrowser->directory()),LocalFiles::pathIdentity(a),10000);QTRY_VERIFY_WITH_TIMEOUT(mainBrowser->settleRestoration(),10000);
    QPointer<LocalFileSnapshot> merged=dynamic_cast<LocalFileSnapshot *>(windowProbeProjectionSource(mainBrowser->activeView()->model()));QVERIFY2(merged,"Merged tab must retain an independent usable projection after its source is destroyed");
    const auto secondIndex=merged->indexForPath(second.fileName());QVERIFY(secondIndex.isValid());QVERIFY(merged->setData(secondIndex,"second-renamed.txt",Qt::EditRole));const auto secondRenamed=QDir(a).filePath("second-renamed.txt");QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(secondRenamed),15000);
    QTRY_VERIFY_WITH_TIMEOUT(merged&&merged->indexForPath(secondRenamed).isValid(),15000);QVERIFY(!merged->indexForPath(second.fileName()).isValid());
    QVERIFY(main.isVisible());QCOMPARE(windowProbeProjectionSource(mainBrowser->activeView()->model()),static_cast<QAbstractItemModel *>(merged.data()));
}
