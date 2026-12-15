#include <QtTest>
#include <QApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QPainter>
#include <QTextLayout>
#include <QDir>
#include <QScreen>
#include <QWindow>
#include <QTimer>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include "runtime/runtime_paths.h"
#include "runtime/update/update_presentation.h"
#include "helpers/update_network_fixture.h"
#include "ui/windows/template_window.h"
#include "ui/controls/side_navigation.h"
#include "ui/controls/navigation_splitter.h"
#include "ui/controls/action_button.h"
#include "ui/controls/activity_sweep.h"
#include "ui/controls/notice_tip.h"
#include "ui/controls/color_palette_popup.h"
#include "ui/controls/scale_slider.h"
#include "ui/controls/file_table.h"
#include "ui/controls/wrap_layout.h"
#include "ui/pages/console_page.h"
#include "ui/delegates/file_delegate.h"
#include <QStandardItemModel>
#include "ui/controls/app_menu.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"
#include "ui/theme/pixel_paint.h"

using namespace UpdateProtocol;
class UpdateAttentionTest final : public QObject {
    Q_OBJECT
    QTemporaryDir m_root;
    static UpdateSnapshot candidate(UpdateSnapshot::State state){
        UpdateSnapshot value;value.state=state;value.release.updateAvailable=true;value.release.latestVersion="0.3-release";
        value.busy=state==UpdateSnapshot::State::Downloading||state==UpdateSnapshot::State::Verifying;
        return value;
    }
private slots:
    void failedPortableImportDoesNotPoisonUpdateAttention_data(){
        QTest::addColumn<bool>("visible");QTest::addColumn<bool>("portable");
        for(bool visible:{false,true})for(bool portable:{false,true})
            QTest::newRow(qPrintable(QString("visible-%1-portable-%2").arg(visible).arg(portable)))<<visible<<portable;
    }
    void failedPortableImportDoesNotPoisonUpdateAttention(){
        QFETCH(bool,visible);QFETCH(bool,portable);QTemporaryDir preferences;
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        auto settings=RuntimePaths::settings();settings.setValue("navigation/sidebarVisible",visible);settings.setValue("navigation/sidebarCompact",true);settings.sync();
        QFile file(QStringLiteral(FRAME_ATTENTION_FIXTURE));QVERIFY(file.open(QIODevice::ReadOnly));const auto fixture=QJsonDocument::fromJson(file.readAll()).object();
        auto script=std::make_shared<UpdateFixture::Script>();script->responses={{200,QJsonDocument(fixture["envelope"].toObject()).toJson()}};
        UpdateOptions options;options.enabled=true;options.installed={"0.2-release",QString(64,'a'),"win-x64"};
        options.publicKeyDer=QByteArray::fromBase64(fixture["publicKeyDer"].toString().toLatin1());options.manifestUrl=QUrl("https://updates.invalid/manifest");
        options.cacheDirectory=preferences.filePath("cache");options.installRoot=preferences.filePath("installation");QVERIFY(QDir().mkpath(options.installRoot));
        options.route=[](const QUrl &){return std::optional<QNetworkProxy>(QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",1081));};
        options.networkFactory=[script]{return new UpdateFixture::Network(script);};
        UpdateController controller(options);TemplateWindow host(nullptr,nullptr,&controller);host.restoreNavigation();host.showSavedState();QTRY_VERIFY(host.isVisible());QVERIFY(QTest::qWaitForWindowExposed(&host));
        QVERIFY(controller.check(false));QTRY_VERIFY(!controller.snapshot().busy);QVERIFY(controller.startAutomaticChecks());
        auto *nav=host.findChild<SideNavigation *>();QVERIFY(nav);auto *notice=nav->findChild<NoticeTip *>();QVERIFY(notice);QTRY_VERIFY(notice->bubble());
        QFile invalid(preferences.filePath("invalid.7z"));QVERIFY(invalid.open(QIODevice::WriteOnly));invalid.write("not an archive");invalid.close();
        const auto requestCount=script->requests.size();
        QVERIFY(portable?controller.applyPortableOffline(invalid.fileName()):controller.importOffline(invalid.fileName()));
        QVERIFY(controller.snapshot().offline);
        QTRY_VERIFY(!controller.snapshot().busy);QCOMPARE(script->requests.size(),requestCount);
        QVERIFY(controller.snapshot().state!=UpdateSnapshot::State::Ready);
        QVERIFY(controller.snapshot().verifiedArchive.isEmpty());QVERIFY(presentUpdate(controller.snapshot()).noticeEligible);
        QTRY_VERIFY(notice->bubble()&&notice->bubble()->isVisible());
        auto *clock=controller.findChild<QTimer *>("automaticUpdateClock");QVERIFY(clock);QVERIFY(clock->isActive());
    }
    void cachedStartupDoesNotSuppressLaterUpdateNotices_data(){
        QTest::addColumn<bool>("visible");QTest::addColumn<bool>("validCache");QTest::addColumn<bool>("beforeHost");
        for(bool visible:{false,true})for(bool valid:{false,true})for(bool before:{false,true})
            QTest::newRow(qPrintable(QString("visible-%1-cache-%2-before-%3").arg(visible).arg(valid).arg(before)))<<visible<<valid<<before;
    }
    void cachedStartupDoesNotSuppressLaterUpdateNotices(){
        QFETCH(bool,visible);QFETCH(bool,validCache);QFETCH(bool,beforeHost);QTemporaryDir preferences;
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        auto settings=RuntimePaths::settings();settings.setValue("navigation/sidebarVisible",visible);settings.setValue("navigation/sidebarCompact",true);settings.sync();
        QFile file(QStringLiteral(FRAME_ATTENTION_FIXTURE));QVERIFY(file.open(QIODevice::ReadOnly));const auto fixture=QJsonDocument::fromJson(file.readAll()).object();
        const auto envelope=QJsonDocument(fixture["envelope"].toObject()).toJson();
        auto script=std::make_shared<UpdateFixture::Script>();script->responses={{200,envelope}};
        UpdateOptions options;options.enabled=true;options.installed={"0.2-release",QString(64,'a'),"win-x64"};
        options.publicKeyDer=QByteArray::fromBase64(fixture["publicKeyDer"].toString().toLatin1());options.manifestUrl=QUrl("https://updates.invalid/manifest");
        options.cacheDirectory=preferences.filePath("update-cache");QVERIFY(QDir().mkpath(options.cacheDirectory));
        options.route=[](const QUrl &){return std::optional<QNetworkProxy>(QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",1081));};
        options.networkFactory=[script]{return new UpdateFixture::Network(script);};
        QFile cache(QDir(options.cacheDirectory).filePath("last-signed-manifest.json"));QVERIFY(cache.open(QIODevice::WriteOnly));cache.write(validCache?envelope:QByteArray("invalid"));cache.close();
        UpdateController controller(options);if(beforeHost)QVERIFY(controller.restoreCachedState());
        TemplateWindow host(nullptr,nullptr,&controller);host.restoreNavigation();host.showSavedState();QTRY_VERIFY(host.isVisible());QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *nav=host.findChild<SideNavigation *>();QVERIFY(nav);auto *notice=nav->findChild<NoticeTip *>();QVERIFY(notice);
        if(!beforeHost)QVERIFY(controller.restoreCachedState());QTRY_VERIFY(!controller.snapshot().busy);
        if(!validCache){QVERIFY(controller.check(false));QTRY_VERIFY(!controller.snapshot().busy);}
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Available);
        QTRY_VERIFY_WITH_TIMEOUT(notice->bubble()&&notice->bubble()->isVisible(),1000);
    }
    void restoredHiddenSidebarReceivesControllerUpdates_data(){
        QTest::addColumn<int>("page");QTest::addColumn<bool>("knownBeforeHost");QTest::addColumn<bool>("manual");
        for(int page:{int(SideNavigation::FilesPage),int(SideNavigation::LayoutPage),int(SideNavigation::AboutPage)})
            for(bool before:{false,true})for(bool manual:{false,true})
                QTest::newRow(qPrintable(QString("%1-before-%2-manual-%3").arg(page).arg(before).arg(manual)))<<page<<before<<manual;
    }
    void restoredHiddenSidebarReceivesControllerUpdates(){
        QFETCH(int,page);QFETCH(bool,knownBeforeHost);QFETCH(bool,manual);QTemporaryDir preferences;
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        auto settings=RuntimePaths::settings();settings.setValue("navigation/sidebarVisible",false);settings.setValue("navigation/sidebarCompact",true);
        settings.setValue("navigation/sidebarWidth",44.130626);settings.setValue("navigation/lastPage",SideNavigation::pageKey(page));settings.sync();
        QFile file(QStringLiteral(FRAME_ATTENTION_FIXTURE));QVERIFY(file.open(QIODevice::ReadOnly));const auto fixture=QJsonDocument::fromJson(file.readAll()).object();
        auto script=std::make_shared<UpdateFixture::Script>();script->responses={{200,QJsonDocument(fixture["envelope"].toObject()).toJson()}};
        UpdateOptions options;options.enabled=true;options.installed={"0.2-release",QString(64,'a'),"win-x64"};
        options.publicKeyDer=QByteArray::fromBase64(fixture["publicKeyDer"].toString().toLatin1());options.manifestUrl=QUrl("https://updates.invalid/manifest");
        options.cacheDirectory=preferences.filePath("update-cache");options.route=[](const QUrl &){return std::optional<QNetworkProxy>(QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",1081));};
        options.networkFactory=[script]{return new UpdateFixture::Network(script);};UpdateController controller(options);
        if(knownBeforeHost){QVERIFY(controller.check(manual));QTRY_VERIFY(!controller.snapshot().busy);}
        TemplateWindow host(nullptr,nullptr,&controller);host.restoreNavigation();host.resize(1000,700);host.showSavedState();QTRY_VERIFY(host.isVisible());QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *nav=host.findChild<SideNavigation *>();QVERIFY(nav);QVERIFY(nav->isHidden());
        auto *notice=nav->findChild<NoticeTip *>();QVERIFY(notice);
        if(!knownBeforeHost){QVERIFY(controller.check(manual));QTRY_VERIFY(!controller.snapshot().busy);}
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Available);
        if(page==SideNavigation::AboutPage){QVERIFY(!notice->bubble());host.showPage(SideNavigation::FilesPage);}
        QTRY_VERIFY(notice->bubble());QTRY_VERIFY(notice->bubble()->windowHandle()&&notice->bubble()->windowHandle()->isExposed());
#ifdef Q_OS_WIN
        QVERIFY(IsWindowVisible(reinterpret_cast<HWND>(notice->bubble()->winId())));
#endif
        QVERIFY(host.screen()->availableGeometry().contains(notice->bubble()->geometry()));
    }
    void startupUpdateNoticeWithHiddenSidebar_data(){
        QTest::addColumn<bool>("beforeShow");QTest::addColumn<bool>("sidebarVisible");
        for(bool before:{false,true})for(bool visible:{false,true})
            QTest::newRow(qPrintable(QString("before-%1-visible-%2").arg(before).arg(visible)))<<before<<visible;
    }
    void startupUpdateNoticeWithHiddenSidebar(){
        QFETCH(bool,beforeShow);QFETCH(bool,sidebarVisible);
        auto settings=RuntimePaths::settings();settings.setValue("navigation/sidebarVisible",sidebarVisible);settings.sync();
        const auto reset=qScopeGuard([]{auto value=RuntimePaths::settings();value.setValue("navigation/sidebarVisible",true);value.sync();});
        UpdateController controller({});TemplateWindow host(nullptr,nullptr,&controller);host.restoreNavigation();host.showPage(SideNavigation::FilesPage);
        auto *nav=host.findChild<SideNavigation *>();QVERIFY(nav);auto *notice=nav->findChild<NoticeTip *>();QVERIFY(notice);
        if(beforeShow)nav->setUpdateSnapshot(candidate(UpdateSnapshot::State::Available));
        host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        if(!beforeShow)nav->setUpdateSnapshot(candidate(UpdateSnapshot::State::Available));
        QTRY_VERIFY(notice->bubble());QTRY_VERIFY(notice->bubble()->isVisible());
        QTRY_VERIFY(notice->bubble()->windowHandle()&&notice->bubble()->windowHandle()->isExposed());
#ifdef Q_OS_WIN
        QTRY_VERIFY(notice->bubble()->internalWinId()&&IsWindowVisible(reinterpret_cast<HWND>(notice->bubble()->internalWinId())));
#endif
        QVERIFY(host.screen()->availableGeometry().contains(notice->bubble()->geometry()));
    }
    void noticeSurvivesOpaqueChildrenCoveringItsBoundaryHost(){
        QWidget host;QVBoxLayout layout(&host);layout.setContentsMargins(0,0,0,0);layout.setSpacing(0);
        QWidget boundary(&host),anchor(&boundary),cover(&host);anchor.setGeometry(0,40,30,30);
        cover.setAttribute(Qt::WA_OpaquePaintEvent);layout.addWidget(&boundary);layout.addWidget(&cover);boundary.hide();
        host.resize(400,300);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        NoticeTip notice(&anchor);notice.setBoundaryAnchor(&boundary);notice.setRequested(true,"v-new","New");
        QTRY_VERIFY(notice.bubble());
    }
    void initiallyHiddenSidebarDiscoversUpdatesAndRetainsItsSemanticSlot(){
        auto settings=RuntimePaths::settings();settings.setValue("navigation/sidebarVisible",false);settings.sync();
        const auto reset=qScopeGuard([&]{auto state=RuntimePaths::settings();state.setValue("navigation/sidebarVisible",true);state.sync();});
        UpdateController controller({});TemplateWindow host(nullptr,nullptr,&controller);host.restoreNavigation();host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *nav=host.findChild<SideNavigation *>();auto *splitter=host.findChild<NavigationSplitter *>();QVERIFY(nav);QVERIFY(splitter);QVERIFY(nav->isHidden());
        auto *notice=nav->findChild<NoticeTip *>();QVERIFY(notice);host.showPage(SideNavigation::AboutPage);
        nav->setUpdateSnapshot(candidate(UpdateSnapshot::State::Available));QVERIFY(!notice->bubble());
        host.showPage(SideNavigation::FilesPage);QTRY_VERIFY(notice->bubble());const int hiddenY=notice->bubble()->geometry().center().y();
        splitter->setNavigationVisible(true);QTRY_VERIFY(!nav->isHidden());QTRY_VERIFY(notice->bubble());
        QTRY_COMPARE(notice->bubble()->geometry().center().y(),hiddenY);
    }
    void initTestCase(){QVERIFY(m_root.isValid());QVERIFY(RuntimePaths::initialize(m_root.path(),false));}
    void cleanup(){Theme::setScalePercent(100);Theme::setDark(false);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);}
    void noticeDismissBodyClickAndDownloadSession_data(){
        QTest::addColumn<bool>("night");QTest::addColumn<int>("scale");QTest::addColumn<bool>("compact");
        for(bool night:{false,true})for(int scale:{85,100,150,200})for(bool compact:{false,true})
            QTest::newRow(qPrintable(QString("%1-%2-%3").arg(night).arg(scale).arg(compact)))<<night<<scale<<compact;
    }
    void noticeDismissBodyClickAndDownloadSession(){
        QFETCH(bool,night);QFETCH(int,scale);QFETCH(bool,compact);Theme::setDark(night);Theme::setScalePercent(scale);
        UpdateController controller({});TemplateWindow host(nullptr,nullptr,&controller);
        auto *nav=host.findChild<SideNavigation *>();QVERIFY(nav);nav->setCollapsed(compact);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto value=candidate(UpdateSnapshot::State::Available);nav->setUpdateSnapshot(value);
        auto *notice=nav->findChild<NoticeTip *>();QVERIFY(notice);QTRY_VERIFY(notice->bubble());
        auto *about=nav->findChild<QAbstractButton *>("navigationPage2");QVERIFY(about);
        const auto image=about->grab().toImage();const auto color=image.pixelColor(image.width()/2,qRound(Theme::dp(4)*image.devicePixelRatio()));
        QVERIFY(color.red()>color.green()*1.5);
        auto *bubble=notice->bubble();QVERIFY(about->screen()->availableGeometry().contains(bubble->geometry()));
        if(scale==100&&compact){
            QVERIFY(host.grab().save(QStringLiteral(FRAME_ATTENTION_OUTPUT)+QString("/attention-available-%1.png").arg(night?"night":"day")));
            QVERIFY(bubble->grab().save(QStringLiteral(FRAME_ATTENTION_OUTPUT)+QString("/attention-tip-%1.png").arg(night?"night":"day")));
        }
        auto *close=bubble->findChild<QAbstractButton *>("noticeTipClose");QVERIFY(close);
        QVERIFY(bubble->rect().contains(close->geometry()));
        const auto noticeBody=bubble->property("noticeBody").toRect(),noticeText=bubble->property("noticeText").toRect();
        QCOMPARE(close->width(),Theme::captionActionHeight());
        QCOMPARE(noticeBody.right()-close->geometry().right(),Theme::dp(4));
        const int textInkRight=noticeText.left()+bubble->fontMetrics().tightBoundingRect(bubble->accessibleName()).right();
        QCOMPARE(close->x()-textInkRight-1,Theme::dp(4));
        const auto pixels=bubble->grab().toImage();const qreal dpr=pixels.devicePixelRatio();
        int textRight=-1,crossLeft=pixels.width(),crossRight=-1;
        for(int y=qCeil((noticeBody.top()+Theme::dp(5))*dpr);y<qFloor((noticeBody.bottom()-Theme::dp(5))*dpr);++y)
          for(int x=qCeil((noticeBody.left()+Theme::dp(2))*dpr);x<qFloor((noticeBody.right()-Theme::dp(2))*dpr);++x){
            const auto color=pixels.pixelColor(x,y);if(color.red()<220||color.green()<220||color.blue()<220)continue;
            if(x<qFloor(close->x()*dpr))textRight=qMax(textRight,x);
            else {crossLeft=qMin(crossLeft,x);crossRight=qMax(crossRight,x);}
          }
        QVERIFY(textRight>=0);QVERIFY(crossRight>=crossLeft);
        const qreal leftGap=crossLeft-textRight-1,rightGap=(noticeBody.right()+1)*dpr-crossRight-1;
        QVERIFY2(qAbs(leftGap-rightGap)<=qMax(2.,2*dpr),"Visible close-glyph gaps must match, including punctuation side bearings");
        QVERIFY(noticeText.width()>=bubble->fontMetrics().horizontalAdvance(bubble->accessibleName()));
        QTest::mouseClick(close,Qt::LeftButton);QTRY_VERIFY(!notice->bubble());QCOMPARE(host.currentPage(),int(SideNavigation::FilesPage));
        nav->setUpdateSnapshot(value);QVERIFY(!notice->bubble());
        value.release.latestVersion="0.4-release";nav->setUpdateSnapshot(value);QTRY_VERIFY(notice->bubble());
        bubble=notice->bubble();const auto body=bubble->property("noticeBody").toRect();
        QTest::mouseClick(bubble,Qt::LeftButton,Qt::NoModifier,QPoint(body.left()+Theme::dp(12),body.center().y()));
        QTRY_COMPARE(host.currentPage(),int(SideNavigation::AboutPage));QVERIFY(!notice->bubble());
        host.showPage(SideNavigation::FilesPage);QTRY_VERIFY(notice->bubble());
        value.state=UpdateSnapshot::State::Downloading;nav->setUpdateSnapshot(value);QVERIFY(!notice->bubble());
        QTRY_VERIFY(ActivitySweep::clockRunning());
        if(scale==100&&compact){QTest::qWait(170);QVERIFY(host.grab().save(QStringLiteral(FRAME_ATTENTION_OUTPUT)+QString("/attention-downloading-%1.png").arg(night?"night":"day")));}
        value.state=UpdateSnapshot::State::Verifying;nav->setUpdateSnapshot(value);QVERIFY(!notice->bubble());
        value.state=UpdateSnapshot::State::Paused;nav->setUpdateSnapshot(value);QVERIFY(!notice->bubble());
        QTRY_VERIFY(!ActivitySweep::clockRunning());
        value.state=UpdateSnapshot::State::Ready;nav->setUpdateSnapshot(value);QVERIFY(!notice->bubble());
        value.state=UpdateSnapshot::State::Maintenance;nav->setUpdateSnapshot(value);
        QVERIFY(!notice->bubble());
    }
    void hiddenSidebarRetainsTheSemanticUpdateSlotAndTracksExpansion(){
        UpdateController controller({});TemplateWindow host(nullptr,nullptr,&controller);host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *nav=host.findChild<SideNavigation *>();auto *splitter=host.findChild<NavigationSplitter *>();QVERIFY(nav);QVERIFY(splitter);
        auto *notice=nav->findChild<NoticeTip *>();QVERIFY(notice);nav->setUpdateSnapshot(candidate(UpdateSnapshot::State::Available));QTRY_VERIFY(notice->bubble());
        const auto original=notice->bubble()->geometry();
        splitter->setNavigationVisible(false);QTRY_VERIFY(nav->isHidden());QTRY_VERIFY(notice->bubble());
        const auto hidden=notice->bubble()->geometry();QVERIFY(hidden.left()<original.left());QCOMPARE(hidden.center().y(),original.center().y());
        splitter->setNavigationVisible(true);QTRY_VERIFY(!nav->isHidden());QTRY_COMPARE(notice->bubble()->geometry(),original);
        notice->dismissFor(60000);QVERIFY(!notice->bubble());splitter->setNavigationVisible(false);QTRY_VERIFY(nav->isHidden());QVERIFY(!notice->bubble());
        splitter->setNavigationVisible(true);QTRY_VERIFY(!nav->isHidden());QVERIFY(!notice->bubble());
    }
    void genericNoticeExpiryAndScreenEdges(){
        QWidget host;QVBoxLayout layout(&host);auto *button=new ActionButton(new QAction("Anchor",&host),{},0,&host);
        layout.addWidget(button);host.resize(150,70);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        NoticeTip notice(button);notice.setRequested(true,"v1","Notice");QTRY_VERIFY(notice.bubble());
        QCOMPARE(notice.bubble()->windowType(),Qt::Tool);
        QVERIFY(notice.bubble()->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(!notice.bubble()->windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        QCOMPARE(notice.bubble()->parentWidget(),&host);
        Theme::setScalePercent(150);QCoreApplication::processEvents();QVERIFY(notice.bubble());
        auto *close=notice.bubble()->findChild<QAbstractButton *>("noticeTipClose");QVERIFY(close);
        QVERIFY(notice.bubble()->rect().contains(close->geometry()));
        notice.dismissFor(50);QVERIFY(!notice.bubble());QTRY_VERIFY(notice.bubble());
        for(auto point:{host.screen()->availableGeometry().topLeft(),host.screen()->availableGeometry().bottomRight()-QPoint(160,80)}){
            host.move(point);QCoreApplication::processEvents();QVERIFY(notice.bubble());
            QVERIFY(host.screen()->availableGeometry().contains(notice.bubble()->geometry()));
        }
        notice.setRequested(false,"v1",{});QVERIFY(!notice.bubble());
    }
    void cataloguePaletteNeverCommitsAndReleasesItsPopup(){
        QWidget host;QVBoxLayout layout(&host);auto *button=new ActionButton(new QAction("Palette",&host),{},0,&host);
        layout.addWidget(button);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *appearance=ThemeAppearance::instance();const auto original=appearance->primary(Theme::dark);
        const auto settings=RuntimePaths::settings().allKeys();
        auto *popup=new ColorPalettePopup(&host,ColorPalettePopup::Persistence::PreviewOnly);popup->toggleNear(button);
        auto *menu=dynamic_cast<AppMenu *>(host.findChild<QMenu *>("colorPalettePopup"));QVERIFY(menu);QPointer<AppMenu> retired=menu;
        auto *slider=menu->findChild<ScaleSlider *>("paletteValueSlider");QVERIFY(slider);slider->setValue(400);
        appearance->flushPreview();delete popup;
        QTRY_VERIFY(retired.isNull());QCOMPARE(appearance->primary(Theme::dark),original);
        QCOMPARE(RuntimePaths::settings().allKeys(),settings);
    }
    void sweepMovesClipsAndStopsWithoutVisibleConsumers(){
        for(bool night:{false,true}){
            Theme::setDark(night);QWidget host;QVBoxLayout layout(&host);
            auto *button=new ActionButton(new QAction("Download",&host),{},0,&host,ActionButton::Appearance::Danger);
            layout.addWidget(button);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            button->setActivityRunning(true);QTRY_COMPARE(ActivitySweep::activeConsumers(),1);QVERIFY(ActivitySweep::clockRunning());
            const auto first=button->grab().toImage();QTest::qWait(170);QVERIFY(button->grab().toImage()!=first);
            host.hide();QTRY_VERIFY(!ActivitySweep::clockRunning());QCOMPARE(ActivitySweep::activeConsumers(),0);
            host.show();QTRY_VERIFY(ActivitySweep::clockRunning());
            button->setActivityRunning(false);QTRY_VERIFY(!ActivitySweep::clockRunning());
            for(int i=0;i<40;++i){button->setActivityRunning(true);button->setActivityRunning(false);}
            QCOMPARE(button->findChildren<QObject *>("sharedActivitySweep").size(),0);
            for(qreal phase:{0.,.25,.5,.75,1.}){
                QImage mask(200,60,QImage::Format_ARGB32_Premultiplied);mask.fill(Qt::transparent);
                {QPainter painter(&mask);PixelPaint::activitySweep(painter,QRectF(0,0,200,60),12,Theme::dangerColor(),phase);}
                QCOMPARE(mask.pixelColor(0,0).alpha(),0);QVERIFY(mask.pixelColor(100,30).alpha()>0);
            }
        }
    }
    void avatarPulseSharesClockAndRetires(){
        QWidget host;host.resize(320,160);
        QAction firstAction(&host),secondAction(&host);
        ActionButton first(&firstAction,{},0,&host),second(&secondAction,{},0,&host);
        for(auto *button:{&first,&second}){
            button->setAvatarPresentation(true);button->setAvatarStatus(Theme::statusSuccessMarkerColor());
            button->setAvatarGlowHost(&host);
        }
        first.move(50,30);second.move(180,30);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QTRY_COMPARE(ActivitySweep::activeConsumers(),2);QVERIFY(ActivitySweep::clockRunning());
        const auto frame=host.grab().toImage();QTest::qWait(200);QVERIFY(host.grab().toImage()!=frame);
        first.setAvatarStatus(QColor());QTRY_COMPARE(ActivitySweep::activeConsumers(),1);
        host.hide();QTRY_COMPARE(ActivitySweep::activeConsumers(),0);QTRY_VERIFY(!ActivitySweep::clockRunning());
        host.show();QTRY_COMPARE(ActivitySweep::activeConsumers(),1);
        second.setAvatarGlowHost(nullptr);QTRY_COMPARE(ActivitySweep::activeConsumers(),0);
        QTRY_VERIFY(!ActivitySweep::clockRunning());
    }
    void fileDelegatePaintsExplicitCellFont(){
        QStandardItemModel model(1,2);model.setData(model.index(0,0),QStringLiteral("status"));
        FileTable view(&model);view.resize(480,180);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto *delegate=dynamic_cast<FileDelegate *>(view.itemDelegate());QVERIFY(delegate);
        const auto render=[&]{
            QImage image(220,48,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            QPainter painter(&image);QStyleOptionViewItem option;option.rect=image.rect();option.widget=view.viewport();
            option.state=QStyle::State_Enabled;delegate->paint(&painter,option,model.index(0,0));return image;
        };
        const auto normal=render();model.setData(model.index(0,0),Theme::font(13,QFont::DemiBold),Qt::FontRole);
        QVERIFY(render()!=normal);model.setData(model.index(0,0),QVariant(),Qt::FontRole);QCOMPARE(render(),normal);
    }
    void compactCjkCellTextKeepsAntialiasedInk(){
        const int previousScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);});
        QStandardItemModel model(1,2);
        const auto cell=model.index(0,1);
        const QString labels[]={QStringLiteral("\u8fd0\u884c\u4e2d"),QStringLiteral("\u5df2\u505c\u6b62")};
        FileTable view(&model);
        view.setPresentation(FileTable::Presentation::CardList);
        const auto *delegate=view.itemDelegate();
        const auto render=[&](qreal dpr){
            QImage image(QSize(200,40)*dpr,QImage::Format_RGB32);
            image.setDevicePixelRatio(dpr);
            image.fill(Qt::black);
            QPainter painter(&image);
            QStyleOptionViewItem option;
            option.rect=QRect(0,0,200,40);
            option.widget=&view;
            option.state=QStyle::State_Enabled;
            delegate->paint(&painter,option,view.model()->index(0,1));
            painter.end();
            return image;
        };
        model.setData(cell,QBrush(Qt::white),Qt::ForegroundRole);
        const auto captureDir=qEnvironmentVariable("CRF_COMPACT_TEXT_CAPTURE");
        if(!captureDir.isEmpty()){
            QVERIFY(QDir().mkpath(captureDir));
            Theme::setScalePercent(100);
            model.setData(cell,labels[0]+QStringLiteral(" / ")+labels[1]);
            for(const auto &entry:{"default","vertical","compact"}){
                const auto variant=QLatin1StringView(entry);
                auto font=variant=="compact"?Theme::compactLabelFont(12,QFont::DemiBold):Theme::font(12,QFont::DemiBold);
                if(variant=="vertical")font.setHintingPreference(QFont::PreferVerticalHinting);
                QTextLayout layout(cell.data().toString(),font);
                layout.beginLayout();layout.createLine().setLineWidth(200);layout.endLayout();
                for(const auto &run:layout.glyphRuns()){
                    const auto face=run.rawFont();
                    qInfo()<<entry<<face.familyName()<<face.styleName()<<face.pixelSize();
                }
                model.setData(cell,font,Qt::FontRole);
                QVERIFY(render(1).save(QDir(captureDir).filePath(QString::fromLatin1(entry)+QStringLiteral(".png"))));
            }
        }
        for(int scale:{100,125,150}){
            Theme::setScalePercent(scale);
            const auto font=Theme::compactLabelFont(12,QFont::DemiBold);
            QCOMPARE(font.pixelSize(),Theme::font(12,QFont::DemiBold).pixelSize());
            QCOMPARE(font.hintingPreference(),QFont::PreferNoHinting);
            model.setData(cell,font,Qt::FontRole);
            for(const auto &label:labels)for(qreal dpr:{1.,1.25,2.}){
                model.setData(cell,QString());
                const auto empty=render(dpr);
                model.setData(cell,label);
                const auto image=render(dpr);
                int softPixels=0;
                for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
                    const int coverage=qGray(image.pixel(x,y));
                    const auto pixel=image.pixel(x,y);
                    if(pixel==empty.pixel(x,y))continue;
                    if(coverage>8&&coverage<247)++softPixels;
                }
                QVERIFY(softPixels>10);
            }
        }
    }
    void consoleConfirmationStaysInsideCommandCell(){
        for(const int scale:{100,125,150,200}){
            const int oldScale=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(oldScale);});
            Theme::setScalePercent(scale);ConsolePage page;page.resize(1100,800);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
            auto *group=page.findChild<QAbstractButton *>("consoleGroup0");QVERIFY(group);group->click();
            auto *table=page.findChild<FileTable *>("consoleGroupTable0");QVERIFY(table);
            QWidget *host=nullptr;
            QTRY_VERIFY([&]{for(auto *item:table->viewport()->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly))if(item->property("fileCellCommands").toBool()&&item->isVisible()){host=item;return true;}return false;}());
            auto *button=dynamic_cast<ActionButton *>(host->findChild<QAbstractButton *>());QVERIFY(button);
            const auto inside=[&]{return host->rect().contains(button->geometry())&&table->viewport()->rect().contains(QRect(host->mapTo(table->viewport(),button->geometry().topLeft()),button->size()));};
            QVERIFY(inside());const int idleRight=button->mapTo(table->viewport(),QPoint(button->width(),0)).x();
            button->click();QVERIFY(button->confirmationArmed());
            QTRY_VERIFY(button->width()>=button->maximumPresentationSize().width());
            QVERIFY(inside());QCOMPARE(button->mapTo(table->viewport(),QPoint(button->width(),0)).x(),idleRight);
            QTest::keyClick(button,Qt::Key_Escape);QVERIFY(!button->confirmationArmed());
        }
    }
    void controllerDrivesNormalHostWithoutPagePolling(){
        QFile file(QStringLiteral(FRAME_ATTENTION_FIXTURE));QVERIFY(file.open(QIODevice::ReadOnly));
        const auto fixture=QJsonDocument::fromJson(file.readAll()).object();
        auto script=std::make_shared<UpdateFixture::Script>();script->responses={{200,QJsonDocument(fixture["envelope"].toObject()).toJson()}};
        UpdateOptions options;options.enabled=true;options.installed={"0.2-release",QString(64,'a'),"win-x64"};
        options.publicKeyDer=QByteArray::fromBase64(fixture["publicKeyDer"].toString().toLatin1());
        options.manifestUrl=QUrl("https://updates.invalid/manifest");options.cacheDirectory=m_root.filePath("controller-cache");
        options.route=[](const QUrl &){return std::optional<QNetworkProxy>(QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",8119));};
        options.networkFactory=[script]{return new UpdateFixture::Network(script);};
        UpdateController controller(options);TemplateWindow host(nullptr,nullptr,&controller);host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Available);
        auto *nav=host.findChild<SideNavigation *>();QVERIFY(nav);
        auto *notice=nav->findChild<NoticeTip *>();QVERIFY(notice);QTRY_VERIFY(notice->bubble());
        host.showPage(SideNavigation::AboutPage);
        auto *action=dynamic_cast<ActionButton *>(host.findChild<QAbstractButton *>("applicationUpdateActionButton"));QVERIFY(action);
        QVERIFY(!action->activityRunning());QVERIFY(!notice->bubble());
        UpdateFixture::Response hold{200,QByteArray(1024*1024+7,'x')};hold.hold=true;script->responses={hold};
        QTest::mouseClick(action,Qt::LeftButton);QTRY_COMPARE(controller.snapshot().state,UpdateSnapshot::State::Downloading);
        QVERIFY(action->activityRunning());QVERIFY(ActivitySweep::clockRunning());
        host.showPage(SideNavigation::FilesPage);QTRY_VERIFY(ActivitySweep::activeConsumers()>0);
        controller.cancel();QTRY_VERIFY(!controller.snapshot().busy);QTRY_VERIFY(!ActivitySweep::clockRunning());QVERIFY(!notice->bubble());
        QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(UpdateAttentionTest)
#include "update_attention_test.moc"
