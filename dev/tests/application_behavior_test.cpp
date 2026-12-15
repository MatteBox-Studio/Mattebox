#include "runtime/mapped_raster.h"
#include <QGraphicsOpacityEffect>
#include <cstdio>
#include <memory>
#include <QtTest>
#include <QTemporaryDir>
#include <QDataStream>
#include <QFile>
#include <QDir>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPainter>
#include <QSystemTrayIcon>
#include <QAbstractButton>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include "windowing/title_bar.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QCloseEvent>
#include "runtime/process_stats_backend.h"
#include "runtime/application_behavior.h"
#include "runtime/desktop_shortcut_service.h"
#include "runtime/runtime_paths.h"
#include "runtime/file_image_cache_store.h"
#include "runtime/folder_tab_cache.h"
#include "runtime/file_manager_channel.h"
#include "runtime/update/process_barrier.h"
#include "runtime/update/job_lifecycle.h"
#include "runtime/update/install_transaction.h"
#include "runtime/browser_hints.h"
#include "runtime/file_bookmarks.h"
#include "ui/controls/text_input.h"
#include "runtime/file_operations.h"
#include "runtime/file_shell_commands.h"
#include "ui/controls/notice_tip.h"
#include "ui/controls/file_document_preview.h"
#include "ui/pages/files_page.h"
#include <QProcess>
#include <QProcessEnvironment>
#include <QEventLoop>
#include <QThread>
#include <QThreadPool>
#include <QCryptographicHash>
#include <QSysInfo>
#include <QIcon>
#include <QSemaphore>
#include <QContextMenuEvent>
#include <QSet>
#include "ui/windows/application_window_policy.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/controls/starfield_widget.h"
#include "ui/windows/child_window_host.h"
#include "ui/pages/layout_settings_page.h"
#include "ui/controls/action_button.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/separator.h"
#include <QScreen>
#include "ui/controls/file_browser.h"
#include "ui/controls/side_navigation.h"
#include "ui/controls/navigation_splitter.h"
#include <QResizeEvent>
#include "ui/controls/file_tree.h"
#include "ui/delegates/file_delegate.h"
#include "ui/controls/file_table.h"
#include <QHeaderView>
#include <QSlider>
#include <QScrollBar>
#include <QScrollArea>
#include "ui/controls/scroll_style.h"
#include "ui/models/local_files.h"
#include "ui/models/local_file_snapshot.h"
#include "ui/models/system_file_icons.h"
#include "ui/models/file_model.h"
#include "ui/theme/theme.h"
#include "generated_application_info.h"
#ifdef Q_OS_WIN
#include <windows.h>
namespace {
LRESULT CALLBACK observeMinimizeCommand(int code,WPARAM wparam,LPARAM lparam){
    if(code>=0){
        const auto *message=reinterpret_cast<const CWPSTRUCT *>(lparam);
        if(message->message==WM_SYSCOMMAND&&(message->wParam&0xfff0)==SC_MINIMIZE)
            if(auto *count=reinterpret_cast<int *>(GetPropW(message->hwnd,L"FrameTestMinimizeCount")))++*count;
    }
    return CallNextHookEx(nullptr,code,wparam,lparam);
}
}
#endif

#include "helpers/page_cpu_probe.h"
#include "helpers/app_menu_edge_probe.h"
class ApplicationBehaviorTests final : public QObject {
    Q_OBJECT
    QTemporaryDir m_root;
    QString launcher() const {return QCoreApplication::applicationFilePath();}
private slots:
  void backgroundDirectoryFailureDoesNotReportAgainstAnotherLocation(){
    QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Active"));QVERIFY(root.mkdir("Other"));
    TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(root.filePath("Active")));QTRY_VERIFY(browser->settleRestoration());
    const QVariantMap failed{{"ok",false},{"stage","attributes"},{"nativeStatus",2},{"readGeneration",quint64(1)}};
    browser->localFiles()->directoryReadFailed(root.filePath("Other"),failed);QVERIFY(!window.findChild<QWidget *>("sharedToastSurface"));
    browser->localFiles()->directoryReadFailed(root.filePath("Active"),failed);
    QTest::qWait(50);QVERIFY(!window.findChild<QWidget *>("sharedToastSurface"));
    browser->setTabPreparationPending(true,root.filePath("Other"));
    browser->localFiles()->directoryReadFailed(root.filePath("Active"),failed);QVERIFY(!window.findChild<QWidget *>("sharedToastSurface"));
    browser->localFiles()->directoryReadFailed(root.filePath("Other"),failed);
    QTest::qWait(50);QVERIFY(!window.findChild<QWidget *>("sharedToastSurface"));browser->setTabPreparationPending(false);
  }
  void mainWindowExplicitRefreshFailureHasOneVisibleReceipt(){
    QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Target"));
    TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(root.filePath("Target")));
    QTRY_VERIFY(browser->settleRestoration());auto *local=browser->localFiles();QVERIFY(local);local->setWatchingEnabled(false);
    QVERIFY(root.rename("Target","Offline"));QSignalSpy failed(local,&LocalFiles::directoryReloadFailed);
    auto *action=browser->findChild<QAction *>("browserRefresh");QVERIFY(action);action->trigger();
    QTRY_COMPARE(failed.size(),1);QCOMPARE(failed.first().at(2).toInt(),1);
    auto *toast=window.findChild<QWidget *>("sharedToastSurface");QTRY_VERIFY(toast&&toast->isVisible());
    QVERIFY(!toast->findChild<QLabel *>("sharedToastRepeat"));
    auto *hit=window.childAt(toast->geometry().center());QVERIFY(hit&&(hit==toast||toast->isAncestorOf(hit)));
    action->trigger();QTRY_COMPARE(failed.size(),2);auto *repeat=toast->findChild<QLabel *>("sharedToastRepeat");QTRY_VERIFY(repeat);QCOMPARE(repeat->text(),QString("x 2"));
  }
  void explicitRefreshPromotesDeferredAutomaticFailure(){
    QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Target"));const auto target=root.filePath("Target");
    QFile item(QDir(target).filePath("child.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
    TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(target));QTRY_VERIFY(browser->settleRestoration());
    auto *local=browser->localFiles();QVERIFY(local);local->setWatchingEnabled(false);QTRY_VERIFY(local->isDirectoryLoaded(target));
    auto state=browser->state();state.rows=LocalFileSnapshot::capture(local,target,{});QVERIFY(state.rows);QVERIFY(root.rename("Target","Offline"));
    class PaintGate final:public QObject {
    public:QPointer<FileBrowser> browser;bool held=true;
      bool eventFilter(QObject *object,QEvent *event)override{
        auto *widget=qobject_cast<QWidget *>(object);
        return held&&event->type()==QEvent::Paint&&browser&&widget&&(widget==browser||browser->isAncestorOf(widget));
      }
    } gate;
    gate.browser=browser;qApp->installEventFilter(&gate);const auto removeGate=qScopeGuard([&]{qApp->removeEventFilter(&gate);});
    QSignalSpy failures(local,&LocalFiles::directoryLoadFailed),completed(local,&LocalFiles::directoryReloadFailed);
    browser->restoreState(state);
    const auto hasTarget=[&](const char *key){for(const auto &value:local->synchronizationState().value(key).toList())
        if(LocalFiles::pathIdentity(value.toMap().value("path").toString())==LocalFiles::pathIdentity(target))return true;return false;};
    QTRY_VERIFY(hasTarget("active"));
    const auto pendingTarget=[&]{for(const auto &value:local->synchronizationState().value("pending").toList())
        if(LocalFiles::pathIdentity(value.toMap().value("address").toString())==LocalFiles::pathIdentity(target))return true;return false;};
    QTRY_VERIFY(pendingTarget());bool observed=false;QVariantMap observedReceipt;
    const auto witness=FileShellCommands::readDirectory(target,&gate,[&](QVariantMap receipt){observedReceipt=std::move(receipt);observed=true;});
    QVERIFY(witness);QTRY_VERIFY(observed);QVERIFY(!observedReceipt.value("ok").toBool());QCOMPARE(failures.size(),0);
    auto *refresh=browser->findChild<QAction *>("browserRefresh");QVERIFY(refresh);refresh->trigger();QTRY_VERIFY(pendingTarget());
    QVERIFY(!window.findChild<QWidget *>("sharedToastSurface"));
    QVERIFY(!hasTarget("queued"));gate.held=false;browser->activeView()->viewport()->update();
    QTRY_VERIFY(!failures.isEmpty());QTRY_COMPARE(completed.size(),1);QCOMPARE(completed.first().at(2).toInt(),1);
    auto *toast=window.findChild<QWidget *>("sharedToastSurface");QTRY_VERIFY(toast&&toast->isVisible());QVERIFY(!toast->findChild<QLabel *>("sharedToastRepeat"));
  }
  void itemsNavigationReusesLegacyLayoutAndReclaimsItsView(){
    const int items=SideNavigation::pageFromKey("items");QVERIFY(items!=SideNavigation::FilesPage);
    TemplateWindow window;window.showPage(items);window.resize(1200,800);window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *login=window.findChild<QAction *>("itemsStarfieldContinue");QVERIFY(login);login->trigger();
    FileBrowser *browser=nullptr;QTRY_VERIFY((browser=window.findChild<FileBrowser *>()));QVERIFY(!browser->localFiles());
    QPointer<FileTable> table=qobject_cast<FileTable *>(browser->activeView());QVERIFY(table);
    QVERIFY(window.findChild<QWidget *>("pageHeader"));
    QVERIFY(!window.findChild<QWidget *>("browserSearch"));QVERIFY(!window.findChild<QWidget *>("browserModes"));
    QCOMPARE(table->horizontalHeader()->height(),Theme::dp(61));
    QCOMPARE(table->model()->rowCount(),3);
    QVERIFY(table->model()->index(0,FileModel::Name).data().toString().startsWith("CRoundedFrame"));
    const auto id=table->model()->index(0,FileModel::Name).data(FileModel::IdentityRole).toString();browser->selectIds({id});
    window.showPage(SideNavigation::FilesPage);QVERIFY(table.isNull());
    window.showPage(items);login=window.findChild<QAction *>("itemsStarfieldContinue");QVERIFY(login);login->trigger();
    QTRY_VERIFY((browser=window.findChild<FileBrowser *>())&&browser->selectedIds().contains(id));
  }
  void diagnosticPageCpuSampling(){if(!qEnvironmentVariableIsSet("FRAME_DIAG_PAGE_CPU"))QSKIP("Explicit CPU diagnostic only");measurePageCpuOnOwnedDesktop();}
  void starfieldLoginRetiresOnPageExitAndWarpCompletion_data(){
    QTest::addColumn<bool>("night");
    QTest::newRow("day")<<false;
    QTest::newRow("night")<<true;
  }
  void starfieldLoginRetiresOnPageExitAndWarpCompletion(){
    QFETCH(bool,night);
    Theme::setDark(night);
    TemplateWindow window;
    window.resize(960,640);
    auto *previousPage=window.findChild<QScrollArea *>("pageViewport")->widget();
    QVERIFY(previousPage);
    auto previousPalette=previousPage->palette();previousPalette.setColor(QPalette::Window,QColor(255,0,255));
    previousPage->setPalette(previousPalette);previousPage->setAutoFillBackground(true);
    window.showPage(SideNavigation::ItemsPage);
    window.resize(1080,680);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *overlay=window.findChild<QWidget *>("itemsStarfieldOverlay");
    QVERIFY(overlay&&overlay->isVisible());
    QCOMPARE(overlay->geometry(),window.rect());
    auto *loginBackground=window.findChild<QWidget *>("itemsStarfieldPageBackground");
    QVERIFY(loginBackground);
    QVERIFY(loginBackground==window.findChild<QScrollArea *>("pageViewport")->widget());
    QVERIFY(!window.findChild<FilesPage *>());
    QVERIFY(!overlay->testAttribute(Qt::WA_OpaquePaintEvent));
    QVERIFY(loginBackground->testAttribute(Qt::WA_OpaquePaintEvent));
    const auto composite=window.grab().toImage();QVERIFY(!composite.isNull());
    int stalePrevious=0;
    for(int y=0;y<composite.height();++y)for(int x=0;x<composite.width();++x){const auto pixel=composite.pixelColor(x,y);stalePrevious+=pixel.red()>250&&pixel.blue()>250&&pixel.green()<5;}
    QCOMPARE(stalePrevious,0);
    const qreal dpr=composite.devicePixelRatio();
    const QRectF title(window.titleBar()->mapTo(&window,QPoint()),window.titleBar()->size());
    int titleForeground=0;const QRect titleBounds=QRectF(title.topLeft()*dpr,title.size()*dpr).toAlignedRect().intersected(composite.rect());
    for(int y=titleBounds.top();y<=titleBounds.bottom();++y)for(int x=titleBounds.left();x<=titleBounds.right();++x){
      const int gray=qGray(composite.pixel(x,y));titleForeground+=night?gray>170:gray<80;
    }
    QVERIFY(titleForeground>50);
    window.resize(1280,800);
    QTRY_COMPARE(overlay->geometry(),window.rect());
    auto *form=window.findChild<QWidget *>("itemsStarfieldLogin");
    QVERIFY(form&&form->parentWidget()==overlay->parentWidget());
    QCOMPARE(form->width(),360);
    QVERIFY((form->geometry().center()-window.rect().center()).manhattanLength()<=2);
    QVERIFY(!form->autoFillBackground());
    QVERIFY(overlay->testAttribute(Qt::WA_TransparentForMouseEvents));
    window.showPage(SideNavigation::FilesPage);
    QTRY_VERIFY(!window.findChild<QWidget *>("itemsStarfieldOverlay"));
    window.showPage(SideNavigation::ItemsPage);
    auto *login=window.findChild<QAction *>("itemsStarfieldContinue");
    QVERIFY(login);
    class PaintIntervals final:public QObject {
    public:
      QElapsedTimer clock;
      qint64 previous=0;
      QList<double> milliseconds;
      bool eventFilter(QObject *,QEvent *event) override {
        if(event->type()==QEvent::Paint){
          const auto now=clock.nsecsElapsed();
          if(previous)milliseconds.append((now-previous)/1e6);
          previous=now;
        }
        return false;
      }
    } intervals;
    intervals.clock.start();
    auto *warpOverlay=window.findChild<StarfieldWidget *>("itemsStarfieldOverlay");
    QVERIFY(warpOverlay);
    warpOverlay->installEventFilter(&intervals);
    bool formFullyFaded=false;
    connect(warpOverlay,&StarfieldWidget::formFadeProgress,&window,[&](qreal progress){
      if(progress>=1)formFullyFaded=true;
    });
    ProcessStatsBackend stats;
    stats.sample(true,true,false);
    login->trigger();
    QTRY_VERIFY(window.findChild<FilesPage *>());
    auto *fade=qobject_cast<QGraphicsOpacityEffect *>(window.findChild<FilesPage *>()->graphicsEffect());
    QVERIFY(fade);
    QVERIFY(MappedRaster::liveBytes(MappedRaster::Domain::PageReveal)>0);
    QTRY_VERIFY(fade->opacity()>0.);
    intervals.previous=0;
    const auto frame=window.grab().toImage();
    intervals.previous=0;
    QVERIFY(!frame.isNull());
    QCOMPARE(frame.pixelColor(frame.width()/2,frame.height()/2).alpha(),255);
    QTRY_VERIFY(formFullyFaded);
    QVERIFY(!window.findChild<QWidget *>("itemsStarfieldLogin"));
    QVERIFY(window.findChild<QWidget *>("itemsStarfieldOverlay"));
    QTRY_VERIFY(!window.findChild<QWidget *>("itemsStarfieldOverlay"));
    QVERIFY(!window.findChild<FilesPage *>()->graphicsEffect());
    QCOMPARE(MappedRaster::liveBytes(MappedRaster::Domain::PageReveal),qint64(0));
    const auto sample=stats.sample(true,true,false);
    QVERIFY(!intervals.milliseconds.isEmpty());
    std::sort(intervals.milliseconds.begin(),intervals.milliseconds.end());
    qInfo()<<"starfield-warp"<<window.size()<<"DPR"<<window.devicePixelRatioF()
           <<"paint intervals"<<intervals.milliseconds.size()
           <<"p95 ms"<<intervals.milliseconds.at((intervals.milliseconds.size()-1)*95/100)
           <<"max ms"<<intervals.milliseconds.last()<<"process"<<sample;
    QCOMPARE(window.currentPage(),int(SideNavigation::ItemsPage));
  }

  void mappedRevealCaptureMatchesWidgetGrab(){
    QWidget page;page.resize(960,640);page.setAutoFillBackground(true);page.setPalette(Theme::palette(&page));
    auto *layout=new QVBoxLayout(&page);auto *title=new QLabel(QString::fromUtf16(u"\u5217\u8868\u9879 / CRoundedFrame"),&page);
    title->setFont(Theme::font(26,QFont::DemiBold));layout->addWidget(title);layout->addStretch();
    page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));QCoreApplication::processEvents();
    const auto expected=page.grab().toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const qreal dpr=page.devicePixelRatioF();const QSize pixels(qCeil(page.width()*dpr),qCeil(page.height()*dpr));
    {
      auto actual=MappedRaster::allocate(pixels,QImage::Format_ARGB32_Premultiplied,64ll*1024*1024,MappedRaster::Domain::PageReveal);
      QVERIFY(!actual.isNull());actual.setDevicePixelRatio(dpr);actual.fill(Qt::transparent);
      QPainter painter(&actual);page.render(&painter);painter.end();
      QCOMPARE(actual,expected);
      QVERIFY(MappedRaster::liveBytes(MappedRaster::Domain::PageReveal)>=actual.sizeInBytes());
    }
    QCOMPARE(MappedRaster::liveBytes(MappedRaster::Domain::PageReveal),qint64(0));
  }

    void sidebarClicksSwitchPagesWithoutAnyPointerMovement(){
        for(bool native:{false,true}){
#ifndef Q_OS_WIN
            if(native)continue;
#endif
            TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);
            window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *navigation=window.findChild<SideNavigation *>();QVERIFY(navigation);
            for(bool collapsed:{false,true}){
                navigation->setCollapsed(collapsed);QCoreApplication::processEvents();
                for(int repeat=0;repeat<3;++repeat)for(int page:{1,2,3,4,0}){
                    auto *button=navigation->findChild<QAbstractButton *>(QString("navigationPage%1").arg(page));QVERIFY(button);
                    QSignalSpy pressed(button,&QAbstractButton::pressed),released(button,&QAbstractButton::released),clicked(button,&QAbstractButton::clicked);
                    const auto point=button->rect().center();
                    if(!native){QTest::mousePress(button,Qt::LeftButton,Qt::NoModifier,point);QTest::mouseRelease(button,Qt::LeftButton,Qt::NoModifier,point);}
#ifdef Q_OS_WIN
                    else {
                        const auto client=button->mapTo(&window,point)*window.devicePixelRatioF();
                        const auto position=MAKELPARAM(client.x(),client.y());const auto handle=reinterpret_cast<HWND>(window.winId());
                        SendMessageW(handle,WM_LBUTTONDOWN,MK_LBUTTON,position);
                        SendMessageW(handle,WM_LBUTTONUP,0,position);
                    }
#endif
                    QTRY_COMPARE(clicked.size(),1);QCOMPARE(pressed.size(),1);QCOMPARE(released.size(),1);
                    QCOMPARE(window.currentPage(),page);QVERIFY(button->isChecked());QVERIFY(!button->isDown());
                    QCoreApplication::processEvents();
                }
            }
        }
    }
    void nativeCommandsWakeAnIdleEventLoopWithoutPointerMovement(){
#ifndef Q_OS_WIN
        QSKIP("Windows idle native-message admission");
#else
        const auto receiptRoot=qEnvironmentVariable("FRAME_TEST_IDLE_COMMAND_RECEIPTS");
        if(!receiptRoot.isEmpty()){
            TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);
            window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *splitter=window.findChild<NavigationSplitter *>();QVERIFY(splitter);
            auto *button=window.titleBar()->findChild<QAbstractButton *>("toggleSideNavigationButton");QVERIFY(button);
            int completed=0;QEventLoop loop;
            const auto record=[&]{
                const auto point=button->mapTo(&window,button->rect().center())*window.devicePixelRatioF();
                QFile file(QDir(receiptRoot).filePath(QString::number(completed)+".json"));
                if(!file.open(QIODevice::WriteOnly))qFatal("Cannot write owned idle-command receipt");
                file.write(QJsonDocument(QJsonObject{{"hwnd",QString::number(quintptr(window.winId()))},
                    {"x",point.x()},{"y",point.y()},{"visible",splitter->navigationVisible()},
                    {"hidden",splitter->widget(0)->isHidden()},{"down",button->isDown()}}).toJson());file.close();
                if(completed==12)loop.quit();
            };
            connect(splitter->findChild<QVariantAnimation *>("sidebarWidthTransition"),&QVariantAnimation::finished,&loop,[&]{++completed;record();});
            // No polling timer, QTRY loop or injected movement runs in this process.
            record();loop.exec();return;
        }
        QTemporaryDir receipts;QVERIFY(receipts.isValid());QProcess child;
        auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_TEST_IDLE_COMMAND_RECEIPTS",receipts.path());child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(),{"nativeCommandsWakeAnIdleEventLoopWithoutPointerMovement"});QVERIFY(child.waitForStarted());
        const auto retire=qScopeGuard([&]{if(child.state()!=QProcess::NotRunning){child.kill();child.waitForFinished();}});
        const auto read=[&](int index){
            const auto path=receipts.filePath(QString::number(index)+".json");QElapsedTimer elapsed;elapsed.start();
            while(elapsed.elapsed()<5000){QFile file(path);if(file.open(QIODevice::ReadOnly)){
                const auto result=QJsonDocument::fromJson(file.readAll()).object();if(!result.isEmpty())return result;
            }QThread::msleep(5);}return QJsonObject();
        };
        auto receipt=read(0);QVERIFY2(!receipt.isEmpty(),child.readAll().constData());
        for(int cycle=1;cycle<=12;++cycle){
            QThread::msleep(30);const auto hwnd=reinterpret_cast<HWND>(quintptr(receipt.value("hwnd").toString().toULongLong()));
            const auto position=MAKELPARAM(receipt.value("x").toInt(),receipt.value("y").toInt());
            SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,position);SendMessageW(hwnd,WM_LBUTTONUP,0,position);
            const auto next=read(cycle);QVERIFY2(!next.isEmpty(),"A native command stayed pending in an idle event loop without mouse movement");
            QCOMPARE(next.value("visible").toBool(),!receipt.value("visible").toBool());
            QCOMPARE(next.value("hidden").toBool(),!next.value("visible").toBool());QVERIFY(!next.value("down").toBool());receipt=next;
        }
        QVERIFY(child.waitForFinished(5000));QCOMPARE(child.exitCode(),0);
