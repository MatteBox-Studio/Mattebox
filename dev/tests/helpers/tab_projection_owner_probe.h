#pragma once
#include <QAbstractProxyModel>
#include <QPointer>
#include <QScrollBar>
#include <QTreeView>

// Return the actual source, not a transient sorting/filtering proxy.
inline QAbstractItemModel *tabProjectionSource(QAbstractItemModel *model){
    while(auto *proxy=qobject_cast<QAbstractProxyModel *>(model))model=proxy->sourceModel();
    return model;
}

inline void verifyTabProjectionOwnershipAndReconciliation(PaintProfiler *profiler){
    QTRY_VERIFY(FolderTabCache::idle());
    QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
    QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkpath("A/Parent"));QVERIFY(root.mkdir("B"));
    const auto a=root.filePath("A"),parent=root.filePath("A/Parent"),b=root.filePath("B");
    QFile existing(QDir(parent).filePath("old-item.txt"));QVERIFY(existing.open(QIODevice::WriteOnly));existing.write("old");existing.close();
    for(int i=0;i<96;++i){QFile entry(QDir(a).filePath(QString("row-%1.txt").arg(i,3,10,QLatin1Char('0'))));QVERIFY(entry.open(QIODevice::WriteOnly));}
    QFile other(QDir(b).filePath("other.txt"));QVERIFY(other.open(QIODevice::WriteOnly));other.close();
    TemplateWindow window;window.restoreNavigation();window.resize(950,620);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(a));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
    browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
    auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);QModelIndex parentIndex;
    QTRY_VERIFY_WITH_TIMEOUT([&]{const auto rows=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,parent,1,Qt::MatchExactly);if(rows.isEmpty())return false;parentIndex=rows.first();return true;}(),10000);
    tree->setExpanded(parentIndex,true);QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(parent),10000);
    browser->selectIds({existing.fileName()},true);QTRY_COMPARE(browser->selectedIds(),QStringList{existing.fileName()});
    const auto anchorBefore=browser->state().scrollIdentity;const auto offsetBefore=browser->state().scrollOffset;
    auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);const int aIndex=tabs->currentIndex();
    QVERIFY(tabs->open(b));QTRY_COMPARE(tabs->currentIndex(),aIndex+1);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
    auto clickTab=[&](int index){auto *bar=tabs->bar();QVERIFY(bar);const auto point=bar->tabRect(index).center();QVERIFY(bar->rect().contains(point));QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,point);};
    clickTab(aIndex);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),aIndex,5000);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
    auto *firstSource=tabProjectionSource(browser->activeView()->model());
    auto *stable=dynamic_cast<LocalFileSnapshot *>(firstSource);
    QVERIFY2(stable,"The active tab must publish its own retained projection, not the shared directory model");
    QPointer<LocalFileSnapshot> owner=stable;
    clickTab(aIndex+1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),aIndex+1,5000);QVERIFY(owner);
    clickTab(aIndex);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),aIndex,5000);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
    QCOMPARE(tabProjectionSource(browser->activeView()->model()),static_cast<QAbstractItemModel *>(owner.data()));
    QCOMPARE(browser->selectedIds(),QStringList{existing.fileName()});QCOMPARE(browser->state().scrollIdentity,anchorBefore);QCOMPARE(browser->state().scrollOffset,offsetBefore);
    clickTab(aIndex+1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),aIndex+1,5000);
    const auto added=QDir(parent).filePath("new-item.txt");QFile changed(added);QVERIFY(changed.open(QIODevice::WriteOnly));changed.write("new");changed.close();
    FileOperations::instance()->notifyChangedDirectories({parent},771);QTRY_VERIFY_WITH_TIMEOUT(owner&&owner->indexForPath(added).isValid(),15000);
    int frames=0;bool mismatch=false;const auto clear=qScopeGuard([&]{profiler->afterPaint={};});
    profiler->afterPaint=[&](QObject *object){if(tabs->currentIndex()!=aIndex)return;auto *view=qobject_cast<QTreeView *>(browser->activeView());if(!view||object!=view->viewport())return;++frames;
        if(LocalFiles::pathIdentity(view->rootIndex().data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(a)){mismatch=true;return;}
        const auto parentHits=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,parent,1,Qt::MatchExactly|Qt::MatchRecursive);
        const auto newHits=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,added,1,Qt::MatchExactly|Qt::MatchRecursive);
        if(parentHits.isEmpty()||!view->isExpanded(parentHits.first())||newHits.isEmpty())mismatch=true;};
    clickTab(aIndex);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),aIndex,5000);browser->activeView()->viewport()->update();QTRY_VERIFY_WITH_TIMEOUT(frames>0,10000);
    QVERIFY2(!mismatch,"A published tab frame used stale rows, collapsed descendants or the wrong tab identity");
    QCOMPARE(tabProjectionSource(browser->activeView()->model()),static_cast<QAbstractItemModel *>(owner.data()));
    QCOMPARE(browser->selectedIds(),QStringList{existing.fileName()});QCOMPARE(browser->state().scrollIdentity,anchorBefore);QCOMPARE(browser->state().scrollOffset,offsetBefore);
    profiler->afterPaint={};clickTab(aIndex+1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),aIndex+1,5000);tabs->close(aIndex);
    QTRY_VERIFY_WITH_TIMEOUT(owner.isNull(),10000);QVERIFY(browser->activeView());QVERIFY(tabs->count()>=1);
}

