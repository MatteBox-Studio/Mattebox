#include <QWidgetAction>
#include "generated_application_info.h"
#include <QActionEvent>
#include <QtTest>
#include <QThreadPool>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QFile>
#include <QDirIterator>
#include <QWindow>
#include <QThread>
#include <QTimer>
#include <QVariantAnimation>
#include <QLayout>
#include <QLibrary>
#include <QLineEdit>
#include <QScrollArea>
#include <QScreen>
#include <QVBoxLayout>
#include "ui/controls/color_palette_popup.h"
#include "ui/controls/file_table.h"
#include "ui/models/file_model.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <miniz.h>
#include <QDesktopServices>
#include <QStandardPaths>
#include <QtCore/qscopeguard.h>
#include "ui/theme/theme.h"
#include "ui/theme/icons.h"
#include <algorithm>
#include "ui/controls/title_menu_bar.h"
#include "ui/controls/action_button.h"
#include "ui/controls/segmented_control.h"
#include "ui/controls/image_view.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/check_box.h"
#include "ui/windows/template_window.h"
#include "windowing/title_bar.h"
#include "windowing/window_shadow_policy.h"
#include "runtime/log_export.h"
#include "runtime/file_reveal.h"
#include "runtime/file_shell_commands.h"
#include "runtime/runtime_log.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/controls/title_tab_bar.h"
#include "runtime/background_process.h"
#include <QProcess>
#include <memory>
#include <vector>
#include <csignal>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include "runtime/runtime_paths.h"
#include "runtime/folder_tab_cache.h"
#include "ui/controls/file_browser.h"
#include "ui/pages/files_page.h"
#include "helpers/menu_show_probe.h"

class DirectoryReceiver final : public QObject {
    Q_OBJECT
public:
    QUrl opened;
public slots:
    void receive(const QUrl &url){opened=url;}
};

class CaptionMoveReceiver final : public QObject {
    Q_OBJECT
public:
    int calls=0;
public slots:
    bool startSystemMove(){++calls;return true;}
};

class NativeTitleMoveProbe final : public FramelessWindow {
public:
    using FramelessWindow::nativeEvent;
};