#endif
    }
    void titleToggleCompletesWithoutAnyPointerMovement(){
        for(bool native:{false,true}){
#ifndef Q_OS_WIN
            if(native)continue;
#endif
            TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);
            window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *splitter=window.findChild<NavigationSplitter *>();QVERIFY(splitter);
            auto *button=window.titleBar()->findChild<QAbstractButton *>("toggleSideNavigationButton");QVERIFY(button);
            for(int cycle=0;cycle<12;++cycle){
                const bool before=splitter->navigationVisible();
                QSignalSpy clicked(button,&QAbstractButton::clicked);
                const auto point=button->rect().center();
                if(!native){QTest::mousePress(button,Qt::LeftButton,Qt::NoModifier,point);QTest::mouseRelease(button,Qt::LeftButton,Qt::NoModifier,point);}
#ifdef Q_OS_WIN
                else {
                    const auto client=button->mapTo(&window,point)*window.devicePixelRatioF();
                    const auto position=MAKELPARAM(client.x(),client.y());const auto handle=reinterpret_cast<HWND>(window.winId());
                    SendMessageW(handle,WM_LBUTTONDOWN,MK_LBUTTON,position);
                    SendMessageW(handle,WM_LBUTTONUP,0,position);
                }
#endif
                QTRY_COMPARE(clicked.size(),1);QCOMPARE(splitter->navigationVisible(),!before);
                QTRY_COMPARE(splitter->findChild<QVariantAnimation *>("sidebarWidthTransition")->state(),QAbstractAnimation::Stopped);
                QCOMPARE(splitter->widget(0)->isHidden(),before);QVERIFY(!button->isDown());
            }
        }
    }
    void retiredBrowserStateFollowsAncestorRename_data(){
        QTest::addColumn<int>("mode");
        for(int mode:{0,1,2})QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void retiredBrowserStateFollowsAncestorRename(){
        QFETCH(int,mode);QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Before/Expanded"));
        for(int row=0;row<80;++row){QFile item(root.filePath(QString("Before/Item-%1.txt").arg(row,3,10,QChar('0'))));QVERIFY(item.open(QIODevice::WriteOnly));item.write("fixture");}
        QFile child(root.filePath("Before/Expanded/child.txt"));QVERIFY(child.open(QIODevice::WriteOnly));child.close();
        TemplateWindow window;window.resize(950,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);browser->setMode(FileBrowser::Mode(mode));
        QVERIFY(browser->navigate(root.filePath("Before")));QTRY_VERIFY(browser->settleRestoration());
        const auto chosen=root.filePath("Before/Item-060.txt");browser->selectIds({chosen},true);
        browser->activeView()->doItemsLayout();
        auto *scroll=browser->activeView()->verticalScrollBar();QTRY_VERIFY(scroll->maximum()>0);
        scroll->setValue(qMax(1,scroll->maximum()/2));
        const auto saved=browser->state();QVERIFY(saved.scroll.y()>0);
        window.showPage(SideNavigation::LayoutPage);QVERIFY(!window.findChild<FileBrowser *>());
        auto *operations=FileOperations::instance();QTRY_COMPARE(operations->pendingCount(),0);QSignalSpy finished(operations,&FileOperations::finished);
        const auto id=operations->rename(root.filePath("Before"),"After");QVERIFY(id);QTRY_VERIFY(!finished.isEmpty());
        QCOMPARE(finished.first()[0].toULongLong(),id);QVERIFY2(finished.first()[1].toBool(),qPrintable(finished.first()[2].toString()));
        window.showPage(SideNavigation::FilesPage);browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QTRY_VERIFY(browser->settleRestoration());QCOMPARE(browser->directory(),root.filePath("After"));
        QCOMPARE(browser->selectedIds(),QStringList{root.filePath("After/Item-060.txt")});
        QTRY_COMPARE(browser->activeView()->verticalScrollBar()->value(),saved.scroll.y());
        QVERIFY(browser->localFiles()->index(root.filePath("After/Expanded")).isValid());
        QVERIFY(!browser->localFiles()->index(root.filePath("Before/Expanded")).isValid());
    }
    void starSearchHintRequiresAnEligibleViewAndActualUserInput(){
        QTemporaryDir preferences,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        auto settings=RuntimePaths::settings();settings.setValue("fileBrowser/toolbarHintCompleted",true);settings.setValue("fileBrowser/starSearchHintCompleted",false);settings.sync();
        const auto marked=files.filePath("Marked.txt");QFile file(marked);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QVERIFY(QDir(files.path()).mkdir("Empty"));auto *hints=BrowserHints::instance();
        TemplateWindow window;window.resize(1100,750);window.showPage(SideNavigation::FilesPage);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *tip=browser->findChild<NoticeTip *>("browserStarSearchHint");QVERIFY(tip);
        QTRY_VERIFY_WITH_TIMEOUT(hints->shouldShow(BrowserHints::Kind::StarSearch),3500);QVERIFY(!tip->bubble());
        QVERIFY(FileBookmarks::instance()->setStarred({marked},true));QTRY_VERIFY(tip->bubble());
        auto *search=browser->findChild<QLineEdit *>("browserSearch");QVERIFY(search);
        search->setText("*");QVERIFY(!hints->completed(BrowserHints::Kind::StarSearch));search->clear();
        QVERIFY(browser->navigate(files.filePath("Empty")));QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(!tip->bubble());
        QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(tip->bubble());
        search->setFocus();QTest::keyClicks(search,"*");QTRY_VERIFY(hints->completed(BrowserHints::Kind::StarSearch));QTRY_VERIFY(!tip->bubble());
        QVERIFY(RuntimePaths::settings().value("fileBrowser/starSearchHintCompleted").toBool());
        window.showPage(SideNavigation::LayoutPage);window.showPage(SideNavigation::FilesPage);
        QVERIFY(!hints->shouldShow(BrowserHints::Kind::StarSearch));
    }
    void previewHintRequiresThePreviewToggleAndPersistsCompletion(){
        QTemporaryDir preferences;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        auto settings=RuntimePaths::settings();settings.setValue("fileBrowser/previewHintCompleted",false);settings.sync();
        BrowserHints delayed(nullptr,3000);QVERIFY(!delayed.shouldShow(BrowserHints::Kind::Preview));
        TemplateWindow window;window.resize(1100,750);window.showPage(SideNavigation::FilesPage);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *preview=browser->findChild<FileDocumentPreview *>();QVERIFY(preview);
        auto *toggle=window.findChild<QAbstractButton *>("documentPreviewToggle");QVERIFY(toggle);
        auto *tip=toggle->findChild<NoticeTip *>("documentPreviewHint");QVERIFY(tip);
        QTRY_VERIFY_WITH_TIMEOUT(BrowserHints::instance()->shouldShow(BrowserHints::Kind::Preview),3500);QTRY_VERIFY(tip->bubble());
        QVERIFY(!tip->bubble()->findChild<QAbstractButton *>("noticeTipClose"));
        preview->setExpanded(true);QTRY_VERIFY(!tip->bubble());QVERIFY(!BrowserHints::instance()->completed(BrowserHints::Kind::Preview));
        preview->setExpanded(false);QTRY_VERIFY(tip->bubble());toggle->click();QVERIFY(preview->expanded());
        QTRY_VERIFY(BrowserHints::instance()->completed(BrowserHints::Kind::Preview));QTRY_VERIFY(!tip->bubble());
        QVERIFY(RuntimePaths::settings().value("fileBrowser/previewHintCompleted").toBool());
        toggle->click();QVERIFY(!preview->expanded());QVERIFY(!tip->bubble());
    }
    void firstUseToolbarNoticeWaitsAcrossOtherPagesAndOnlyCompletesOnTheActualMenu(){
        QTemporaryDir preferences;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        auto settings=RuntimePaths::settings();settings.setValue("fileBrowser/toolbarHintCompleted",false);settings.sync();
        auto *hints=BrowserHints::instance();TemplateWindow window;window.restoreNavigation();window.showPage(SideNavigation::LayoutPage);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY_WITH_TIMEOUT(hints->shouldShow(),3500);QVERIFY(!window.findChild<NoticeTip *>("browserToolbarHint"));
        window.showPage(SideNavigation::FilesPage);auto *tip=window.findChild<NoticeTip *>("browserToolbarHint");QVERIFY(tip);QTRY_VERIFY(tip->bubble());
        QVERIFY(!tip->bubble()->findChild<QAbstractButton *>("noticeTipClose"));QCOMPARE(tip->bubble()->property("noticePlacement").toInt(),int(AppToolTip::Placement::Below));
        const auto point=tip->bubble()->rect().center();QMouseEvent release(QEvent::MouseButtonRelease,point,tip->bubble()->mapToGlobal(point),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(tip->bubble(),&release);QVERIFY(hints->shouldShow());
        window.showPage(SideNavigation::LayoutPage);window.showPage(SideNavigation::FilesPage);QVERIFY(hints->shouldShow());
        auto *toolbar=window.findChild<QWidget *>("browserNavigationButtons");QVERIFY(toolbar);
        QContextMenuEvent menu(QContextMenuEvent::Mouse,toolbar->rect().center(),toolbar->mapToGlobal(toolbar->rect().center()));QApplication::sendEvent(toolbar,&menu);
        QTRY_VERIFY(QApplication::activePopupWidget());QVERIFY(!hints->shouldShow());QVERIFY(RuntimePaths::settings().value("fileBrowser/toolbarHintCompleted").toBool());QApplication::activePopupWidget()->close();
    }
    void installationExitAndTerminalCollectionRespectOwnedRuntimeLifetimes(){
        QTemporaryDir jobs,foreign;QVERIFY(QDir(jobs.path()).mkpath("runtime"));QVERIFY(QDir(foreign.path()).mkpath("runtime"));
        const auto helper=QString::fromUtf8(FRAME_UPDATE_EXIT_HELPER),name=QFileInfo(helper).fileName();
        const auto binary=jobs.filePath("runtime/"+name),other=foreign.filePath("runtime/"+name);
        QVERIFY(QFile::copy(helper,binary));QVERIFY(QFile::copy(helper,other));const auto installation=jobs.path();
        const auto start=[&](QProcess &child,const QString &program,const QString &installation){
            auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_UPDATE_EXIT_ROOT",installation);
            environment.insert("PATH",QCoreApplication::applicationDirPath()+QDir::listSeparator()+environment.value("PATH"));child.setProcessEnvironment(environment);
            child.setProcessChannelMode(QProcess::MergedChannels);
            child.start(program,{"installationExitAndTerminalCollectionRespectOwnedRuntimeLifetimes"});
            if(!child.waitForStarted(5000))return false;
            QByteArray output;
            for(int line=0;line<32;++line){
                if(!child.canReadLine()&&!child.waitForReadyRead(5000)){qWarning().noquote()<<output<<child.errorString()<<child.state()<<child.exitCode()<<child.exitStatus();return false;}
                const auto value=child.readLine();output+=value;if(value.trimmed()=="READY")return true;
            }
            qWarning().noquote()<<output;
            return false;
        };
        QProcess first,second,stalled,unrelated;QVERIFY(start(first,binary,installation));QVERIFY(start(second,binary,installation));
        auto stalledEnvironment=QProcessEnvironment::systemEnvironment();stalledEnvironment.insert("FRAME_UPDATE_EXIT_ROOT",installation);stalledEnvironment.insert("FRAME_UPDATE_EXIT_STALL_AFTER_SIGNAL","1");
        stalledEnvironment.insert("PATH",QCoreApplication::applicationDirPath()+QDir::listSeparator()+stalledEnvironment.value("PATH"));stalled.setProcessEnvironment(stalledEnvironment);
        stalled.setProcessChannelMode(QProcess::MergedChannels);
        stalled.start(binary,{});QVERIFY(stalled.waitForStarted(5000));
        for(int line=0;line<32&&!stalled.canReadLine();++line)QVERIFY(stalled.waitForReadyRead(5000));QCOMPARE(stalled.readLine().trimmed(),QByteArray("READY"));
        QVERIFY(start(unrelated,other,foreign.path()));
        const auto native=[](const QString &value){return std::filesystem::u8path(value.toUtf8().constData());};
        const auto installed=native(installation);std::string error;
        QVERIFY(!NativeUpdate::runtimeQuiescent(installed,&error));
        const auto jobRoot=native(jobs.path());
        const auto completed=NativeUpdate::updateJobsDirectory(jobRoot)/std::string(32,'a');
        const auto active=NativeUpdate::updateJobsDirectory(jobRoot)/std::string(32,'b');
        QVERIFY(NativeUpdate::makeDirectory(completed/"payload",&error));QVERIFY(NativeUpdate::makeDirectory(active/"payload",&error));
        QVERIFY(NativeUpdate::durableWrite(completed/"result","failed\nretained diagnostic\n",&error));
        QVERIFY(NativeUpdate::durableWrite(completed/"complete-payload","1\n",&error));
        {
            NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(jobRoot));QVERIFY(lock.acquired());
            QVERIFY2(NativeUpdate::collectFinishedUpdateJobs(jobRoot,lock,&error),error.c_str());
            QVERIFY(!std::filesystem::exists(completed/"payload"));QVERIFY(!std::filesystem::exists(completed/"complete-payload"));
            QVERIFY(std::filesystem::exists(active/"payload"));
        }
        QVERIFY2(NativeUpdate::waitForRuntimeExit(installed,1000,&error),error.c_str());
        QVERIFY(first.waitForFinished(5000)||first.state()==QProcess::NotRunning);QCOMPARE(first.exitCode(),0);
        QVERIFY(second.waitForFinished(5000)||second.state()==QProcess::NotRunning);QCOMPARE(second.exitCode(),0);
        QVERIFY(stalled.waitForFinished(5000)||stalled.state()==QProcess::NotRunning);
        QCOMPARE(unrelated.state(),QProcess::Running);
        QVERIFY2(NativeUpdate::waitForRuntimeExit(native(foreign.path()),10000,&error),error.c_str());
        QVERIFY(unrelated.waitForFinished(5000)||unrelated.state()==QProcess::NotRunning);QCOMPARE(unrelated.exitCode(),0);
    }
    void updateExitBypassesTrayMinimization(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        QSignalSpy exited(&policy,&ApplicationWindowPolicy::exitRequested);policy.requestExit();
        QCOMPARE(exited.count(),1);QVERIFY(!window.isVisible());policy.restore();QVERIFY(!window.isVisible());
    }
    void browserLaunchChannelForwardsSelectionIntoTheExistingChildHost(){
        const auto requested=qEnvironmentVariable("FRAME_BROWSER_CHANNEL_PROBE");
        if(!requested.isEmpty()){
            FileManagerChannel sender(requested);FileManagerIntegration::BrowseIntent intent;intent.requested=true;intent.directory=qEnvironmentVariable("FRAME_BROWSER_CHANNEL_DIRECTORY");intent.selection={qEnvironmentVariable("FRAME_BROWSER_CHANNEL_SELECTION")};
            QCOMPARE(sender.forward(intent),FileManagerChannel::Delivery::Accepted);return;
        }
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkdir("folder with spaces"));const auto folder=root.filePath("folder with spaces");
        QStringList paths;for(const auto *name:{"first.txt","second.txt"}){QFile file(QDir(folder).filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));file.close();paths.append(file.fileName());}
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));const auto previous=window.findChild<FileBrowser *>()->directory();
        FileManagerChannel channel(root.path());QVERIFY(channel.listen());int requests=0;
        channel.setHandler([&](const FileManagerIntegration::BrowseIntent &intent){++requests;window.openExternalLocation(intent.directory,intent.selection);});
        auto *host=ChildWindowHost::forOwner(&window);
        for(const auto &path:paths){
            QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_BROWSER_CHANNEL_PROBE",root.path());environment.insert("FRAME_BROWSER_CHANNEL_DIRECTORY",folder);environment.insert("FRAME_BROWSER_CHANNEL_SELECTION",path);child.setProcessEnvironment(environment);
            const int count=requests;child.start(QCoreApplication::applicationFilePath(),{"browserLaunchChannelForwardsSelectionIntoTheExistingChildHost"});QVERIFY(child.waitForStarted());QTRY_COMPARE(requests,count+1);QVERIFY(child.state()==QProcess::NotRunning||child.waitForFinished(10000));QCOMPARE(child.exitCode(),0);QCOMPARE(host->windowCount(),1);
            FileBrowser *opened=nullptr;for(auto *top:QApplication::topLevelWidgets())if(top!=&window)if(auto *page=top->findChild<FilesPage *>())opened=page->browser();
            QVERIFY(opened);QTRY_VERIFY2(opened->selectedIds().contains(path),qPrintable(QString("request=%1 directory=%2 selected=%3 retained=%4 pending=%5").arg(path,opened->directory(),opened->selectedIds().join('|'),opened->state().selection.join('|')).arg(opened->state().rows?1:0)));QCOMPARE(opened->directory(),folder);QCOMPARE(window.findChild<FileBrowser *>()->directory(),previous);
        }
        QVERIFY(host->closeChildren());
    }
    void browserLaunchChannelAcceptsNativePathCase(){
        QTemporaryDir root;const auto folder=root.filePath("mixedCase"),file=QDir(folder).filePath("item.txt");
        QVERIFY(QDir().mkpath(folder));
        const auto variant=QDir(folder.toUpper()).filePath("other.txt");
        const auto intent=FileManagerIntegration::browseIntent({"application","--select",file,variant});
#ifdef Q_OS_WIN
        QCOMPARE(intent.selection.size(),2);QVERIFY(FileManagerIntegration::sameDirectory(folder,folder.toUpper()));
        FileManagerChannel channel(root.path());QVERIFY(channel.listen());int requests=0;FileManagerIntegration::BrowseIntent received;
        channel.setHandler([&](const FileManagerIntegration::BrowseIntent &value){++requests;received=value;});
        QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_BROWSER_CHANNEL_PROBE",root.path());
        environment.insert("FRAME_BROWSER_CHANNEL_DIRECTORY",folder);environment.insert("FRAME_BROWSER_CHANNEL_SELECTION",variant);child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(),{"browserLaunchChannelForwardsSelectionIntoTheExistingChildHost"});QVERIFY(child.waitForStarted());
        QTRY_COMPARE(requests,1);QVERIFY(child.state()==QProcess::NotRunning||child.waitForFinished(10000));QCOMPARE(child.exitCode(),0);QCOMPARE(received.selection,QStringList{variant});
