#pragma once

inline void verifyStartupTreeFirstFrame(PaintProfiler *profiler){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkpath("Tree/Parent/Child"));QVERIFY(root.mkdir("Other"));
    for(int i=0;i<50;++i)QVERIFY(root.mkdir(QString("Tree/Parent/Child/Item-%1").arg(i,3,10,QLatin1Char('0'))));
    const auto treePath=root.filePath("Tree"),parent=root.filePath("Tree/Parent"),child=root.filePath("Tree/Parent/Child");
    {
        TemplateWindow first;first.restoreNavigation();first.resize(900,700);first.show();QVERIFY(QTest::qWaitForWindowExposed(&first));
        auto *browser=first.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(treePath));QTRY_VERIFY(browser->settleRestoration());
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={parent,child};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int treeTab=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),treeTab+1);
        tabs->activate(treeTab);QTRY_COMPARE(tabs->currentIndex(),treeTab);QTRY_VERIFY(browser->settleRestoration());
        bool finished=false;first.prepareExit([&]{finished=true;});QTRY_VERIFY_WITH_TIMEOUT(finished,15000);
    }
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
    TemplateWindow restored;restored.resize(900,700);int frames=0;bool invalid=false;
    const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});
    profiler->afterPaint=[&](QObject *object){auto *browser=restored.findChild<FileBrowser *>();if(!browser||!restored.isVisible())return;
        auto *view=qobject_cast<FileTree *>(browser->activeView());if(!view||object!=view->viewport())return;
        if(LocalFiles::pathIdentity(browser->directory())!=LocalFiles::pathIdentity(treePath)){if(view->model()&&view->model()->rowCount(view->rootIndex())>0)invalid=true;return;}
        if(LocalFiles::pathIdentity(view->rootIndex().data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(treePath)){invalid=true;return;}++frames;
        for(const auto &path:{parent,child}){const auto found=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);
            if(found.isEmpty()||!view->isExpanded(found.first())||view->model()->rowCount(found.first())==0)invalid=true;}
    };
    restored.restoreNavigation();restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));QTRY_VERIFY_WITH_TIMEOUT(frames>0,10000);
    QVERIFY2(!invalid,"Startup painted a partial or collapsed saved tree");
}

inline void verifyManyTabFramesHaveRows(PaintProfiler *profiler){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());for(int i=0;i<6;++i){const auto path=root.filePath(QString("Tab-%1").arg(i));QVERIFY(QDir().mkpath(path));QFile child(QDir(path).filePath("child.txt"));QVERIFY(child.open(QIODevice::WriteOnly));}
    TemplateWindow window;window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Tab-0")));QTRY_VERIFY(browser->settleRestoration());
    auto *tabs=WindowFolderTabs::forBrowser(browser);const int first=tabs->currentIndex();
    for(int i=1;i<6;++i){QVERIFY(tabs->open(root.filePath(QString("Tab-%1").arg(i))));QTRY_COMPARE(tabs->currentIndex(),first+i);QTRY_VERIFY(browser->settleRestoration());}
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});
    QString target;int frames=0;bool blank=false;
    profiler->afterPaint=[&](QObject *object){auto *view=browser->activeView();if(!view||object!=view->viewport()||LocalFiles::pathIdentity(view->rootIndex().data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(target))return;
        ++frames;if(view->model()->rowCount(view->rootIndex())==0)blank=true;};
    for(int i=0;i<6;++i){target=root.filePath(QString("Tab-%1").arg(i));const int before=frames;tabs->activate(first+i);QTRY_COMPARE(tabs->currentIndex(),first+i);browser->activeView()->viewport()->update();QTRY_VERIFY_WITH_TIMEOUT(frames>before,10000);}
    QVERIFY2(!blank,"A retained tab painted an empty target frame");
}

