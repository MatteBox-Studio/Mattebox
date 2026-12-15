#pragma once

// Observe every target frame of a same-tab directory navigation, including a
// child whose cached directory was retired after the previous visit.
inline void sameTabTreeFirstFrameProbe(){
    QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("One/Parent/Nested"));QVERIFY(root.mkdir("Two"));
    for(int i=0;i<70;++i)QVERIFY(root.mkdir(QString("One/Parent/Nested/Item%1").arg(i,3,10,QChar('0'))));
    FileBrowser browser;browser.resize(1000,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    const auto one=root.filePath("One"),two=root.filePath("Two"),parent=root.filePath("One/Parent"),nested=root.filePath("One/Parent/Nested");
    QVERIFY(browser.navigate(one));QTRY_VERIFY(browser.settleRestoration());auto state=browser.state();state.mode=FileBrowser::Mode::Tree;state.expanded={parent,nested};browser.restoreState(state);QTRY_VERIFY(browser.settleRestoration());
    auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
    const auto map=[&](const QString &path){
        auto *view=browser.activeView();auto *model=view->model();const auto target=LocalFiles::pathIdentity(path);
        const auto find=[&](auto &&self,const QModelIndex &parent)->QModelIndex{
            for(int row=0;row<model->rowCount(parent);++row){const auto child=model->index(row,0,parent);
                if(LocalFiles::pathIdentity(child.data(FileModel::IdentityRole).toString())==target)return child;
                if(model->hasChildren(child)){const auto nested=self(self,child);if(nested.isValid())return nested;}}
            return {};
        };return find(find,view->rootIndex());
    };
    tree->scrollTo(map(root.filePath("One/Parent/Nested/Item050")),QAbstractItemView::PositionAtTop);QVERIFY(browser.state().scrollIdentity.endsWith("Item050"));
    const auto traceState=[&](const char *stage){const auto current=browser.state();qInfo()<<"same-tab-tree-state"<<stage
      <<"parent-saved"<<current.expanded.contains(parent)<<"nested-saved"<<current.expanded.contains(nested)
      <<"parent-loaded"<<browser.localFiles()->isDirectoryLoaded(parent)<<"nested-loaded"<<browser.localFiles()->isDirectoryLoaded(nested);};traceState("before-leave");
    QVERIFY(browser.navigate(two));QTRY_VERIFY(browser.settleRestoration());traceState("after-leave");browser.localFiles()->setWatchingEnabled(false);
    browser.localFiles()->releaseUnreferencedDirectories({two});QTRY_VERIFY(!browser.localFiles()->isDirectoryLoaded(nested));traceState("after-release");
    auto *profiler=static_cast<PaintProfiler *>(qApp);int frames=0;QStringList failures;
    const auto retire=qScopeGuard([&]{profiler->afterPaint={};});profiler->afterPaint=[&](QObject *object){
        auto *view=qobject_cast<FileTree *>(browser.activeView());if(!view||object!=view->viewport())return;
        if(LocalFiles::pathIdentity(view->rootIndex().data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(one))return;
        ++frames;const auto parentIndex=map(parent),nestedIndex=map(nested);
        if(!view->isExpanded(parentIndex)||!view->isExpanded(nestedIndex)){
          qInfo()<<"same-tab-tree-frame"<<"frame"<<frames<<"parent-valid"<<parentIndex.isValid()<<"parent-expanded"<<view->isExpanded(parentIndex)
                 <<"nested-valid"<<nestedIndex.isValid()<<"nested-expanded"<<view->isExpanded(nestedIndex)
                 <<"root-loaded"<<browser.localFiles()->isDirectoryLoaded(one)<<"parent-loaded"<<browser.localFiles()->isDirectoryLoaded(parent)
                 <<"nested-loaded"<<browser.localFiles()->isDirectoryLoaded(nested)<<"presentation-pending"<<browser.presentationPending()
                 <<"saved-parent"<<browser.state().expanded.contains(parent)<<"saved-nested"<<browser.state().expanded.contains(nested);
          failures.append("collapsed-target-frame");}
    };
    QVERIFY(browser.navigate(one));traceState("after-navigate");QTRY_VERIFY_WITH_TIMEOUT(browser.settleRestoration(),15000);QTRY_VERIFY_WITH_TIMEOUT(frames>0,5000);traceState("after-restoration");
    QVERIFY2(failures.isEmpty(),qPrintable(failures.join(',')));
}

inline void tabPathSpellingFirstFrameProbe(){
#ifndef Q_OS_WIN
    QSKIP("Windows case-insensitive path identity");
#else
    QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("MiXeD"));QVERIFY(root.mkdir("Other"));
    const auto target=root.filePath("MiXeD"),other=root.filePath("Other");
    TemplateWindow window;window.resize(1000,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(target));QTRY_VERIFY(browser->settleRestoration());
    auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(other));QTRY_COMPARE(tabs->currentIndex(),1);
    auto *profiler=static_cast<PaintProfiler *>(qApp);int frames=0;QStringList failures;const auto retire=qScopeGuard([&]{profiler->afterPaint={};});
    profiler->afterPaint=[&](QObject *object){auto *view=browser->activeView();if(!view||object!=view->viewport())return;
      const auto rootPath=view->rootIndex().data(FileModel::IdentityRole).toString();if(LocalFiles::pathIdentity(rootPath)!=LocalFiles::pathIdentity(target))return;
      ++frames;if(rootPath!=target||browser->directory()!=target)failures.append("path-spelling-changed");};
    tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QTRY_VERIFY_WITH_TIMEOUT(frames>0,5000);
    QSignalSpy loaded(browser->localFiles(),&FileDirectoryModel::directoryLoaded);
    browser->localFiles()->reloadDirectory(target.toLower(),false,true);QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(),10000);
    QCoreApplication::processEvents();QVERIFY2(failures.isEmpty(),qPrintable(failures.join(',')));
