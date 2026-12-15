#pragma once
#include <filesystem>
#include <chrono>
inline void sidebarTransitionPixelFramesImpl(){
        const auto output=qEnvironmentVariable("FRAME_SIDEBAR_FRAMES");if(output.isEmpty())QSKIP("Set FRAME_SIDEBAR_FRAMES for explicit screenshot comparison");QVERIFY(QDir().mkpath(output));
        QTemporaryDir preferences;QVERIFY(preferences.isValid());const auto previousRoot=RuntimePaths::applicationRoot();
        const auto restoreRoot=qScopeGuard([&]{RuntimePaths::initialize(previousRoot,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        const bool previousDark=Theme::dark;const int previousScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);Theme::setDark(previousDark);});
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1100,700);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();auto *splitter=window.findChild<NavigationSplitter *>();auto *toggle=window.findChild<QAction *>("toggleSideNavigation");QVERIFY(browser&&splitter&&toggle);
        auto *motion=splitter->findChild<QVariantAnimation *>("sidebarWidthTransition");QVERIFY(motion);
        auto *view=qobject_cast<QTreeView *>(browser->activeView());Q_UNUSED(view);
        for(int scale:{85,100,125,150,200})for(bool dark:{false,true})for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            Theme::setScalePercent(scale);Theme::setDark(dark);browser->setMode(mode);QCoreApplication::processEvents();
            for(int direction=0;direction<2;++direction){
                toggle->trigger();QVERIFY(motion->state()==QAbstractAnimation::Running);motion->pause();
                for(int ms:{0,40,80,120,160}){
                    motion->setCurrentTime(ms);QCoreApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QCoreApplication::processEvents();
                    const auto image=window.grab().toImage();QVERIFY(!image.isNull());
                    QVERIFY(image.save(QDir(output).filePath(QString("%1-%2-%3-%4-%5.png").arg(scale).arg(dark).arg(int(mode)).arg(direction).arg(ms))));
                }
                if(motion->state()!=QAbstractAnimation::Stopped){motion->resume();QTRY_VERIFY_WITH_TIMEOUT(motion->state()==QAbstractAnimation::Stopped,5000);}
            }
        }
    }

inline void sidebarTransitionInterruptionFramesImpl(){
    const auto output=qEnvironmentVariable("FRAME_SIDEBAR_FRAMES");if(output.isEmpty())QSKIP("Set FRAME_SIDEBAR_FRAMES for explicit screenshot comparison");QVERIFY(QDir().mkpath(output));
    QTemporaryDir preferences,files;QVERIFY(preferences.isValid()&&files.isValid());const auto previousRoot=RuntimePaths::applicationRoot();
    const auto restoreRoot=qScopeGuard([&]{RuntimePaths::initialize(previousRoot,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
    const bool previousDark=Theme::dark;const int previousScale=Theme::scalePercent();const auto restoreTheme=qScopeGuard([&]{Theme::setScalePercent(previousScale);Theme::setDark(previousDark);});
    QDir root(files.path());QVERIFY(root.mkpath("A/parent"));QVERIFY(root.mkpath("B/parent"));
    for(const auto *name:{"A/parent/child.txt","B/parent/child.txt"}){QFile item(root.filePath(name));QVERIFY(item.open(QIODevice::WriteOnly));item.write("sample");}
    for(const auto *name:{"A/parent","B/parent"}){std::error_code error;std::filesystem::last_write_time(std::filesystem::path(root.filePath(name).toStdWString()),std::filesystem::file_time_type(std::chrono::seconds(1700000000)),error);QVERIFY(!error);}
    TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();auto *splitter=window.findChild<NavigationSplitter *>();auto *toggle=window.findChild<QAction *>("toggleSideNavigation");QVERIFY(browser&&splitter&&toggle);
    auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(root.filePath("A")));QTRY_COMPARE(tabs->currentIndex(),1);QVERIFY(tabs->open(root.filePath("B")));QTRY_COMPARE(tabs->currentIndex(),2);
    auto *motion=splitter->findChild<QVariantAnimation *>("sidebarWidthTransition");QVERIFY(motion);
    for(int scale:{100,150,200})for(bool dark:{false,true}){
        Theme::setScalePercent(scale);Theme::setDark(dark);tabs->activate(2);QTRY_COMPARE(tabs->currentIndex(),2);browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser->settleRestoration());QCoreApplication::processEvents();
        const auto save=[&](int step){QCoreApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QCoreApplication::processEvents();
            QVERIFY(browser->activeView());const auto prefix=QString("interrupt-%1-%2-%3").arg(scale).arg(dark).arg(step);
            QVERIFY(browser->activeView()->viewport()->grab().save(QDir(output).filePath(prefix+"-view.png")));
            QVERIFY(tabs->bar()->grab().save(QDir(output).filePath(prefix+"-tabs.png")));};
        toggle->trigger();QVERIFY(motion->state()==QAbstractAnimation::Running);motion->pause();motion->setCurrentTime(80);tabs->activate(1);QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());save(0);
        toggle->trigger();QVERIFY(motion->state()==QAbstractAnimation::Running);motion->pause();motion->setCurrentTime(80);save(1);
        motion->resume();QTRY_VERIFY_WITH_TIMEOUT(motion->state()==QAbstractAnimation::Stopped,5000);window.resize(1220,760);window.move(window.pos()+QPoint(10,10));save(2);window.resize(1100,700);window.move(window.pos()-QPoint(10,10));
    }
}