inline void verifyOversizedStartupTreeFrame(PaintProfiler *profiler){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkpath("Tree/Parent/Child"));QVERIFY(root.mkdir("Other"));
    for(int i=0;i<530;++i){QFile item(root.filePath(QString("Tree/Item-%1.txt").arg(i,4,10,QLatin1Char('0'))));QVERIFY(item.open(QIODevice::WriteOnly));}
    const auto treePath=root.filePath("Tree"),parent=root.filePath("Tree/Parent");
    {
        TemplateWindow first;first.restoreNavigation();first.resize(900,700);first.show();QVERIFY(QTest::qWaitForWindowExposed(&first));
        auto *browser=first.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(treePath));QTRY_VERIFY(browser->settleRestoration());
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={parent};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int tab=tabs->currentIndex();QElapsedTimer latency;latency.start();QVERIFY(tabs->open(root.filePath("Other")));const auto openMs=latency.elapsed();QTRY_COMPARE(tabs->currentIndex(),tab+1);
        latency.restart();tabs->activate(tab);const auto activateMs=latency.elapsed();QTRY_COMPARE(tabs->currentIndex(),tab);QTRY_VERIFY(browser->settleRestoration());
        qInfo()<<"oversized-tab-dispatch-ms"<<openMs<<activateMs;QVERIFY2(openMs<250&&activateMs<250,"Tab dispatch spent excessive time on cached metadata");
        bool done=false;first.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);
    }
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);TemplateWindow restored;restored.resize(900,700);int frames=0;bool invalid=false;
    const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});profiler->afterPaint=[&](QObject *object){auto *browser=restored.findChild<FileBrowser *>();if(!browser||LocalFiles::pathIdentity(browser->directory())!=LocalFiles::pathIdentity(treePath))return;
        auto *view=qobject_cast<FileTree *>(browser->activeView());if(!view||object!=view->viewport())return;++frames;
        const auto parentIndexes=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,parent,1,Qt::MatchExactly|Qt::MatchRecursive);
        if(parentIndexes.isEmpty()||!view->isExpanded(parentIndexes.first())||view->model()->rowCount(parentIndexes.first())==0)invalid=true;
    };
    restored.restoreNavigation();restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));QTRY_VERIFY_WITH_TIMEOUT(frames>0,10000);
    QVERIFY2(!invalid,"Oversized startup painted a partial or collapsed saved tree");
}

inline void verifyLegacyUnboundOfflineStartup(PaintProfiler *profiler){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkpath("Tree/Parent/Child"));QVERIFY(root.mkdir("Other"));const auto tree=root.filePath("Tree"),parent=root.filePath("Tree/Parent");
    {
        TemplateWindow first;first.restoreNavigation();first.resize(900,700);first.show();QVERIFY(QTest::qWaitForWindowExposed(&first));
        auto *browser=first.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(tree));QTRY_VERIFY(browser->settleRestoration());
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={parent};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);const auto tab=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),tab+1);
        tabs->activate(tab);QTRY_COMPARE(tabs->currentIndex(),tab);QTRY_VERIFY(browser->settleRestoration());bool done=false;first.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);
    }
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);bool okay=false;auto saved=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);
    auto tabs=saved.value("tabs").toList();const int current=saved.value("current").toInt();QVERIFY(current>=0&&current<tabs.size());auto tab=tabs[current].toMap();QVERIFY(!tab.value("cacheToken").toString().isEmpty());
    auto screen=FileStartupSnapshot::decodeTabSnapshot(QByteArray::fromBase64(tab.value("firstScreen").toByteArray()));QVERIFY(!screen.isEmpty());screen.remove("snapshotToken");
    tab.insert("firstScreen",QString::fromLatin1(FileStartupSnapshot::encodeTabSnapshot(screen).toBase64()));tabs[current]=tab;saved.insert("tabs",tabs);QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",saved));
    auto location=RuntimePaths::userData("fileBrowser/location",&okay).toMap();QVERIFY(okay);location.remove("firstScreen");QVERIFY(RuntimePaths::setUserData("fileBrowser/location",location));QVERIFY(root.rename("Tree","Offline"));
    TemplateWindow restored;restored.resize(900,700);int frames=0;bool invalid=false;const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});
    profiler->afterPaint=[&](QObject *object){auto *browser=restored.findChild<FileBrowser *>();if(!browser||LocalFiles::pathIdentity(browser->directory())!=LocalFiles::pathIdentity(tree))return;
        auto *view=qobject_cast<FileTree *>(browser->activeView());if(!view||object!=view->viewport())return;++frames;
        const auto found=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,parent,1,Qt::MatchExactly|Qt::MatchRecursive);
        if(found.isEmpty()||!view->isExpanded(found.first())||view->model()->rowCount(found.first())==0)invalid=true;};
    restored.restoreNavigation();restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));QTRY_VERIFY_WITH_TIMEOUT(frames>0,10000);
    QVERIFY2(!invalid,"Legacy unbound offline startup painted a partial tree");
    auto *restoredTabs=WindowFolderTabs::forBrowser(restored.findChild<FileBrowser *>());QVERIFY(restoredTabs);
    QTRY_VERIFY_WITH_TIMEOUT(restoredTabs->stateAt(current).tabCacheToken==tab.value("cacheToken").toString(),10000);
    QVERIFY(FileStartupSnapshot::decodeTabSnapshot(restoredTabs->stateAt(current).tabPresentation).value("snapshotToken").toString().isEmpty());
}