class TitleMenuTest final : public QObject {
    Q_OBJECT
    void settleRootTransactions(){
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
        if(auto *pool=qApp->findChild<QThreadPool *>("tabManifestWorker"))QVERIFY(pool->waitForDone(10000));
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
    }
private slots:
    void maximizedNativeAndDeferredMovesKeepTheVisibleTitlePressHeight(){
#ifndef Q_OS_WIN
        QSKIP("Windows native restore anchor protocol");
#else
        NativeTitleMoveProbe window;window.resize(700,480);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        CaptionMoveReceiver receiver;
        window.windowHandle()->setProperty("qwk-system-move-handler",QVariant::fromValue<QObject *>(&receiver));
        const auto hwnd=reinterpret_cast<HWND>(window.winId());
        for(bool nativeCaption:{false,true})for(int pressY:{10,20,30}){
            window.showMaximized();QTRY_VERIFY(window.isMaximized());
            const auto press=window.titleBar()->mapToGlobal(QPoint(150,pressY));
            const auto ratio=window.devicePixelRatioF();
            if(nativeCaption){
                RECT bounds={};QVERIFY(GetWindowRect(hwnd,&bounds));
                const auto local=window.mapFromGlobal(press);
                MSG down={};down.hwnd=hwnd;down.message=WM_NCLBUTTONDOWN;down.wParam=HTCAPTION;
                down.lParam=MAKELPARAM(bounds.left+qRound(local.x()*ratio),bounds.top+qRound(local.y()*ratio));
                qintptr result=0;window.nativeEvent(QByteArrayLiteral("windows_generic_MSG"),&down,&result);
            }else QVERIFY(window.beginTitleCommandMove(press));
            window.showNormal();QTRY_VERIFY(!window.isMaximized());
            RECT proposal={100,80,975,680};const auto size=QSize(proposal.right-proposal.left,proposal.bottom-proposal.top);
            MSG moving={};moving.hwnd=hwnd;moving.message=WM_MOVING;
            moving.pt={500,420};moving.lParam=reinterpret_cast<LPARAM>(&proposal);
            qintptr result=0;window.nativeEvent(QByteArrayLiteral("windows_generic_MSG"),&moving,&result);
            QVERIFY(qAbs(proposal.top-(420-qRound(pressY*ratio)))<=1);
            QCOMPARE(proposal.left,LONG(100));QCOMPARE(QSize(proposal.right-proposal.left,proposal.bottom-proposal.top),size);
            MSG end={};end.hwnd=hwnd;
            end.message=pressY==10?WM_EXITSIZEMOVE:pressY==20?WM_CANCELMODE:(nativeCaption?WM_NCLBUTTONUP:WM_LBUTTONUP);
            window.nativeEvent(QByteArrayLiteral("windows_generic_MSG"),&end,&result);
            RECT ordinary={100,80,975,680};moving.lParam=reinterpret_cast<LPARAM>(&ordinary);
            window.nativeEvent(QByteArrayLiteral("windows_generic_MSG"),&moving,&result);
            QCOMPARE(ordinary.top,LONG(80));
        }
#endif
    }
    void systemCaptionCommandsHaveNoTipsInEitherState(){
        TitleBar bar;
        for(bool maximized:{false,true}){
            bar.setMaximized(maximized);
            for(const auto *name:{"MinimizeWindowButton","MaximizeWindowButton","CloseWindowButton"}){
                auto *button=bar.findChild<QAbstractButton *>(name);QVERIFY(button);
                QVERIFY(button->toolTip().isEmpty());QVERIFY(!button->accessibleName().isEmpty());
            }
        }
    }
    void captionPaintRejectsStaleNativeEnterPosition(){
        TemplateWindow window;window.resize(1000,650);window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        for(const auto &name:{"MinimizeWindowButton","MaximizeWindowButton","CloseWindowButton"}){
            auto *button=window.findChild<QAbstractButton *>(name);QVERIFY(button);
            QVERIFY(!button->rect().contains(button->mapFromGlobal(QCursor::pos())));
            button->setAttribute(Qt::WA_UnderMouse,false);button->setDown(false);
            const auto neutral=button->grab().toImage();
            const auto point=button->rect().center();
            QEnterEvent stale(point,point,button->mapToGlobal(point));QCoreApplication::sendEvent(button,&stale);
            button->setAttribute(Qt::WA_UnderMouse,true);
            QCOMPARE(button->grab().toImage(),neutral);
        }
    }
    void captionTransientStateCannotSurviveWindowSuspension(){
        for(const auto type:{QEvent::Hide,QEvent::WindowDeactivate,QEvent::WindowStateChange}){
            TemplateWindow window;window.resize(1000,650);window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            for(const auto &name:{"MinimizeWindowButton","MaximizeWindowButton","CloseWindowButton"}){
                auto *button=window.findChild<QAbstractButton *>(name);QVERIFY(button);
                button->setAttribute(Qt::WA_UnderMouse,true);button->setDown(true);
                QEvent suspend(type);QCoreApplication::sendEvent(&window,&suspend);
                QVERIFY2(!button->underMouse(),name);QVERIFY2(!button->isDown(),name);
            }
        }
    }
    void embeddedPaletteRemainsAnchoredAndScreenBoundedDuringLiveZoom(){
        const int previous=Theme::scalePercent();Theme::setScalePercent(100);
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        QWidget host;auto *layout=new QVBoxLayout(&host);QAction command("Palette",&host);
        auto *anchor=new ActionButton(&command,{},0,&host);layout->addWidget(anchor,0,Qt::AlignLeft);layout->addStretch();
        host.resize(960,720);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        ColorPalettePopup popup;popup.toggleNear(anchor);
        QPointer<AppMenu> menu=dynamic_cast<AppMenu *>(host.findChild<QMenu *>("colorPalettePopup"));QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        auto *viewport=menu->findChild<QScrollArea *>();QVERIFY(viewport);const auto initial=menu->size();
        for(int scale:{200,85,175,100}){
            Theme::setScalePercent(scale);
            QTRY_VERIFY(menu->screen()->availableGeometry().contains(menu->geometry()));
            qInfo()<<"live-palette-geometry"<<scale<<menu->size()<<menu->bodyRect()
                   <<QRect(viewport->mapTo(menu,QPoint()),viewport->size())<<viewport->minimumSize()<<viewport->maximumSize();
            QTRY_VERIFY(menu->bodyRect().contains(QRect(viewport->mapTo(menu,QPoint()),viewport->size())));
        }
        QTRY_COMPARE(menu->size(),initial);menu->close();QTRY_VERIFY(menu.isNull());
    }
    void outsidePopupPressStartsTheFirstNativeListDrag(){
#ifndef Q_OS_LINUX
        QSKIP("Linux popup grab handoff; Windows keeps native replay");
#else
        if(QGuiApplication::platformName()!="xcb"||qEnvironmentVariable("WIDGETS_OWNED_XEPHYR_PID").isEmpty())
            QSKIP("Requires the owned input-isolated X11 desktop");
        QLibrary x11("libX11.so.6"),xtst("libXtst.so.6");
        auto open=reinterpret_cast<void *(*)(const char *)>(x11.resolve("XOpenDisplay"));
        auto close=reinterpret_cast<int (*)(void *)>(x11.resolve("XCloseDisplay"));
        auto sync=reinterpret_cast<int (*)(void *,int)>(x11.resolve("XSync"));
        auto motion=reinterpret_cast<int (*)(void *,int,int,int,unsigned long)>(xtst.resolve("XTestFakeMotionEvent"));
        auto button=reinterpret_cast<int (*)(void *,unsigned int,int,unsigned long)>(xtst.resolve("XTestFakeButtonEvent"));
        QVERIFY(open&&close&&sync&&motion&&button);
        void *display=open(nullptr);QVERIFY(display);
        const auto cleanup=qScopeGuard([&]{button(display,1,0,0);sync(display,0);close(display);});
        FileModel model;FileTable table(&model);table.resize(1000,500);table.move(60,60);table.show();
        QVERIFY(QTest::qWaitForWindowExposed(&table));
        auto *viewport=table.viewport();
        const QPoint start(viewport->width()-80,viewport->height()-30),end(100,90);
        QVERIFY(!table.indexAt(start).isValid());
        const auto move=[&](QPoint point){
            const QPoint global=viewport->mapToGlobal(point);
            motion(display,-1,global.x(),global.y(),0);sync(display,0);QTest::qWait(50);
        };
        const auto press=[&](bool down){button(display,1,int(down),0);sync(display,0);QTest::qWait(50);};
        // Both a context popup and a nested popup must hand off the original press.
        for(bool nested:{false,true}){
            table.clearSelection();AppMenu menu(&table);menu.addAction("Command");
            AppMenu *child=nested?menu.addSubMenu("Nested"):nullptr;
            menu.popup(viewport->mapToGlobal(QPoint(60,50)));
            QTRY_VERIFY(menu.isVisible());
            if(child){child->addAction("Child");child->popup(viewport->mapToGlobal(QPoint(300,50)));QTRY_VERIFY(child->isVisible());}
            move(start);press(true);QTRY_VERIFY(!menu.isVisible());move(end);
            auto *band=viewport->findChild<QWidget *>("sharedSelectionBand");
            QVERIFY2(band&&band->isVisible(),"First outside press was consumed instead of starting selection");
            QVERIFY(!table.selectedSourceRows().isEmpty());
            press(false);QVERIFY(!viewport->findChild<QWidget *>("sharedSelectionBand"));
        }
        QLineEdit field(viewport);field.setGeometry(40,viewport->height()-70,400,40);
        field.setText("Select this text after a popup closes");field.show();
        AppMenu textMenu(&table);textMenu.addAction("Command");
        textMenu.popup(viewport->mapToGlobal(QPoint(600,50)));QTRY_VERIFY(textMenu.isVisible());
        move(field.mapTo(viewport,QPoint(field.width()-5,field.height()/2)));press(true);
        QTRY_VERIFY(!textMenu.isVisible());
        move(field.mapTo(viewport,QPoint(5,field.height()/2)));
        QVERIFY2(!field.selectedText().isEmpty(),"Popup dismissal consumed the first text selection press");
        press(false);
#endif
    }
    void popupOutsideCaptionPressStartsTheFirstDrag(){
        TemplateWindow window;window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        for(auto *button:{window.titleBar()->minimizeButton,window.titleBar()->maximizeButton,
                          window.titleBar()->closeButton,window.titleBar()->paletteButton})
            QVERIFY(!window.isTitleCaption(button->mapToGlobal(button->rect().center())));
        QVERIFY(!window.isTitleCaption(window.mapToGlobal(QPoint(window.width()/2,window.height()-30))));
        CaptionMoveReceiver receiver;
        window.windowHandle()->setProperty("qwk-system-move-handler",QVariant::fromValue<QObject *>(&receiver));
        for(const char *name:{"updateTitleMenuButton","settingsTitleMenuButton","PaletteWindowButton"}){
            auto *button=window.findChild<QAbstractButton *>(name);QVERIFY(button);
            QTest::mouseClick(window.windowHandle(),Qt::LeftButton,{},button->mapTo(&window,button->rect().center()));
            QTRY_VERIFY(QApplication::activePopupWidget());
            auto *popup=QApplication::activePopupWidget();
            const QPoint global=window.titleBar()->mapToGlobal(QPoint(window.titleBar()->width()/2,window.titleBar()->height()/2));
            QMouseEvent press(QEvent::MouseButtonPress,QPointF(popup->mapFromGlobal(global)),QPointF(global),
                Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            const int before=receiver.calls;QCoreApplication::sendEvent(popup,&press);
            QCOMPARE(receiver.calls,before+1);QVERIFY(!QApplication::activePopupWidget());
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
        window.windowHandle()->setProperty("qwk-system-move-handler",QVariant());
    }
    void captionAndNavigationKeepNeutralNightText(){
        const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true}){
            Theme::setDark(night);
            QCOMPARE(Theme::navigationTextColor(true),Theme::filledButtonTextColor(night?Theme::navigationFill(true,false,false):Theme::accent));
            QCOMPARE(Theme::navigationTextColor(false),Theme::text);
            if(night)QCOMPARE(Theme::titleTextColor("caption"),Theme::text);
            QCOMPARE(Theme::font(13).weight(),QFont::Normal);
        }
    }
    void titleMenusUseFullTitleBarHitHeight(){
        const int previous=Theme::scalePercent();
        TemplateWindow window;
        for(int scale:{85,100,125,150,200}){
            Theme::setScalePercent(scale);
            auto *button=window.findChild<QAbstractButton *>("settingsTitleMenuButton");QVERIFY(button);
            QCOMPARE(button->height(),Theme::chromeHeight());
            auto *action=static_cast<ActionButton *>(button);
            QCOMPARE(action->visualRect().height(),qreal(Theme::titleMenuVisualHeight()));
            QCOMPARE(action->visualRect().center().y(),action->height()/2.0);
        }
        Theme::setScalePercent(previous);
    }
    void sharedInteractionRolesPreserveNightAndStrengthenDay(){
        const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        Theme::setDark(false);
        QVERIFY(Theme::buttonHoverColor().blue()>Theme::buttonHoverColor().red());
        QVERIFY(Theme::buttonHoverColor()!=Theme::buttonPressedColor());
        QVERIFY(Theme::navigationFill(true,false,false)!=Theme::navigationFill(true,true,false));
        QVERIFY(Theme::navigationFill(true,true,false)!=Theme::navigationFill(true,true,true));
        Theme::setDark(true);
        QVERIFY(Theme::buttonHoverColor()!=QColor("#363636"));
        QCOMPARE(Theme::buttonPressedColor(),Theme::pressed);
        QCOMPARE(Theme::navigationFill(true,false,false),Theme::accent.darker(120));
        QCOMPARE(Theme::navigationTextColor(true,true,false),Theme::filledButtonTextColor(Theme::navigationFill(true,true,false)));
        QVERIFY(Theme::navigationFill(true,false,false)!=Theme::selection);
        QVERIFY(Theme::relativeLuminance(Theme::selection)>Theme::relativeLuminance(QColor("#184567")));
        QVERIFY((Theme::relativeLuminance(Theme::text)+.05)/(Theme::relativeLuminance(Theme::selection)+.05)>=4.5);
    }
    void streamingSnapshotBoundsGrowthAndDetectsTruncation(){
        QTemporaryDir directory;QFile file(directory.filePath("growing.log"));
        QVERIFY(file.open(QIODevice::ReadWrite));QCOMPARE(file.write("abc"),qint64(3));
        LogExport::Snapshot snapshot{&file,file.size()};
        QCOMPARE(file.write("def"),qint64(3));QVERIFY(file.flush());
        char buffer[16]{};
        QCOMPARE(LogExport::readSnapshot(&snapshot,0,buffer,sizeof(buffer)),size_t(3));
        QCOMPARE(QByteArray(buffer,3),QByteArray("abc"));QVERIFY(!snapshot.failed);
        QCOMPARE(LogExport::readSnapshot(&snapshot,3,buffer,sizeof(buffer)),size_t(0));
        QVERIFY(!snapshot.failed);
        QVERIFY(file.resize(1));
        QCOMPARE(LogExport::readSnapshot(&snapshot,0,buffer,sizeof(buffer)),size_t(1));
        QVERIFY(snapshot.failed);
    }
    void renamedMenusKeepSharedSurface(){
        AppMenu menu;menu.setObjectName("independentAccessibleMenuId");menu.addAction("Shared item");
        menu.popup(QPoint(160,160));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        const auto image=menu.grab().toImage();QCOMPARE(image.pixelColor(0,0).alpha(),0);
        menu.hide();
    }
    void lateCommandRowsKeepTheirNativeActionGeometry(){
        AppMenu menu;
        auto *first=menu.addAction("First");
        menu.presentCommand(first);
        auto *retired=menu.addAction("Pending");
        menu.presentCommand(retired);
        auto *child=menu.addSubMenu("Pending submenu");
        auto *pending=child->menuAction();
        pending->setEnabled(false);
        auto *submenu=menu.presentCommand(pending);
        menu.popup(QPoint(100,100));
        QTRY_VERIFY(menu.isVisible());
        child->addAction("Discovered command");
        submenu->setEnabled(true);
        QVERIFY(submenu->isEnabled());
        auto *embeddedSubmenu=qobject_cast<QWidgetAction *>(submenu);
        QVERIFY(embeddedSubmenu&&embeddedSubmenu->defaultWidget()->isEnabled());
        retired->setVisible(false);
        menu.presentCommand(menu.addAction("Resolved"));
        menu.refreshContentLayout();
        QRect previous;
        int visible=0;
        for(auto *action:menu.actions()){
            auto *embedded=qobject_cast<QWidgetAction *>(action);
            if(!embedded||!embedded->isVisible()||!embedded->defaultWidget())continue;
            const auto rect=menu.actionGeometry(action);
            QCOMPARE(embedded->defaultWidget()->geometry(),rect);
            QVERIFY(!previous.intersects(rect));
            previous=rect;
            ++visible;
        }
        QCOMPARE(visible,3);
        menu.close();
    }
    void nativeActionChangesSynchronizeEmbeddedRowsWithoutCallerRefresh(){
        AppMenu menu;menu.addActionPair(menu.addAction("Copy"),menu.addAction("Paste"));
        menu.addActionPair(menu.addAction("Cut"),menu.addAction("Delete"));
        auto *native=menu.addAction("Pending native row");native->setVisible(false);
        auto *submenu=menu.addSubMenu("Open with");menu.presentCommand(submenu->menuAction());
        menu.presentCommand(menu.addAction("Properties"));
        const auto verify=[&]{
            QRect previous;
            for(auto *action:menu.actions())if(action->isVisible()){
                const auto bounds=menu.actionGeometry(action);if(bounds.isEmpty())continue;
                QVERIFY(!bounds.intersects(previous));previous=bounds;
                if(auto *entry=qobject_cast<QWidgetAction *>(action);entry&&entry->defaultWidget())
                    QCOMPARE(entry->defaultWidget()->geometry(),bounds);
            }
        };
        menu.popup(QPoint(120,120));verify();QVERIFY(QTest::qWaitForWindowExposed(&menu));
        for(int iteration=0;iteration<12;++iteration){
            native->setVisible(true);verify();native->setVisible(false);verify();
            auto *late=new QAction("Late native row",&menu);menu.insertAction(native,late);verify();
            menu.removeAction(late);delete late;verify();
        }
    }
    void removedSubmenuCannotResurrectItsEmbeddedRow(){
        AppMenu menu;auto *child=menu.addSubMenu("Open with");child->addAction("Application");
        auto *entry=qobject_cast<QWidgetAction *>(menu.presentCommand(child->menuAction()));QVERIFY(entry);
        menu.presentCommand(menu.addAction("Properties"));menu.popup({120,120});QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QPointer<QWidget> row=entry->defaultWidget();QVERIFY(row);QVERIFY(row->isVisibleTo(&menu));
        menu.removeAction(entry);QVERIFY(!row->isVisibleTo(&menu));
        entry->setEnabled(false);QVERIFY(!row->isVisibleTo(&menu));
        entry->setEnabled(true);QVERIFY(!row->isVisibleTo(&menu));
        menu.addAction(entry);QVERIFY(row->isVisibleTo(&menu));
        menu.clear();QVERIFY(row.isNull());
    }
    void commandRowsAreCompleteBeforeTheyEnterALiveMenu(){
        struct Admission final:QObject{
            bool saw=false,complete=true;
            bool eventFilter(QObject *,QEvent *event)override{
                if(event->type()==QEvent::ActionAdded)if(auto *entry=qobject_cast<QWidgetAction *>(static_cast<QActionEvent *>(event)->action())){
                    saw=true;complete&=entry->property("sharedCommandRow").toBool();
                }
                return false;
            }
        } probe;
        AppMenu menu;menu.addAction("Existing");menu.popup({120,120});QVERIFY(QTest::qWaitForWindowExposed(&menu));menu.installEventFilter(&probe);
        auto *child=menu.addSubMenu("Open with");child->addAction("Application");menu.presentCommand(child->menuAction());
        menu.presentCommand(menu.addAction("Properties"));
        QVERIFY(probe.saw);QVERIFY2(probe.complete,"Command rows must be configured before their live QAction admission");
    }
    void detachedOrdinaryCommandCannotReappearOnMetadataChange(){
        AppMenu menu;auto *command=menu.addAction("Delayed application");menu.presentCommand(command);
        auto *entry=qobject_cast<QWidgetAction *>(menu.actions().first());QVERIFY(entry);
        QPointer<QWidget> row=entry->defaultWidget();QVERIFY(row);
        menu.popup({120,120});QVERIFY(QTest::qWaitForWindowExposed(&menu));
        menu.removeAction(entry);command->setEnabled(false);command->setEnabled(true);
        QVERIFY(!row||row->isHidden());
    }
    void reorderedIconSubmenusKeepOneLayoutDuringDiscovery_data(){
        QTest::addColumn<int>("scale");QTest::addColumn<bool>("night");
        for(int scale:{100,125,150})for(bool night:{false,true})QTest::newRow(qPrintable(QString::number(scale)+QString::number(night)))<<scale<<night;
    }
    void reorderedIconSubmenusKeepOneLayoutDuringDiscovery(){
        QFETCH(int,scale);QFETCH(bool,night);const int previousScale=Theme::scalePercent();const bool previousNight=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);Theme::setDark(previousNight);});
        Theme::setScalePercent(scale);Theme::setDark(night);AppMenu menu;
        const auto command=[&](const QString &name){auto *action=menu.addAction(name);action->setObjectName(name);action->setIcon(Icons::glyph("link"));action->setProperty("glyph","link");return action;};
        menu.addActionPair(command("Copy"),command("Paste"));menu.addActionPair(command("Cut"),command("Delete"));
        menu.presentCommand(command("Copy path"));
        auto *child=menu.addSubMenu("Open with");child->menuAction()->setObjectName("open-with");child->menuAction()->setIcon(Icons::glyph("more"));
        auto *group=menu.presentCommand(child->menuAction());group->setEnabled(false);
        auto *divider=menu.addSeparator();
        for(const auto &name:QStringList{"7-Zip","Create sibling"}){
            auto *nested=menu.addSubMenu(name);nested->menuAction()->setObjectName(name);nested->menuAction()->setIcon(Icons::glyph("folder"));menu.presentCommand(nested->menuAction());
        }
        menu.addSeparator();
        menu.presentCommand(command("Properties"));menu.setRowOrder(menu.rowOrder(),[](const auto &){});menu.popup({120,120});QVERIFY(QTest::qWaitForWindowExposed(&menu));
        const auto verify=[&]{
            QRect previous;
            for(auto *action:menu.actions())if(action->isVisible()){
                const auto bounds=menu.actionGeometry(action);if(bounds.isEmpty())continue;QVERIFY(!bounds.intersects(previous));previous=bounds;
                if(auto *entry=qobject_cast<QWidgetAction *>(action);entry&&entry->defaultWidget()){
                    QCOMPARE(entry->defaultWidget()->geometry(),bounds);QVERIFY(entry->defaultWidget()->isVisibleTo(&menu));
                    for(auto *button:entry->defaultWidget()->findChildren<QAbstractButton *>()){
                        const QRect ink(button->mapTo(&menu,QPoint()),button->size());
                        QVERIFY2(bounds.contains(ink),qPrintable(QString("row=%1 button=%2 rowRect=%3,%4 %5x%6 buttonRect=%7,%8 %9x%10").arg(action->text(),button->text()).arg(bounds.x()).arg(bounds.y()).arg(bounds.width()).arg(bounds.height()).arg(ink.x()).arg(ink.y()).arg(ink.width()).arg(ink.height())));
                    }
                }
            }
        };
        for(int iteration=0;iteration<8;++iteration){
            child->clear();auto *nested=child->addSubMenu("Discovered application");child->presentCommand(nested->menuAction());
            group->setEnabled(true);auto order=menu.rowOrder();std::reverse(order.begin(),order.end());menu.setRowOrder(order,[](const auto &){});verify();
            group->setVisible(false);verify();group->setVisible(true);verify();QCoreApplication::processEvents();verify();
            ActionButton::setCommandPending(group,true);verify();ActionButton::setCommandPending(group,false);verify();
            divider->setVisible(false);verify();divider->setVisible(true);verify();
            for(auto *action:menu.actions())if(action->isVisible()&&!action->isSeparator()){
                menu.setActiveCommand(action);verify();
                if(auto *entry=qobject_cast<QWidgetAction *>(action))if(auto *button=entry->defaultWidget()->findChild<QAbstractButton *>()){
                    QTest::mouseMove(button,button->rect().center());QCoreApplication::processEvents();verify();
                }
            }
        }
        QVERIFY(menu.grab().save(QDir(QCoreApplication::applicationDirPath()).filePath(QString("menu-layout-%1-%2.png").arg(scale).arg(night))));
    }
    void menuGroupsUseSharedSpacing(){
        TitleMenuBar bar;
        QCOMPARE(bar.layout()->spacing(),Theme::dp(Theme::captionButtonSpacing));
        QAction action("Item");auto *button=bar.addMenu("sample","Sample",{&action});
        bar.resize(500,60);bar.show();QCoreApplication::processEvents();QCOMPARE(button->x(),0);
    }
    void submenuBodiesStayAdjacentAndFlipAtScreenEdge(){
        const int before=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(before);});
        for(int scale:{100,150})for(bool nearRight:{false,true}){
            Theme::setScalePercent(scale);AppMenu root;auto *child=root.addSubMenu("Nested");child->addAction("Item");
            const QRect available=QGuiApplication::primaryScreen()->availableGeometry();
            root.popup(QPoint(nearRight?available.right()-Theme::dp(210):available.left()+Theme::dp(50),available.top()+Theme::dp(50)));
            QVERIFY(QTest::qWaitForWindowExposed(&root));root.setActiveAction(child->menuAction());
            QTest::keyClick(&root,Qt::Key_Right);QTRY_VERIFY(child->isVisible());
            const QRect parentBody(root.mapToGlobal(root.bodyRect().topLeft()),root.bodyRect().size());
            const QRect childBody(child->mapToGlobal(child->bodyRect().topLeft()),child->bodyRect().size());
            const int gap=childBody.left()>parentBody.left()?childBody.left()-parentBody.right()-1:parentBody.left()-childBody.right()-1;
            QCOMPARE(gap,Theme::dp(4));QVERIFY(available.contains(childBody));
            if(nearRight)QVERIFY(childBody.right()<parentBody.left());
            root.close();
        }
    }
    void submenusKeepRootAnchorActive(){
        QAction action("Root");ActionButton button(&action,{},80);
        button.show();AppMenu root;root.setToggleAnchor(&button);
        auto *child=root.addSubMenu("Nested");child->addAction("Command");
        root.popup(QPoint(180,180));QVERIFY(QTest::qWaitForWindowExposed(&root));
        child->popup(QPoint(400,180));QVERIFY(QTest::qWaitForWindowExposed(child));
        // Root-popup activity is distinct from a genuine hover on the anchor.
        QTest::mouseMove(&root,root.bodyRect().center());
        QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(&button,&leave);
        const QPoint sample(button.width()/2,3);
        QCOMPARE(button.grab().toImage().pixelColor(sample).rgba(),Theme::buttonHoverColor().rgba());
        child->hide();QVERIFY(root.isVisible());
        QCOMPARE(button.grab().toImage().pixelColor(sample).rgba(),Theme::buttonHoverColor().rgba());
        root.hide();
        // The window manager may restore real hover when it releases the
        // popup grab. Isolate popup-active paint from that independent state.
        button.setAttribute(Qt::WA_UnderMouse,false);
        QVERIFY(button.grab().toImage().pixelColor(sample).rgba()!=Theme::buttonHoverColor().rgba());
    }
    void menusAppearWithoutNativeAnimation(){
        QApplication::setEffectEnabled(Qt::UI_AnimateMenu,true);
        QApplication::setEffectEnabled(Qt::UI_FadeMenu,true);
        AppMenu menu;
        QVERIFY(!QApplication::isEffectEnabled(Qt::UI_AnimateMenu));
        QVERIFY(!QApplication::isEffectEnabled(Qt::UI_FadeMenu));
        menu.addAction("Immediate item");menu.popup(QPoint(160,160));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QVERIFY(menu.windowHandle()->property("instantPopupSurface").toBool());
        QCOMPARE(menu.windowOpacity(),1.0);menu.hide();
    }
    void dayCaptionUsesSharedDarkerRole(){
        const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        Theme::setDark(false);
        QCOMPARE(Theme::titleTextColor("caption"),QColor("#090909"));
        AppMenu menu;
        QCOMPARE(menu.palette().color(QPalette::WindowText),Theme::menuEnabledTextColor());
        QCOMPARE(Theme::menuEnabledTextColor(),QColor("#040404"));
        TemplateWindow window;
        bool found=false;
        for(auto *widget:window.findChildren<QWidget *>())
            if(widget->property("themeTextRole").toString()=="caption"){
                QCOMPARE(widget->palette().color(QPalette::WindowText),Theme::titleTextColor("caption"));found=true;
            }
        QVERIFY(found);
    }
    void actionsUseExistingPageOwner(){
        TemplateWindow window;
        auto *notes=window.findChild<QAction *>("showReleaseNotes");QVERIFY(notes);
        auto *preferences=window.findChild<QAction *>("showPreferences");QVERIFY(preferences);
        QVERIFY(window.findChild<QAction *>("exportRuntimeLogs"));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *update=window.findChild<QAction *>("updateTitleMenu");
        QVERIFY(update);
        update->trigger();
        auto *popup=window.findChild<QMenu *>();
        QVERIFY(popup);
        QStringList names;
        for(auto *item:popup->actions())names.append(item->objectName());
        QCOMPARE(names,QStringList({"showReleaseNotes","exportRuntimeLogs","offlinePackageSeparator",
                                    "exportOfflinePackage","importOfflinePackage"}));
        QVERIFY(popup->actions().at(2)->isSeparator());
        popup->close();
        QVERIFY(window.findChild<QAction *>("createDesktopShortcut"));
        QVERIFY(window.findChild<QAction *>("clearTemporaryCaches"));
        QCOMPARE(window.findChildren<TitleMenuBar *>().size(),1);
        notes->trigger();QCOMPARE(window.currentPage(),int(SideNavigation::AboutPage));
        preferences->trigger();QCOMPARE(window.currentPage(),int(SideNavigation::LayoutPage));
    }
    void temporaryCacheMaintenanceUsesOneDialogAndSeparateDomains(){
        settleRootTransactions();if(QTest::currentTestFailed())return;
        QTemporaryDir root;QVERIFY(root.isValid());QString error;QVERIFY2(RuntimePaths::initialize(root.path(),false,&error),qPrintable(error));TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *action=window.findChild<QAction *>("clearTemporaryCaches");QVERIFY(action);action->trigger();
        auto *dialog=window.findChild<AppDialog *>();QVERIFY(dialog);auto *path=dialog->findChild<QWidget *>("temporaryCachePath");QVERIFY(path);
        QCOMPARE(path->property("text").toString(),QFileInfo(RuntimePaths::imageCacheDirectory()).absoluteDir().absolutePath());
        auto *images=dynamic_cast<CheckBox *>(dialog->findChild<QWidget *>("clearThumbnailCache"));auto *icons=dynamic_cast<CheckBox *>(dialog->findChild<QWidget *>("clearIconCache"));QVERIFY(images);QVERIFY(icons);QVERIFY(images->isChecked());QVERIFY(icons->isChecked());
        auto *group=dialog->findChild<QVBoxLayout *>("sharedDialogOptionGroup");QVERIFY(group);QCOMPARE(group->spacing(),0);
        QCOMPARE(icons->mapTo(dialog,QPoint()).y()-images->mapTo(dialog,QPoint(0,images->height())).y(),0);
        QTRY_VERIFY(!images->text().contains(QString::fromUtf16(u"\u6b63\u5728\u7edf\u8ba1")));QTRY_VERIFY(!icons->text().contains(QString::fromUtf16(u"\u6b63\u5728\u7edf\u8ba1")));
    }
    void releaseToggleHoverAndLifetime(){
        TitleMenuBar bar;
        QAction first("First",&bar),second("Second",&bar);
        auto *a=bar.addMenu("first","First",{&first});
        auto *b=bar.addMenu("second","Second",{&second});
        bar.show();QVERIFY(QTest::qWaitForWindowExposed(&bar));
        const auto point=[&](QWidget *item){return item->mapTo(&bar,item->rect().center());};
        QTest::mousePress(bar.windowHandle(),Qt::LeftButton,{},point(a));
        QVERIFY(!QApplication::activePopupWidget());
        QTest::mouseRelease(bar.windowHandle(),Qt::LeftButton,{},point(a));
        QTRY_VERIFY(QApplication::activePopupWidget());
        QPointer<QWidget> old=QApplication::activePopupWidget();
        QCOMPARE(old->objectName(),QString("firstTitleMenuButtonPopup"));
        const QPoint bGlobal=b->mapToGlobal(b->rect().center());
        QTest::mouseMove(old->windowHandle(),old->mapFromGlobal(bGlobal));
        QTRY_VERIFY(QApplication::activePopupWidget()&&QApplication::activePopupWidget()!=old);
        QCOMPARE(QApplication::activePopupWidget()->objectName(),QString("secondTitleMenuButtonPopup"));
        QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(b,&leave);
        const QPoint sample(b->width()/2,qRound(b->visualRect().top())+3);
        QCOMPARE(b->grab().toImage().pixelColor(sample).rgba(),Theme::buttonHoverColor().rgba());
        bar.closeMenu();QTRY_VERIFY(!QApplication::activePopupWidget());QTRY_VERIFY(old.isNull());
        QTest::mouseClick(bar.windowHandle(),Qt::LeftButton,{},point(a));
        QTRY_VERIFY(QApplication::activePopupWidget());
        QPointer<QWidget> active=QApplication::activePopupWidget();
        const auto outside=active->mapFromGlobal(a->mapToGlobal(a->rect().center()));
        QTest::mousePress(active->windowHandle(),Qt::LeftButton,{},outside);
        QTest::mouseRelease(bar.windowHandle(),Qt::LeftButton,{},point(a));
        QTRY_VERIFY(!QApplication::activePopupWidget());QTRY_VERIFY(active.isNull());
    }
    void draggingSuppressesMenuActivation(){
        TitleMenuBar bar;QAction action("Command",&bar);
        auto *button=bar.addMenu("drag","Drag",{&action});
        bar.resize(220,40);
        bar.show();QVERIFY(QTest::qWaitForWindowExposed(&bar));
        QSignalSpy move(&bar,&TitleMenuBar::windowMoveRequested);
        const QPoint start=button->mapTo(&bar,button->rect().center());
        QTest::mousePress(bar.windowHandle(),Qt::LeftButton,{},start);
        QTest::mouseMove(bar.windowHandle(),start+QPoint(QApplication::startDragDistance()+5,0));
        // A native move may return a late release after the button is re-armed.
        button->setDown(true);
        QTest::mouseRelease(bar.windowHandle(),Qt::LeftButton,{},start+QPoint(25,0));
        QCOMPARE(move.size(),1);QVERIFY(!QApplication::activePopupWidget());
        QCOMPARE(move.first().size(),1);
        QCOMPARE(move.first().at(0).toPoint(),bar.mapToGlobal(start));
        QTest::mouseClick(bar.windowHandle(),Qt::LeftButton,{},start);
        QTRY_VERIFY(QApplication::activePopupWidget());bar.closeMenu();
    }
    void titleDragThresholdUsesFiveUnscaledLogicalPixels(){
        const int previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,150,200}){
            Theme::setScalePercent(scale);
            TitleMenuBar bar;QAction action("Command",&bar);
            auto *button=bar.addMenu("boundary","Drag",{&action});
            bar.show();QVERIFY(QTest::qWaitForWindowExposed(&bar));
            QSignalSpy move(&bar,&TitleMenuBar::windowMoveRequested);
            const QPoint start=button->mapTo(&bar,button->rect().center());
            QTest::mousePress(bar.windowHandle(),Qt::LeftButton,{},start);
            QTest::mouseMove(bar.windowHandle(),start+QPoint(3,4));
            QCOMPARE(move.size(),0);
            QTest::mouseMove(bar.windowHandle(),start+QPoint(4,4));
            QCOMPARE(move.size(),1);
            QCOMPARE(move.first().at(0).toPoint(),bar.mapToGlobal(start));
            QTest::mouseRelease(bar.windowHandle(),Qt::LeftButton,{},start+QPoint(4,4));
            QVERIFY(!QApplication::activePopupWidget());
        }
    }
    void fractionalPressCoordinatesDoNotRoundTheThreshold(){
        TitleMenuBar bar;QAction action("Command",&bar);
        auto *button=bar.addMenu("fractional","Drag",{&action});
        bar.show();QVERIFY(QTest::qWaitForWindowExposed(&bar));
        QSignalSpy move(&bar,&TitleMenuBar::windowMoveRequested);
        const QPointF local=QPointF(button->rect().center())+QPointF(.25,.25);
        const QPointF global=QPointF(button->mapToGlobal(QPoint()))+local;
        QMouseEvent press(QEvent::MouseButtonPress,local,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QCoreApplication::sendEvent(button,&press);
        for(qreal delta:{5.,5.25}){
            const QPointF position=global+QPointF(delta,0);
            QMouseEvent motion(QEvent::MouseMove,position-QPointF(bar.mapToGlobal(QPoint())),position,
                               Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QCoreApplication::sendEvent(&bar,&motion);
            QCOMPARE(move.size(),delta==5.?0:1);
        }
        QMouseEvent release(QEvent::MouseButtonRelease,local,global,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QCoreApplication::sendEvent(button,&release);
        QVERIFY(!QApplication::activePopupWidget());
    }
    void exportStreamsLogsAndRejectsConcurrentWork(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
#ifdef Q_OS_WIN
        FramelessWindow shadowFixture;
#endif
        QWidget diagnosticWindow;diagnosticWindow.setWindowTitle("private-window-title");QWidget diagnosticShadow(&diagnosticWindow);diagnosticShadow.setObjectName("sharedSurfaceShadow");
        QFile file(directory.filePath("sample.log"));QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray content(180000,'x');QCOMPARE(file.write(content),qint64(content.size()));file.close();
        const auto backup=directory.filePath(".crf-replaced-12345678-1234-4567-89ab-123456789abc");
        QFile previous(backup);QVERIFY(previous.open(QIODevice::WriteOnly));previous.write("private previous content");previous.close();
        const auto history=directory.filePath(".crf-history-12345678-1234-4567-89ab-123456789abc");QVERIFY(QDir().mkpath(history));
        QFile nested(QDir(history).filePath("sample.log"));QVERIFY(nested.open(QIODevice::WriteOnly));nested.write("private undo data");nested.close();
        LogExport exporter;QSignalSpy done(&exporter,&LogExport::finished);
        const QString path=directory.filePath("export.zip");
        QVERIFY(exporter.start(path,{directory.path()}));
        QVERIFY(!exporter.start(directory.filePath("other.zip"),{}));
        QTRY_COMPARE(done.size(),1);QCOMPARE(done.first().at(1).toString(),QString());
        QFile output(path);QVERIFY(output.open(QIODevice::ReadOnly));const auto bytes=output.readAll();
        QVERIFY(bytes.startsWith("PK"));QVERIFY(bytes.size()<content.size()/10);
        mz_zip_archive archive{};QVERIFY(mz_zip_reader_init_mem(&archive,bytes.constData(),size_t(bytes.size()),0));
        QCOMPARE(mz_zip_reader_get_num_files(&archive),mz_uint(2));
        QByteArray restored(content.size(),Qt::Uninitialized);
        QVERIFY(mz_zip_reader_extract_file_to_mem(&archive,"logs/sample.log",restored.data(),size_t(restored.size()),0));
        QCOMPARE(restored,content);
        size_t size=0;
        void *metadata=mz_zip_reader_extract_file_to_heap(&archive,"support-info.txt",&size,0);QVERIFY(metadata);
        const QByteArray support(static_cast<char *>(metadata),qsizetype(size));
        mz_free(metadata);mz_zip_reader_end(&archive);
        QVERIFY(support.startsWith(QByteArray(ApplicationInfo::product)+" support information\n"));
        QVERIFY(support.contains(QByteArray("application: ")+ApplicationInfo::product+"\n"));
        QVERIFY(support.contains("os: "));QVERIFY(support.contains("kernel: "));QVERIFY(support.contains("qt: "));
        QVERIFY(support.contains("Display adapter device identifiers may be included"));
        QVERIFY(support.contains("Crash dumps and diagnostic stack records may contain sensitive process memory."));
        QByteArray resources;
        for(const auto &line:support.split('\n'))if(line.startsWith("resource_snapshot_json: "))resources=line.mid(QByteArray("resource_snapshot_json: ").size());
        const auto snapshot=QJsonDocument::fromJson(resources).object();
        QVERIFY(snapshot.contains("thumbnail_cache_bytes"));QVERIFY(snapshot.contains("image_preview_bytes"));
        QVERIFY(snapshot.contains("visible_image_backing_bytes"));QVERIFY(snapshot.contains("limitations"));
#ifdef Q_OS_WIN
        const auto heaps=snapshot.value("windows_heap").toObject();QVERIFY(heaps.contains("available"));
        if(heaps.value("available").toBool()){QVERIFY(heaps.contains("complete"));QVERIFY(heaps.contains("allocated_bytes"));}
        QVERIFY(support.contains("window_shadow_capabilities_json:"));
        QVERIFY(support.contains("\"system_candidate\":"));
        QVERIFY(support.contains("\"external_shadow\":"));
        QVERIFY(support.contains("\"shadow_pixels_verified\":false"));
        const auto jsonLine=[&](const QByteArray &prefix){for(const auto &line:support.split('\n'))if(line.startsWith(prefix))return line.mid(prefix.size());return QByteArray();};
        const auto facts=QJsonDocument::fromJson(jsonLine("window_shadow_capabilities_json: ")).object();
        QCOMPARE(facts.value("system_candidate").toBool(),systemShadowCandidate(windowShadowCapabilities()));
        const auto surfaces=QJsonDocument::fromJson(jsonLine("window_surfaces_json: ")).array();bool found=false;
        for(const auto &value:surfaces){const auto item=value.toObject();
            if(item.value("class").toString()=="FramelessWindow"&&item.value("handle").toString()==QString::number(quintptr(shadowFixture.internalWinId()),16)){
                QCOMPARE(item.value("external_shadow").toBool(),shadowFixture.externalWindowShadow());
                QVERIFY(!item.value("shadow_pixels_verified").toBool());found=true;break;
            }}
        QVERIFY(found);
#endif
        QVERIFY(!support.contains("user_name"));QVERIFY(!support.contains("private-window-title"));QVERIFY(support.contains("window_surfaces_json:"));QVERIFY(support.contains("surface-shadow"));
        QVERIFY(QFileInfo::exists(backup));QVERIFY(QFileInfo::exists(nested.fileName()));
        QTRY_VERIFY(exporter.findChildren<QThread *>().isEmpty());
    }
    void automaticExportAndFailureCleanup(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        LogExport exporter;QSignalSpy done(&exporter,&LogExport::finished);
        QVERIFY(exporter.startAutomatic(directory.path(),{}));QTRY_COMPARE(done.size(),1);
        const auto path=done.first().at(0).toString();QVERIFY(path.endsWith(".zip"));
        const QString stem=QString::fromLatin1(ApplicationInfo::product)+"-logs-"+QDate::currentDate().toString("yyyyMMdd");
        QCOMPARE(QFileInfo(path).fileName(),stem+".zip");
        QCOMPARE(done.first().at(1).toString(),QString());QVERIFY(QFileInfo::exists(path));
        QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        QVERIFY(exporter.startAutomatic(directory.path(),{}));QTRY_COMPARE(done.size(),2);
        QCOMPARE(QFileInfo(done.last().at(0).toString()).fileName(),stem+"-2.zip");
        QVERIFY(exporter.start(path,{}));QTRY_COMPARE(done.size(),3);
        QVERIFY(!done.last().at(1).toString().isEmpty());
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);original.close();
        QCOMPARE(QDir(directory.path()).entryList({"*.part"},QDir::Files|QDir::Hidden).size(),0);
    }
    void logRetentionExpiresOwnedEvidenceWithoutSweepingOtherFiles(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const QDateTime now(QDate(2026,10,31),QTime(12,0));
        const auto old=now.addSecs(-72*3600-1),recent=now.addSecs(-3600);
        const QStringList expired={"CRoundedFrame-crash-20261028_115959_42.dmp"};
        const QStringList protectedNames={"notes.log","another-app.dmp","diagnostic-2026-11-01.log",
            "CRoundedFrame-crash-20261030_120000_42.dmp","diagnostic-2026-99-99.log",
            "diagnostic-2026-10-28.log","runtime-2026-10-27.log","runtime.log.previous","crash.log"};
        for(const auto &name:expired+protectedNames+QStringList{"runtime.log","CRoundedFrame-crash-20261027_120000_99.dmp"}){
            QFile file(directory.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("evidence"),qint64(8));
            QVERIFY(file.flush());
            QVERIFY(file.setFileTime(name=="runtime.log"||name.endsWith("99.dmp")?recent:old,QFileDevice::FileModificationTime));
        }
        QCOMPARE(RuntimeLog::pruneExpired(directory.path(),now),expired.size());
        for(const auto &name:expired)QVERIFY2(!QFile::exists(directory.filePath(name)),qPrintable(name));
        for(const auto &name:protectedNames)QVERIFY2(QFile::exists(directory.filePath(name)),qPrintable(name));
        QVERIFY(QFile::exists(directory.filePath("runtime.log")));
        QVERIFY(QFile::exists(directory.filePath("CRoundedFrame-crash-20261027_120000_99.dmp")));
        QCOMPARE(RuntimeLog::pruneExpired(directory.path(),now),0);
    }
    void persistentRuntimeLogIsAvailableForExport(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QVERIFY(RuntimeLog::initialize(directory.path()));
        qInfo("diagnostic-export-fixture");RuntimeLog::shutdown();
        const auto name="runtime-"+QDate::currentDate().toString(Qt::ISODate)+".log";
        QFile file(directory.filePath(name));QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes=file.readAll();QVERIFY(bytes.contains("diagnostic-export-fixture"));
        QVERIFY(bytes.contains("pid="));QVERIFY(bytes.contains("runtime-session-start"));QVERIFY(bytes.contains("runtime-session-end clean=true"));
        file.close();LogExport exporter;QSignalSpy done(&exporter,&LogExport::finished);
        const auto archivePath=directory.filePath("export.zip");QVERIFY(exporter.start(archivePath,{directory.path()}));
        QTRY_COMPARE(done.size(),1);QCOMPARE(done.first().at(1).toString(),QString());
        QFile output(archivePath);QVERIFY(output.open(QIODevice::ReadOnly));const auto archiveBytes=output.readAll();
        mz_zip_archive archive{};QVERIFY(mz_zip_reader_init_mem(&archive,archiveBytes.constData(),size_t(archiveBytes.size()),0));
        const auto member=("logs/"+name).toUtf8();QByteArray restored(bytes.size(),Qt::Uninitialized);
        QVERIFY(mz_zip_reader_extract_file_to_mem(&archive,member.constData(),restored.data(),size_t(restored.size()),0));
        QCOMPARE(restored,bytes);mz_zip_reader_end(&archive);
    }
    void pageEntryPointsShareSidebarSelectionMotion(){
        TemplateWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *sidebar=window.findChild<SideNavigation *>();
        QVERIFY(sidebar);
        const auto motion=[&]{return sidebar->findChild<QVariantAnimation *>("navigationSelectionMotion");};
        auto *about=sidebar->findChild<QAbstractButton *>("navigationPage2");
        auto *settings=sidebar->findChild<QAbstractButton *>("navigationPage1");
        auto *files=sidebar->findChild<QAbstractButton *>("navigationPage0");
        auto *notes=window.findChild<QAction *>("showReleaseNotes");
        auto *preferences=window.findChild<QAction *>("showPreferences");
        QVERIFY(about&&settings&&files&&notes&&preferences);
        window.showPage(SideNavigation::FilesPage);
        notes->trigger();
        QCOMPARE(window.currentPage(),int(SideNavigation::AboutPage));
        QVERIFY(about->isChecked());
        auto *shared=motion();
        QVERIFY(shared);
        const auto from=files->mapTo(sidebar,files->rect().center());
        const auto to=about->mapTo(sidebar,about->rect().center());
        QVERIFY(to.y()>from.y());
        shared->setCurrentTime(0);
        const auto start=sidebar->grab().toImage();
        shared->setCurrentTime(36);
        const auto frame=sidebar->grab().toImage();
        const auto dpr=frame.devicePixelRatio();
        const int x=qRound((from.x()-files->width()/3.)*dpr);
        const int y=qRound((from.y()+(to.y()-from.y())*shared->currentValue().toReal())*dpr);
        const auto highlight=Theme::navigationFill(true,false,false).rgba();
        QVERIFY(start.pixelColor(x,y).rgba()!=highlight);
        QCOMPARE(frame.pixelColor(x,y).rgba(),highlight);
        QVERIFY(frame.pixelColor(x,qRound(from.y()*dpr)).rgba()!=highlight);
        preferences->trigger();
        QCOMPARE(motion(),shared);
        QCOMPARE(window.currentPage(),int(SideNavigation::LayoutPage));
        QVERIFY(settings->isChecked());
        QTest::mouseClick(about,Qt::LeftButton);
        QVERIFY(about->isChecked());
        QCOMPARE(window.currentPage(),int(SideNavigation::AboutPage));
        window.showPage(SideNavigation::FilesPage);
        QCOMPARE(sidebar->currentPage(),int(SideNavigation::FilesPage));
        QCOMPARE(motion(),shared);
        QTRY_VERIFY(!motion());
        notes->trigger();
        QVERIFY(motion());
        window.hide();
        QTRY_VERIFY(!motion());
        QVERIFY(about->isChecked());
    }
    void segmentsSlideAcrossIntermediatePositions(){
        SegmentedControl segments({"List","Tree","Tiles"});
        segments.show();
        QVERIFY(QTest::qWaitForWindowExposed(&segments));
        const auto motion=[&]{return segments.findChild<QVariantAnimation *>("segmentSelectionMotion");};
        QVERIFY(!motion());
        auto *first=segments.findChild<QAbstractButton *>("segment-0");
        auto *last=segments.findChild<QAbstractButton *>("segment-2");
        QVERIFY(first&&last);
        QSignalSpy activated(&segments,&SegmentedControl::activated);
        segments.setCurrentIndex(2);
        QCOMPARE(segments.currentIndex(),2);
        QVERIFY(activated.isEmpty());
        auto *shared=motion();
        QVERIFY(shared);
        shared->setCurrentTime(0);
        const auto start=segments.grab().toImage();
        shared->setCurrentTime(36);
        const auto frame=segments.grab().toImage();
        const qreal progress=shared->currentValue().toReal(),dpr=frame.devicePixelRatio();
        const QRect from=first->geometry(),to=last->geometry();
        const int x=qRound((from.center().x()*(1.-progress)+to.center().x()*progress)*dpr);
        const int y=qRound((from.top()+Theme::dp(3))*dpr);
        const auto highlight=Theme::primaryButtonFill(true,false,false).rgba();
        QVERIFY(start.pixelColor(x,y).rgba()!=highlight);
        QCOMPARE(frame.pixelColor(x,y).rgba(),highlight);
        QTest::keyClick(last,Qt::Key_Home);
        QCOMPARE(segments.currentIndex(),0);
        QCOMPARE(activated.size(),1);
        QCOMPARE(motion(),shared);
        QTest::mouseClick(last,Qt::LeftButton);
        QCOMPARE(segments.currentIndex(),2);
        QCOMPARE(activated.size(),2);
        QCOMPARE(motion(),shared);
        segments.hide();
        QTRY_VERIFY(!motion());
        QCOMPARE(segments.currentIndex(),2);
        segments.show();
        QVERIFY(QTest::qWaitForWindowExposed(&segments));
        QVERIFY(!motion());
        const auto settled=segments.grab().toImage();
        auto *middle=segments.findChild<QAbstractButton *>("segment-1");
        QVERIFY(middle);
        QCOMPARE(middle->x()-first->geometry().right()-1,Theme::dp(4));
        const auto gapPixel=[&](const QWidget *left,const QWidget *right,int offset){
            const qreal x=(left->geometry().right()+1+right->x())/2.;
            const qreal y=QRectF(left->geometry()).center().y()+Theme::dp(offset);
            return settled.pixelColor(qRound(x*settled.devicePixelRatio()),qRound(y*settled.devicePixelRatio()));
        };
        QVERIFY(gapPixel(first,middle,0)!=gapPixel(first,middle,-8));
        QCOMPARE(gapPixel(middle,last,0),gapPixel(middle,last,-8));
        const auto sample=(QPointF(last->geometry().center().x(),last->geometry().top()+Theme::dp(3))
                           *settled.devicePixelRatio()).toPoint();
        const auto settledFill=settled.pixelColor(sample).rgba();
        // The mouse click can leave the pointer over the selected segment.
        QVERIFY(settledFill==highlight||settledFill==Theme::primaryButtonFill(true,true,false).rgba());
    }
    void nightAccentInkAndAvatarBrushesFollowTheCurrentColor(){
        const bool previous=Theme::dark;
        const auto previousAccent=Theme::accent;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);Theme::accent=previousAccent;});
        for(const auto *name:{"#77ce5b","#2bb4df"}){
            const QColor accent(name);
            Theme::setDark(false);
            QCOMPARE(Theme::filledButtonTextColor(accent),QColor(Qt::black));
            QCOMPARE(Theme::avatarFaceBrush(QRectF(0,0,54,54),accent).color(),accent);
            Theme::setDark(true);
            Theme::accent=accent;
            const QColor expectedInk=accent==QColor("#77ce5b")?Qt::black:Qt::white;
            QCOMPARE(Theme::filledButtonTextColor(accent),expectedInk);
            QImage image(64,64,QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            const QRectF bounds(5,5,54,54);
            QPainter painter(&image);
            const auto outline=Theme::avatarOutlineBrush(bounds);
            for(const auto &stop:outline.gradient()->stops()){
                const auto edge=stop.second;
                QVERIFY(qAbs(edge.hsvHueF()-accent.hsvHueF())<.08);
                QVERIFY(edge.hsvSaturationF()>.12);
            }
            PixelPaint::circleSurfaceBrush(painter,bounds,Theme::avatarFaceBrush(bounds,accent),outline);
            painter.end();
            QVERIFY(qGray(image.pixel(20,20))>qGray(accent.rgb()));
            QVERIFY(qGray(image.pixel(44,44))<qGray(accent.rgb()));
            QVERIFY(qGray(image.pixel(32,5))>qGray(image.pixel(32,58)));
        }
        QCOMPARE(Theme::filledButtonTextColor(QColor("#b3b3b3")),QColor(Qt::white));
        for(const auto *name:{"#b4b4b4","#ffffff","#ffff00","#00ffff"})
            QCOMPARE(Theme::filledButtonTextColor(QColor(name)),QColor(Qt::black));
    }
    void panoramaUsesTheSharedMenuGlyphExtent(){
        const QVariantMap command{{"applicationCommand",true},{"glyph",QStringLiteral("restore")}};
        for(qreal dpr:{1.,1.25,2.}){
            const int slot=Theme::actionIconSize();
            const qreal side=Theme::menuGlyphExtent(slot);
            const QRect box(6,6,slot,slot);
            QImage panorama(QSize(48,48)*dpr,QImage::Format_ARGB32_Premultiplied);
            panorama.setDevicePixelRatio(dpr);
            panorama.fill(Qt::transparent);
            QImage menu=panorama;
            {QPainter painter(&panorama);Icons::shellCommandIcon(command).paint(&painter,box);}
            const auto center=QRectF(box).center();
            const QRectF bounds(center-QPointF(side/2,side/2),QSizeF(side,side));
            {QPainter painter(&menu);Icons::paint(painter,bounds,"restore",Theme::text,nullptr,true);}
            const auto windowInk=Icons::visibleArtwork(menu);
            QVERIFY(!windowInk.isNull());
            QCOMPARE(panorama,menu);
            for(const auto *glyph:{"copy","trash"}){
                menu.fill(Qt::transparent);
                {QPainter painter(&menu);Icons::paint(painter,bounds,QString::fromLatin1(glyph),Theme::text,nullptr,true);}
                const auto otherInk=Icons::visibleArtwork(menu);
                QVERIFY(windowInk.width()<=otherInk.width());
                QVERIFY(windowInk.height()<otherInk.height());
            }
        }
    }
    void uploadedAvatarFillsTheCircleUpToItsOutline(){
        const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        QAction action;
        QPixmap photograph(256,256);photograph.fill(Qt::white);
        action.setIcon(QIcon(photograph));
        ActionButton avatar(&action,{},0);
        avatar.setAvatarPresentation(true);
        for(bool night:{false,true}){
            Theme::setDark(night);
            const auto image=avatar.grab().toImage();
            const auto dpr=image.devicePixelRatio();
            const QPointF center=QRectF(avatar.rect()).center();
            const qreal top=center.y()-Theme::dp(54)/2.;
            QCOMPARE(image.pixelColor(qRound(center.x()*dpr),qRound((top+2)*dpr)),QColor(Qt::white));
        }
    }
    void avatarCropClipKeepsAntialiasedEdges(){
        ImageView view;
        view.resize(263,237);
        view.setAvatarCropEnabled(true);
        QImage source(320,180,QImage::Format_ARGB32_Premultiplied);
        source.fill(Qt::white);
        view.setImage(source);
        for(qreal dpr:{1.,1.25,2.}){
            QImage frame(view.size()*dpr,QImage::Format_ARGB32_Premultiplied);
            frame.setDevicePixelRatio(dpr);
            frame.fill(Qt::transparent);
            view.render(&frame,QPoint(),QRegion(),QWidget::DrawChildren);
            QCOMPARE(frame.pixelColor(0,0).alpha(),0);
            QCOMPARE(frame.pixelColor(frame.width()/2,frame.height()/2),QColor(Qt::white));
            int softEdges=0;
            for(int y=0;y<frame.height();++y){
                const auto *row=reinterpret_cast<const QRgb *>(frame.constScanLine(y));
                for(int x=0;x<frame.width();++x){
                    const int alpha=qAlpha(row[x]);
                    if(alpha>0&&alpha<255)++softEdges;
                }
            }
            QVERIFY(softEdges>50);
        }
        const auto result=view.croppedImage();
        QCOMPARE(result.size(),QSize(256,256));
        QCOMPARE(result.pixelColor(0,0),QColor(Qt::white));
    }
    void nightFlatCommandInkTracksPaintedFill(){
        const bool previousMode=Theme::dark;
        const auto previousAccent=Theme::accent;
        const auto restore=qScopeGuard([&]{Theme::setDark(previousMode);Theme::accent=previousAccent;});
        Theme::setDark(true);
        Theme::accent=QColor("#c0c0c0");
        QAction action(QStringLiteral("Sample"));
        ActionButton button(&action,QStringLiteral("check"),0,nullptr,ActionButton::Appearance::Primary);
        button.resize(button.sizeHint());
        for(bool active:{false,true}){
            button.setPopupActive(active);
            const auto image=button.grab().toImage();
            const auto fill=image.pixelColor(image.width()/2, image.height()/4);
            const auto expected=active?QColor(Qt::black):QColor(Qt::white);
            QCOMPARE(Theme::filledButtonTextColor(fill),expected);
            int ink=0;
            for(int y=image.height()/3;y<2*image.height()/3;++y){
                for(int x=image.width()/8;x<7*image.width()/8;++x){
                    const int gray=qGray(image.pixel(x,y));
                    if(active?gray<30:gray>230)++ink;
                }
            }
            QVERIFY(ink>3);
        }
    }
    void tabDetachDiagnosticsReachActualExport(){
        QTemporaryDir logs,files;QVERIFY(logs.isValid()&&files.isValid());
        QVERIFY(QDir(files.path()).mkdir("one"));QVERIFY(QDir(files.path()).mkdir("two"));
        QVERIFY(RuntimeLog::initialize(logs.path()));const auto cleanup=qScopeGuard([]{RuntimeLog::shutdown();});
        TemplateWindow window;window.resize(1000,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs);
        QVERIFY(tabs->open(files.filePath("one")));QVERIFY(tabs->open(files.filePath("two")));
        auto *bar=tabs->bar();const auto point=bar->tabRect(1).center();
        QContextMenuEvent context(QContextMenuEvent::Mouse,point,bar->mapToGlobal(point));QCoreApplication::sendEvent(bar,&context);
        auto *menu=window.findChild<QMenu *>("folderTabMenu");QVERIFY(menu);auto *action=menu->findChild<QAction *>("detachFolderTab");QVERIFY(action&&action->isEnabled());
        action->trigger();QTRY_COMPARE(tabs->count(),2);menu->close();RuntimeLog::shutdown();
        const auto name="runtime-"+QDate::currentDate().toString(Qt::ISODate)+".log";
        LogExport exporter;QSignalSpy done(&exporter,&LogExport::finished);const auto path=logs.filePath("export.zip");
        QVERIFY(exporter.start(path,{logs.path()}));QTRY_COMPARE(done.size(),1);QCOMPARE(done.first().at(1).toString(),QString());
        QFile output(path);QVERIFY(output.open(QIODevice::ReadOnly));const auto bytes=output.readAll();mz_zip_archive archive{};
        QVERIFY(mz_zip_reader_init_mem(&archive,bytes.constData(),size_t(bytes.size()),0));const auto member=("logs/"+name).toUtf8();
        const int index=mz_zip_reader_locate_file(&archive,member.constData(),nullptr,0);QVERIFY(index>=0);mz_zip_archive_file_stat stat{};QVERIFY(mz_zip_reader_file_stat(&archive,index,&stat));
        QByteArray log(qsizetype(stat.m_uncomp_size),Qt::Uninitialized);QVERIFY(mz_zip_reader_extract_to_mem(&archive,index,log.data(),size_t(log.size()),0));mz_zip_reader_end(&archive);
        QVERIFY(log.contains("folder-tab-detach id="));QVERIFY(log.contains("stage=admission"));QVERIFY(log.contains("stage=source"));
        QVERIFY(log.contains("selection-count="));QVERIFY(log.contains("stage=capture result=complete elapsed-ms="));
        QVERIFY(log.contains("stage=receipt result=success"));QVERIFY(log.contains("stage=commit result=closed"));
        QVERIFY(log.contains("folder-tab-detach-window stage=host result=success"));QVERIFY(!log.contains(files.path().toUtf8()));
    }
    void shellSubmenuDiagnosticsReachExportedArchive(){
        QTemporaryDir directory;QVERIFY(directory.isValid());QVERIFY(RuntimeLog::initialize(directory.path()));
        const auto cleanup=qScopeGuard([]{FileShellCommands::setSubmenuBackendForTesting({});RuntimeLog::shutdown();});
        FileShellCommands::setSubmenuBackendForTesting([](QVariantMap,const auto &,auto){return QVariantMap{{"ok",true},{"resolveMs",11},{"queryMs",22},{"walkMs",33},{"rows",QVariantList{}}};});
        QObject owner;bool completed=false;const QStringList group{QStringLiteral("diagnostic fixture")};
        const auto id=FileShellCommands::commandId("@group",group,{}).toUtf8();
        QVERIFY(FileShellCommands::resolveSubmenu({{"directory",directory.path()},{"paths",QStringList{}}},group,&owner,[&](QVariantList){completed=true;}));
        QTRY_VERIFY_WITH_TIMEOUT(completed,10000);RuntimeLog::shutdown();
        const auto name="runtime-"+QDate::currentDate().toString(Qt::ISODate)+".log";
        LogExport exporter;QSignalSpy done(&exporter,&LogExport::finished);const auto archivePath=directory.filePath("export.zip");
        QVERIFY(exporter.start(archivePath,{directory.path()}));QTRY_COMPARE(done.size(),1);QCOMPARE(done.first().at(1).toString(),QString());
        QFile output(archivePath);QVERIFY(output.open(QIODevice::ReadOnly));const auto data=output.readAll();mz_zip_archive archive{};
        QVERIFY(mz_zip_reader_init_mem(&archive,data.constData(),size_t(data.size()),0));const auto member=("logs/"+name).toUtf8();
        const int index=mz_zip_reader_locate_file(&archive,member.constData(),nullptr,0);QVERIFY(index>=0);mz_zip_archive_file_stat stat{};QVERIFY(mz_zip_reader_file_stat(&archive,index,&stat));
        QByteArray restored(qsizetype(stat.m_uncomp_size),Qt::Uninitialized);QVERIFY(mz_zip_reader_extract_to_mem(&archive,index,restored.data(),size_t(restored.size()),0));mz_zip_reader_end(&archive);
        QVERIFY(restored.contains("shell-submenu-admission"));QVERIFY(restored.contains("shell-submenu-result"));QVERIFY(restored.contains(id));
        QVERIFY(restored.contains("queue-ms"));QVERIFY(restored.contains("resolve-ms 11"));QVERIFY(restored.contains("query-ms 22"));QVERIFY(restored.contains("walk-ms 33"));
        QVERIFY(!restored.contains(directory.path().toUtf8()));
    }
    void realShellMenuDiagnosticsReachExportedArchive(){
#ifndef Q_OS_WIN
        QSKIP("Native Shell receipt requires Windows");
#else
        QTemporaryDir directory,files;QVERIFY(directory.isValid()&&files.isValid());QFile item(files.filePath("fixture.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        QVERIFY(RuntimeLog::initialize(directory.path()));const auto cleanup=qScopeGuard([]{RuntimeLog::shutdown();});
        TemplateWindow window;window.resize(1000,700);window.showPage(SideNavigation::FilesPage);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *view=browser->activeView();QTRY_VERIFY(view&&view->model()->rowCount(view->rootIndex())>0);browser->selectIds({files.filePath("fixture.txt")});
        MenuShowProbe probe;probe.owner=window.findChild<FilesPage *>();QVERIFY(probe.owner);probe.menuName="fileContextMenu";bool opened=false;
        probe.shown=[&](QMenu *menu){
            opened=true;
            QMetaObject::invokeMethod(menu,[menu]{
                auto *button=menu->findChild<QAbstractButton *>("deleteMenuSnapshotButton");
                if(button){
                    const auto center=button->rect().center();
                    const auto end=center+QPoint(3,1);
                    QTest::mousePress(button,Qt::LeftButton,Qt::NoModifier,center);
                    QMouseEvent move(QEvent::MouseMove,end,button->mapToGlobal(end),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
                    QCoreApplication::sendEvent(button,&move);
                    QTest::mouseRelease(button,Qt::LeftButton,Qt::NoModifier,end);
                }
                if(menu->isVisible())menu->close();
            },Qt::QueuedConnection);
        };qApp->installEventFilter(&probe);
        const auto unwatch=qScopeGuard([&]{qApp->removeEventFilter(&probe);});
        const auto index=view->model()->index(0,0,view->rootIndex());const auto point=view->visualRect(index).center();
        QContextMenuEvent event(QContextMenuEvent::Mouse,point,view->viewport()->mapToGlobal(point));QCoreApplication::sendEvent(view->viewport(),&event);QVERIFY(opened);
        RuntimeLog::shutdown();const auto name="runtime-"+QDate::currentDate().toString(Qt::ISODate)+".log";
        LogExport exporter;QSignalSpy done(&exporter,&LogExport::finished);const auto path=directory.filePath("export.zip");QVERIFY(exporter.start(path,{directory.path()}));QTRY_COMPARE(done.size(),1);QCOMPARE(done.first().at(1).toString(),QString());
        QFile output(path);QVERIFY(output.open(QIODevice::ReadOnly));const auto data=output.readAll();mz_zip_archive archive{};QVERIFY(mz_zip_reader_init_mem(&archive,data.constData(),size_t(data.size()),0));
        const auto member=("logs/"+name).toUtf8();const int indexZip=mz_zip_reader_locate_file(&archive,member.constData(),nullptr,0);QVERIFY(indexZip>=0);mz_zip_archive_file_stat stat{};QVERIFY(mz_zip_reader_file_stat(&archive,indexZip,&stat));
        QByteArray log(qsizetype(stat.m_uncomp_size),Qt::Uninitialized);QVERIFY(mz_zip_reader_extract_to_mem(&archive,indexZip,log.data(),size_t(log.size()),0));mz_zip_reader_end(&archive);
        QVERIFY(log.contains("shell-menu-snapshot"));QVERIFY(log.contains("selection-count"));
        const auto text=QString::fromUtf8(log);
        const auto request=QRegularExpression("file-context-menu requested-at (\\d+)").match(text);
        QVERIFY(request.hasMatch());
        const auto prefix="file-context-command request="+request.captured(1).toUtf8();
        QVERIFY(log.contains(prefix+" stage=activation elapsed-ms="));
        QVERIFY(log.contains(prefix+" result=dispatched"));
#endif
    }
    void runtimeLogUsesSharedDailyRetentionAndPreservesLegacyFiles(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const QDate today=QDate::currentDate();
        for(int days=1;days<=3;++days){QFile old(directory.filePath("runtime-"+today.addDays(-days).toString(Qt::ISODate)+".log"));QVERIFY(old.open(QIODevice::WriteOnly));QCOMPARE(old.write("old"),qint64(3));}
        for(const auto *name:{"runtime.log","runtime.log.previous"}){QFile legacy(directory.filePath(name));QVERIFY(legacy.open(QIODevice::WriteOnly));QCOMPARE(legacy.write("legacy"),qint64(6));}
        QVERIFY(RuntimeLog::initialize(directory.path()));qInfo("daily-retention-fixture");RuntimeLog::shutdown();
        QFile current(directory.filePath("runtime-"+today.toString(Qt::ISODate)+".log"));QVERIFY(current.open(QIODevice::ReadOnly));QVERIFY(current.readAll().contains("daily-retention-fixture"));
        for(int days=1;days<=2;++days)QVERIFY(QFile::exists(directory.filePath("runtime-"+today.addDays(-days).toString(Qt::ISODate)+".log")));
        QVERIFY(!QFile::exists(directory.filePath("runtime-"+today.addDays(-3).toString(Qt::ISODate)+".log")));
        for(const auto *name:{"runtime.log","runtime.log.previous"}){QFile legacy(directory.filePath(name));QVERIFY(legacy.open(QIODevice::ReadOnly));QCOMPARE(legacy.readAll(),QByteArray("legacy"));}
    }
    void linkedRuntimeLogDirectoryDoesNotPruneExistingFiles(){
        QTemporaryDir root,target;QVERIFY(root.isValid());QVERIFY(target.isValid());
        const auto link=root.filePath("linked-logs");
        if(!QFile::link(target.path(),link)||!QFileInfo(link).isSymLink())QSKIP("Directory symlinks unavailable");
        const QDate today=QDate::currentDate();
        for(int days=1;days<=3;++days){QFile old(target.filePath("runtime-"+today.addDays(-days).toString(Qt::ISODate)+".log"));QVERIFY(old.open(QIODevice::WriteOnly));QCOMPARE(old.write("old"),qint64(3));}
        QVERIFY(RuntimeLog::initialize(link));qInfo("linked-daily-fixture");RuntimeLog::shutdown();
        for(int days=1;days<=3;++days)QVERIFY(QFile::exists(target.filePath("runtime-"+today.addDays(-days).toString(Qt::ISODate)+".log")));
        QFile current(target.filePath("runtime-"+today.toString(Qt::ISODate)+".log"));QVERIFY(current.open(QIODevice::ReadOnly));QVERIFY(current.readAll().contains("linked-daily-fixture"));
    }
    void stalledLogWriterDoesNotBlockAdmissionAndItsQueueIsBounded(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QVERIFY(RuntimeLog::initialize(directory.path()));
        auto *pool=qApp->findChild<QThreadPool *>("runtimeLogWorker");QVERIFY(pool);pool->waitForDone();
        const int maximum=pool->maxThreadCount();pool->setMaxThreadCount(1);
        QSemaphore entered,finish;bool held=true;
        pool->start([&]{entered.release();finish.acquire();});
        const auto release=qScopeGuard([&]{
            if(held)finish.release();
            RuntimeLog::shutdown();pool->waitForDone();pool->setMaxThreadCount(maximum);
        });
        QVERIFY(entered.tryAcquire(1,3000));
        // Deterministically stop the consumer without stalling the GUI. A
        // synchronous write would appear on disk before consumer admission.
        const QByteArray payload(1024,'x');
        for(int row=0;row<600;++row)qInfo("bounded-log-fixture row=%d %s",row,payload.constData());
        QFile pending(directory.filePath("runtime-"+QDate::currentDate().toString(Qt::ISODate)+".log"));QVERIFY(pending.open(QIODevice::ReadOnly));
        QVERIFY(!pending.readAll().contains("bounded-log-fixture"));pending.close();
        bool delivered=false;QMetaObject::invokeMethod(this,[&]{delivered=true;},Qt::QueuedConnection);
        QCoreApplication::processEvents();QVERIFY(delivered);
        finish.release();held=false;
        RuntimeLog::shutdown();
        QFile file(directory.filePath("runtime-"+QDate::currentDate().toString(Qt::ISODate)+".log"));QVERIFY(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();
        const auto count=bytes.count("bounded-log-fixture");QVERIFY(count>0);QVERIFY(count<260);
        QVERIFY(bytes.contains("runtime-log-overload dropped="));
        QVERIFY(bytes.contains("runtime-session-end clean=true"));
    }
    void parallelRuntimeLogRecordsNeverOverwriteEachOther(){
        const auto root=qEnvironmentVariable("FRAME_LOG_APPEND_PROBE");
        if(!root.isEmpty()){
            QVERIFY(RuntimeLog::initialize(root));const auto worker=qEnvironmentVariable("FRAME_LOG_APPEND_WORKER").toInt();
            for(int row=0;row<200;++row)qInfo("append-fixture worker=%d row=%d payload=abcdefghijklmnopqrstuvwxyz0123456789",worker,row);
            RuntimeLog::shutdown();return;
        }
        QTemporaryDir directory;std::vector<std::unique_ptr<QProcess>> children;
        for(int worker=0;worker<4;++worker){
            auto child=std::make_unique<QProcess>();auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_LOG_APPEND_PROBE",directory.path());environment.insert("FRAME_LOG_APPEND_WORKER",QString::number(worker));child->setProcessEnvironment(environment);
            BackgroundProcess::prepare(*child);child->start(QCoreApplication::applicationFilePath(),{"parallelRuntimeLogRecordsNeverOverwriteEachOther","-o",directory.filePath(QString("worker-%1.txt,txt").arg(worker))});
            QVERIFY(child->waitForStarted());children.push_back(std::move(child));
        }
        for(auto &child:children){QVERIFY(child->waitForFinished(15000));QCOMPARE(child->exitCode(),0);}
        QFile file(directory.filePath("runtime-"+QDate::currentDate().toString(Qt::ISODate)+".log"));QVERIFY(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();
        for(int worker=0;worker<4;++worker)for(int row=0;row<200;++row){
            const auto marker=QString("append-fixture worker=%1 row=%2 payload=abcdefghijklmnopqrstuvwxyz0123456789").arg(worker).arg(row).toUtf8();
            QCOMPARE(bytes.count(marker),1);
        }
    }
    void nativeFaultLogsDoNotRequireQtMessageDelivery(){
        const auto childRoot=qEnvironmentVariable("FRAME_LOG_NATIVE_PROBE");
        if(!childRoot.isEmpty()){
            QVERIFY(RuntimeLog::initialize(childRoot));
#ifdef Q_OS_WIN
            SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
            RaiseException(0xe1234567,EXCEPTION_NONCONTINUABLE,0,nullptr);
#else
            std::raise(SIGABRT);
#endif
            QFAIL("The native fault unexpectedly returned");
        }
        QTemporaryDir directory;QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_LOG_NATIVE_PROBE",directory.path());child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(),{"nativeFaultLogsDoNotRequireQtMessageDelivery"});
        QVERIFY(child.waitForStarted());QVERIFY(child.waitForFinished(15000));QVERIFY(child.exitCode()!=0||child.exitStatus()==QProcess::CrashExit);
        QByteArray bytes;const auto reports=QDir(directory.path()).entryList({"diagnostic-*.log"},QDir::Files);QVERIFY(!reports.isEmpty());
        for(const auto &name:reports){QFile report(directory.filePath(name));QVERIFY(report.open(QIODevice::ReadOnly));bytes+=report.readAll();}
#ifdef Q_OS_WIN
        const auto lower=bytes.toLower();
        const bool observed=lower.contains("[external-minidump]")&&lower.contains("success=1")&&lower.contains("exception=0xe1234567")&&lower.contains("first_chance=0");
        QVERIFY2(observed||lower.contains("ui-native-exception"),bytes.constData());
        bool validDump=false;QDirIterator dumps(directory.path(),{"*.dmp"},QDir::Files,QDirIterator::Subdirectories);
        while(dumps.hasNext()){QFile dump(dumps.next());if(dump.open(QIODevice::ReadOnly)&&dump.size()>32&&dump.read(4)=="MDMP")validDump=true;}
        QVERIFY(validDump);
#else
        QVERIFY2(bytes.contains("native-crash"),bytes.constData());
#endif
        QVERIFY(bytes.contains("pid="));
    }
    void automaticConcurrentExportsNeverReplaceEachOther(){
        QTemporaryDir directory;
        LogExport first,second;
        QSignalSpy a(&first,&LogExport::finished),b(&second,&LogExport::finished);
        QVERIFY(first.startAutomatic(directory.path(),{}));
        QVERIFY(second.startAutomatic(directory.path(),{}));
        QTRY_COMPARE(a.size(),1);QTRY_COMPARE(b.size(),1);
        QCOMPARE(a.first().at(1).toString(),QString());
        QCOMPARE(b.first().at(1).toString(),QString());
        QVERIFY(a.first().at(0).toString()!=b.first().at(0).toString());
        QVERIFY(QFileInfo::exists(a.first().at(0).toString()));
        QVERIFY(QFileInfo::exists(b.first().at(0).toString()));
    }
    void duplicateLogNamesFailWithoutNumberedSourceFolders(){
        QTemporaryDir directory;QDir root(directory.path());
        for(const char *name:{"one","two"}){
            QVERIFY(root.mkdir(name));QFile file(root.filePath(QString(name)+"/runtime.log"));
            QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(name),qint64(3));
        }
        const QString archive=root.filePath("export.zip");LogExport exporter;
        QSignalSpy done(&exporter,&LogExport::finished);
        QVERIFY(exporter.start(archive,{root.filePath("one"),root.filePath("two")}));
        QTRY_COMPARE(done.size(),1);QVERIFY(!done.first().at(1).toString().isEmpty());
        QVERIFY(!QFileInfo::exists(archive));
    }
    void exportActionAutomaticallySelectsArchive(){
        settleRootTransactions();if(QTest::currentTestFailed())return;
        QTemporaryDir userRoot;QVERIFY(userRoot.isValid());QString error;QVERIFY2(RuntimePaths::initialize(userRoot.path(),false,&error),qPrintable(error));
        const bool previous=QStandardPaths::isTestModeEnabled();
        QStandardPaths::setTestModeEnabled(true);
        DirectoryReceiver receiver;QDesktopServices::setUrlHandler("file",&receiver,"receive");
        const auto restore=qScopeGuard([&]{
            QDesktopServices::unsetUrlHandler("file");QStandardPaths::setTestModeEnabled(previous);
        });
        QString selected;
        auto *revealer=new FileReveal(nullptr,[&](const QString &path){selected=path;return true;});
        TemplateWindow window(nullptr,revealer);
        auto *exporter=window.findChild<LogExport *>();QVERIFY(exporter);
        QSignalSpy done(exporter,&LogExport::finished);
        auto *action=window.findChild<QAction *>("exportRuntimeLogs");QVERIFY(action);
        action->trigger();QVERIFY(!action->isEnabled());
        QTRY_COMPARE(done.size(),1);QCOMPARE(done.first().at(1).toString(),QString());
        const QString path=done.first().at(0).toString();
        QCOMPARE(QFileInfo(path).absolutePath(),userRoot.path());
        QTRY_COMPARE(selected,path);
        QVERIFY(receiver.opened.isEmpty());
        QVERIFY(path.endsWith(".zip"));QVERIFY(action->isEnabled());QVERIFY(!QApplication::activeModalWidget());
        QVERIFY(QFile::remove(path));
    }
    void defaultLogExportSelectsTheArchiveInTheIndependentBrowser(){
        settleRootTransactions();if(QTest::currentTestFailed())return;
        QTemporaryDir userRoot;QVERIFY(userRoot.isValid());QString error;QVERIFY2(RuntimePaths::initialize(userRoot.path(),false,&error),qPrintable(error));
        DirectoryReceiver receiver;QDesktopServices::setUrlHandler("file",&receiver,"receive");
        const auto restore=qScopeGuard([]{QDesktopServices::unsetUrlHandler("file");});
        TemplateWindow window;
        auto *exporter=window.findChild<LogExport *>();QVERIFY(exporter);
        QSignalSpy done(exporter,&LogExport::finished);
        auto *action=window.findChild<QAction *>("exportRuntimeLogs");QVERIFY(action);
        action->trigger();QTRY_COMPARE(done.size(),1);
        QCOMPARE(done.first().at(1).toString(),QString());
        const auto path=done.first().at(0).toString();
        const auto selected=[&]{
            for(auto *top:QApplication::topLevelWidgets()){
                if(top->property("childWindowKey").toString()!="browser:"+userRoot.path())continue;
                if(auto *browser=top->findChild<FileBrowser *>();browser&&browser->selectedIds()==QStringList{path})return true;
            }
            return false;
        };
        QTRY_VERIFY(selected());QVERIFY(receiver.opened.isEmpty());
        const auto flashing=[&]{for(auto *top:QApplication::topLevelWidgets())if(top->property("childWindowKey").toString()=="browser:"+userRoot.path())if(auto *browser=top->findChild<FileBrowser *>())if(auto *view=browser->activeView())return view->property("itemAttentionOwner").value<QObject *>()!=nullptr;return false;};
        QTRY_VERIFY(flashing());
    }
    void revealFallbackOpensParentNotArchive(){
        QTemporaryDir directory;
        const QString path=directory.filePath("export.zip");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QString openedDirectory;
        FileReveal revealer(nullptr,[](const QString &){return false;},[&](const QString &path){openedDirectory=path;return true;});
        QSignalSpy done(&revealer,&FileReveal::completed);
        QVERIFY(revealer.reveal(path));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(),1,15000);QCOMPARE(openedDirectory,directory.path());
        QVERIFY(!done.first().at(1).toBool());QVERIFY(done.first().at(2).toBool());
        QVERIFY(revealer.reveal(directory.filePath("missing.zip")));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(),2,15000);QVERIFY(!done.last().at(1).toBool());QVERIFY(!done.last().at(2).toBool());
    }
    void revealSlowInspectionDoesNotBlockOtherRequestsOrOutliveOwner(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto path=directory.filePath("archive.zip");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        std::function<void(QVariantMap)> delayed;bool tick=false,slowSelected=false,fastSelected=false;
        auto *slow=new FileReveal(nullptr,[&](const QString &){slowSelected=true;return true;},{},
            [&](const QString &,QObject *,std::function<void(QVariantMap)> done){delayed=std::move(done);});
        QSignalSpy slowDone(slow,&FileReveal::completed);QElapsedTimer elapsed;elapsed.start();
        QVERIFY(slow->reveal(path));QVERIFY(elapsed.elapsed()<250);QVERIFY(delayed);
        FileReveal fast(nullptr,[&](const QString &selected){fastSelected=selected==path;return true;});QSignalSpy fastDone(&fast,&FileReveal::completed);
        QTimer::singleShot(0,this,[&]{tick=true;});QVERIFY(fast.reveal(path));
        QTRY_VERIFY_WITH_TIMEOUT(tick&&fastSelected,15000);QCOMPARE(fastDone.size(),1);QCOMPARE(slowDone.size(),0);
        delete slow;delayed({{"exists",true},{"folder",false}});QVERIFY(!slowSelected);
        QList<std::function<void(QVariantMap)>> pending;
        FileReveal bounded(nullptr,{}, {},[&](const QString &,QObject *,std::function<void(QVariantMap)> done){pending.append(std::move(done));});
        QSignalSpy boundedDone(&bounded,&FileReveal::completed);for(int i=0;i<8;++i)QVERIFY(bounded.reveal(path));
        QVERIFY(!bounded.reveal(path));QCOMPARE(boundedDone.size(),1);QCOMPARE(pending.size(),8);
        pending.takeFirst()({{"exists",false}});QCOMPARE(boundedDone.size(),2);QVERIFY(bounded.reveal(path));
    }
    void revealWorkerAdmissionKeepsAFreeLaneAndBoundsTheQueue(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto path=directory.filePath("archive.zip");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        bool primed=false;FileShellCommands::revealOperation("inspectEntry",path,this,[&](QVariantMap row){primed=row.value("exists").toBool();});
        QTRY_VERIFY_WITH_TIMEOUT(primed,15000);auto *pool=qApp->findChild<QThreadPool *>("fileRevealWorkers");QVERIFY(pool);QTRY_COMPARE_WITH_TIMEOUT(pool->activeThreadCount(),0,15000);
        QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release(8);pool->waitForDone(15000);});
        for(int i=0;i<2;++i)pool->start(QRunnable::create([&]{entered.release();release.acquire();}));
        QTRY_COMPARE_WITH_TIMEOUT(entered.available(),2,15000);
        bool selected=false;FileReveal fast(nullptr,[&](const QString &value){selected=value==path;return true;});
        QSignalSpy fastDone(&fast,&FileReveal::completed);QVERIFY(fast.reveal(path));
        QTRY_VERIFY_WITH_TIMEOUT(selected,15000);QCOMPARE(fastDone.size(),1);release.release(2);QTRY_COMPARE_WITH_TIMEOUT(pool->activeThreadCount(),0,15000);
        QSemaphore enteredAll,releaseAll;const auto unblockAll=qScopeGuard([&]{releaseAll.release(4);pool->waitForDone(15000);});
        for(int i=0;i<4;++i)pool->start(QRunnable::create([&]{enteredAll.release();releaseAll.acquire();}));
        QTRY_COMPARE_WITH_TIMEOUT(enteredAll.available(),4,15000);QObject owner;int receipts=0;bool busy=false;
        for(int i=0;i<8;++i)FileShellCommands::revealOperation("inspectEntry",path,&owner,[&](QVariantMap row){if(row.value("exists").toBool())++receipts;});
        FileShellCommands::revealOperation("inspectEntry",path,&owner,[&](QVariantMap row){busy=row.value("stage")=="busy";});
        QTRY_VERIFY(busy);QCOMPARE(receipts,0);releaseAll.release(4);QTRY_COMPARE_WITH_TIMEOUT(receipts,8,20000);
    }
    void cancellationLeavesNoPublishedArchive(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QFile large(directory.filePath("large.log"));QVERIFY(large.open(QIODevice::WriteOnly));
        QVERIFY(large.resize(64*1024*1024));large.close();
        const auto path=directory.filePath("cancelled.zip");
        QPointer<QThread> worker;
        QElapsedTimer elapsed;elapsed.start();
        {LogExport exporter;QVERIFY(exporter.start(path,{directory.path()}));worker=exporter.m_worker;QVERIFY(worker);QVERIFY(!worker->parent());}
        QVERIFY(elapsed.elapsed()<500);
        QTRY_VERIFY_WITH_TIMEOUT(worker.isNull(),10000);
        QVERIFY(!QFileInfo::exists(path));
        QCOMPARE(QDir(directory.path()).entryList({"*.part"},QDir::Files|QDir::Hidden).size(),0);
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(TitleMenuTest)
#include "title_menu_test.moc"
