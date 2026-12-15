#pragma once

inline void verifyCardHoverElevationInBothThemes(){
    const bool oldDark=Theme::dark;
    const auto restore=qScopeGuard([oldDark]{Theme::setDark(oldDark);});
    QWidget host;
    Surface card(Surface::Kind::Settings,&host);
    card.setInteractive(true);
    for(bool perspective:{false,true}){
        card.setPerspectiveEnabled(perspective);
        QEvent enter(QEvent::Enter),leave(QEvent::Leave);
        QApplication::sendEvent(&card,&enter);
        for(bool dark:{false,true}){
            Theme::setDark(dark);
            QCOMPARE(Surface::elevationStrength(&card),1.8);
        }
        QApplication::sendEvent(&card,&leave);
        QCOMPARE(Surface::elevationStrength(&card),1.0);
    }
}

inline void verifyConsoleDisclosureInScrollHost(){
    for(const QSize size:{QSize(760,500),QSize(1024,720),QSize(640,360)}){
        QScrollArea scroll;
        scroll.setWidgetResizable(true);
        auto *page=new ConsolePage;
        scroll.setWidget(page);
        scroll.resize(size);
        scroll.show();
        QVERIFY(QTest::qWaitForWindowExposed(&scroll));
        auto *overview=page->findChild<QWidget *>("consoleOverviewCards");QVERIFY(overview);
        auto *button=page->findChild<QAbstractButton *>("consoleGroup1");QVERIFY(button);
        auto *first=page->findChild<QWidget *>("consoleGroupSurface0");QVERIFY(first);
        auto *table=page->findChild<FileTable *>("consoleGroupTable1");QVERIFY(table);
        auto *section=table->parentWidget();
        QCoreApplication::processEvents();
        const auto overviewGeometry=overview->geometry(),firstGeometry=first->geometry();
        auto *left=overview->layout()->itemAt(0)->widget(),*right=overview->layout()->itemAt(2)->widget();
        QVERIFY(left&&right);
        QCOMPARE(first->mapTo(page,QPoint()).x(),left->mapTo(page,QPoint()).x());
        QCOMPARE(first->mapTo(page,QPoint()).x()+first->width(),right->mapTo(page,QPoint()).x()+right->width());
        const auto firstViewport=first->mapTo(scroll.viewport(),QPoint());
        const int scrollValue=scroll.verticalScrollBar()->value();
        const auto stable=[&]{
            return overview->geometry()==overviewGeometry && first->geometry()==firstGeometry &&
                first->mapTo(scroll.viewport(),QPoint())==firstViewport && scroll.verticalScrollBar()->value()==scrollValue;
        };
        const auto motion=[&]{return section->findChild<QVariantAnimation *>("surfaceSectionMotion");};
        button->click();
        QVERIFY(motion());
        motion()->setCurrentTime(motion()->duration()/2);
        const int midHeight=section->height();
        QVERIFY(midHeight>0&&midHeight<motion()->endValue().toInt());
        QVERIFY(stable());
        button->click();
        QVERIFY(motion());
        QCOMPARE(motion()->startValue().toInt(),midHeight);
        page->hide();
        QVERIFY(section->isHidden());
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QVERIFY(!motion());
        page->show();
        for(int i=0;i<3;++i){
            button->click();
            QTRY_VERIFY(!motion());
            QVERIFY(stable());
            button->click();
            QTRY_VERIFY(!motion());
            QVERIFY(section->isHidden());
            QVERIFY(stable());
        }
    }
}