inline void verifyColdTokenWithoutFrameNeverPaintsEmpty(PaintProfiler *profiler,bool blockRead=true,bool omitFrame=true){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkpath("Tree/Parent/Child"));QVERIFY(root.mkdir("Other"));const auto tree=root.filePath("Tree"),parent=root.filePath("Tree/Parent");
    {TemplateWindow window;window.restoreNavigation();window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(tree));QTRY_VERIFY(browser->settleRestoration());
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={parent};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);}
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);bool okay=false;auto saved=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);auto entries=saved.value("tabs").toList();QCOMPARE(entries.size(),2);auto target=entries[0].toMap();const auto token=target.value("cacheToken").toString();QVERIFY(!token.isEmpty());
    if(omitFrame)target.remove("firstScreen");else QVERIFY2(!target.value("firstScreen").toString().isEmpty(),"A normal committed snapshot must include its bound first screen");entries[0]=target;saved.insert("tabs",entries);saved.insert("current",1);QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",saved));QVERIFY(root.rename("Tree","Offline"));
    QLockFile held(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin.lock"));held.setStaleLockTime(0);if(blockRead)QVERIFY(held.tryLock(0));
    TemplateWindow restored;restored.resize(900,700);restored.restoreNavigation();restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));auto *browser=restored.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);if(!blockRead)QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabPresentation.isEmpty(),10000);
    int frames=0;bool empty=false;const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});profiler->afterPaint=[&](QObject *object){auto *view=browser->activeView();if(!view||object!=view->viewport()||!view->model())return;
        const auto paintedRoot=view->rootIndex().data(FileModel::IdentityRole).toString();if(LocalFiles::pathIdentity(paintedRoot)!=LocalFiles::pathIdentity(tree))return;
        ++frames;if(view->model()->rowCount(view->rootIndex())==0)empty=true;};
    tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,5000);browser->activeView()->viewport()->update();QTRY_VERIFY_WITH_TIMEOUT(frames>0,5000);if(blockRead)held.unlock();if(!(blockRead&&omitFrame))QVERIFY2(!empty,"An available retained frame must not be replaced by an empty view");
}

inline void verifyLiveLargeTabAfterEviction(PaintProfiler *profiler,int entryCount=700,qint64 minimumBytes=0){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkpath("Target/Parent/Child"));
    for(int i=0;i<entryCount;++i){QByteArray name;for(int j=0;j<4;++j)name+=QCryptographicHash::hash(QByteArray::number(i)+":"+QByteArray::number(j),QCryptographicHash::Sha256).toHex();QFile item(root.filePath("Target/"+QString::fromLatin1(name.left(180))+".txt"));QVERIFY(item.open(QIODevice::WriteOnly));}
    for(int i=0;i<5;++i){const auto path=root.filePath(QString("Other-%1").arg(i));QVERIFY(QDir().mkpath(path));QFile item(QDir(path).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));}
    TemplateWindow window;window.restoreNavigation();window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());
    auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={root.filePath("Target/Parent")};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);const int target=tabs->currentIndex();
    for(int i=0;i<5;++i){QVERIFY(tabs->open(root.filePath(QString("Other-%1").arg(i))));QTRY_COMPARE(tabs->currentIndex(),target+i+1);QTRY_VERIFY(browser->settleRestoration());}
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),30000);const auto saved=tabs->stateAt(target);QVERIFY(!saved.tabCacheToken.isEmpty());QVERIFY2(saved.tabPresentation.isEmpty(),"Fixture must exceed compact frame budget");qint64 snapshotBytes=0;QVERIFY(FolderTabCache::readChunks(saved.tabCacheToken,[&](const QByteArray &chunk){snapshotBytes+=chunk.size();return true;}));QVERIFY2(snapshotBytes>=minimumBytes,"Fixture snapshot did not reach the required byte boundary");
    browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->releaseUnreferencedDirectories({});QVERIFY(root.rename("Target","Offline"));QLockFile held(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(saved.tabCacheToken+".bin.lock"));held.setStaleLockTime(0);QVERIFY(held.tryLock(0));
    int frames=0;bool invalid=false;const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});profiler->afterPaint=[&](QObject *object){if(tabs->currentIndex()!=target)return;auto *view=browser->activeView();if(!view||object!=view->viewport())return;++frames;if(!view->model()||view->model()->rowCount(view->rootIndex())==0)invalid=true;};
    tabs->activate(target);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),target,5000);browser->activeView()->viewport()->update();QTRY_VERIFY_WITH_TIMEOUT(frames>0,5000);held.unlock();QVERIFY2(!invalid,"A live tab lost its owned first frame after cache eviction");
}