#endif
}

inline void historyTreeFirstFrameProbe(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("One/Parent/Nested"));QVERIFY(root.mkdir("Two"));
        for(int i=0;i<100;++i)QVERIFY(root.mkdir(QString("One/Parent/Nested/Item%1").arg(i,3,10,QChar('0'))));
        FileBrowser browser;browser.resize(1000,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        const auto one=root.filePath("One"),two=root.filePath("Two"),parent=root.filePath("One/Parent"),nested=root.filePath("One/Parent/Nested");
        QVERIFY(browser.navigate(one));QTRY_VERIFY(browser.settleRestoration());auto initial=browser.state();initial.mode=FileBrowser::Mode::Tree;initial.expanded={parent,nested};browser.restoreState(initial);
        QTRY_VERIFY(browser.settleRestoration());auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
        const auto map=[&](const QString &path){return qobject_cast<QSortFilterProxyModel *>(browser.activeView()->model())->mapFromSource(browser.localFiles()->index(path));};
        tree->scrollTo(map(root.filePath("One/Parent/Nested/Item050")),QAbstractItemView::PositionAtTop);
        const auto saved=browser.state();QVERIFY(saved.scrollIdentity.endsWith("Item050"));
        QVERIFY(browser.navigate(two));QTRY_VERIFY(browser.settleRestoration());QCOMPARE(browser.directory(),two);
        auto *profiler=static_cast<PaintProfiler *>(qApp);int frames=0;QStringList failures;
        const auto retire=qScopeGuard([&]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){
            auto *view=qobject_cast<FileTree *>(browser.activeView());if(!view||object!=view->viewport()||browser.directory()!=one)return;
            ++frames;if(!view->isExpanded(map(parent))||!view->isExpanded(map(nested)))failures.append("collapsed-first-frame");
            const auto current=browser.state();if(current.scrollIdentity!=saved.scrollIdentity||current.scrollOffset!=saved.scrollOffset)failures.append("changed-first-frame-anchor");
        };
        for(int repeat=0;repeat<2;++repeat){browser.back();QTRY_VERIFY(browser.settleRestoration());QCOMPARE(browser.activeView(),tree);QTRY_VERIFY(frames>repeat);
            QVERIFY2(failures.isEmpty(),qPrintable(failures.join(',')));browser.forward();QTRY_VERIFY(browser.settleRestoration());QCOMPARE(browser.directory(),two);}
    }
