#pragma once
#include <QAbstractProxyModel>
#include <QPointer>
#include <atomic>
#include <functional>
#include <memory>

inline QAbstractItemModel *failureProbeProjectionSource(QAbstractItemModel *model){
    while(auto *proxy=qobject_cast<QAbstractProxyModel *>(model))model=proxy->sourceModel();
    return model;
}

inline QModelIndex projectionProbeIndex(QAbstractItemView *view,const QString &path){
    const auto root=view->rootIndex();
    const auto hits=view->model()->match(view->model()->index(0,0,root),FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);
    return hits.isEmpty()?QModelIndex():hits.first();
}

inline void verifyPageRetirementCaptureBudget(){
    QTemporaryDir files;
    QVERIFY(files.isValid());
    LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
    source.setRootPath(files.path());
    QVariantList entries;
    for(int i=0;i<10000;++i)entries.append(QVariantMap{{"name",QString("entry-%1.txt").arg(i)},{"folder",false}});
    source.adoptSearchEntries(files.path(),entries,true);
    QVERIFY(source.isDirectoryLoaded(files.path()));
    QCOMPARE(source.rowCount(source.index(files.path())),10000);
    constexpr qint64 budget=4*1024*1024;
    QElapsedTimer elapsed;
    elapsed.start();
    const auto full=LocalFileSnapshot::capture(&source,files.path(),{});
    const double fullMs=elapsed.nsecsElapsed()/1e6;
    QVERIFY(LocalFileSnapshot::completeForPresentation(full,files.path(),{}));
    elapsed.restart();
    const auto bounded=LocalFileSnapshot::capture(&source,files.path(),{},budget);
    const double boundedMs=elapsed.nsecsElapsed()/1e6;
    QVERIFY(!bounded);
    qInfo("page-retirement-capture rows=10000 full-wall-ms=%.3f bounded-wall-ms=%.3f",fullMs,boundedMs);

    source.adoptSearchEntries(files.path(),{entries.first()},true);
    const auto smallCapture=LocalFileSnapshot::capture(&source,files.path(),{},budget);
    QVERIFY(LocalFileSnapshot::completeForPresentation(smallCapture,files.path(),{}));
    QVERIFY(!LocalFileSnapshot::capture(&source,files.path(),{},LocalFileSnapshot::captureCost(smallCapture->rows.size(),0)));
}