#else
        QCOMPARE(intent.selection.size(),1);QVERIFY(!FileManagerIntegration::sameDirectory(folder,folder.toUpper()));
#endif
    }
    void browserLaunchChannelForwardsActivation(){
        const auto requested=qEnvironmentVariable("FRAME_BROWSER_ACTIVATION_PROBE");
        if(!requested.isEmpty()){FileManagerChannel sender(requested);QCOMPARE(sender.forward({}),FileManagerChannel::Delivery::Accepted);return;}
        QTemporaryDir root;TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window);window.showMinimized();QTRY_VERIFY(window.isMinimized());
        FileManagerChannel channel(root.path());QVERIFY(channel.listen());int activations=0;
        channel.setHandler([&](const FileManagerIntegration::BrowseIntent &intent){if(!intent.requested){++activations;policy.restore();}});
        QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_BROWSER_ACTIVATION_PROBE",root.path());child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(),{"browserLaunchChannelForwardsActivation"});QVERIFY(child.waitForStarted());QTRY_COMPARE(activations,1);
        QVERIFY(child.state()==QProcess::NotRunning||child.waitForFinished(10000));QCOMPARE(child.exitCode(),0);
        QTRY_VERIFY(window.isVisible()&&!window.isMinimized());
    }
    void browserLaunchChannelAcceptsDuringSlowWindowStartup(){
        const auto requested=qEnvironmentVariable("FRAME_BROWSER_SLOW_START_PROBE");
        if(!requested.isEmpty()){FileManagerChannel sender(requested);QCOMPARE(sender.forward({}),FileManagerChannel::Delivery::Accepted);return;}
        QTemporaryDir root;FileManagerChannelService service(root.path());QVERIFY(service.listen());
        QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_BROWSER_SLOW_START_PROBE",root.path());child.setProcessEnvironment(environment);
        child.start(QCoreApplication::applicationFilePath(),{"browserLaunchChannelAcceptsDuringSlowWindowStartup"});QVERIFY(child.waitForStarted());
        // The GUI deliberately does not process events until the other process exits.
        QVERIFY(child.waitForFinished(10000));QCOMPARE(child.exitCode(),0);
        QObject receiver;int activations=0;service.setHandler(&receiver,[&](const FileManagerIntegration::BrowseIntent &intent){if(!intent.requested)++activations;});
        QTRY_COMPARE(activations,1);
    }
    void titleNavigationRevealsHiddenSidebarEvenOnTheCurrentPage(){
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *splitter=window.findChild<NavigationSplitter *>();QVERIFY(splitter);
        for(const auto &entry:{qMakePair("showReleaseNotes",int(SideNavigation::AboutPage)),qMakePair("showPreferences",int(SideNavigation::LayoutPage))}){
            for(int repeat=0;repeat<2;++repeat){
                splitter->setNavigationVisible(false);QTRY_VERIFY(splitter->widget(0)->isHidden());
                auto *action=window.findChild<QAction *>(entry.first);QVERIFY(action);action->trigger();
                QCOMPARE(window.currentPage(),entry.second);QVERIFY(splitter->navigationVisible());QTRY_VERIFY(!splitter->widget(0)->isHidden());
            }
        }
    }
    void externalFolderEntryOpensAnIndependentWindowWithoutChangingTheMainBrowser(){
        QTemporaryDir files;QFile item(files.filePath("selected.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        TemplateWindow window;auto *mainBrowser=window.findChild<FileBrowser *>();QVERIFY(mainBrowser);const auto previous=mainBrowser->directory();
        QVERIFY(!mainBrowser->shellWindowRegistrationEnabled());
        auto *splitter=window.findChild<NavigationSplitter *>();QVERIFY(splitter);const bool navigation=splitter->navigationVisible();
        window.openExternalLocation(files.path(),{item.fileName()});QVERIFY(!window.isVisible());
        auto *host=ChildWindowHost::forOwner(&window);QCOMPARE(host->windowCount(),1);
        FileBrowser *browser=nullptr;for(auto *top:QApplication::topLevelWidgets())if(top!=&window&&top->isVisible())if(auto *page=top->findChild<FilesPage *>())browser=page->browser();
        QVERIFY(browser);QCOMPARE(browser->directory(),files.path());QVERIFY(browser!=mainBrowser);
        QVERIFY(browser->shellWindowRegistrationEnabled());
        QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(files.path()));QTRY_VERIFY(browser->selectedIds().contains(item.fileName()));
        for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            browser->setMode(mode);QTRY_VERIFY(browser->settleRestoration());
            auto *search=browser->findChild<QLineEdit *>("browserSearch");QVERIFY(search);search->setText("not-the-selected-file");
            QTRY_VERIFY(!browser->selectedIds().contains(item.fileName()));
            window.openExternalLocation(files.path(),{item.fileName()});QCOMPARE(host->windowCount(),1);
            QTRY_VERIFY(browser->selectedIds().contains(item.fileName()));QCOMPARE(search->text(),QString());
        }
        const auto newer=files.filePath("new selection.txt");QFile next(newer);QVERIFY(next.open(QIODevice::WriteOnly));next.close();
        browser->revealSelection({newer},false);QTRY_VERIFY(browser->selectedIds().contains(newer));
        QCOMPARE(mainBrowser->directory(),previous);QCOMPARE(splitter->navigationVisible(),navigation);QVERIFY(host->closeChildren());
    }
    void sidebarVisibilityPersistsBeforeTheNextWindowIsShown(){
        QTemporaryDir preferences;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *splitter=window.findChild<NavigationSplitter *>();QVERIFY(splitter);splitter->setNavigationVisible(false);QTRY_VERIFY(splitter->widget(0)->isHidden());}
        {TemplateWindow window;window.restoreNavigation();auto *splitter=window.findChild<NavigationSplitter *>();QVERIFY(splitter);QVERIFY(!splitter->navigationVisible());
            QVERIFY(splitter->widget(0)->isHidden());window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QVERIFY(splitter->widget(0)->isHidden());
            splitter->setNavigationVisible(true);QTRY_COMPARE(splitter->findChild<QVariantAnimation *>("sidebarWidthTransition")->state(),QAbstractAnimation::Stopped);}
        {TemplateWindow window;window.restoreNavigation();QVERIFY(window.findChild<NavigationSplitter *>()->navigationVisible());}
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *splitter=window.findChild<NavigationSplitter *>();splitter->setNavigationVisible(false);window.hide();}
        {TemplateWindow window;window.restoreNavigation();QVERIFY(!window.findChild<NavigationSplitter *>()->navigationVisible());}
    }
    void titleToggleSharesTheSidebarTransitionOwner(){
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *navigation=window.findChild<SideNavigation *>();QVERIFY(navigation);
        auto *button=window.titleBar()->findChild<QAbstractButton *>("toggleSideNavigationButton");QVERIFY(button);QVERIFY(navigation->isCollapsed());
        QVERIFY(qAbs(button->pos().x()-button->pos().y())<=1);
        QCOMPARE(button->size(),window.titleBar()->minimizeButton->size());
#ifdef Q_OS_WIN
        const auto point=button->mapTo(&window,button->rect().center());POINT screen{qRound(point.x()*window.devicePixelRatioF()),qRound(point.y()*window.devicePixelRatioF())};
        const auto handle=reinterpret_cast<HWND>(window.winId());QVERIFY(ClientToScreen(handle,&screen));QCOMPARE(SendMessageW(handle,WM_NCHITTEST,0,MAKELPARAM(screen.x,screen.y)),LRESULT(HTCLIENT));
#endif
        const int compact=navigation->width();button->click();QTRY_VERIFY(navigation->isHidden());QVERIFY(navigation->isCollapsed());
        button->click();QTRY_VERIFY(!navigation->isHidden());QTRY_COMPARE(navigation->width(),compact);button->click();button->click();QTRY_VERIFY(!navigation->isHidden());QTRY_COMPARE(navigation->width(),compact);
    }
    void configuredTrayIsPublishedBeforeTheFirstClose(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;int published=0;ApplicationWindowPolicy policy(&window,&behavior,[&](QSystemTrayIcon *){++published;return true;});
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QTRY_COMPARE(published,1);QVERIFY(window.isVisible());QVERIFY(!window.isMinimized());
        QVERIFY(policy.findChild<QSystemTrayIcon *>());policy.restore();QCOMPARE(published,1);
    }
    void sidebarReopeningHasNoFinalWidthRecoil(){
        const int previousScale=Theme::scalePercent();const auto restoreScale=qScopeGuard([&]{Theme::setScalePercent(previousScale);});
        class Widths final:public QObject {public:QList<int> samples;bool recording=false;bool eventFilter(QObject *owner,QEvent *event)override{if(recording&&static_cast<QWidget *>(owner)->isVisible()&&event->type()==QEvent::Resize)samples.append(static_cast<QResizeEvent *>(event)->size().width());return false;}} widths;
        for(int scale:{85,100,125,150}){
            Theme::setScalePercent(scale);TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *navigation=window.findChild<SideNavigation *>();auto *splitter=window.findChild<NavigationSplitter *>();auto *button=window.titleBar()->findChild<QAbstractButton *>("toggleSideNavigationButton");QVERIFY(navigation&&splitter&&button);navigation->installEventFilter(&widths);
            auto *caption=window.titleBar();auto *title=caption->findChild<QLabel *>("captionTitle");QVERIFY(title);
            QCOMPARE(title->mapTo(caption,QPoint()).x()-button->mapTo(caption,QPoint(button->width(),0)).x(),Theme::dp(Theme::captionButtonSpacing));
            for(int cycle=0;cycle<3;++cycle){
                const int target=navigation->width();widths.samples.clear();widths.recording=true;button->click();QTRY_VERIFY(navigation->isHidden());widths.recording=false;
                QVERIFY(!widths.samples.isEmpty());int closing=target;for(int width:widths.samples){QVERIFY2(width<=closing,"Sidebar contraction must not rebound before it hides");closing=width;}
                widths.samples.clear();widths.recording=true;button->click();
                QTRY_COMPARE(splitter->findChild<QVariantAnimation *>("sidebarWidthTransition")->state(),QAbstractAnimation::Stopped);widths.recording=false;
                QCOMPARE(navigation->width(),target);QVERIFY(!widths.samples.isEmpty());int previous=0;
                QVERIFY(splitter->handle(1)->isVisible());
                const auto handle=splitter->handle(1)->geometry();
                QVERIFY(handle.contains(QPoint(navigation->geometry().right(),navigation->height()/2)));
                qInfo()<<"sidebar-reopen-widths"<<scale<<target<<widths.samples;
                for(int width:widths.samples){QVERIFY2(width>=previous,"Sidebar expansion must not reverse during or after its submitted transition");QVERIFY(width<=target);previous=width;}
            }
            navigation->removeEventFilter(&widths);
        }
    }
    void navigationHandleKeepsInvisibleResizeTarget(){
        const int previousScale=Theme::scalePercent();
        const auto restoreScale=qScopeGuard([&]{Theme::setScalePercent(previousScale);});
        for(int scale:{85,100,125,150}){
            Theme::setScalePercent(scale);TemplateWindow window;window.resize(960,640);window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *splitter=window.findChild<NavigationSplitter *>();QVERIFY(splitter);
            auto *navigation=window.findChild<SideNavigation *>();QVERIFY(navigation);
            auto *handle=splitter->handle(1);QVERIFY(handle&&handle->isVisible());
            QCOMPARE(splitter->handleWidth(),0);
            QVERIFY(handle->geometry().contains(QPoint(navigation->geometry().right(),navigation->height()/2)));
            const QPoint boundary=handle->mapFrom(splitter,QPoint(navigation->geometry().right(),navigation->height()/2));
            QCOMPARE(splitter->childAt(handle->mapTo(splitter,boundary)),static_cast<QWidget *>(handle));
            QCOMPARE(handle->cursor().shape(),Qt::SplitHCursor);
        }
    }
    void maximizingDoesNotReplaceTheBrowserOrItsSort_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void maximizingDoesNotReplaceTheBrowserOrItsSort(){
        class Paints final:public QObject {public:int count=0;bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Paint)++count;return false;}} paints;
        QFETCH(int,mode);QTemporaryDir files,startup;for(int i=0;i<60;++i){QFile file(files.filePath(QString("Item-%1.dat").arg(i,3,10,QChar('0'))));QVERIFY(file.open(QIODevice::WriteOnly));QVERIFY(file.write(QByteArray(i+1,'x'))>0);QVERIFY(file.setFileTime(QDateTime::fromSecsSinceEpoch(1600000000+i),QFileDevice::FileModificationTime));}
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);browser->setMode(FileBrowser::Mode(mode));QVERIFY(browser->navigate(files.path()));
        QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(files.path()));QTRY_VERIFY(browser->settleRestoration());
        const auto identities=[browser]{QStringList ids;auto *view=browser->activeView();for(int row=0;row<view->model()->rowCount(view->rootIndex());++row)ids.append(view->model()->index(row,0,view->rootIndex()).data(FileModel::IdentityRole).toString());return ids;};
        for(int column:{0,1,3}){
            browser->sort(column,Qt::DescendingOrder);QCOMPARE(identities().size(),60);const auto before=identities();auto *view=browser->activeView();view->viewport()->installEventFilter(&paints);
            int painted=paints.count;view->viewport()->update();QTRY_VERIFY(paints.count>painted);
            view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum()/3);const auto anchor=browser->state();
            for(int turn=0;turn<2;++turn){
#ifdef Q_OS_WIN
                SendMessageW(reinterpret_cast<HWND>(window.winId()),WM_NCLBUTTONDBLCLK,HTCAPTION,0);
#else
                window.toggleMaximized();
#endif
                QTRY_COMPARE(window.isMaximized(),turn==0);QCOMPARE(window.findChild<FileBrowser *>(),browser);QCOMPARE(identities(),before);QCOMPARE(browser->state().sortColumn,column);QCOMPARE(browser->state().sortOrder,Qt::DescendingOrder);
                if(mode!=2)QCOMPARE(browser->state().scrollIdentity,anchor.scrollIdentity);
            }
        }
    }
    void trayHidePreservesPlacementAndCaptionUsesNativeMinimize(){
#ifndef Q_OS_WIN
        QSKIP("Windows system command delivery; Linux uses its platform window state");
#else
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        HWND shadow=FindWindowExW(nullptr,nullptr,L"FramelessNativeShadowWindow",nullptr);QVERIFY(shadow);QTRY_VERIFY(IsWindowVisible(shadow));
        int commands=0;const auto target=reinterpret_cast<HWND>(window.winId());
        QVERIFY(SetPropW(target,L"FrameTestMinimizeCount",reinterpret_cast<HANDLE>(&commands)));
        const HHOOK hook=SetWindowsHookExW(WH_CALLWNDPROC,observeMinimizeCommand,nullptr,GetCurrentThreadId());QVERIFY(hook);
        const auto cleanup=qScopeGuard([&]{UnhookWindowsHookEx(hook);RemovePropW(target,L"FrameTestMinimizeCount");});
        window.titleBar()->minimizeButton->click();QVERIFY(window.isMinimized());QCOMPARE(commands,1);QVERIFY(!IsWindow(shadow));
        policy.restore();QTRY_VERIFY(!window.isMinimized());shadow=FindWindowExW(nullptr,nullptr,L"FramelessNativeShadowWindow",nullptr);QVERIFY(shadow);QTRY_VERIFY(IsWindowVisible(shadow));
        QVERIFY(!window.close());QVERIFY(!window.isMinimized());QVERIFY(!window.isVisible());QCOMPARE(commands,1);QVERIFY(!IsWindow(shadow));
        policy.restore();QTRY_VERIFY(!window.isMinimized());
        FramelessWindow child(&window);child.resize(400,300);child.show();QVERIFY(QTest::qWaitForWindowExposed(&child));
        child.windowHandle()->setTransientParent(window.windowHandle());
        QVERIFY(child.windowHandle()->transientParent());
        int childCommands=0;const auto childTarget=reinterpret_cast<HWND>(child.winId());
        QVERIFY(SetPropW(childTarget,L"FrameTestMinimizeCount",reinterpret_cast<HANDLE>(&childCommands)));
        const auto removeChild=qScopeGuard([&]{RemovePropW(childTarget,L"FrameTestMinimizeCount");});
        child.showMinimized();QVERIFY(child.isMinimized());QVERIFY(!window.isMinimized());QCOMPARE(childCommands,0);
#endif
    }
    void mainTitleUsesTheConfiguredVersion(){
        TemplateWindow window;
        auto *title=window.titleBar()->findChild<QLabel *>("captionTitle");QVERIFY(title);QVERIFY(title->isHidden());
        QCOMPARE(window.windowTitle(),QString::fromLatin1(ApplicationInfo::product));
    }
    void restoredShellDoesNotWaitForDirectoryEnumeration(){
        QTemporaryDir startup,files;QDir root(files.path());QVERIFY(root.mkpath("Parent/Child"));
        for(int i=0;i<180;++i)QVERIFY(root.mkdir(QString("Parent/Child/Folder-%1").arg(i)));
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.path()));QTRY_COMPARE(browser->directory(),root.path());
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={root.filePath("Parent"),root.filePath("Parent/Child")};
        browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
        QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));QJsonArray samples;
        for(int cycle=0;cycle<5;++cycle){
            QVERIFY(!window.close());QVERIFY(!window.isVisible());
            QElapsedTimer elapsed;elapsed.start();policy.restore();
            QVERIFY2(window.isVisible(),"Shell activation must not wait for asynchronous filesystem reconstruction");
            QVERIFY(window.updatesEnabled());browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            const auto shellNs=elapsed.nsecsElapsed();qint64 readyNs=browser->activeView()&&browser->activeView()->updatesEnabled()?shellNs:-1;
            const auto connection=connect(browser,&FileBrowser::restorationReady,&window,[&]{if(readyNs<0)readyNs=elapsed.nsecsElapsed();});
            QTRY_VERIFY(readyNs>=0);disconnect(connection);
            samples.append(QJsonObject{{"cycle",cycle},{"shellCallNs",shellNs},{"directoryReadySignalNs",readyNs}});
        }
        QFile evidence(QCoreApplication::applicationDirPath()+"/restore-latency.json");QVERIFY(evidence.open(QIODevice::WriteOnly));evidence.write(QJsonDocument(samples).toJson());
    }
    void shellSystemCommandRestorePresentsWithoutAnyAdditionalInput(){
#ifndef Q_OS_WIN
        QSKIP("Windows taskbar system-command path");
#else
        QTemporaryDir startup,files;QDir root(files.path());QVERIFY(root.mkdir("Parent"));
        for(int i=0;i<300;++i)QVERIFY(root.mkdir(QString("Parent/Folder-%1").arg(i)));
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(root.path()));
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.directory=state.directory.toCaseFolded();state.expanded={root.filePath("Parent").toCaseFolded()};browser->restoreState(state);
        QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Parent")));
        QTRY_VERIFY(browser->settleRestoration());
        const auto hwnd=reinterpret_cast<HWND>(window.winId());
        class Paints final:public QObject{public:TemplateWindow *window=nullptr;QString expected;QStringList failures;int count=0;bool wrongRoot=false,missingStructure=false;
            bool eventFilter(QObject *object,QEvent *e)override{
                auto *widget=qobject_cast<QWidget *>(object);
                if(e->type()==QEvent::Paint&&widget&&widget->window()==window){
                    if(auto *tree=qobject_cast<FileTree *>(widget->parentWidget());tree&&widget==tree->viewport()){
                        ++count;wrongRoot|=LocalFiles::pathIdentity(tree->rootIndex().data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(expected);
                        const auto parent=tree->model()->index(0,0,tree->rootIndex());
                        const bool missing=!parent.isValid()||!tree->isExpanded(parent)||
                            FileDelegate::disclosureRect(tree,parent).isEmpty()||tree->model()->rowCount(parent)!=300;
                        missingStructure|=missing;
                        if(missing&&failures.size()<8)failures.append(QString("paint=%1 parent=%2 expanded=%3 arrow=%4 children=%5").arg(count).arg(parent.data(FileModel::IdentityRole).toString()).arg(tree->isExpanded(parent)).arg(!FileDelegate::disclosureRect(tree,parent).isEmpty()).arg(tree->model()->rowCount(parent)));
                    }
                }return false;
            }} paints;
        paints.window=&window;paints.expected=files.path();qApp->installEventFilter(&paints);
        for(int cycle=0;cycle<3;++cycle){
            QVERIFY(PostMessageW(hwnd,WM_SYSCOMMAND,SC_MINIMIZE,0));QTRY_VERIFY(IsIconic(hwnd));
            paints.count=0;
            QVERIFY(PostMessageW(hwnd,WM_SYSCOMMAND,SC_RESTORE,0));QTRY_VERIFY(!IsIconic(hwnd));
            QTRY_VERIFY(window.updatesEnabled());QTRY_VERIFY(paints.count>0);
            browser=window.findChild<FileBrowser *>();QVERIFY(browser);QTRY_VERIFY(browser->settleRestoration());
            window.repaint();QCoreApplication::processEvents();QVERIFY2(!paints.wrongRoot,"No tree paint may expose Computer during taskbar snapshot-to-live handoff");
            QVERIFY2(!paints.missingStructure,qPrintable("Every restored tree paint must retain disclosure, expansion and loaded children: "+paints.failures.join(';')));
            HWND shadow=nullptr;
            QTRY_VERIFY((shadow=FindWindowExW(nullptr,nullptr,L"FramelessNativeShadowWindow",nullptr))!=nullptr);
            QTRY_VERIFY(IsWindowVisible(shadow));
        }
#endif
    }
    void retainedFilesystemIdentityUsesTheNativePlatformsPathRules_data(){
        QTest::addColumn<int>("mode");
        for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void retainedFilesystemIdentityUsesTheNativePlatformsPathRules(){
        QFETCH(int,mode);
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("MixedCase/Child"));
        const auto directory=files.filePath("MixedCase"),child=files.filePath("MixedCase/Child");
        FileBrowser original;original.resize(900,600);original.show();QVERIFY(QTest::qWaitForWindowExposed(&original));
        original.setMode(FileBrowser::Mode(mode));QVERIFY(original.navigate(directory));QTRY_VERIFY(original.settleRestoration());
        QTRY_COMPARE(original.activeView()->model()->rowCount(original.activeView()->rootIndex()),1);
        original.selectIds({child});auto state=original.retirementState();QVERIFY(state.rows);
#ifdef Q_OS_WIN
        state.directory=state.directory.toCaseFolded();state.expanded.insert(child.toCaseFolded());state.selection={child.toCaseFolded()};
#else
        state.expanded.insert(child);
#endif
        FileBrowser restored(nullptr,nullptr,FileBrowser::Presentation::Browser,&state);restored.resize(900,600);
        auto *view=restored.activeView();
        if(mode!=int(FileBrowser::Mode::Details))QVERIFY2(view->rootIndex().isValid(),"A retained non-root directory must never become the Computer root when its spelling differs");
        QCOMPARE(view->model()->rowCount(view->rootIndex()),1);
#ifdef Q_OS_WIN
        const auto sensitivity=Qt::CaseInsensitive;
#else
        const auto sensitivity=Qt::CaseSensitive;
#endif
        if(mode!=int(FileBrowser::Mode::Details))QCOMPARE(view->rootIndex().data(FileModel::IdentityRole).toString().compare(directory,sensitivity),0);
        restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));QTRY_VERIFY(restored.settleRestoration());
        if(mode!=int(FileBrowser::Mode::Details))QVERIFY(view->rootIndex().isValid());QCOMPARE(view->model()->rowCount(view->rootIndex()),1);
        QCOMPARE(restored.selectedIds().size(),1);QCOMPARE(LocalFiles::pathIdentity(restored.selectedIds().first()),LocalFiles::pathIdentity(child));
