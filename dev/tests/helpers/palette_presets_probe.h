void PalettePresetTests::palettePresetsKeepIndependentOrderedSlots(){
        auto settings=RuntimePaths::settings();
        const auto priorDay=settings.value("theme/lightColorPresets"),priorNight=settings.value("theme/darkColorPresets");
        const bool originalMode=Theme::dark;auto *owner=ThemeAppearance::instance();
        const auto originalColor=owner->primary(originalMode);const auto originalBrightness=owner->brightness(originalMode);
        const auto cleanup=qScopeGuard([&]{
            if(priorDay.isValid())settings.setValue("theme/lightColorPresets",priorDay);else settings.remove("theme/lightColorPresets");
            if(priorNight.isValid())settings.setValue("theme/darkColorPresets",priorNight);else settings.remove("theme/darkColorPresets");
            settings.sync();Theme::setDark(originalMode);owner->cancel(originalColor,originalBrightness);
        });
        settings.remove("theme/lightColorPresets");settings.remove("theme/darkColorPresets");settings.sync();
        const auto day=owner->colorPresets(false),night=owner->colorPresets(true);
        QCOMPARE(day.size(),5);QCOMPARE(day[0],ThemeAppearance::defaultPrimary(false));
        QCOMPARE(day[1],QColor("#499852"));QVERIFY(!day[2].isValid());QVERIFY(!day[3].isValid());QVERIFY(!day[4].isValid());
        QCOMPARE(night[0],QColor("#2690BD"));QCOMPARE(night[1],QColor("#62B451"));QVERIFY(!night[2].isValid());
        settings.setValue("theme/lightColorPresets",QStringList{"#112233","","#AABBCC",""});settings.sync();
        const auto migrated=owner->colorPresets(false);QCOMPARE(migrated.size(),5);
        QCOMPARE(migrated[0],QColor("#112233"));QCOMPARE(migrated[2],QColor("#AABBCC"));QVERIFY(!migrated[4].isValid());
        settings.remove("theme/lightColorPresets");settings.sync();
        Theme::setDark(false);owner->cancel(QColor("#106EBE"),ThemeAppearance::defaultBrightness(false));
        QWidget host;host.resize(700,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        ColorPalettePopup popup(&host);popup.toggleNear(&host);
        QTRY_VERIFY(QApplication::activePopupWidget());auto *menu=QApplication::activePopupWidget();
        auto *wheel=menu->findChild<ColorWheel *>("paletteWheel");auto *add=menu->findChild<QAction *>("palettePresetAdd");
        auto *hex=menu->findChild<QLineEdit *>("paletteHexInput");QVERIFY(wheel&&add&&hex);
        auto *panel=menu->findChild<QWidget *>("colorPalettePanel");QVERIFY(panel);
        auto *scroll=menu->findChild<QScrollArea *>();QVERIFY(scroll);
        const QPoint blank=scroll->viewport()->mapTo(menu,QPoint(Theme::dp(3),Theme::dp(3)));
        QPointer<QWidget> menuGuard=menu;
        QTest::mousePress(menu->windowHandle(),Qt::LeftButton,{},blank);
        QVERIFY(menuGuard&&menuGuard->isVisible());
        QTest::mouseRelease(menu->windowHandle(),Qt::LeftButton,{},blank);
        QVERIFY(menu->isVisible());QCOMPARE(QApplication::activePopupWidget(),menu);
        auto *first=dynamic_cast<ActionButton *>(menu->findChild<QWidget *>("palettePreset1Button"));
        auto *third=dynamic_cast<ActionButton *>(menu->findChild<QWidget *>("palettePreset3Button"));QVERIFY(first&&third);
        QVERIFY(menu->findChild<QWidget *>("palettePreset5Button"));
        auto *addButton=menu->findChild<QWidget *>("palettePresetAddButton");QVERIFY(addButton);
        QCOMPARE(addButton->size(),QSize(Theme::dp(32),Theme::dp(32)));
        QCOMPARE(first->size(),QSize(Theme::dp(28),Theme::dp(28)));
        QVERIFY(first->geometry().center().x()>wheel->geometry().center().x());
        add->trigger();QCOMPARE(owner->colorPresets(false),day);
        bool duplicateToast=false;
        Surface *toastSurface=nullptr;
        for(auto *widget:QApplication::allWidgets())if(auto *label=qobject_cast<QLabel *>(widget))
            duplicateToast|=label->objectName()=="sharedToastText"&&label->text()==QString::fromUtf16(u"\u9884\u8bbe\u5df2\u5b58\u5728")&&label->isVisible();
        for(auto *widget:QApplication::allWidgets())if(widget->objectName()=="sharedToastSurface"&&widget->isVisible())
            toastSurface=dynamic_cast<Surface *>(widget);
        QVERIFY(duplicateToast);QVERIFY(menu->isVisible());
        QVERIFY(toastSurface);QCOMPARE(Surface::elevationStrength(toastSurface),1.5);
        const auto capture=qEnvironmentVariable("WIDGETS_PALETTE_TOAST_CAPTURE");
        if(!capture.isEmpty()){
            QDir().mkpath(capture);QCoreApplication::processEvents();
            QVERIFY((toastSurface->isWindow()?toastSurface->grab():host.grab()).save(capture+"/toast-day.png"));
        }
        Theme::setDark(true);QCOMPARE(Surface::elevationStrength(toastSurface),1.35);
        if(!capture.isEmpty()){
            QCoreApplication::processEvents();
            QVERIFY((toastSurface->isWindow()?toastSurface->grab():host.grab()).save(capture+"/toast-night.png"));
        }
        Theme::setDark(false);
        hex->setText("#ABC123");emit hex->textEdited(hex->text());add->trigger();
        QCOMPARE(owner->colorPresets(false)[2],QColor("#ABC123"));add->trigger();
        QVERIFY(!owner->colorPresets(false)[3].isValid());
        hex->setText("#112233");emit hex->textEdited(hex->text());add->trigger();
        hex->setText("#334455");emit hex->textEdited(hex->text());add->trigger();
        hex->setText("#667788");emit hex->textEdited(hex->text());add->trigger();
        QCOMPARE(owner->colorPresets(false)[3],QColor("#112233"));
        QCOMPARE(owner->colorPresets(false)[4],QColor("#334455"));
        bool fullToast=false;
        for(auto *widget:QApplication::allWidgets())if(auto *label=qobject_cast<QLabel *>(widget))
            fullToast|=label->objectName()=="sharedToastText"&&label->text()==QString::fromUtf16(u"\u69fd\u4f4d\u5df2\u6ee1\uff0c\u53ef\u53f3\u952e\u5220\u9664")&&label->isVisible();
        QVERIFY(fullToast);
        const auto context=[&](ActionButton *button,int row){
            QPointer<QWidget> parent=button->window();
            QTest::mouseClick(button,Qt::RightButton,{},button->rect().center());
            QContextMenuEvent event(QContextMenuEvent::Mouse,button->rect().center(),button->mapToGlobal(button->rect().center()));
            QApplication::sendEvent(button,&event);
            QTRY_VERIFY(QApplication::activePopupWidget() && QApplication::activePopupWidget()->objectName()=="palettePresetContextMenu");
            auto *child=dynamic_cast<AppMenu *>(QApplication::activePopupWidget());
            QVERIFY(child && child->parentMenu() && parent && parent->isVisible());
            const QRect childBody(child->mapToGlobal(child->bodyRect().topLeft()),child->bodyRect().size());
            auto *parentMenu=dynamic_cast<AppMenu *>(parent.data());QVERIFY(parentMenu);
            const QRect parentBody(parentMenu->mapToGlobal(parentMenu->bodyRect().topLeft()),parentMenu->bodyRect().size());
            QVERIFY(childBody.intersects(parentBody));
            QVERIFY((childBody.topLeft()-button->mapToGlobal(button->rect().center())).manhattanLength()<=Theme::dp(4));
            auto *action=child->actions().at(row);
            QTest::mouseClick(child->windowHandle(),Qt::LeftButton,{},child->actionGeometry(action).center());
            QTRY_VERIFY(parent && parent->isVisible() && QApplication::activePopupWidget()==parent);
        };
        const auto previewBeforeContext=hex->text();
        context(third,0);
        QCOMPARE(hex->text(),previewBeforeContext);
        QVERIFY(!owner->colorPresets(false)[2].isValid());QCOMPARE(owner->colorPresets(false)[3],QColor("#112233"));
        if(!QApplication::activePopupWidget())popup.toggleNear(&host);
        QTRY_VERIFY(QApplication::activePopupWidget());menu=QApplication::activePopupWidget();
        add=menu->findChild<QAction *>("palettePresetAdd");first=dynamic_cast<ActionButton *>(menu->findChild<QWidget *>("palettePreset1Button"));
        hex=menu->findChild<QLineEdit *>("paletteHexInput");QVERIFY(add&&first&&hex);
        hex->setText("#667788");emit hex->textEdited(hex->text());
        add->trigger();QCOMPARE(owner->colorPresets(false)[2],QColor("#667788"));
        first->click();QTRY_COMPARE(Theme::accent,ThemeAppearance::defaultPrimary(false));
        menu->findChild<QAction *>("cancelPalette")->trigger();QTRY_VERIFY(!QApplication::activePopupWidget());
        QCOMPARE(owner->colorPresets(false)[2],QColor("#667788"));QCOMPARE(owner->colorPresets(true),night);
        Theme::setDark(true);popup.toggleNear(&host);QTRY_VERIFY(QApplication::activePopupWidget());
        menu=QApplication::activePopupWidget();
        auto *nightFirst=dynamic_cast<ActionButton *>(menu->findChild<QWidget *>("palettePreset1Button"));QVERIFY(nightFirst);
        context(nightFirst,1);QCOMPARE(owner->colorPresets(true),QList<QColor>({QColor(),QColor(),QColor(),QColor(),QColor()}));
        QCOMPARE(owner->colorPresets(false)[2],QColor("#667788"));
        if(QApplication::activePopupWidget())QApplication::activePopupWidget()->close();
        QTRY_VERIFY(!QApplication::activePopupWidget());
        for(int repeat=0;repeat<3;++repeat){
            popup.toggleNear(&host);QTRY_VERIFY(QApplication::activePopupWidget());
            auto *parent=dynamic_cast<AppMenu *>(QApplication::activePopupWidget());QVERIFY(parent);
            auto *slot=parent->findChild<QWidget *>("palettePreset1Button");QVERIFY(slot);
            QContextMenuEvent event(QContextMenuEvent::Mouse,slot->rect().center(),slot->mapToGlobal(slot->rect().center()));
            QApplication::sendEvent(slot,&event);
            QTRY_VERIFY(QApplication::activePopupWidget() && QApplication::activePopupWidget()->objectName()=="palettePresetContextMenu");
            parent->close();QTRY_VERIFY(!QApplication::activePopupWidget());
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
        owner->setColorPresets(false,{QColor(),QColor(),QColor(),QColor(),QColor()});
        settings.sync();QCOMPARE(owner->colorPresets(false),QList<QColor>({QColor(),QColor(),QColor(),QColor(),QColor()}));
        QCOMPARE(owner->colorPresets(true),QList<QColor>({QColor(),QColor(),QColor(),QColor(),QColor()}));
    }