inline void verifyExpandedTabWithBlockedCapture(PaintProfiler *profiler){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QDir root(files.path());QVERIFY(root.mkpath("Target/Parent/Child"));QVERIFY(root.mkdir("Other"));QFile item(root.filePath("Target/Parent/Child/item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
    TemplateWindow window;window.restoreNavigation();window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);const int target=tabs->currentIndex();
    QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),target+1);QTRY_VERIFY(FolderTabCache::idle());tabs->activate(target);QTRY_COMPARE(tabs->currentIndex(),target);QTRY_VERIFY(browser->settleRestoration());auto *tree=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tree);const auto parentPath=root.filePath("Target/Parent");QModelIndex parent;
    QTRY_VERIFY_WITH_TIMEOUT([&]{const auto hits=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,parentPath,1,Qt::MatchExactly);if(hits.isEmpty())return false;parent=hits.first();return true;}(),10000);
    QObject blocker;QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});FolderTabCache::WriteObserver observer;observer.chunk=[&](const QByteArray &){entered.release();release.acquire();return true;};
    FolderTabCache::writeChunksAsync(FolderTabCache::createToken(),&blocker,[sent=false](QByteArray *chunk)mutable{if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="held";return FolderTabCache::ChunkResult::Data;},{},std::move(observer));QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);
    tree->setExpanded(parent,true);QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(parentPath),10000);tabs->activate(target+1);QTRY_COMPARE(tabs->currentIndex(),target+1);
    int frames=0;bool invalid=false;const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});profiler->afterPaint=[&](QObject *object){if(tabs->currentIndex()!=target)return;auto *view=qobject_cast<QTreeView *>(browser->activeView());if(!view||object!=view->viewport())return;++frames;const auto hits=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,parentPath,1,Qt::MatchExactly|Qt::MatchRecursive);if(hits.isEmpty()||!view->isExpanded(hits.first())||view->model()->rowCount(hits.first())==0)invalid=true;};
    tabs->activate(target);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),target,5000);browser->activeView()->viewport()->update();QTRY_VERIFY_WITH_TIMEOUT(frames>0,5000);release.release();QVERIFY2(!invalid,"Expanded children disappeared while the new snapshot was pending");
}

inline void verifyConfirmedRemovedRootNeverPaintsOldRows(PaintProfiler *profiler){
    QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));QDir root(files.path());QVERIFY(root.mkpath("Parent/Target"));QVERIFY(root.mkdir("Other"));const auto targetPath=root.filePath("Parent/Target");QFile item(QDir(targetPath).filePath("old-item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
    TemplateWindow window;window.restoreNavigation();window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(targetPath));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);const int target=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),target+1);QTRY_VERIFY(FolderTabCache::idle());const auto token=tabs->stateAt(target).tabCacheToken;QVERIFY(!token.isEmpty());browser->localFiles()->setWatchingEnabled(false);
    QVERIFY(root.rename("Parent","Moved"));emit FileOperations::instance()->sourceRootsChanged(1,{root.filePath("Parent")},false);QVERIFY(tabs->stateAt(target).tabCacheStale);QCOMPARE(tabs->stateAt(target).tabCacheToken,token);
    int frames=0;bool oldVisible=false;const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});profiler->afterPaint=[&](QObject *object){if(tabs->currentIndex()!=target)return;auto *view=browser->activeView();if(!view||object!=view->viewport())return;++frames;const auto hits=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,item.fileName(),1,Qt::MatchExactly|Qt::MatchRecursive);if(!hits.isEmpty())oldVisible=true;};
    tabs->activate(target);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),target,5000);browser->activeView()->viewport()->update();QTRY_VERIFY_WITH_TIMEOUT(frames>0,5000);QVERIFY2(!oldVisible,"A confirmed removed tab root painted old rows");QVERIFY(QFileInfo::exists(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin")));
    QVERIFY(root.mkpath("Parent/Target"));QFile replacement(QDir(targetPath).filePath("new-item.txt"));QVERIFY(replacement.open(QIODevice::WriteOnly));replacement.close();browser->localFiles()->reconcileDirectory(targetPath);QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(target).tabRootRemoved,10000);
    QTRY_VERIFY_WITH_TIMEOUT([&]{auto *view=browser->activeView();return view&&view->model()&&!view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,replacement.fileName(),1,Qt::MatchExactly).isEmpty();}(),10000);
}