#ifdef Q_OS_WIN
        const auto before=restored.state();QVERIFY(restored.navigate(directory.toUpper()));QCOMPARE(restored.state().history.size(),before.history.size());QCOMPARE(restored.selectedIds().size(),1);
#else
        const auto distinct=files.filePath("mixedcase");QVERIFY(QDir().mkpath(distinct));QVERIFY(restored.navigate(distinct));QCOMPARE(restored.directory(),distinct);QVERIFY(restored.selectedIds().isEmpty());
#endif
    }
    void pageChangeDuringRecoveryCannotLeavePaintingSuspended(){
        QTemporaryDir startup,files;QDir root(files.path());QVERIFY(root.mkdir("Parent"));
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(root.path()));
        QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.path()));
        window.showMinimized();window.restoreFromMinimized();window.showPage(SideNavigation::ItemsPage);
        QTRY_VERIFY_WITH_TIMEOUT(window.updatesEnabled(),5000);
        QCOMPARE(window.currentPage(),int(SideNavigation::ItemsPage));
    }
    void interruptedTaskbarRecoveryCannotLeavePaintingSuspended(){
        QTemporaryDir startup,files;QDir root(files.path());QVERIFY(root.mkdir("Parent"));
        for(int i=0;i<300;++i)QVERIFY(root.mkdir(QString("Parent/Folder-%1").arg(i)));
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(root.path()));
        auto state=browser->state();state.expanded={root.filePath("Parent")};browser->restoreState(state);
        QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Parent")));
        window.showMinimized();window.restoreFromMinimized();
        // Re-suspension may destroy the page that owns the asynchronous ready signal.
        window.showMinimized();window.restoreFromMinimized();
        QTRY_VERIFY_WITH_TIMEOUT(window.updatesEnabled(),5000);
        QVERIFY(window.findChild<FileBrowser *>());
    }
    void taskbarExpandedRecoveryRestoresUpdatesThroughoutWidgetTree(){
        QTemporaryDir startup,files;QDir root(files.path());
        QVERIFY(root.mkpath("Parent/Child/Nested"));
        for(int i=0;i<200;++i)QVERIFY(root.mkdir(QString("Parent/Child/Folder-%1").arg(i)));
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.path()));QTRY_COMPARE(browser->directory(),root.path());
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;
        state.expanded={root.filePath("Parent"),root.filePath("Parent/Child"),root.filePath("Parent/Child/Nested")};
        browser->restoreState(state);QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Parent/Child")));
        for(int cycle=0;cycle<6;++cycle){
            window.showMinimized();QVERIFY(window.isMinimized());window.restoreFromMinimized();
            QTRY_VERIFY_WITH_TIMEOUT(window.updatesEnabled(),5000);
            QTRY_VERIFY((browser=window.findChild<FileBrowser *>())&&browser->activeView()&&browser->activeView()->updatesEnabled());
            for(auto *widget:window.findChildren<QWidget *>())if(widget->isVisible())
                QVERIFY2(widget->updatesEnabled(),qPrintable(QString::fromLatin1(widget->metaObject()->className())+':'+widget->objectName()));
            browser=window.findChild<FileBrowser *>();QVERIFY(browser);
            QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Parent/Child")));
        }
    }
    void neutralCaptionIsPaintedBeforeTrayPageRelease(){
        struct PaintObserver final:QObject{
            QAbstractButton *button=nullptr;int neutral=0;
            bool eventFilter(QObject *,QEvent *event) override{
                if(event->type()==QEvent::Paint&&!button->underMouse()&&!button->isDown())++neutral;
                return false;
            }
        } observer;
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        observer.button=window.titleBar()->closeButton;observer.button->installEventFilter(&observer);
        observer.button->setAttribute(Qt::WA_UnderMouse,true);observer.button->setDown(true);observer.button->repaint();observer.neutral=0;
        bool paintedBeforeRelease=false,retiredWhileVisible=false,retiredAfterMinimize=false,publishedAfterMinimize=false;
        connect(browser,&QObject::destroyed,&window,[&]{
            paintedBeforeRelease=observer.neutral>0;retiredWhileVisible=window.isVisible()&&!window.isMinimized();retiredAfterMinimize=window.isMinimized();
#ifdef Q_OS_WIN
            retiredAfterMinimize=retiredAfterMinimize&&IsIconic(reinterpret_cast<HWND>(window.winId()));
#endif
        });
        ApplicationWindowPolicy policy(&window,&behavior,[&](QSystemTrayIcon *){publishedAfterMinimize=window.isMinimized();return publishedAfterMinimize;});
        QVERIFY(!window.close());QVERIFY(!window.isVisible());QTRY_VERIFY(paintedBeforeRelease);
        QVERIFY2(!retiredWhileVisible,"Never erase the still-visible body while its external shadow remains mapped");
        QVERIFY2(retiredAfterMinimize,"Tray close must share the actual minimize path before retiring page objects");
        QVERIFY2(publishedAfterMinimize,"Native minimization must begin before a potentially slow tray publication");
    }
    void neutralCaptionIsPaintedBeforeTaskbarMinimize(){
        struct PaintObserver final:QObject{
            QAbstractButton *button=nullptr;int neutral=0;
            bool eventFilter(QObject *,QEvent *event) override{
                if(event->type()==QEvent::Paint&&!button->underMouse()&&!button->isDown())++neutral;
                return false;
            }
        } observer;
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        observer.button=window.titleBar()->minimizeButton;observer.button->installEventFilter(&observer);
        observer.button->setAttribute(Qt::WA_UnderMouse,true);observer.button->setDown(true);observer.button->repaint();observer.neutral=0;
        window.showMinimized();QVERIFY(window.isMinimized());QVERIFY(observer.neutral>0);
    }
    void presentationCommitClearsCaptionReentryAfterUpdatesResume(){
        struct Reentry final:QObject{
            TitleBar *bar=nullptr;bool observed=false;
            bool eventFilter(QObject *,QEvent *event) override{
                if(event->type()==QEvent::Show){observed=true;for(auto *button:{bar->minimizeButton,bar->maximizeButton,bar->closeButton}){
                    button->setAttribute(Qt::WA_UnderMouse,true);button->setDown(true);
                }}
                return false;
            }
        } reentry;
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        QVERIFY(!window.close());reentry.bar=window.titleBar();window.installEventFilter(&reentry);
        policy.restore();QTRY_VERIFY(window.isVisible());QVERIFY(reentry.observed);QVERIFY(window.updatesEnabled());
        for(auto *button:{reentry.bar->minimizeButton,reentry.bar->maximizeButton,reentry.bar->closeButton}){
            QVERIFY(!button->underMouse());QVERIFY(!button->isDown());
        }
    }
    void initTestCase(){QVERIFY(m_root.isValid());QVERIFY(RuntimePaths::initialize(m_root.path(),false));QVERIFY(ScrollStyle::install());}
    void init(){auto settings=RuntimePaths::settings();settings.remove("application");settings.remove("fileBrowser");settings.setValue("fileBrowser/toolbarHintCompleted",true);settings.remove("navigation/lastPage");settings.sync();QVERIFY(RuntimePaths::setUserData("fileBrowser/location",QVariantMap{}));}
    void cleanup(){Theme::setScalePercent(100);Theme::setDark(false);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);}
    void trayMenuUsesLogicalScreenAnchorEvenThroughBasePopup(){
        verifyContextMenuBodyAtScreenEdge();
        for(int scale:{85,100,125,150,200}){
            Theme::setScalePercent(scale);
            for(QRect screen:{QRect(0,0,1280,720),QRect(-1600,0,1600,900),QRect(1920,-400,960,1080)}){
                const QSize size(220,140);const int inset=AppMenu::shadowInset();
                for(QPoint anchor:{screen.topLeft(),screen.topRight(),screen.bottomLeft(),screen.bottomRight(),screen.center()}){
                    const QPoint position=AppMenu::anchoredPosition(anchor,size,screen,inset);
                    QVERIFY(screen.contains(QRect(position+QPoint(inset,inset),size-QSize(2*inset,2*inset))));
                }
                const int bodyWidth=size.width()-2*inset;
                const QPoint anchor=screen.bottomRight()-QPoint(bodyWidth/2,0);
                const QPoint position=AppMenu::anchoredPosition(anchor,size,screen,inset);
                QCOMPARE(position.x()+size.width()-inset,anchor.x());
                for(int x:{screen.left(),screen.center().x(),screen.right()+1-bodyWidth}){
                    const QPoint rightAnchor(x,screen.center().y());
                    const QPoint rightPosition=AppMenu::anchoredPosition(rightAnchor,size,screen,inset);
                    QCOMPARE(rightPosition.x()+inset,x);
                }
            }
            AppMenu menu;menu.addAction("Restore");menu.addAction("Exit");
            const QRect available=QGuiApplication::primaryScreen()->availableGeometry();
            const QPoint anchor=available.bottomRight()-QPoint(100,0);
            QPoint pointer=anchor;int reads=0;
            menu.setScreenAnchor([&]{++reads;return pointer;});
            static_cast<QMenu *>(&menu)->popup(available.topLeft());
            QVERIFY(QTest::qWaitForWindowExposed(&menu));
            QCOMPARE(menu.pos(),AppMenu::anchoredPosition(anchor,menu.size(),available,AppMenu::shadowInset()));
            QCOMPARE(reads,1);pointer=available.center();menu.refreshContentLayout();
            QCOMPARE(reads,1);QCOMPARE(menu.pos(),AppMenu::anchoredPosition(anchor,menu.size(),available,AppMenu::shadowInset()));
            const QRect body(menu.mapToGlobal(menu.bodyRect().topLeft()),menu.bodyRect().size());
            QVERIFY(available.bottom()-body.bottom()<=1);
            menu.hide();
        }
    }
    void closePreferencesAndNavigationPersistUnderRootConfig(){
        QCOMPARE(QFileInfo(RuntimePaths::settings().fileName()).absoluteFilePath(),m_root.filePath("config/settings.ini"));
        QTemporaryDir startup;
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        for(auto action:{ApplicationBehavior::CloseAction::Ask,ApplicationBehavior::CloseAction::Exit,ApplicationBehavior::CloseAction::Tray}){
            QVERIFY(behavior.setCloseAction(action));ApplicationBehavior reopened(nullptr,launcher(),startup.path());QCOMPARE(reopened.closeAction(),action);
        }
        QVERIFY(!behavior.setCloseAction(static_cast<ApplicationBehavior::CloseAction>(99)));
        {
            TemplateWindow window;window.restoreNavigation();window.showPage(SideNavigation::ComponentLibrary);
            QCOMPARE(RuntimePaths::settings().value("navigation/lastPage").toString(),QString("components"));
        }
        {
            TemplateWindow reopened;reopened.restoreNavigation();QCOMPARE(reopened.currentPage(),int(SideNavigation::ComponentLibrary));
            reopened.showPage(SideNavigation::LayoutPage);
        }
        TemplateWindow reopened;reopened.restoreNavigation();QCOMPARE(reopened.currentPage(),int(SideNavigation::LayoutPage));
        auto settings=RuntimePaths::settings();settings.setValue("navigation/lastPage","unknown");settings.sync();
        TemplateWindow invalid;invalid.restoreNavigation();QCOMPARE(invalid.currentPage(),int(SideNavigation::FilesPage));
    }
    void restartOnAnotherPagePreservesTheBrowserLocationAndTree(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Parent/Child"));
        const QSet<QString> expanded{root.filePath("Parent"),root.filePath("Parent/Child")};
        for(const auto page:{SideNavigation::ComponentLibrary,SideNavigation::LayoutPage,SideNavigation::AboutPage}){
            {
                TemplateWindow window;window.restoreNavigation();window.showPage(SideNavigation::FilesPage);
                auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
                QVERIFY(browser->navigate(root.path()));auto state=browser->state();
                state.mode=FileBrowser::Mode::Tree;state.expanded=expanded;browser->restoreState(state);
                QTRY_VERIFY(browser->settleRestoration());window.showPage(page);
                QVERIFY(!window.findChild<FileBrowser *>());
            }
            TemplateWindow reopened;reopened.restoreNavigation();QCOMPARE(reopened.currentPage(),int(page));
            QVERIFY(!reopened.findChild<FileBrowser *>());reopened.showPage(SideNavigation::FilesPage);
            auto *browser=reopened.findChild<FileBrowser *>();QVERIFY(browser);
            QTRY_VERIFY(browser->settleRestoration());
            QCOMPARE(QDir::cleanPath(browser->state().directory),QDir::cleanPath(root.path()));
            QCOMPARE(browser->state().mode,FileBrowser::Mode::Tree);
            QCOMPARE(browser->state().expanded,expanded);
        }
    }
    void homeColumnsAndZoomPersistWithoutAResidentPage(){
        QByteArray treeColumns,detailsColumns;
        {
            FileBrowser browser;browser.enablePreferences();browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            browser.setZoom(135);auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
            tree->header()->resizeSection(0,420);treeColumns=FileTable::saveColumns(tree->header());
            browser.setMode(FileBrowser::Mode::Details);
            auto *table=qobject_cast<FileTable *>(browser.activeView());QVERIFY(table);
            table->horizontalHeader()->resizeSection(0,390);detailsColumns=FileTable::saveColumns(table->horizontalHeader());
            browser.setMode(FileBrowser::Mode::Tiles);browser.setZoom(180);
        }
        auto settings=RuntimePaths::settings();QCOMPARE(settings.value("fileBrowser/treeZoom").toInt(),135);
        QCOMPARE(settings.value("fileBrowser/tileZoom").toInt(),180);
        QCOMPARE(settings.value("fileBrowser/computerTreeHeader").toByteArray(),treeColumns);
        QCOMPARE(settings.value("fileBrowser/computerDetailsHeader").toByteArray(),detailsColumns);
        FileBrowser reopened;reopened.enablePreferences();const auto state=reopened.state();
        QCOMPARE(state.treeZoom,135);QCOMPARE(state.tileZoom,180);
        QCOMPARE(state.computerDetailsHeader,detailsColumns);
        QVERIFY(reopened.localFiles());
    }
    void computerAndFolderColumnWidthsPersistIndependently(){
        QTemporaryDir folder;QVERIFY(folder.isValid());
        for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
            QByteArray computerColumns,folderColumns;
            {
                FileBrowser browser;browser.enablePreferences();browser.resize(1100,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
                QVERIFY(browser.navigate(QString()));QTRY_VERIFY(browser.settleRestoration());browser.setMode(mode);QTRY_VERIFY(browser.settleRestoration());
                const auto header=[&]()->QHeaderView *{if(auto *tree=qobject_cast<FileTree *>(browser.activeView()))return tree->header();
                    if(auto *table=qobject_cast<FileTable *>(browser.activeView()))return table->horizontalHeader();return nullptr;};
                QVERIFY(header());header()->resizeSection(0,450);computerColumns=FileTable::saveColumns(header());
                QVERIFY(browser.navigate(folder.path()));QTRY_VERIFY(browser.settleRestoration());QVERIFY(header());
                header()->resizeSection(0,260);folderColumns=FileTable::saveColumns(header());QVERIFY(computerColumns!=folderColumns);
                QVERIFY(browser.navigate(QString()));QTRY_VERIFY(browser.settleRestoration());QVERIFY(header());
                QCOMPARE(header()->property("fileColumnRatios").toList(),[&]{QDataStream s(computerColumns);QByteArray native;QVariantList ratios;s>>native>>ratios;return ratios;}());
                QVERIFY(browser.navigate(folder.path()));QTRY_VERIFY(browser.settleRestoration());
                QCOMPARE(header()->property("fileColumnRatios").toList(),[&]{QDataStream s(folderColumns);QByteArray native;QVariantList ratios;s>>native>>ratios;return ratios;}());
            }
            const auto settings=RuntimePaths::settings();const auto computerKey=mode==FileBrowser::Mode::Tree?"fileBrowser/computerTreeHeader":"fileBrowser/computerDetailsHeader";
            const auto folderKey=mode==FileBrowser::Mode::Tree?"fileBrowser/treeHeader":"fileBrowser/detailsHeader";
            const auto savedComputer=settings.value(computerKey).toByteArray(),savedFolder=settings.value(folderKey).toByteArray();
            QVERIFY(!savedComputer.isEmpty());QVERIFY(!savedFolder.isEmpty());QVERIFY(savedComputer!=savedFolder);
            FileBrowser reopened;reopened.enablePreferences();reopened.resize(1100,700);reopened.show();QVERIFY(QTest::qWaitForWindowExposed(&reopened));
            reopened.setMode(mode);QTRY_VERIFY(reopened.settleRestoration());
            const auto header=[&]()->QHeaderView *{if(auto *tree=qobject_cast<FileTree *>(reopened.activeView()))return tree->header();
                if(auto *table=qobject_cast<FileTable *>(reopened.activeView()))return table->horizontalHeader();return nullptr;};
            const auto ratios=[](const QByteArray &saved){QDataStream s(saved);QByteArray native;QVariantList value;s>>native>>value;return value;};
            QVERIFY(reopened.navigate(QString()));QTRY_VERIFY(reopened.settleRestoration());QVERIFY(header());QCOMPARE(header()->property("fileColumnRatios").toList(),ratios(savedComputer));
            QVERIFY(reopened.navigate(folder.path()));QTRY_VERIFY(reopened.settleRestoration());QCOMPARE(header()->property("fileColumnRatios").toList(),ratios(savedFolder));
        }
    }
    void trayAndTaskbarRestoreTheActualNativeShadow(){
#ifndef Q_OS_WIN
        QSKIP("Windows external native shadow; other platforms use the inline shadow");
#else
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.resize(800,600);window.move(160,130);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        const auto hwnd=reinterpret_cast<HWND>(window.winId());
        const auto shadowVisible=[&]{const auto shadow=GetWindow(hwnd,GW_HWNDNEXT);wchar_t name[128]{};
            return shadow&&IsWindowVisible(shadow)&&GetClassNameW(shadow,name,128)>0&&QString::fromWCharArray(name)=="FramelessNativeShadowWindow";};
        QTRY_VERIFY_WITH_TIMEOUT(shadowVisible(),10000);
        for(int cycle=0;cycle<4;++cycle){
            if(cycle%2){window.showMinimized();QTRY_VERIFY(window.isMinimized());window.restoreFromMinimized();}
            else {QVERIFY(!window.close());QTRY_VERIFY(!window.isVisible());policy.restore();}
            QTRY_VERIFY_WITH_TIMEOUT(window.isVisible()&&!window.isMinimized(),10000);
            QTRY_VERIFY_WITH_TIMEOUT(shadowVisible(),10000);
        }
#endif
    }
    void nativeAutoStartIsOwnedIdempotentAndPersistent(){
        QTemporaryDir startup;QVERIFY(startup.isValid());
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());QSignalSpy completed(&behavior,&ApplicationBehavior::operationFinished);
        behavior.setAutoStartEnabled(true);QTRY_COMPARE(completed.size(),1);
        QVERIFY2(completed.last().at(0).toBool(),qPrintable(completed.last().at(1).toString()));
        QVERIFY(behavior.autoStartEnabled());QVERIFY(RuntimePaths::settings().value("application/autoStart").toBool());
        const auto path=behavior.autoStartState().value("path").toString();QVERIFY(QFileInfo(path).isFile());
        QVERIFY(QFileInfo(path).absolutePath()==startup.path());
        QVERIFY(setApplicationAutoStart(launcher(),true,startup.path()).value("ok").toBool());
        QCOMPARE(QDir(startup.path()).entryList(QDir::Files|QDir::NoDotAndDotDot).size(),1);
        ApplicationBehavior reopened(nullptr,launcher(),startup.path());reopened.refreshAutoStart();QTRY_VERIFY(!reopened.autoStartBusy());QVERIFY(reopened.autoStartEnabled());
        behavior.setAutoStartEnabled(false);QTRY_COMPARE(completed.size(),2);QVERIFY(completed.last().at(0).toBool());
        QVERIFY(!behavior.autoStartEnabled());QVERIFY(!RuntimePaths::settings().value("application/autoStart").toBool());QVERIFY(!QFileInfo::exists(path));
        QFile foreign(path);QVERIFY(foreign.open(QIODevice::WriteOnly));foreign.write("foreign startup item");foreign.close();
        QVERIFY(!setApplicationAutoStart(launcher(),true,startup.path()).value("ok").toBool());
        QVERIFY(!setApplicationAutoStart(launcher(),false,startup.path()).value("ok").toBool());
        QVERIFY(foreign.open(QIODevice::ReadOnly));QCOMPARE(foreign.readAll(),QByteArray("foreign startup item"));
    }
    void settingsFirstCardUsesSharedControlsAndSurvivesPageExit(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        auto *page=new LayoutSettingsPage(nullptr,&behavior);page->resize(700,600);page->show();QVERIFY(QTest::qWaitForWindowExposed(page));
        QTRY_VERIFY(!behavior.autoStartBusy());
        auto *card=page->findChild<QWidget *>("basicSettingsSurface");QVERIFY(card);
        auto *choice=card->findChild<QComboBox *>("closeWindowAction");auto *check=card->findChild<QCheckBox *>("loginAutoStart");
        QVERIFY(choice);QVERIFY(check);QCOMPARE(choice->count(),3);
        for(int index=0;index<3;++index){choice->setCurrentIndex(index);QVERIFY(QMetaObject::invokeMethod(choice,"activated",Q_ARG(int,index)));QCOMPARE(int(behavior.closeAction()),index);}
        check->click();QVERIFY(behavior.autoStartBusy());QPointer<LayoutSettingsPage> retired=page;delete page;QVERIFY(retired.isNull());
        QTRY_VERIFY(!behavior.autoStartBusy());QVERIFY(behavior.autoStartEnabled());
        for(bool night:{false,true})for(int scale:{85,100,150,200}){
            Theme::setDark(night);Theme::setScalePercent(scale);
            LayoutSettingsPage restored(nullptr,&behavior);restored.resize(Theme::dp(700),Theme::dp(600));restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));
            QTRY_VERIFY(!behavior.autoStartBusy());QVERIFY(restored.findChild<QCheckBox *>("loginAutoStart")->isChecked());
            auto *select=restored.findChild<QComboBox *>("closeWindowAction");QCOMPARE(select->currentIndex(),2);
            QVERIFY(select->width()>=select->sizeHint().width());
            auto *slider=restored.findChild<QSlider *>("fontScaleSlider");QVERIFY(slider);
            auto *separator=restored.findChild<QWidget *>("applicationBehaviorSeparator");QVERIFY(dynamic_cast<Separator *>(separator));
            QVERIFY(separator->isVisible());
            QVERIFY(separator->mapTo(&restored,QPoint()).y()>=slider->mapTo(&restored,QPoint(0,slider->height())).y());
            QVERIFY(select->mapTo(&restored,QPoint()).y()>=separator->mapTo(&restored,QPoint(0,separator->height())).y());
            if(scale==100)QVERIFY(restored.grab().save(QCoreApplication::applicationDirPath()+QString("/application-settings-%1.png").arg(night?"night":"day")));
        }
        behavior.setAutoStartEnabled(false);QTRY_VERIFY(!behavior.autoStartBusy());QVERIFY(!behavior.autoStartEnabled());
    }
    void asynchronousExitBarrierKeepsTheEventLoopAlive(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
#ifdef Q_OS_WIN
        HWND shadow=FindWindowExW(nullptr,nullptr,L"FramelessNativeShadowWindow",nullptr);QVERIFY(shadow);QTRY_VERIFY(IsWindowVisible(shadow));
        class HideOrder final:public QObject { public: HWND shadow=nullptr;bool observed=false,retiredBeforeHide=false;
            bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Hide){observed=true;retiredBeforeHide=!IsWindow(shadow)||!IsWindowVisible(shadow);}return false;}
        } hideOrder;hideOrder.shadow=shadow;window.installEventFilter(&hideOrder);
