#pragma once

inline void verifyTabClickSurvivesResize(){
    TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"One","Two"},0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
    QSignalSpy activated(&tabs,&TitleTabBar::currentChanged);
    const auto point=tabs.tabRect(1).center();QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,point);
    tabs.resize(720,Theme::chromeHeight());QCoreApplication::processEvents();
    QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(activated.size(),1);QCOMPARE(activated.first().first().toInt(),1);
}
inline void verifyTabClickTracksIdentity(){
    TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"One","Two"},0,{"/one","/two"});tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
    QSignalSpy activated(&tabs,&TitleTabBar::currentChanged);auto point=tabs.tabRect(1).center();
    QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,point);tabs.setTabs({"First","Second"},0,{"/one","/two"});
    QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,tabs.tabRect(1).center());QCOMPARE(activated.size(),1);QCOMPARE(activated.last().first().toInt(),1);
    point=tabs.tabRect(1).center();QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,point);tabs.setTabs({"First","Other"},0,{"/one","/other"});
    QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,tabs.tabRect(1).center());QCOMPARE(activated.size(),1);
    point=tabs.tabRect(1).center();QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,point);tabs.setTabs({"First","Other"},0,{"/one","/replacement"});
    QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,tabs.tabRect(1).center());QCOMPARE(activated.size(),1);
}
inline void verifyReentrantTabActivationKeepsLatestIntent(){
    QTemporaryDir files;QDir root(files.path());for(const auto *name:{"A","B","C"})QVERIFY(root.mkdir(name));
    TemplateWindow window;window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("A")));QTRY_VERIFY(browser->settleRestoration());
    auto *tabs=WindowFolderTabs::forBrowser(browser);const int first=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("B")));QVERIFY(tabs->open(root.filePath("C")));
    tabs->activate(first);QTRY_COMPARE(tabs->currentIndex(),first);bool submitted=false;
    const auto connection=QObject::connect(browser,&FileBrowser::directoryChanged,tabs,[&](const QString &path){
        if(!submitted&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(root.filePath("B"))){submitted=true;tabs->activate(first+2);}
    });
    tabs->activate(first+1);QTRY_VERIFY(submitted);QTRY_COMPARE(tabs->currentIndex(),first+2);
    QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("C")));QObject::disconnect(connection);
}