inline void verifyExpandedDropAttention(){
    QTemporaryDir files, incoming;
    QVERIFY(files.isValid()&&incoming.isValid());
    QVERIFY(QDir(files.path()).mkdir("MixedCase"));
    const auto branch=files.filePath("MixedCase"), output=files.filePath("MixedCase/result.txt");
    QFile existing(files.filePath("MixedCase/existing.txt"));
    QVERIFY(existing.open(QIODevice::WriteOnly));existing.close();
    QFile payload(incoming.filePath("result.txt"));
    QVERIFY(payload.open(QIODevice::WriteOnly));payload.close();
    FileBrowser browser;browser.resize(800,500);browser.show();
    QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
    auto *local=browser.localFiles();
    local->prepareLocation(branch,&browser);QTRY_VERIFY(local->isDirectoryLoaded(branch));
    auto state=browser.state();state.expanded={branch};
    state.rows=LocalFileSnapshot::capture(local,files.path(),state.expanded);QVERIFY(state.rows);
    auto *projection=new LocalFileSnapshot(state.rows,local,&browser);state.tabProjection=projection;
    QCOMPARE(browser.restoreState(state),FileBrowser::StateRestore::Committed);
    auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
    QTRY_VERIFY(tree->isExpanded(projectionProbeIndex(tree,branch)));
    auto *operations=FileOperations::instance();
    QSignalSpy handedOff(operations,&FileOperations::transferHandedOff);
    QSignalSpy outputs(operations,&FileOperations::transferOutputsReady);
    QMimeData data;data.setUrls({QUrl::fromLocalFile(payload.fileName())});
    quint64 job=0;
    QVERIFY(local->dropToDirectory(&data,Qt::CopyAction,projection->indexForPath(branch).data(FileModel::IdentityRole).toString(),&job));
    QTRY_VERIFY(!outputs.isEmpty());
    const auto receipt=outputs.takeFirst();
    QCOMPARE(receipt.at(2).toULongLong(),job);
    QTRY_VERIFY(QFileInfo::exists(output));
    if(!handedOff.isEmpty()){
        QCOMPARE(handedOff.first().at(0).toULongLong(),job);
        QVERIFY(receipt.at(1).toStringList().isEmpty());
        QVERIFY(!tree->findChild<QObject *>("itemAttention"));
        // The desktop API supplies dispatch only. Exercise the same presenter
        // with a confirmed output, as archive completion would on this host.
        local->reloadDirectory(branch,true);
        QTRY_VERIFY(local->index(output).isValid());
        QVERIFY(browser.revealChangedItems({output}));
    }else{
        QVERIFY(receipt.at(1).toStringList().contains(output));
        QTRY_VERIFY(local->index(output).isValid());
    }
    QTRY_VERIFY(tree->findChild<QObject *>("pendingResultAttention"));
    QCOMPARE(ItemAttention::opacity(tree,projectionProbeIndex(tree,branch)),0.);
    const auto rows=LocalFileSnapshot::capture(local,files.path(),{branch});QVERIFY(rows);
    projection->replaceRows(rows);
    QTRY_VERIFY(ItemAttention::opacity(tree,projectionProbeIndex(tree,output))>0);
    projection->replaceRows(std::make_shared<LocalFileRows>(*rows));
    QTRY_VERIFY(ItemAttention::opacity(tree,projectionProbeIndex(tree,output))>0);
}

inline void verifyPageReentryPaint(){
    QTemporaryDir data, files;
    const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{QTRY_VERIFY(FolderTabCache::idle());RuntimePaths::initialize(previous,false);});
    QVERIFY(RuntimePaths::initialize(data.path(),false));
    const auto branch=files.filePath("MixedCase"), child=files.filePath("MixedCase/ChildName.txt");
    QVERIFY(QDir().mkdir(branch));QFile file(child);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
    TemplateWindow window;window.restoreNavigation();window.resize(900,650);window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));
    QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode::Tree);
    auto state=browser->state();state.expanded={branch};browser->restoreState(state);
    QTRY_VERIFY(browser->settleRestoration());
    window.showPage(SideNavigation::LayoutPage);
    QVERIFY(!window.findChild<FileBrowser *>());
    struct PaintProbe final: QObject {
        TemplateWindow *window=nullptr;
        QString branch,child;
        bool seen=false,complete=false;
        bool eventFilter(QObject *object,QEvent *event)override{
            if(seen||event->type()!=QEvent::Paint)return false;
            auto *browser=window->findChild<FileBrowser *>();
            auto *tree=browser?qobject_cast<FileTree *>(browser->activeView()):nullptr;
            if(!tree||object!=tree->viewport())return false;
            seen=true;
            const auto parent=projectionProbeIndex(tree,branch),leaf=projectionProbeIndex(tree,child);
            complete=browser->activeTabProjection()&&parent.isValid()&&tree->isExpanded(parent)&&
                parent.data().toString()=="MixedCase"&&leaf.data().toString()=="ChildName.txt";
            return false;
        }
    } paint;
    paint.window=&window;paint.branch=branch;paint.child=child;
    qApp->installEventFilter(&paint);
    const auto remove=qScopeGuard([&]{qApp->removeEventFilter(&paint);});
    window.showPage(SideNavigation::FilesPage);
    QTRY_VERIFY(paint.seen);QVERIFY(paint.complete);
}

