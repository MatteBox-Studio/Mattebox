#pragma once

#include <QDial>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>
#include <QWindow>
#include <QtTest>
#include "ui/controls/number_input.h"
#include "ui/controls/option_select.h"
#include "ui/controls/scale_slider.h"
#include "ui/controls/smooth_scroll.h"
#include "ui/theme/theme.h"
#include "../imported/runtime_smoke_input.h"

inline void verifyAdjustmentWheelScrollsContainingView(){
    QScrollArea area;
    area.resize(460,360);
    auto *content=new QWidget;
    content->resize(420,850);
    area.setWidget(content);
    SmoothScroll::install(&area);
    OptionSelect choice(content);choice.addItems({"One","Two","Three"});choice.setCurrentIndex(1);
    ScaleSlider slider(content,ScaleSlider::Purpose::Palette);slider.setRange(0,100);slider.setValue(50);
    NumberInput number(content);number.setValue(30);
    QDial dial(content);dial.setValue(40);
    QDoubleSpinBox decimal(content);decimal.setValue(12.5);
    auto *editor=number.findChild<QLineEdit *>();QVERIFY(editor);
    const QList<QWidget *> controls{&choice,&slider,&number,&dial,&decimal};
    for(int i=0;i<controls.size();++i)controls[i]->setGeometry(20,10+55*i,220,44);
    area.show();area.activateWindow();QVERIFY(QTest::qWaitForWindowExposed(&area));
    auto *scroll=area.verticalScrollBar();
    QVERIFY(scroll->maximum()>0);
    auto *window=area.windowHandle();QVERIFY(window);
    RuntimeSmokeInput input(false);
    const auto send=[&](QWidget *underPointer,bool windowDelivery){
        const auto global=underPointer->mapToGlobal(underPointer->rect().center());
        if(windowDelivery){
            input.wheel(window,window->mapFromGlobal(global),QPoint(0,-120));
            return;
        }
        const auto local=underPointer->mapFromGlobal(global);
        QWheelEvent event(local,global,{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(underPointer,&event);
    };
    send(area.viewport(),false);
    const auto step=Theme::dp(Theme::wheelStep);
    QTRY_COMPARE(scroll->value(),step);
    for(bool viaWindow:{false,true})for(auto *control:QList<QWidget *>{&choice,&slider,editor,&dial,&decimal}){
        scroll->setValue(0);
        choice.setFocus();
        send(control,viaWindow);
        QTRY_COMPARE(scroll->value(),step);
        QCOMPARE(choice.currentIndex(),1);
        QCOMPARE(slider.value(),50);
        QCOMPARE(number.value(),30);
        QCOMPARE(dial.value(),40);
        QCOMPARE(decimal.value(),12.5);
    }
    scroll->setValue(0);
    QTest::mouseClick(editor,Qt::LeftButton);
    send(editor,true);
    QVERIFY(number.value()<30);
    QCOMPARE(scroll->value(),0);
    QVERIFY(input.wheelPreservedSystemCursor());
}

inline void verifyAdjustmentWheelRequiresClickedFocus(){
    QWidget host;host.resize(500,300);
    OptionSelect choice(&host);choice.addItems({"Automatic","Normal","Low"});choice.setGeometry(10,10,180,40);
    ScaleSlider slider(&host,ScaleSlider::Purpose::Palette);slider.setGeometry(10,70,300,40);slider.setRange(0,100);slider.setValue(50);
    NumberInput number(&host);number.setRange(1,65535);number.setValue(1080);number.setGeometry(10,130,100,40);
    host.show();host.activateWindow();QVERIFY(QTest::qWaitForWindowExposed(&host));
    const auto wheel=[](QWidget *target,QPoint point){
        QWheelEvent event(point,target->mapToGlobal(point),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(target,&event);
    };
    choice.setCurrentIndex(1);choice.setFocus();wheel(&choice,choice.rect().center());QCOMPARE(choice.currentIndex(),1);
    slider.setFocus();wheel(&slider,slider.rect().center());QCOMPARE(slider.value(),50);
    number.setFocus();wheel(&number,number.rect().center());QCOMPARE(number.value(),1080);
    QTest::mouseClick(&slider,Qt::LeftButton,Qt::NoModifier,slider.rect().center());
    const int clicked=slider.value();wheel(&slider,slider.rect().center());QVERIFY(slider.value()>clicked);
    const int changed=slider.value();wheel(&slider,QPoint(-5,-5));QCOMPARE(slider.value(),changed);
    QTest::mouseClick(&host,Qt::LeftButton,Qt::NoModifier,QPoint(450,250));
    QVERIFY(!slider.hasFocus());
    wheel(&slider,slider.rect().center());QCOMPARE(slider.value(),changed);
    auto *editor=number.findChild<QLineEdit *>();QVERIFY(editor);
    QTest::mouseClick(editor,Qt::LeftButton);wheel(&number,number.rect().center());QVERIFY(number.value()>1080);
    QTest::mouseClick(&host,Qt::LeftButton,Qt::NoModifier,QPoint(450,250));
    QVERIFY(!editor->hasFocus());
    const int saved=number.value();wheel(&number,number.rect().center());QCOMPARE(number.value(),saved);
    QTest::mouseClick(&choice,Qt::LeftButton);choice.hidePopup();
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    choice.setFocus(Qt::PopupFocusReason);wheel(&choice,choice.rect().center());QCOMPARE(choice.currentIndex(),0);
}