#endif
        ApplicationWindowPolicy policy(&window,&behavior);std::function<void()> finish;int admissions=0;
        policy.setExitBarrier([&](std::function<void()> done){++admissions;finish=std::move(done);});
        QSignalSpy exited(&policy,&ApplicationWindowPolicy::exitRequested);policy.requestExit();
        QCOMPARE(admissions,1);QVERIFY(!window.isVisible());QCOMPARE(exited.size(),0);QVERIFY(bool(finish));
#ifdef Q_OS_WIN
        QVERIFY(hideOrder.observed);
        QVERIFY2(hideOrder.retiredBeforeHide,"The exit barrier must retire the external shadow before unmapping the body");
        QVERIFY(!IsWindow(shadow)||!IsWindowVisible(shadow));
#endif
        policy.requestExit();QCOMPARE(admissions,1);QCOMPARE(exited.size(),0);finish();QTRY_COMPARE(exited.size(),1);
    }
    void childVetoAfterExitBarrierRestoresTheWindow(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior);std::function<void()> finish;int cancelled=0;
        policy.setExitBarrier([&](std::function<void()> done){finish=std::move(done);},[&]{++cancelled;});
        QSignalSpy exited(&policy,&ApplicationWindowPolicy::exitRequested);policy.requestExit();QVERIFY(bool(finish));
        class Veto final:public QObject{bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Close){static_cast<QCloseEvent *>(event)->ignore();return true;}return false;}} veto;
        auto *child=ChildWindowHost::forOwner(&window)->open("late-veto","Veto",[]{return new QLabel("Owned child");});child->installEventFilter(&veto);
        finish();QTRY_COMPARE(cancelled,1);QVERIFY(window.isVisible());QCOMPARE(exited.size(),0);
        child->removeEventFilter(&veto);policy.requestExit();QVERIFY(bool(finish));finish();QTRY_COMPARE(exited.size(),1);
    }
    void showingWindowCancelsItsPendingExitBarrier(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior);std::function<void()> finish;int cancelled=0;
        policy.setExitBarrier([&](std::function<void()> done){finish=std::move(done);},[&]{++cancelled;});
        QSignalSpy exited(&policy,&ApplicationWindowPolicy::exitRequested);policy.requestExit();QVERIFY(bool(finish));
        window.show();QCOMPARE(cancelled,1);finish();QCoreApplication::processEvents();QCOMPARE(exited.size(),0);QVERIFY(window.isVisible());
    }
    void askCancelTrayRestoreAndExplicitExitSharePolicy(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        // Register the child host after the policy to exercise event-filter order.
        auto *children=ChildWindowHost::forOwner(&window);QPointer<FramelessWindow> child=children->open("fixture","Fixture",[]{return new QLabel("Temporary child");});QVERIFY(child);
        QSignalSpy exit(&policy,&ApplicationWindowPolicy::exitRequested);
        QVERIFY(!window.close());QVERIFY(window.isVisible());QVERIFY(child);
        auto *prompt=window.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(prompt);
        auto *cancel=prompt->findChild<QAbstractButton *>("dialogCancelButton");QVERIFY(cancel);cancel->click();
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(window.isVisible());QVERIFY(child);QCOMPARE(behavior.closeAction(),ApplicationBehavior::CloseAction::Ask);
        QVERIFY(!window.close());prompt=window.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(prompt);
        prompt->findChild<QAbstractButton *>("dialogAlternateButton")->click();QVERIFY(!window.isVisible());
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(child.isNull());
        QCOMPARE(behavior.closeAction(),ApplicationBehavior::CloseAction::Tray);QTRY_VERIFY(!window.findChild<FileBrowser *>());QTRY_VERIFY(!window.findChild<LocalFiles *>());
        auto *restore=window.findChild<QAction *>("trayRestore");QVERIFY(restore);restore->trigger();QVERIFY(window.isVisible());QVERIFY(window.findChild<FileBrowser *>());
        const int baseline=window.findChildren<QObject *>().size();
        for(int cycle=0;cycle<8;++cycle){
            QVERIFY(!window.close());QTRY_VERIFY(!window.findChild<FileBrowser *>());restore->trigger();
            QCoreApplication::processEvents();
            QVERIFY(window.isVisible());
            QVERIFY(!window.isMinimized());
#ifdef Q_OS_WIN
            QVERIFY(!IsIconic(reinterpret_cast<HWND>(window.winId())));
#endif
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(window.findChildren<QObject *>().size()<=baseline+12);
        }
        window.findChild<QAction *>("trayExit")->trigger();QCOMPARE(exit.size(),1);QVERIFY(!window.isVisible());
    }
    void exitModeAndMissingTrayNeverLeaveAnUnreachableWindow(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return false;});
        QVERIFY(!window.close());QVERIFY(window.isMinimized());policy.restore();QVERIFY(!window.isMinimized());QVERIFY(window.isVisible());
        QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Exit));QSignalSpy exit(&policy,&ApplicationWindowPolicy::exitRequested);
        QVERIFY(window.close());QCOMPARE(exit.size(),1);QVERIFY(!window.findChild<AppDialog *>());
    }
    void promptExitPersistsAndChildVetoIsRespected(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return false;});
        QSignalSpy exited(&policy,&ApplicationWindowPolicy::exitRequested);
        QVERIFY(!window.close());auto *prompt=window.findChild<AppDialog *>();QVERIFY(prompt);
        prompt->findChild<QAbstractButton *>("dialogAcceptButton")->click();QCOMPARE(exited.size(),1);
        ApplicationBehavior reopened(nullptr,launcher(),startup.path());QCOMPARE(reopened.closeAction(),ApplicationBehavior::CloseAction::Exit);
        class Veto final:public QObject{bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Close){static_cast<QCloseEvent *>(event)->ignore();return true;}return false;}} veto;
        TemplateWindow guarded;guarded.show();QVERIFY(QTest::qWaitForWindowExposed(&guarded));
        ApplicationWindowPolicy guard(&guarded,&behavior);QSignalSpy blocked(&guard,&ApplicationWindowPolicy::exitRequested);
        auto *child=ChildWindowHost::forOwner(&guarded)->open("veto","Veto",[]{return new QLabel("Owned child");});child->installEventFilter(&veto);
        QVERIFY(!guarded.close());QCOMPARE(blocked.size(),0);QVERIFY(guarded.isVisible());
        child->removeEventFilter(&veto);QVERIFY(guarded.close());QCOMPARE(blocked.size(),1);
    }
    void rapidTrayRebindingKeepsTheSnapshotIdentity(){
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTemporaryDir startup,files,preferences;
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QFile entry(files.filePath("entry.txt"));
        QVERIFY(entry.open(QIODevice::WriteOnly));entry.close();
        {
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));
        QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
        QString token;QList<QPointer<LocalFiles>> retired;
        for(int cycle=0;cycle<4;++cycle){
            QPointer<FileBrowser> oldView=browser;retired.append(browser->localFiles());QVERIFY(!window.close());
            QTRY_VERIFY_WITH_TIMEOUT(oldView.isNull(),15000);
            QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabCacheToken.isEmpty(),15000);
            QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);token=tabs->stateAt(0).tabCacheToken;
            LocalFileSnapshotChunkDecoder decoder(files.path());
            QVERIFY(FolderTabCache::readChunks(token,[&](const QByteArray &chunk){return decoder.append(chunk);}));
            const auto rows=decoder.finish();QVERIFY(rows);QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(files.filePath("entry.txt"))));
            policy.restore();QTRY_VERIFY_WITH_TIMEOUT(window.findChild<FileBrowser *>(),15000);
            browser=window.findChild<FileBrowser *>();QTRY_VERIFY_WITH_TIMEOUT(window.isVisible()&&!window.isMinimized(),15000);
            QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
            QCOMPARE(tabs->stateAt(0).tabCacheToken,token);
            QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        for(const auto &model:retired)QTRY_VERIFY_WITH_TIMEOUT(model.isNull(),15000);
        QCOMPARE(window.findChildren<LocalFiles *>().size(),1);
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,15000);
        }
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        QVERIFY(RuntimePaths::initialize(previous,false));QVERIFY(!FolderTabCache::createToken().isEmpty());
    }
    void rebindingAnotherDirectoryRetiresThePreviousSnapshotIdentity(){
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTemporaryDir files,preferences;
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("other"));
        {
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto replacement=std::make_unique<FileBrowser>();replacement->show();QVERIFY(QTest::qWaitForWindowExposed(replacement.get()));
        QVERIFY(replacement->navigate(files.filePath("other")));QTRY_VERIFY(replacement->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
        QPointer<FileBrowser> oldView=browser;window.showPage(SideNavigation::LayoutPage);QVERIFY(oldView.isNull());
        QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabCacheToken.isEmpty(),15000);
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);const auto token=tabs->stateAt(0).tabCacheToken;LocalFileSnapshotChunkDecoder decoder(files.path());
        QVERIFY(FolderTabCache::readChunks(token,[&](const QByteArray &chunk){return decoder.append(chunk);}));QVERIFY(decoder.finish());
        tabs->bind(replacement.get());QCOMPARE(LocalFiles::pathIdentity(tabs->stateAt(0).directory),LocalFiles::pathIdentity(files.filePath("other")));
        QVERIFY(tabs->stateAt(0).tabCacheToken.isEmpty());QVERIFY(tabs->stateAt(0).tabPresentation.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        tabs->unbind();replacement.reset();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        }
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        QVERIFY(RuntimePaths::initialize(previous,false));QVERIFY(!FolderTabCache::createToken().isEmpty());
    }
    void repeatedTrayCyclesReleaseNativeFilesAndRecordMemory(){
        QTemporaryDir startup,files;QVERIFY(QDir(files.path()).mkdir("Folder"));
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        ProcessStatsBackend stats;QJsonArray evidence;
        const auto record=[&](const char *stage,int cycle,TemplateWindow *window,qreal settle=0.){
            auto sample=stats.sample(false,true,false);sample["stage"]=stage;sample["cycle"]=cycle;
            sample["objects"]=window?window->findChildren<QObject *>().size():0;sample["settle_ms"]=settle;evidence.append(QJsonObject::fromVariantMap(sample));
        };
        record("before",-1,nullptr);
        {
            TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
            auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.path()));browser->setMode(FileBrowser::Mode::Tiles);browser->setZoom(150);
            QTRY_COMPARE(browser->localFiles()->rowCount(browser->localFiles()->index(files.path())),1);
            browser->selectIds({files.filePath("Folder")});record("active",-1,&window);
            const int baseline=window.findChildren<QObject *>().size();
            for(int cycle=0;cycle<8;++cycle){
                QPointer<LocalFiles> oldModel=browser->localFiles();QPointer<FileBrowser> oldView=browser;
                QElapsedTimer retired;retired.start();
                QVERIFY(!window.close());QTRY_VERIFY(oldView.isNull());QTRY_VERIFY(oldModel.isNull());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);record("hidden",cycle,&window,retired.nsecsElapsed()/1000000.);
                QElapsedTimer elapsed;elapsed.start();policy.restore();window.repaint();QCoreApplication::processEvents();
                browser=window.findChild<FileBrowser *>();QVERIFY(browser);QCOMPARE(browser->directory(),files.path());QCOMPARE(browser->mode(),FileBrowser::Mode::Tiles);
                QTRY_COMPARE(browser->selectedIds(),QStringList{files.filePath("Folder")});
                record("restored",cycle,&window,elapsed.nsecsElapsed()/1000000.);QVERIFY(window.findChildren<QObject *>().size()<=baseline+20);
            }
        }
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);record("destroyed",8,nullptr);
        QFile output(QCoreApplication::applicationDirPath()+"/application-behavior-memory.json");QVERIFY(output.open(QIODevice::WriteOnly));output.write(QJsonDocument(evidence).toJson());
    }
    void trayRestorePresentsLoadedExpandedRowsAtSavedScroll(){
        QTemporaryDir startup,files;
        QVERIFY(QDir(files.path()).mkdir("Parent"));
        for(int i=0;i<300;++i)QVERIFY(QDir(files.filePath("Parent")).mkdir(QString("Folder-%1").arg(i,4,10,QLatin1Char('0'))));
        QFile largeFile(files.filePath("Parent/Large.bin"));QVERIFY(largeFile.open(QIODevice::WriteOnly));QVERIFY(largeFile.resize(3*1024*1024));largeFile.close();
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.restoreNavigation();window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        if(qEnvironmentVariableIsSet("FRAME_DIAG_RESTORE_DIRECTORIES")){
            connect(browser,&FileBrowser::directoryChanged,browser,[](const QString &directory){qInfo()<<"tray-directory-changed"<<directory;});
            connect(browser->localFiles(),&LocalFiles::directoryLoaded,browser,[](const QString &directory){qInfo()<<"tray-directory-loaded"<<directory;});
            connect(browser->localFiles(),&LocalFiles::directoryLoadFailed,browser,[](const QString &directory){qInfo()<<"tray-directory-failed"<<directory;});
        }
        browser->setMode(FileBrowser::Mode::Tree);QVERIFY(browser->navigate(files.path()));
        QTRY_VERIFY(browser->settleRestoration());auto *tree=qobject_cast<FileTree *>(browser->activeView());QVERIFY(tree);
        qInfo()<<"tray-fixture-root-before-admission"<<tree->rootIndex().data(FileModel::PathRole)<<files.path();
        QTRY_COMPARE(tree->rootIndex().data(FileModel::PathRole).toString(),files.path());
        QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),1);
        QPersistentModelIndex parent=tree->model()->index(0,0,tree->rootIndex());tree->expand(parent);
        QTRY_COMPARE(tree->model()->rowCount(parent),301);
        for(int row=0;row<301;++row){const auto name=tree->model()->index(row,0,parent);
            QVERIFY(!name.data().toString().contains("MB"));
            if(name.data(FileModel::FolderRole).toBool())QVERIFY(tree->model()->index(row,1,parent).data().toString().isEmpty());
        }
        browser->selectIds({files.filePath("Parent/Folder-0000")});tree->setFocus();
        tree->doItemsLayout();
        tree->verticalScrollBar()->setValue(400);QCOMPARE(tree->verticalScrollBar()->value(),400);
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        QVERIFY(!window.close());QVERIFY(!window.isVisible());policy.restore();
        QTRY_VERIFY(window.isVisible());QTRY_VERIFY((browser=window.findChild<FileBrowser *>())&&(tree=qobject_cast<FileTree *>(browser->activeView())));
        QTRY_VERIFY(tree->updatesEnabled());
        parent=tree->model()->index(0,0,tree->rootIndex());QVERIFY(tree->isExpanded(parent));
        QCOMPARE(tree->model()->rowCount(parent),301);QCOMPARE(tree->verticalScrollBar()->value(),400);
        const auto first=tree->indexAt(QPoint(150,10)).data(FileModel::IdentityRole).toString();
        QCoreApplication::processEvents();window.repaint();QCoreApplication::processEvents();
        QCOMPARE(tree->verticalScrollBar()->value(),400);QCOMPARE(tree->indexAt(QPoint(150,10)).data(FileModel::IdentityRole).toString(),first);
        window.showMinimized();QVERIFY(window.isMinimized());window.restoreFromMinimized();
        QTRY_VERIFY(!window.isMinimized());browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QTRY_COMPARE(browser->activeView()->verticalScrollBar()->value(),400);
    }
    void cachedTypeArtworkDiskHitIgnoresIndividualFileStamps(){
        QTemporaryDir root;QVERIFY(root.isValid());const auto previousRoot=RuntimePaths::applicationRoot();
        QVERIFY(QFileInfo(previousRoot).isDir());
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previousRoot,false);});
        auto *icons=SystemFileIcons::instance();QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
        QVERIFY(RuntimePaths::initialize(root.path(),false));bool ready=false;
        icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        const QString kind="type:png",key=kind+'|'+QIcon::themeName();
        const auto stamp=QCryptographicHash::hash(QByteArray("CRF.SystemArtwork.v3|")+QSysInfo::kernelVersion().toUtf8()+'|'+QT_VERSION_STR+'|'+QIcon::themeName().toUtf8(),QCryptographicHash::Sha256);
        QImage image(64,64,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::red);bool saved=false;
        QThreadPool worker;worker.start([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,
          QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),stamp,image,64,
          {{"cacheKey",key},{"kind",kind},{"contentStamp",123}});});
        QVERIFY(worker.waitForDone(15000));QVERIFY(saved);ready=false;
        icons->preparePresentation({QVariantMap{{"path","a.png"},{"modified",456},{"side",64}}},this,
          []{return true;},[&]{ready=true;},true);
        QTRY_VERIFY_WITH_TIMEOUT(ready,15000);QCOMPARE(icons->request("a.png",false,64,false),image);
        QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
        QVERIFY(RuntimePaths::initialize(previousRoot,false));ready=false;
        icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        QVERIFY(RuntimePaths::initialize(root.path(),false));ready=false;
        icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        const auto submitted=icons->submittedJobs();QCOMPARE(icons->request("a.png",false,64,true,456),image);
        QCOMPARE(icons->submittedJobs(),submitted);
    }
    void diagnosticsCanRetireAViewWhileArtworkIsPreparing(){
        auto *icons=SystemFileIcons::instance();bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY(ready);
        auto *pool=qApp->findChild<QThreadPool *>("systemArtworkWorkers");QVERIFY(pool);
        auto *cachePool=qApp->findChild<QThreadPool *>("systemArtworkCacheWorker");QVERIFY(cachePool);
        QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        QSemaphore entered,release;const auto retire=qScopeGuard([&]{release.release(2);pool->waitForDone(15000);cachePool->waitForDone(15000);});
        pool->start([&]{entered.release();release.acquire();});cachePool->start([&]{entered.release();release.acquire();});QVERIFY(entered.tryAcquire(2,5000));
        QVERIFY(RuntimePaths::initialize(root.path(),false));const bool diagnostics=Theme::uiDiagnosticsEnabled;Theme::uiDiagnosticsEnabled=true;
        const auto reset=qScopeGuard([&]{Theme::uiDiagnosticsEnabled=diagnostics;});
        TemplateWindow window;window.restoreNavigation();window.showPage(SideNavigation::FilesPage);
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(!browser->activeView());
        window.showPage(SideNavigation::LayoutPage);QVERIFY(!window.findChild<FileBrowser *>());
    }
    void trayAndTaskbarRestoreSelectedMidScrollInEveryMode(){
        const bool diagnostics=Theme::uiDiagnosticsEnabled;Theme::uiDiagnosticsEnabled=true;
        const auto resetDiagnostics=qScopeGuard([&]{Theme::uiDiagnosticsEnabled=diagnostics;});
        QTemporaryDir startup,files;
        for(int i=0;i<160;++i)QVERIFY(QDir(files.path()).mkdir(QString("Folder-%1").arg(i,4,10,QLatin1Char('0'))));
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
            auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.path()));browser->setMode(mode);
            QTRY_VERIFY(browser->settleRestoration());
            auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),160);
            browser->selectIds({files.filePath("Folder-0000")});view->setFocus();view->doItemsLayout();
            const int position=qMin(400,view->verticalScrollBar()->maximum());QVERIFY(position>0);
            view->verticalScrollBar()->setValue(position);QCOMPARE(browser->state().scroll.y(),position);
            const auto expectedAnchor=browser->state();
            for(int cycle=0;cycle<4;++cycle){
                if(cycle%2){window.showMinimized();QVERIFY(window.isMinimized());QTRY_VERIFY(!window.findChild<FileBrowser *>());window.restoreFromMinimized();}
                else{QVERIFY(!window.close());QVERIFY(!window.isVisible());QTRY_VERIFY(!window.findChild<FileBrowser *>());policy.restore();}
                browser=window.findChild<FileBrowser *>();QVERIFY(browser);view=browser->activeView();
                QCOMPARE(view->model()->rowCount(view->rootIndex()),160);
                qInfo()<<"restore-scroll-anchor"<<int(mode)<<cycle<<position<<view->verticalScrollBar()->value()<<expectedAnchor.scrollIdentity<<browser->state().scrollIdentity<<expectedAnchor.scrollOffset<<browser->state().scrollOffset;
                QCOMPARE(browser->state().scrollIdentity,expectedAnchor.scrollIdentity);QCOMPARE(browser->state().scrollOffset,expectedAnchor.scrollOffset);
                QPointer<QAbstractItemView> restoredView=view;
                QCoreApplication::processEvents();window.repaint();QCoreApplication::processEvents();
                QVERIFY2(restoredView,"A superseded native minimize acknowledgement must not retire the restored page");
                QCOMPARE(browser->state().scrollIdentity,expectedAnchor.scrollIdentity);QCOMPARE(browser->state().scrollOffset,expectedAnchor.scrollOffset);
                QCOMPARE(browser->selectedIds(),QStringList{files.filePath("Folder-0000")});
            }
        }
    }
    void newestScrollBeforeMinimizeSupersedesQueuedLayout_data(){
        QTest::addColumn<int>("mode");QTest::addColumn<bool>("tray");
        for(int mode=0;mode<3;++mode)for(bool tray:{false,true})QTest::newRow(qPrintable(QString("%1-tray-%2").arg(mode).arg(tray)))<<mode<<tray;
    }
    void newestScrollBeforeMinimizeSupersedesQueuedLayout(){
        QFETCH(int,mode);QFETCH(bool,tray);QTemporaryDir files,startup;
        for(int i=0;i<160;++i)QVERIFY(QDir(files.path()).mkdir(QString("Folder-%1").arg(i,4,10,QChar('0'))));
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);browser->setMode(FileBrowser::Mode(mode));QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),160);view->doItemsLayout();
        browser->sort(0,Qt::DescendingOrder);view->doItemsLayout();
        view->verticalScrollBar()->setValue(qMin(400,view->verticalScrollBar()->maximum()));const auto expected=browser->state();QVERIFY(expected.scroll.y()>0);QVERIFY(!expected.scrollIdentity.isEmpty());
        if(tray){QVERIFY(!window.close());QTRY_VERIFY(!window.findChild<FileBrowser *>());policy.restore();}
        else {window.showMinimized();QTRY_VERIFY(!window.findChild<FileBrowser *>());window.restoreFromMinimized();}
        browser=window.findChild<FileBrowser *>();QVERIFY(browser);QCOMPARE(browser->state().scrollIdentity,expected.scrollIdentity);QCOMPARE(browser->state().scrollOffset,expected.scrollOffset);
    }
    void computerRootRestoreFetchesExpandedAncestorsWithoutAVisibleView(){
        QTemporaryDir startup,files;QVERIFY(QDir(files.path()).mkdir("Parent"));
        for(int i=0;i<100;++i)QVERIFY(QDir(files.filePath("Parent")).mkdir(QString("Folder-%1").arg(i)));
        ApplicationBehavior behavior(nullptr,launcher(),startup.path());QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.restoreNavigation();window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();auto state=browser->state();state.directory.clear();state.mode=FileBrowser::Mode::Tree;
        QString path=files.filePath("Parent");
        for(;;){state.expanded.insert(path);const auto parent=QFileInfo(path).absolutePath();if(parent==path)break;path=parent;}
        if(qEnvironmentVariableIsSet("FRAME_DIAG_RESTORE_DIRECTORIES")){
            qInfo()<<"restore-target"<<files.filePath("Parent")<<state.expanded;
            connect(browser->localFiles(),&LocalFiles::directoryLoaded,browser,[](const QString &directory){qInfo()<<"restore-loaded"<<directory;});
            connect(browser->localFiles(),&LocalFiles::directoryLoadFailed,browser,[](const QString &directory){qInfo()<<"restore-failed"<<directory;});
            connect(browser->localFiles(),&LocalFiles::directoryInvalidated,browser,[](const QString &directory){qInfo()<<"restore-invalidated"<<directory;});
        }
        state.scroll={0,400};browser->restoreState(state);
        QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(files.filePath("Parent")));
        QTRY_VERIFY(browser->settleRestoration());
        const auto beforeClose=browser->state();
        const int rootRows=browser->activeView()->model()->rowCount(browser->activeView()->rootIndex());QVERIFY(rootRows>0);
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        QVERIFY(!window.close());QVERIFY(!window.isVisible());policy.restore();
        browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QCOMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),rootRows);
        QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(),5000);
        browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->directory().isEmpty());
        QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(files.filePath("Parent")));
        QTRY_COMPARE(browser->activeView()->verticalScrollBar()->value(),beforeClose.scroll.y());
        QCOMPARE(browser->state().scrollIdentity,beforeClose.scrollIdentity);
        const auto columns=browser->state().treeHeader;
        QVERIFY(!window.close());policy.restore();QTRY_VERIFY(window.isVisible());
        browser=window.findChild<FileBrowser *>();QCOMPARE(browser->state().treeHeader,columns);
    }
    void failedConfigCommitDoesNotLeaveAutoStartEnabled(){
        QTemporaryDir startup;ApplicationBehavior behavior(nullptr,launcher(),startup.path());
        const auto path=RuntimePaths::settings().fileName();QFile original(path);QByteArray bytes;
        if(original.open(QIODevice::ReadOnly)){bytes=original.readAll();original.close();}
        QFile::remove(path);QVERIFY(QDir().mkdir(path));
        const auto restore=qScopeGuard([&]{QDir().rmdir(path);QFile file(path);if(file.open(QIODevice::WriteOnly))file.write(bytes);});
        QVERIFY(!behavior.setCloseAction(ApplicationBehavior::CloseAction::Exit));QCOMPARE(behavior.closeAction(),ApplicationBehavior::CloseAction::Ask);
        QSignalSpy completed(&behavior,&ApplicationBehavior::operationFinished);behavior.setAutoStartEnabled(true);QTRY_COMPARE(completed.size(),1);
        QVERIFY(!completed.last().at(0).toBool());QVERIFY(!behavior.autoStartEnabled());
        QVERIFY(!applicationAutoStartStatus(launcher(),startup.path()).value("enabled").toBool());
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(ApplicationBehaviorTests)
#include "application_behavior_test.moc"