// injectFailure is supplied by the owning test class, which can access the
// instance-scoped snapshot writer without adding a public product switch.
inline void verifyActiveProjectionUpdatesWhenSnapshotWriteFails(
        const std::function<void(WindowFolderTabs *,const std::shared_ptr<std::atomic_bool> &)> &injectFailure){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));const auto a=root.filePath("A"),b=root.filePath("B");
    QFile original(QDir(a).filePath("old.txt"));QVERIFY(original.open(QIODevice::WriteOnly));original.write("old");original.close();
    QFile other(QDir(b).filePath("other.txt"));QVERIFY(other.open(QIODevice::WriteOnly));other.close();
    TemplateWindow window;window.restoreNavigation();window.resize(900,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(a));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
    auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);const int aIndex=tabs->currentIndex();QVERIFY(tabs->open(b));QTRY_COMPARE(tabs->currentIndex(),aIndex+1);
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);auto *bar=tabs->bar();QVERIFY(bar);QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,bar->tabRect(aIndex).center());
    QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),aIndex,5000);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
    QPointer<LocalFileSnapshot> projection=dynamic_cast<LocalFileSnapshot *>(failureProbeProjectionSource(browser->activeView()->model()));
    QVERIFY2(projection,"The active tab must have an independent projection before testing write failure");
    const auto failed=std::make_shared<std::atomic_bool>(false);injectFailure(tabs,failed);
    const auto added=QDir(a).filePath("added.txt");QFile change(added);QVERIFY(change.open(QIODevice::WriteOnly));change.write("new-content");change.close();
    bool reloaded=false;const auto connection=QObject::connect(browser->localFiles(),&LocalFiles::directoryReloaded,&window,[&](const QString &path,bool success,int){if(success&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(a))reloaded=true;});
    browser->requestRefresh();QTRY_VERIFY_WITH_TIMEOUT(reloaded,15000);QObject::disconnect(connection);
    QTRY_VERIFY_WITH_TIMEOUT(projection&&projection->indexForPath(added).isValid(),15000);
    const auto watched=QDir(a).filePath("watched.txt");QFile external(watched);QVERIFY(external.open(QIODevice::WriteOnly));external.write("external");external.close();
    QTRY_VERIFY_WITH_TIMEOUT(projection&&projection->indexForPath(watched).isValid(),15000);
    QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,bar->tabRect(aIndex+1).center());
    QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),aIndex+1,5000);QTRY_VERIFY_WITH_TIMEOUT(failed->load(),15000);
    QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,bar->tabRect(aIndex).center());
    QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),aIndex,5000);
    QCOMPARE(failureProbeProjectionSource(browser->activeView()->model()),static_cast<QAbstractItemModel *>(projection.data()));
    const auto displayed=browser->activeView()->model()->match(browser->activeView()->model()->index(0,0,browser->activeView()->rootIndex()),FileModel::IdentityRole,added,1,Qt::MatchExactly|Qt::MatchRecursive);
    QVERIFY2(!displayed.isEmpty(),"The published view must contain a reconciled file even when persistence failed");
    browser->selectIds({added});QTRY_COMPARE(browser->selectedIds(),QStringList{added});const auto index=projection->indexForPath(added);QVERIFY(index.isValid());
    QVERIFY(projection->setData(index,"renamed.txt",Qt::EditRole));const auto renamed=QDir(a).filePath("renamed.txt");QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(renamed),15000);
    QTRY_VERIFY_WITH_TIMEOUT(projection&&projection->indexForPath(renamed).isValid(),15000);QVERIFY(!projection->indexForPath(added).isValid());
    browser->localFiles()->removePermanently({original.fileName(),watched});
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(original.fileName())&&!QFileInfo::exists(watched),15000);
    browser->requestRefresh();
    QTRY_VERIFY_WITH_TIMEOUT(!projectionProbeIndex(browser->activeView(),original.fileName()).isValid()&&
                             !projectionProbeIndex(browser->activeView(),watched).isValid(),15000);
    QCOMPARE(tabs->currentIndex(),aIndex);
    bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);QVERIFY(QFileInfo::exists(renamed));
}
