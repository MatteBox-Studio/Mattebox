#pragma once
#include <QTimer>

inline void verifyContextMenuBodyAtScreenEdge(){
    AppMenu menu;
    menu.addAction("Open");
    menu.addAction("Rename");
    const auto available=QGuiApplication::primaryScreen()->availableGeometry();
    const auto expected=[&](QPoint anchor){
        return AppMenu::anchoredPosition(anchor,menu.size(),available,AppMenu::shadowInset());
    };
    for(const auto &anchor:{available.topLeft(),available.bottomRight()}){
        menu.popup(anchor);
        QCOMPARE(menu.pos(),expected(anchor));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QCOMPARE(menu.pos(),expected(anchor));
        menu.hide();
    }
    const QPoint anchor=available.bottomLeft();
    QPoint mapped;
    QTimer::singleShot(0,&menu,[&]{mapped=menu.pos();menu.hide();});
    menu.exec(anchor);
    QCOMPARE(mapped,expected(anchor));
}
