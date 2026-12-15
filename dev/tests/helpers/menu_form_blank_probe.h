#pragma once

inline void verifyEmbeddedFormBlankDoesNotDismissMenu(){
    QWidget host;host.resize(640,480);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
    AppMenu menu(&host);auto *form=new QWidget(&menu);form->setFixedSize(220,140);
    auto *layout=new QVBoxLayout(form);layout->setContentsMargins(30,30,30,30);
    auto *command=new QAction("Test",form);auto *button=new ActionButton(command,{},0,form);
    layout->addWidget(button);menu.addContentWidget(form);
    int triggered=0;QObject::connect(command,&QAction::triggered,&host,[&]{++triggered;});
    menu.popup(host.mapToGlobal(QPoint(100,100)));QTRY_VERIFY(menu.isVisible());
    const auto blank=form->mapTo(&menu,QPoint(5,5));
    QTest::mouseClick(menu.windowHandle(),Qt::LeftButton,{},blank);
    QVERIFY(menu.isVisible());QCOMPARE(triggered,0);
    QTest::mouseClick(button,Qt::LeftButton);QCOMPARE(triggered,1);
    QVERIFY(menu.isVisible());
    QTest::mouseClick(menu.windowHandle(),Qt::LeftButton,{},menu.mapFromGlobal(host.mapToGlobal(QPoint(10,10))));
    QTRY_VERIFY(!menu.isVisible());
}
