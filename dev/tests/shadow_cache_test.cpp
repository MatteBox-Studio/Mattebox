#include <QtTest>
#include "external_shadow_controller.h"
#include "windowing/frameless_window.h"
#include "windowing/window_services.h"
#include "windowing/window_shadow_paint.h"
#include "windowing/native_shadow_bitmap.h"
#include <QPainter>
#include "ui/controls/app_menu.h"
#include "ui/controls/file_drop.h"
#include "ui/controls/surface.h"
#include "ui/controls/popup_surface.h"
#include "ui/theme/theme.h"
#include <QLabel>
#include <QExposeEvent>
#include <QBackingStore>
#include <QSurfaceFormat>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QElapsedTimer>
#include <QDir>
#include <QVariantAnimation>
#include <algorithm>
#include <vector>
#include <memory>
#include <cstring>
#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE
#include "windowing/linux_helpers.h"
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

class ExternalShadowFadeTest : public QObject {
    Q_OBJECT
private slots:
    void floatingDropPreviewUsesSharedPopupShadow(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        QWidget host;host.resize(600,400);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        FileDrop drop(&host,nullptr,[](QPoint){return QModelIndex();});
        for(bool night:{false,true}){
            Theme::setDark(night);
            drop.showExternalPreview(host.mapToGlobal(QPoint(300,220)),"test",false,false,1);
            auto *surface=dynamic_cast<Surface *>(host.findChild<QWidget *>("fileTransferPreview"));QVERIFY(surface);
            QVERIFY(QTest::qWaitForWindowExposed(surface));
            const auto image=surface->grab().toImage();const qreal ratio=image.devicePixelRatio();
            const auto capture=qEnvironmentVariable("WIDGETS_SHADOW_CAPTURE");
            if(!capture.isEmpty()){QDir().mkpath(capture);QVERIFY(image.save(capture+(night?"/drop-night.png":"/drop-day.png")));}
            QImage expected(image.size(),QImage::Format_ARGB32_Premultiplied);
            expected.setDevicePixelRatio(ratio);expected.fill(Qt::transparent);
            const int inset=Surface::elevationShadowInset();
            const QRectF outer=surface->bodyRect().adjusted(-inset,-inset,inset,inset).translated(0,Surface::elevationShadowOffset());
            QCOMPARE(Surface::elevationStrength(surface),night?1.35:1.5);
            {QPainter painter(&expected);WindowShadowPaint::paint(painter,outer,inset,surface->cornerRadius(),WindowShadowPaint::Profile::Surface,Surface::elevationStrength(surface));}
            const QPoint edge(qRound((surface->bodyRect().left()-2)*ratio),qRound(surface->bodyRect().center().y()*ratio));
            QVERIFY(expected.pixelColor(edge).alpha()>0);
            QCOMPARE(image.pixelColor(edge).alpha(),expected.pixelColor(edge).alpha());
            drop.clear();
        }
    }
    void softShadowFallsFromTheBodyWithoutCornerOverdraw(){
        const bool previous=Theme::dark;const int previousScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);Theme::setDark(previous);});
        for(bool night:{false,true})for(int scale:{85,100,150,200})for(qreal dpr:{1.,1.25,1.5,2.}){
            Theme::setDark(night);Theme::setScalePercent(scale);
            const int inset=Theme::dp(28),radius=Theme::dp(Theme::menuRadius);
            const QRectF body(90,90,180,100),outer=body.adjusted(-inset,-inset,inset,inset);
            QImage image(qCeil(360*dpr),qCeil(280*dpr),QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
            {QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
                WindowShadowPaint::paint(painter,outer,inset,radius,WindowShadowPaint::Profile::Soft);}
            const auto alpha=[&](qreal x,qreal y){return image.pixelColor(qRound(x*dpr),qRound(y*dpr)).alpha();};
            const int nearAlpha=alpha(body.center().x(),body.bottom()+2);
            const int farAlpha=alpha(body.center().x(),body.bottom()+inset*.6);
            QVERIFY(nearAlpha>farAlpha);QVERIFY(farAlpha>0);
            const int center=alpha(body.center().x(),body.center().y());
            for(const QPointF point:{QPointF(body.left()+radius,body.bottom()-radius),
                                      QPointF(body.right()-radius,body.bottom()-radius)})
                QVERIFY2(alpha(point.x(),point.y())<=center+2,"Corner must not receive two shadow fills");
        }
    }
    void broadDialogShadowExtendsBeyondPopupSpread(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true})for(qreal dpr:{1.,1.25,2.}){
            Theme::setDark(night);const int spread=Theme::dp(120);
            QImage image(qCeil(500*dpr),qCeil(400*dpr),QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
            {QPainter painter(&image);WindowShadowPaint::paint(painter,QRectF(50,30,400,340),spread,Theme::surfaceRadius(),WindowShadowPaint::Profile::Soft);}
            const auto alpha=[&](qreal x){return image.pixelColor(qRound(x*dpr),qRound(200*dpr)).alpha();};
            QVERIFY(alpha(110)>0);QVERIFY(alpha(120)>alpha(110));QVERIFY(alpha(130)>alpha(120));
            QVERIFY(alpha(150)>alpha(130));QVERIFY(alpha(168)>alpha(150));
            QCOMPARE(alpha(49),0);
            // The last 5% must have faded out before reaching the hard clip.
            QCOMPARE(alpha(50+spread*.05),0);
        }
    }
    void shiftedSoftShadowHasNoHollowInterior(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true})for(qreal dpr:{1.,1.25,1.5,2.}){
            Theme::setDark(night);const int spread=Theme::dp(120);const QRectF body(150,120,240,100);
            QImage image(qCeil(540*dpr),qCeil(400*dpr),QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
            {QPainter painter(&image);WindowShadowPaint::paint(painter,body.adjusted(-spread,-spread,spread,spread).translated(0,Theme::dp(12)),spread,Theme::surfaceRadius(),WindowShadowPaint::Profile::Soft);}
            const auto alpha=[&](qreal y){return image.pixelColor(qRound(body.center().x()*dpr),qRound(y*dpr)).alpha();};
            const int first=alpha(body.bottom()+1),middle=alpha(body.bottom()+Theme::dp(6)),edge=alpha(body.bottom()+Theme::dp(12));
            QVERIFY(first>0);QVERIFY(qAbs(first-middle)<=1);QVERIFY(qAbs(middle-edge)<=3);
            QVERIFY(alpha(body.bottom()+Theme::dp(30))<edge);
        }
    }
    void nativeResizeWorkspaceMemoryDiagnostic(){
#ifndef Q_OS_WIN
        QSKIP("Windows native shadow sizing diagnostic");
#else
        // This isolated QWindow has no PerformancePolicy and never trims its working set.
        ExternalShadowController controller;QWindow window;window.resize(990,704);window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        controller.setNativeShadow(&window,true,QUrl("qrc:/ui_runtime/resources/window_shadow.png"),38,1.0,8);
        controller.syncNativeShadow(&window);QTest::qWait(350);
        auto &state=controller.m_nativeShadowByTarget[window.winId()];
        QVERIFY(state.shown);const HWND hwnd=reinterpret_cast<HWND>(window.winId());
        struct Counters { PROCESS_MEMORY_COUNTERS_EX base; SIZE_T privateWorkingSet; ULONGLONG sharedCommit; };
        const auto sample=[&](const char *stage){
            Counters values{};values.base.cb=sizeof(values);
            QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&values),sizeof(values)));
            qInfo().noquote()<<"resize-memory"<<QJsonDocument(QJsonObject{
                {"stage",stage},{"dibBytes",double(NativeShadowBitmap::liveBytes())},
                {"privateCommit",double(values.base.PrivateUsage)},{"privateResident",double(values.privateWorkingSet)},
                {"totalResident",double(values.base.WorkingSetSize)},
                {"capacityWidth",controller.m_shadowWorkspace?controller.m_shadowWorkspace->capacity().width():0},
                {"capacityHeight",controller.m_shadowWorkspace?controller.m_shadowWorkspace->capacity().height():0},
                {"dpr",window.devicePixelRatio()}}).toJson(QJsonDocument::Compact);
        };
        sample("idle");RECT initial{};QVERIFY(GetWindowRect(hwnd,&initial));
        SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);QVector<qint64> times;quintptr previous=0;int allocations=0;
        for(int i=0;i<81;++i){
            const int distance=i<=40?i:80-i;RECT proposal=initial;
            proposal.right+=distance*5;proposal.bottom+=distance*3;
            QElapsedTimer clock;clock.start();
            SendMessageW(hwnd,WM_SIZING,WMSZ_BOTTOMRIGHT,reinterpret_cast<LPARAM>(&proposal));
            QVERIFY(SetWindowPos(hwnd,nullptr,0,0,proposal.right-proposal.left,proposal.bottom-proposal.top,
                                 SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE));
            QCoreApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QCoreApplication::processEvents();
            times.append(clock.nsecsElapsed());
            const auto current=controller.m_shadowWorkspace?controller.m_shadowWorkspace->handle():0;
            if(current&&current!=previous){++allocations;previous=current;}
            if(i==0)sample("first");if(i==40)sample("largest");if(i==80)sample("reversed");
        }
        SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);QCoreApplication::processEvents();sample("exit");
        std::sort(times.begin(),times.end());
        qInfo()<<"resize-memory-timing"<<"frames"<<times.size()<<"dib-handle-changes"<<allocations
               <<"p95-ns"<<times[(times.size()-1)*95/100]<<"max-ns"<<times.last();
        controller.destroyNativeShadow(&window);
#endif
    }
    void openingFadeCannotPublishUnpaintedGrowth(){
#ifndef Q_OS_WIN
        QSKIP("Windows independent shadow surfaces");
#else
        FramelessWindow window;window.setContent(new QLabel("Fade commit ownership"));window.resize(680,460);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;
        auto &state=controller.m_nativeShadowByTarget[window.winId()];const auto committed=state.lastTargetRect;QVERIFY(state.syncSuspended);
        controller.startNativeShadowFade(window.winId(),true);QVERIFY(state.fadeAnimation);
        auto *animation=qobject_cast<QVariantAnimation *>(state.fadeAnimation.data());QVERIFY(animation);
        animation->setStartValue(0.0);
        window.setUpdatesEnabled(false);
        QVERIFY(SetWindowPos(reinterpret_cast<HWND>(window.winId()),nullptr,committed.x(),committed.y(),committed.width()+120,committed.height()+80,SWP_NOZORDER|SWP_NOACTIVATE));
        animation->setCurrentTime(96);QCOMPARE(state.lastTargetRect,committed);
        window.setUpdatesEnabled(true);window.requestPresentationFrame();
        QTRY_COMPARE(state.lastTargetRect.size(),QSize(committed.width()+120,committed.height()+80));
#endif
    }
    void simultaneousWindowPixelStorageHasExplicitOwnershipAndRetires(){
#ifndef Q_OS_WIN
        QSKIP("Windows DIB accounting; X11 server storage is a separate evidence class");
#else
        auto &controller=WindowServices::instance()->shadows;
        const auto initial=controller.m_nativeShadowByTarget.size();
        const auto initialBytes=NativeShadowBitmap::liveBytes();
        NativeShadowBitmap::s_peakBytes=initialBytes;
        QJsonObject report;
        {
            std::vector<std::unique_ptr<FramelessWindow>> windows;
            for(int n=0;n<4;++n){
                auto window=std::make_unique<FramelessWindow>();window->setContent(new QLabel("Owned surface fixture"));
                const QSize sizes[]={QSize(990,704),QSize(820,640),QSize(680,790),QSize(1100,430)};
                window->resize(sizes[n]);window->showSavedState();
                QVERIFY(QTest::qWaitForWindowExposed(window.get()));windows.push_back(std::move(window));
            }
            QTest::qWait(350);qint64 dibBytes=0,backingBytes=0,assetBytes=0,equivalentWindowBytes=0;
            QElapsedTimer alphaClock;alphaClock.start();qint64 maxAlphaNs=0;
            for(int frame=0;frame<12;++frame)for(const auto &window:windows){
                QElapsedTimer frameClock;frameClock.start();
                controller.setNativeShadowPresentationOpacity(window->windowHandle(),frame%2?1.0:.85);
                maxAlphaNs=qMax(maxAlphaNs,frameClock.nsecsElapsed());
            }
            const auto alphaTotalNs=alphaClock.nsecsElapsed();
            QSet<quintptr> bitmaps,assets;QSet<qint64> backings;
            for(const auto &window:windows){
                const auto &state=controller.m_nativeShadowByTarget[window->winId()];
                QVERIFY(!state.committedRaster.source.isNull());
                QVERIFY(!state.bitmapOwner);QVERIFY(!state.cachedBitmap);QVERIFY(!state.cachedBitmapBits);
                equivalentWindowBytes+=qint64(state.committedRaster.size.width())*state.committedRaster.size.height()*4;
                const auto asset=quintptr(state.source.constBits());QVERIFY(asset);
                if(!assets.contains(asset)){assets.insert(asset);assetBytes+=state.source.sizeInBytes();}
                auto *image=dynamic_cast<QImage *>(window->backingStore()->paintDevice());QVERIFY(image);
                if(!backings.contains(image->cacheKey())){backings.insert(image->cacheKey());backingBytes+=image->sizeInBytes();}
            }
            QVERIFY(!controller.m_shadowWorkspace);
            dibBytes=NativeShadowBitmap::liveBytes()-initialBytes;
            QCOMPARE(assets.size(),1);
            report={{"windows",int(windows.size())},{"uniqueNativeDibs",bitmaps.size()},{"nativeDibBytes",dibBytes},
                {"backingBytes",backingBytes},{"sharedAssetBytes",assetBytes},{"combinedPixelBytes",dibBytes+backingBytes+assetBytes},
                {"equivalentPerWindowRasterBytes",equivalentWindowBytes},
                {"peakNativeDibBytes",NativeShadowBitmap::s_peakBytes-initialBytes},
                {"alphaSubmissions",48},{"alphaReplayTotalMs",alphaTotalNs/1.e6},{"alphaReplayMaxMs",maxAlphaNs/1.e6},
                {"dpr",windows.front()->devicePixelRatioF()},{"scope","allocated pixel storage, not private residency or native presentation acceptance"}};
        }
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QCOMPARE(controller.m_nativeShadowByTarget.size(),initial);
        QCOMPARE(NativeShadowBitmap::liveBytes(),initialBytes);
        QSaveFile file(QCoreApplication::applicationDirPath()+"/native-surface-memory.json");QVERIFY(file.open(QIODevice::WriteOnly));
        const auto bytes=QJsonDocument(report).toJson();QCOMPARE(file.write(bytes),bytes.size());QVERIFY(file.commit());
        qInfo().noquote()<<"owned-native-pixel-storage"<<QJsonDocument(report).toJson(QJsonDocument::Compact);
#endif
    }
    void transferredUnpinnedWorkspaceRetiresBeforeReplacementAllocation(){
#ifndef Q_OS_WIN
        QSKIP("Windows GDI allocation lifetime");
#else
        const auto initial=NativeShadowBitmap::liveBytes();
        NativeShadowBitmap::s_peakBytes=initial;
        {
            auto buffer=NativeShadowBitmap::writable({},QSize(320,240),false);QVERIFY(buffer);
            buffer=NativeShadowBitmap::writable(std::move(buffer),QSize(800,600),false);QVERIFY(buffer);
            QCOMPARE(NativeShadowBitmap::liveBytes()-initial,qint64(800*600*4));
            QCOMPARE(NativeShadowBitmap::s_peakBytes-initial,qint64(800*600*4));
        }
        QCOMPARE(NativeShadowBitmap::liveBytes(),initial);
#endif
    }
    void submissionPinsAndSelectedBitmapsCannotBeOverwritten(){
#ifndef Q_OS_WIN
        QSKIP("Windows GDI lease ownership");
#else
        const auto initial=NativeShadowBitmap::liveBytes();
        {
            auto first=NativeShadowBitmap::writable({},QSize(90,70),false);QVERIFY(first);
            memset(first->bits(),0x39,90*70*4);
            const auto pinned=first;
            auto other=NativeShadowBitmap::writable(first,QSize(80,60),false);QVERIFY(other);
            QVERIFY(other->handle()!=first->handle());
            memset(other->bits(),0x72,80*60*4);
            QCOMPARE(static_cast<const uchar *>(pinned->bits())[0],uchar(0x39));
        }
        {
            auto first=NativeShadowBitmap::writable({},QSize(90,70),false);QVERIFY(first);
            first->m_selected=true;
            auto nested=NativeShadowBitmap::writable(first,QSize(80,60),true);QVERIFY(nested);
            QVERIFY(nested->handle()!=first->handle());first->m_selected=false;
        }
        QCOMPARE(NativeShadowBitmap::liveBytes(),initial);
#endif
    }
    void closingTheLastFadingChildRetiresScratchWhileTheParentStaysOpen(){
#ifndef Q_OS_WIN
        QSKIP("Windows layered shadow scratch ownership");
#else
        auto &controller=WindowServices::instance()->shadows;
        FramelessWindow parent;parent.resize(650,480);parent.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        const WId parentId=parent.winId();
        QTRY_VERIFY(controller.m_nativeShadowByTarget.contains(parentId)&&controller.m_nativeShadowByTarget[parentId].everShown);
        QTRY_VERIFY(!controller.m_shadowWorkspace);
        FramelessWindow child(&parent);child.resize(510,380);child.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&child));
        const WId childId=child.winId();
        QTRY_VERIFY(controller.m_nativeShadowByTarget.contains(childId)&&controller.m_nativeShadowByTarget[childId].shown);
        controller.startNativeShadowFade(childId,true);
        controller.setNativeShadowPresentationOpacity(child.windowHandle(),.75);
        QVERIFY(controller.m_shadowWorkspace);
        child.close();
        QVERIFY(!controller.m_nativeShadowByTarget.contains(childId));
        QVERIFY(controller.m_nativeShadowByTarget[parentId].shown);
        QVERIFY(!controller.m_shadowWorkspace);
#endif
    }
    void nestedSubmissionCopiesOnlyThePresentedRaster(){
#ifndef Q_OS_WIN
        QSKIP("Windows layered bitmap submission");
#else
        const auto initial=NativeShadowBitmap::liveBytes();
        const auto target=CreateWindowExW(WS_EX_LAYERED,L"STATIC",L"",WS_POPUP,
            0,0,80,60,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        QVERIFY(target);
        const auto destroy=qScopeGuard([&]{DestroyWindow(target);});
        auto workspace=NativeShadowBitmap::writable({},QSize(1024,768),false);QVERIFY(workspace);
        memset(workspace->bits(),0xff,1024*768*4);
        const auto current=NativeShadowBitmap::liveBytes();
        const auto previousPeak=NativeShadowBitmap::s_peakBytes;
        const auto restore=qScopeGuard([&]{NativeShadowBitmap::s_peakBytes=qMax(previousPeak,NativeShadowBitmap::s_peakBytes);});
        NativeShadowBitmap::s_peakBytes=current;
        workspace->m_selected=true;
        const bool submitted=NativeShadowBitmap::present(workspace,quintptr(target),QRect(0,0,80,60),QSize(80,60),1.0);
        workspace->m_selected=false;
        QVERIFY(submitted);
        QCOMPARE(NativeShadowBitmap::s_peakBytes-current,qint64(80*60*4));
        QCOMPARE(NativeShadowBitmap::liveBytes(),current);
        workspace.reset();QCOMPARE(NativeShadowBitmap::liveBytes(),initial);
#endif
    }
    void mixedSizeWorkspaceReplaysCommittedPixelsForOpacity(){
#ifndef Q_OS_WIN
        QSKIP("Windows layered submission workspace");
#else
        FramelessWindow first,second;
        first.resize(700,460);second.resize(470,650);
        first.setContent(new QLabel("First recipe"));second.setContent(new QLabel("Other dimensions"));
        first.showSavedState();second.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&first));QVERIFY(QTest::qWaitForWindowExposed(&second));
        QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;
        auto &state=controller.m_nativeShadowByTarget[first.winId()];
        const auto recipe=state.committedRaster;QVERIFY(!recipe.source.isNull());
        state.inSizeMove=true; // Inspect an actual leased raster before idle retirement.
        ExternalShadowController::NativeShadowState snapshot;
        snapshot.source=recipe.source;snapshot.opacity=recipe.opacity;
        const QImage expected=controller.renderNativeShadowBitmap(snapshot,recipe.size,
            recipe.margin,recipe.padding,recipe.overlap);
        // Mutating planned state must not alter the successfully committed raster.
        const auto opacity=state.opacity;state.opacity=.123;
        controller.setNativeShadowPresentationOpacity(first.windowHandle(),.63);
        state.opacity=opacity;
        QVERIFY(!state.bitmapOwner);QVERIFY(controller.m_shadowWorkspace);
        const auto scratch=controller.m_shadowWorkspace;
        const QImage actual(static_cast<const uchar *>(scratch->bits()),recipe.size.width(),recipe.size.height(),
            scratch->capacity().width()*4,QImage::Format_ARGB32_Premultiplied);
        QCOMPARE(actual,expected);
        QCOMPARE(state.committedRaster.opacity,recipe.opacity);
        QCOMPARE(state.committedRaster.size,recipe.size);
        controller.setNativeShadowPresentationOpacity(first.windowHandle(),1.0);
        state.inSizeMove=false;controller.retireIdleShadowWorkspace();
        QVERIFY(!controller.m_shadowWorkspace);
#endif
    }
    void idleWorkspaceRetiresButLiveResizeReusesItsLease(){
#ifndef Q_OS_WIN
        QSKIP("Windows CPU shadow workspace lifecycle");
#else
        const auto initial=NativeShadowBitmap::liveBytes();
        FramelessWindow window;window.resize(710,470);window.setContent(new QLabel("Lease lifecycle"));window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;
        auto &state=controller.m_nativeShadowByTarget[window.winId()];
        QVERIFY(!controller.m_shadowWorkspace);QCOMPARE(NativeShadowBitmap::liveBytes(),initial);
        state.inSizeMove=true;state.sizing=true;
        controller.updateNativeShadowBitmap(state,state.lastTargetRect,true,true);
        QVERIFY(controller.m_shadowWorkspace);const auto handle=controller.m_shadowWorkspace->handle();
        controller.updateNativeShadowBitmap(state,state.lastTargetRect,true,true);
        QCOMPARE(controller.m_shadowWorkspace->handle(),handle);
        state.inSizeMove=false;state.sizing=false;controller.retireIdleShadowWorkspace();
        QVERIFY(!controller.m_shadowWorkspace);QCOMPARE(NativeShadowBitmap::liveBytes(),initial);
        NativeShadowBitmap::s_peakBytes=initial;
        MSG message{};message.hwnd=reinterpret_cast<HWND>(window.winId());message.message=WM_SIZE;message.wParam=SIZE_RESTORED;
        qintptr result=0;controller.nativeEventFilter("windows_generic_MSG",&message,&result);
        QCOMPARE(NativeShadowBitmap::s_peakBytes,initial);
#endif
    }
    void suspensionRemovesShadowBeforeTheBodyCanDisappear(){
#ifndef Q_OS_WIN
        QSKIP("Windows independent layered shadow presentation");
#else
        FramelessWindow window;window.resize(680,460);window.setContent(new QLabel("Pre-suspension commit"));
        window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto &controller=WindowServices::instance()->shadows;const WId id=window.winId();
        QTRY_VERIFY(controller.m_nativeShadowByTarget.contains(id));
        QTRY_VERIFY(controller.m_nativeShadowByTarget[id].shown);
        window.prepareSuspension();QVERIFY(window.isVisible());QVERIFY(!window.isMinimized());
        QVERIFY2(!controller.m_nativeShadowByTarget.contains(id),"The shadow must retire before the native body visibility changes, not in hideEvent afterwards");
        window.repaint();QCoreApplication::processEvents();
        QVERIFY(!controller.m_nativeShadowByTarget.contains(id));
        window.showMinimized();window.restoreFromMinimized();window.requestPresentationFrame();
        QTRY_VERIFY(controller.m_nativeShadowByTarget.contains(id));QTRY_VERIFY(controller.m_nativeShadowByTarget[id].shown);
#endif
    }
    void taskbarAndHiddenPresentationRetireTheSameNativeShadow(){
#ifndef Q_OS_WIN
        QSKIP("Windows external shadow owner; Linux uses the inline backing store");
#else
        FramelessWindow window;window.resize(680,460);window.setContent(new QLabel("Presentation lifecycle"));
        window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto &controller=WindowServices::instance()->shadows;const WId id=window.winId();
        for(int cycle=0;cycle<4;++cycle){
            QTRY_VERIFY(controller.m_nativeShadowByTarget.contains(id));
            QTRY_VERIFY(controller.m_nativeShadowByTarget[id].shown);
            if(cycle%2)window.showMinimized();else window.hide();
            QVERIFY2(!controller.m_nativeShadowByTarget.contains(id),"Hidden/minimized windows must not retain a separately fading shadow layer");
            window.show();if(window.isMinimized())window.restoreFromMinimized();
            window.requestPresentationFrame();
        }
#endif
    }
    void committedShrinkContractsBeforePaintButGrowthWaits(){
#ifndef Q_OS_WIN
        QSKIP("Windows independent shadow surfaces");
#else
        FramelessWindow window;window.setContent(new QLabel("Directional shadow presentation"));
        window.resize(680,460);window.move(180,150);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;
        auto &state=controller.m_nativeShadowByTarget[window.winId()];
        const auto target=reinterpret_cast<HWND>(window.winId());
        const auto native=[&]{RECT r={};GetWindowRect(target,&r);return QRect(r.left,r.top,r.right-r.left,r.bottom-r.top);};
        const QRect original=native();QCOMPARE(state.lastTargetRect,original);
        window.setUpdatesEnabled(false);
        QVERIFY(SetWindowPos(target,nullptr,original.x(),original.y(),original.width()+35,original.height()+25,SWP_NOZORDER|SWP_NOACTIVATE));
        QEvent request(QEvent::UpdateRequest);QCoreApplication::sendEvent(&window,&request);
        QCOMPARE(state.lastTargetRect,original);
        QVERIFY(!window.windowHandle()->property("_frameBackingStoreSubmittedSize").toSize().isValid());
        QVERIFY(SetWindowPos(target,nullptr,original.x(),original.y(),original.width(),original.height(),SWP_NOZORDER|SWP_NOACTIVATE));
        window.setUpdatesEnabled(true);window.requestPresentationFrame();QTRY_VERIFY(window.windowHandle()->property("_frameBackingStoreSubmittedSize").toSize().isValid());
        RECT proposal={original.left(),original.top(),original.right()-79,original.bottom()-59};
        SendMessageW(target,WM_SIZING,WMSZ_BOTTOMRIGHT,reinterpret_cast<LPARAM>(&proposal));
        QCOMPARE(state.lastTargetRect,original);
        QVERIFY(SetWindowPos(target,nullptr,original.x(),original.y(),original.width()-100,original.height()-80,SWP_NOZORDER|SWP_NOACTIVATE));
        const QRect contracted=native();QCOMPARE(state.lastTargetRect,contracted);
        QVERIFY(SetWindowPos(target,nullptr,original.x(),original.y(),original.width()-40,original.height()-20,SWP_NOZORDER|SWP_NOACTIVATE));
        QCOMPARE(state.lastTargetRect,contracted);
        QVERIFY(SetWindowPos(target,nullptr,original.x()+15,original.y()+10,contracted.width()-30,original.height(),SWP_NOZORDER|SWP_NOACTIVATE));
        const QRect mixed=native();QCOMPARE(state.lastTargetRect,contracted.intersected(mixed));
        QCoreApplication::processEvents();QTRY_COMPARE(state.lastTargetRect,native());
        QVERIFY(state.syncSuspended);
#endif
    }
    void nativeMoveTranslatesCommittedPixelsWhileResizePaintIsPending(){
#ifndef Q_OS_WIN
        QSKIP("Windows independent shadow position admission");
#else
        FramelessWindow window;window.setContent(new QLabel("Move while resize is pending"));window.resize(600,420);window.move(160,140);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;auto &state=controller.m_nativeShadowByTarget[window.winId()];
        const auto target=reinterpret_cast<HWND>(window.winId());const auto original=state.lastTargetRect;QVERIFY(original.isValid());
        window.setUpdatesEnabled(false);
        QVERIFY(SetWindowPos(target,nullptr,original.x(),original.y(),original.width()+80,original.height()+60,SWP_NOZORDER|SWP_NOACTIVATE));
        QCOMPARE(state.lastTargetRect,original);
        for(const auto &delta:{QPoint(90,50),QPoint(-45,20),QPoint(15,-25)}){
            const QPoint position=original.topLeft()+delta;
            QVERIFY(SetWindowPos(target,nullptr,position.x(),position.y(),0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE));
            QCOMPARE(state.lastTargetRect,QRect(position,original.size()));
            QVERIFY(!window.windowHandle()->property("_frameBackingStoreSubmittedSize").toSize().isValid());
        }
        window.setUpdatesEnabled(true);window.requestPresentationFrame();
        QTRY_COMPARE(state.lastTargetRect.size(),original.size()+QSize(80,60));
#endif
    }
    void partialBackingStoreFlushCannotAdmitUnpaintedGrowth(){
#ifndef Q_OS_WIN
        QSKIP("Windows native layer submission coverage");
#else
        FramelessWindow window;window.setContent(new QLabel("Backing-store coverage"));window.resize(620,430);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        auto &state=WindowServices::instance()->shadows.m_nativeShadowByTarget[window.winId()];const auto original=state.lastTargetRect;QVERIFY(original.isValid());
        const auto handle=reinterpret_cast<HWND>(window.winId());window.setUpdatesEnabled(false);
        QVERIFY(SetWindowPos(handle,nullptr,0,0,original.width()+53,original.height()+47,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE));
        QVERIFY(!window.windowHandle()->property("_frameBackingStoreSubmittedSize").toSize().isValid());
        QVERIFY(window.backingStore());window.backingStore()->flush(QRegion(QRect(0,0,24,24)),window.windowHandle());
        QCOMPARE(state.lastTargetRect,original);QVERIFY(!window.windowHandle()->property("_frameBackingStoreSubmittedSize").toSize().isValid());
        window.setUpdatesEnabled(true);window.requestPresentationFrame();
        QTRY_COMPARE(state.lastTargetRect.size(),original.size()+QSize(53,47));
#endif
    }
    void nativeBackingStoreReplacementReportsPeakAndPreservesStaticPixels(){
#ifndef Q_OS_WIN
        QSKIP("Windows native backing-store allocation and static contents");
#else
        QWindow native;native.setFlags(Qt::FramelessWindowHint);auto format=native.format();format.setAlphaBufferSize(8);native.setFormat(format);
        native.setProperty("_frameTrackBackingStoreSubmit",true);native.create();QVERIFY(native.handle());
        QBackingStore store(&native);const QSize oldSize(2560,1440),newSize(2680,1500);store.resize(oldSize);
        const auto fill=[&](QRect region,QColor color){store.beginPaint(QRegion(region));{QPainter painter(store.paintDevice());painter.fillRect(region,color);}store.endPaint();};
        fill(QRect(QPoint(),oldSize),Qt::darkRed);
        const auto sample=[] {PROCESS_MEMORY_COUNTERS_EX info{};info.cb=sizeof(info);GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&info),sizeof(info));return info;};
        const auto before=sample();QVERIFY(before.PrivateUsage>0);
        store.resize(newSize);fill(QRect(QPoint(),newSize),Qt::darkGreen);
        const auto after=sample();QVERIFY(after.PrivateUsage>0);
        qInfo()<<"backing-replacement-commit"<<oldSize<<newSize<<"private-before"<<qulonglong(before.PrivateUsage)<<"private-after"<<qulonglong(after.PrivateUsage)
               <<"peak-before"<<qulonglong(before.PeakPagefileUsage)<<"peak-after"<<qulonglong(after.PeakPagefileUsage);
        const QRect retained(2,2,20,20);store.setStaticContents(retained);store.resize(QSize(120,80));
        store.beginPaint(QRegion(QRect(40,40,20,20)));const auto finish=qScopeGuard([&]{store.endPaint();});
        auto *image=dynamic_cast<QImage *>(store.paintDevice());QVERIFY(image);QCOMPARE(image->pixelColor(retained.center()),QColor(Qt::darkGreen));
#endif
    }
    void widgetShadowCommitsExposurePaintWithoutAnUpdateRequest(){
#ifndef Q_OS_WIN
        QSKIP("Windows external shadow flush ordering");
#else
        struct PaintWindow final:FramelessWindow{
            int paints=0;
            void paintEvent(QPaintEvent *event) override{++paints;FramelessWindow::paintEvent(event);}
        } window;
        window.setContent(new QLabel("Exposure resize"));window.resize(500,340);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;
        auto &state=controller.m_nativeShadowByTarget[window.winId()];QVERIFY(state.lastTargetRect.isValid());
        for(int i=0;i<6;++i){
            const QRect before=state.lastTargetRect;
            window.setGeometry(220+i*11,160+i*9,i%2?500-i*9:640+i*3,i%2?350-i*6:420+i*5);
            RECT committed={};QVERIFY(GetWindowRect(reinterpret_cast<HWND>(window.winId()),&committed));
            const QRect current(committed.left,committed.top,committed.right-committed.left,committed.bottom-committed.top);
            QCOMPARE(state.lastTargetRect,before.intersected(current));
            QCoreApplication::removePostedEvents(&window,QEvent::UpdateRequest);
            const int paints=window.paints;
            QExposeEvent expose(QRegion(QRect(QPoint(),window.size())));
            QCoreApplication::sendEvent(window.windowHandle(),&expose);QVERIFY(window.paints>paints);
            QCoreApplication::sendPostedEvents(&window,QEvent::MetaCall);
            RECT actual={};QVERIFY(GetWindowRect(reinterpret_cast<HWND>(window.winId()),&actual));
            QCOMPARE(state.lastTargetRect,QRect(actual.left,actual.top,actual.right-actual.left,actual.bottom-actual.top));
            QVERIFY(state.syncSuspended);
        }
#endif
    }
    void surfaceShadowKeepsTheSharedFaintDepthInBothThemes(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        int dayMaximum=-1;
        for(bool night:{false,true}){
            Theme::setDark(night);QImage image(320,200,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            const qreal opacity=night?.24:.10;QCOMPARE(Theme::surfaceShadowOpacity(),opacity);
            {QPainter painter(&image);WindowShadowPaint::paint(painter,QRectF(image.rect()),Theme::surfaceShadowInset(),10,WindowShadowPaint::Profile::Surface);}
            int maximum=0;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)maximum=qMax(maximum,image.pixelColor(x,y).alpha());
            QVERIFY(maximum>0);QVERIFY(maximum<=qCeil(255*opacity));
            if(night)QVERIFY(maximum>dayMaximum);else dayMaximum=maximum;
        }
    }
    void captureMenuShadowOnContrastingBands(){
        const QString directory=qEnvironmentVariable("WIDGETS_SHADOW_CAPTURE");if(directory.isEmpty())return;
        QVERIFY(QDir().mkpath(directory));const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true}){
            Theme::setDark(night);AppMenu menu;
            for(const char *text:{"Share","Copy link","Rename","Duplicate","Delete"})menu.addAction(text);
            menu.popup(QPoint(240,180));QVERIFY(QTest::qWaitForWindowExposed(&menu));
            const auto pixels=menu.grab().toImage();const qreal dpr=pixels.devicePixelRatio();
            const QSize logical=menu.size()+QSize(80,80);
            QImage matte(qCeil(logical.width()*dpr),qCeil(logical.height()*dpr),QImage::Format_RGB32);
            matte.setDevicePixelRatio(dpr);matte.fill(Theme::background);
            {QPainter painter(&matte);painter.fillRect(QRect(0,25,logical.width(),75),Theme::selection);
                painter.fillRect(QRect(0,100,logical.width(),logical.height()-100),Theme::surface);
                painter.drawImage(QPoint(40,40),pixels);}
            QVERIFY(matte.save(directory+QString("/menu-shadow-%1-%2.png").arg(QGuiApplication::platformName(),night?"night":"day")));
            menu.close();
        }
    }
    void compactShadowDepthUsesPopupRole(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true}){
            Theme::setDark(night);
            QImage image(400,320,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            const int inset=Theme::dp(18);
            {QPainter painter(&image);WindowShadowPaint::paint(painter,QRectF(image.rect()),inset,Theme::menuRadius,WindowShadowPaint::Profile::Popup);}
            const int alpha=image.pixelColor(inset-1,160).alpha();
            QVERIFY(alpha>(night?40:25));QVERIFY(alpha<(night?95:65));
            QVERIFY(image.pixelColor(1,160).alpha()<image.pixelColor(inset/2,160).alpha());
            QVERIFY(image.pixelColor(inset/2,160).alpha()<alpha);
            QCOMPARE(image.pixelColor(0,0).alpha(),0);
        }
    }
    void compactShadowSlicesAreContinuous(){
        const int previous=Theme::scalePercent();
        const bool previousNight=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);Theme::setDark(previousNight);});
        for(bool night:{false,true})for(int scale:{85,100,150,200})for(qreal dpr:{1.,1.25,1.5,1.75,2.}){
            Theme::setDark(night);Theme::setScalePercent(scale);
            const int inset=Theme::dp(18),radius=Theme::menuRadius;
            const int corner=qMin(80,inset+radius+2);
            QImage image(qCeil(480*dpr),qCeil(400*dpr),QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
            {QPainter painter(&image);WindowShadowPaint::paint(painter,QRectF(0,0,480,400),inset,radius,WindowShadowPaint::Profile::Popup);}
            const auto alpha=[&](qreal x,qreal y){return image.pixelColor(qBound(0,qRound(x*dpr),image.width()-1),qBound(0,qRound(y*dpr),image.height()-1)).alpha();};
            for(int distance=2;distance<inset;++distance)for(int offset:{-2,-1,0,1}){
                const qreal a=corner+offset/dpr,b=a+1/dpr;
                for(int jump:{qAbs(alpha(a,distance)-alpha(b,distance)),
                              qAbs(alpha(480-a,distance)-alpha(480-b,distance)),
                              qAbs(alpha(a,400-distance)-alpha(b,400-distance)),
                              qAbs(alpha(480-a,400-distance)-alpha(480-b,400-distance)),
                              qAbs(alpha(distance,a)-alpha(distance,b)),
                              qAbs(alpha(distance,400-a)-alpha(distance,400-b)),
                              qAbs(alpha(480-distance,a)-alpha(480-distance,b)),
                              qAbs(alpha(480-distance,400-a)-alpha(480-distance,400-b))})
                    QVERIFY2(jump<=5,qPrintable(QString("slice jump=%1 scale=%2 dpr=%3 distance=%4").arg(jump).arg(scale).arg(dpr).arg(distance)));
            }
        }
    }
    void menuBodyAndShadowShareBackingStore_data(){
        QTest::addColumn<bool>("night");
        QTest::newRow("day")<<false;QTest::newRow("night")<<true;
    }
    void menuBodyAndShadowShareBackingStore(){
        QFETCH(bool,night);const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});Theme::setDark(night);
        AppMenu menu;menu.addAction("Atomic surface");menu.popup(QPoint(240,180));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        const auto image=menu.grab().toImage();
        int translucent=0;
        for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
            const int alpha=image.pixelColor(x,y).alpha();translucent+=alpha>0&&alpha<255;
        }
        QVERIFY(translucent>100);
        // The actual menu must use the shared Soft role, not a separate layer
        // or the main-window depth. Role-specific bounds are checked separately.
        const qreal ratio=image.devicePixelRatio();
        const QPoint edge(qRound((menu.bodyRect().left()-2)*ratio),qRound(menu.bodyRect().center().y()*ratio));
        QImage expected(image.size(),QImage::Format_ARGB32_Premultiplied);
        expected.setDevicePixelRatio(ratio);expected.fill(Qt::transparent);
        {QPainter painter(&expected);WindowShadowPaint::paint(painter,QRectF(menu.rect()),
            AppMenu::shadowInset(),Theme::dp(Theme::menuRadius),WindowShadowPaint::Profile::Soft,(night?.4:.5)/.72);}
        QVERIFY(expected.pixelColor(edge).alpha()>0);
        QCOMPARE(image.pixelColor(edge).alpha(),expected.pixelColor(edge).alpha());
        QVERIFY(!WindowServices::instance()->shadows.m_nativeShadowByTarget.contains(menu.winId()));
        menu.close();
    }
    void popupShadowHasNoOpeningFadeAndIsGoneAtHideNotification(){
        if(QGuiApplication::platformName()=="offscreen")QSKIP("Native popup lifecycle");
        AppMenu menu;menu.addAction("Immediate lifecycle");menu.popup(QPoint(240,180));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto &controller=WindowServices::instance()->shadows;
        const auto id=menu.winId();
        QVERIFY(!controller.m_nativeShadowByTarget.contains(id));
        QCOMPARE(menu.windowOpacity(),1.0);
        bool notified=false;
        connect(&menu,&QMenu::aboutToHide,&menu,[&]{
            notified=true;QVERIFY(!controller.m_nativeShadowByTarget.contains(id));
        });
        menu.close();QVERIFY(notified);
    }
    void linuxShadowWaitsForVisibleExposedMenu(){
#ifndef FRAMELESS_NATIVE_HAS_X11_SHAPE
        QSKIP("Native X11 exposure contract");
#else
        if(QGuiApplication::platformName()!="xcb")QSKIP("Requires native X11");
        QMenu menu;menu.addAction("First-frame contract");menu.setAttribute(Qt::WA_TranslucentBackground);
        const auto id=menu.winId();
        auto &controller=WindowServices::instance()->shadows;
        controller.setNativeShadow(menu.windowHandle(),true,
            QUrl("qrc:/ui_runtime/resources/window_shadow.png"),Theme::dp(18),
            Theme::windowShadowOpacity(),Theme::menuRadius,Theme::surface);
        QVERIFY(controller.m_nativeShadowByTarget.contains(id));
        QVERIFY(!menu.windowHandle()->isVisible());
        QVERIFY(!controller.m_nativeShadowByTarget[id].shown);
        menu.popup(QPoint(240,180));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QTRY_VERIFY(controller.m_nativeShadowByTarget[id].shown);
        menu.hide();controller.destroyNativeShadow(menu.windowHandle());QVERIFY(!controller.m_nativeShadowByTarget.contains(id));
#endif
    }
    void linuxMenuShadowHasPixelsAndDoesNotInterceptInput_data(){
        QTest::addColumn<bool>("dark");
        QTest::newRow("light")<<false;QTest::newRow("dark")<<true;
    }
    void linuxMenuShadowHasPixelsAndDoesNotInterceptInput(){
#ifndef FRAMELESS_NATIVE_HAS_X11_SHAPE
        QSKIP("Native X11 menu shadow");
#else
        if(QGuiApplication::platformName()!="xcb")QSKIP("Requires native X11");
        QFETCH(bool,dark);const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});Theme::setDark(dark);
        QMenu menu;menu.setAttribute(Qt::WA_TranslucentBackground);menu.addAction("Shadow diagnosis");menu.popup(QPoint(240,180));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto &controller=WindowServices::instance()->shadows;
        controller.setNativeShadow(menu.windowHandle(),true,QUrl("qrc:/ui_runtime/resources/window_shadow.png"),
            Theme::dp(18),Theme::windowShadowOpacity(),Theme::menuRadius,Theme::surface);
        const auto id=menu.winId();QTRY_VERIFY(controller.m_nativeShadowByTarget.contains(id));
        QTRY_VERIFY(controller.m_nativeShadowByTarget[id].shown);
        const auto &state=controller.m_nativeShadowByTarget[id];
        QCOMPARE(state.lastTargetRect.size(),menu.size());
        QVERIFY(!state.source.isNull());QVERIFY(state.shadowHwnd);
        auto *display=sharedXDisplay();QVERIFY(display);
        QTRY_VERIFY(x11WindowSizePx(display,state.shadowHwnd).width()>menu.width());
        XWindowAttributes attributes={};QVERIFY(XGetWindowAttributes(display,state.shadowHwnd,&attributes));
        QCOMPARE(attributes.map_state,IsViewable);
        XWindowAttributes targetAttributes={};
        QVERIFY(XGetWindowAttributes(display,id,&targetAttributes));
        QCOMPARE(attributes.override_redirect,targetAttributes.override_redirect);
        const auto rootBounds=[&]{
            int x=0,y=0;Window child=0;
            XTranslateCoordinates(display,state.shadowHwnd,DefaultRootWindow(display),0,0,&x,&y,&child);
            XWindowAttributes current={};XGetWindowAttributes(display,state.shadowHwnd,&current);
            return QRect(x,y,current.width,current.height);
        };
        QTRY_COMPARE(rootBounds(),state.lastShadowRect);
        // Let the WM process mapping/reparenting before checking again.
        QTest::qWait(300);
        QCOMPARE(rootBounds(),state.lastShadowRect);
        int count=0,order=0;auto *rectangles=XShapeGetRectangles(display,state.shadowHwnd,ShapeInput,&count,&order);
        if(rectangles)XFree(rectangles);QCOMPARE(count,0);
        XClearWindow(display,state.shadowHwnd);XSync(display,False);
        auto *image=XGetImage(display,state.shadowHwnd,0,0,attributes.width,attributes.height,AllPlanes,ZPixmap);QVERIFY(image);
        int translucent=0;
        for(int y=0;y<attributes.height;++y)for(int x=0;x<attributes.width;++x){
            const auto alpha=(XGetPixel(image,x,y)>>24)&255;translucent+=alpha>0&&alpha<255;
        }
        XDestroyImage(image);QVERIFY(translucent>20);
        menu.hide();controller.destroyNativeShadow(menu.windowHandle());QVERIFY(!controller.m_nativeShadowByTarget.contains(id));
#endif
    }
    void menuShadowIsTransparentAndReleasedOnHide() {
#ifndef Q_OS_WIN
        QSKIP("Native Windows menu shadow acceptance");
#else
        QMenu menu;menu.setAttribute(Qt::WA_TranslucentBackground);menu.addAction("Menu lifetime");menu.popup(QPoint(200,200));
        QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto &controller=WindowServices::instance()->shadows;
        controller.setNativeShadow(menu.windowHandle(),true,QUrl("qrc:/ui_runtime/resources/window_shadow.png"),
            Theme::dp(18),Theme::windowShadowOpacity(),Theme::menuRadius,Theme::surface);
        const WId id=menu.winId();
        QTRY_VERIFY(controller.m_nativeShadowByTarget.contains(id));
        const auto &state=controller.m_nativeShadowByTarget[id];
        QCOMPARE(state.margin,Theme::dp(18));
        const auto shadow=reinterpret_cast<HWND>(state.shadowHwnd);QVERIFY(shadow);
        const auto flags=GetWindowLongPtrW(shadow,GWL_EXSTYLE);
        QVERIFY(flags&WS_EX_TRANSPARENT);QVERIFY(flags&WS_EX_NOACTIVATE);
        RECT bounds={};GetWindowRect(reinterpret_cast<HWND>(id),&bounds);
        POINT point={bounds.left-3,(bounds.top+bounds.bottom)/2};
        QVERIFY(WindowFromPoint(point)!=shadow);
        menu.hide();controller.destroyNativeShadow(menu.windowHandle());QVERIFY(!controller.m_nativeShadowByTarget.contains(id));
        QVERIFY(!IsWindow(shadow));
#endif
    }
    void normalTallWindowNearWorkAreaEdgesKeepsItsShadow(){
#ifndef Q_OS_WIN
        QSKIP("Windows native arranged-state admission");
#else
        FramelessWindow window;window.setContent(new QLabel("Normal tall window"));
        window.resize(500,340);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        const auto hwnd=reinterpret_cast<HWND>(window.winId());
        MONITORINFO monitor={};monitor.cbSize=sizeof(monitor);
        QVERIFY(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor));
        const auto work=monitor.rcWork;
        using Arranged=BOOL(WINAPI *)(HWND);
        const auto arranged=reinterpret_cast<Arranged>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"IsWindowArranged"));
        QVERIFY(arranged);
        auto &controller=WindowServices::instance()->shadows;
        for(int offset:{0,7,10}){
            QVERIFY(SetWindowPos(hwnd,nullptr,work.left+offset,work.top+offset,
                (work.right-work.left)/2-12,work.bottom-work.top-offset-9,SWP_NOZORDER|SWP_NOACTIVATE));
            QCoreApplication::processEvents();
            SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
            QVERIFY(!arranged(hwnd));
            QVERIFY(!controller.isSnapped(window.windowHandle()));
            QTRY_VERIFY(controller.m_nativeShadowByTarget[window.winId()].shown);
            QVERIFY(IsWindowVisible(reinterpret_cast<HWND>(controller.m_nativeShadowByTarget[window.winId()].shadowHwnd)));
        }
#endif
    }
    void sameSizeNativePlacementDoesNotContractTheCommittedShadow(){
#ifndef Q_OS_WIN
        QSKIP("Windows native placement flag semantics");
#else
        FramelessWindow window;window.setContent(new QLabel("Same-size native placement"));
        window.resize(400,300);window.move(50,80);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;const auto id=window.winId();
        const auto hwnd=reinterpret_cast<HWND>(id);
        QTRY_VERIFY(controller.m_nativeShadowByTarget.contains(id)&&controller.m_nativeShadowByTarget[id].shown);
        RECT before={};QVERIFY(GetWindowRect(hwnd,&before));
        const QSize dimensions(before.right-before.left,before.bottom-before.top);
        window.setUpdatesEnabled(false);
        const auto resume=qScopeGuard([&]{window.setUpdatesEnabled(true);});
        SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
        QVERIFY(SetWindowPos(hwnd,nullptr,before.left+dimensions.width()+30,before.top,
            dimensions.width(),dimensions.height(),SWP_NOZORDER|SWP_NOACTIVATE));
        const auto &state=controller.m_nativeShadowByTarget[id];
        QVERIFY(state.shown);
        QVERIFY(IsWindowVisible(reinterpret_cast<HWND>(state.shadowHwnd)));
        QCOMPARE(state.lastTargetRect.topLeft(),QPoint(before.left+dimensions.width()+30,before.top));
        QCOMPARE(state.lastTargetRect.size(),dimensions);
        SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
        QVERIFY(state.shown);
#endif
    }
    void nativeMoveSettlementPreservesSnapMaximizedAndFullscreenExclusions(){
#ifndef Q_OS_WIN
        QSKIP("Windows native window-state shadow exclusions");
#else
        FramelessWindow window;window.resize(500,340);window.setContent(new QLabel("Shadow state matrix"));
        window.move(90,90);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto &controller=WindowServices::instance()->shadows;const WId id=window.winId();
        const HWND hwnd=reinterpret_cast<HWND>(id);
        const auto shown=[&]{return controller.m_nativeShadowByTarget.contains(id)&&controller.m_nativeShadowByTarget[id].shown;};
        QTRY_VERIFY(shown());
        RECT normal={};QVERIFY(GetWindowRect(hwnd,&normal));
        MONITORINFO monitor={};monitor.cbSize=sizeof(monitor);
        QVERIFY(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor));
        const auto work=monitor.rcWork;
        // Matching work-area dimensions alone do not establish native arrangement.
        // This ordinary SetWindowPos must retain its normal-window shadow.
        QVERIFY(SetWindowPos(hwnd,nullptr,work.left,work.top,(work.right-work.left)/2,work.bottom-work.top,
            SWP_NOZORDER|SWP_NOACTIVATE));
        QCoreApplication::processEvents();SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
        QVERIFY(!controller.isSnapped(window.windowHandle()));QTRY_VERIFY(shown());
        QVERIFY(SetWindowPos(hwnd,nullptr,normal.left,normal.top,normal.right-normal.left,normal.bottom-normal.top,
            SWP_NOZORDER|SWP_NOACTIVATE));
        QCoreApplication::processEvents();SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
        QVERIFY(!controller.isSnapped(window.windowHandle()));QTRY_VERIFY(shown());
        window.toggleMaximized();QTRY_VERIFY(window.isMaximized());
        SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);QVERIFY(!shown());
        window.toggleMaximized();QTRY_VERIFY(!window.isMaximized());QTRY_VERIFY(shown());
        window.toggleFullScreen();QTRY_VERIFY(window.isFullScreen());
        SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);QVERIFY(!shown());
        window.toggleFullScreen();QTRY_VERIFY(!window.isFullScreen());QTRY_VERIFY(shown());
#endif
    }
    void normalShadowCannotPrecedeItsFirstContentCommit(){
#ifndef Q_OS_WIN
        QSKIP("Windows independent shadow presentation");
#else
        FramelessWindow window;window.resize(500,340);window.setContent(new QLabel("First content"));
        window.setUpdatesEnabled(false);window.showSavedState();
        QCoreApplication::processEvents();
        auto &controller=WindowServices::instance()->shadows;const WId id=window.winId();
        QVERIFY(!controller.m_nativeShadowByTarget.contains(id)||!controller.m_nativeShadowByTarget[id].shown);
        window.setUpdatesEnabled(true);window.requestPresentationFrame();
        QTRY_VERIFY(controller.m_nativeShadowByTarget.contains(id)&&controller.m_nativeShadowByTarget[id].shown);
#endif
    }
    void nativeMoveSettlementReconcilesNormalShadowWithoutAnotherMove() {
#ifndef Q_OS_WIN
        QSKIP("Windows native move settlement");
#else
        FramelessWindow window;window.setContent(new QLabel("Move settlement"));
        window.resize(500,340);window.move(90,90);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;
        const WId id=window.winId();
        QVERIFY(controller.m_nativeShadowByTarget.contains(id));
        const HWND hwnd=reinterpret_cast<HWND>(id);
        MONITORINFO monitor={};monitor.cbSize=sizeof(monitor);
        QVERIFY(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor));
        for(int topOffset:{0,7,32}){
            SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
            QVERIFY(SetWindowPos(hwnd,nullptr,monitor.rcWork.left+90,monitor.rcWork.top+topOffset,
                0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE));
            QCoreApplication::processEvents();
            QVERIFY(!controller.isSnapped(window.windowHandle()));
            SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
            QVERIFY(controller.m_nativeShadowByTarget[id].shown);
            QVERIFY(IsWindowVisible(reinterpret_cast<HWND>(controller.m_nativeShadowByTarget[id].shadowHwnd)));
            const HWND shadow=reinterpret_cast<HWND>(controller.m_nativeShadowByTarget[id].shadowHwnd);
            ShowWindow(shadow,SW_HIDE);
            QVERIFY(controller.m_nativeShadowByTarget[id].shown);
            QVERIFY(!IsWindowVisible(shadow));
            QVERIFY(SetWindowPos(hwnd,nullptr,monitor.rcWork.left+100,monitor.rcWork.top+topOffset,
                0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE));
            QTRY_VERIFY(IsWindowVisible(shadow));
            SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
            // A transient eligibility loss must be reconciled at settlement,
            // even if no subsequent move, expose or content update is delivered.
            controller.setNativeShadow(window.windowHandle(),false,
                QUrl("qrc:/ui_runtime/resources/window_shadow.png"),38,
                Theme::windowShadowOpacity(),Theme::windowCornerRadius,Theme::background);
            QVERIFY(!controller.m_nativeShadowByTarget[id].shown);
            SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
            const auto &settled=controller.m_nativeShadowByTarget[id];
            QVERIFY(settled.enabled);QVERIFY(settled.shown);
            QVERIFY(IsWindowVisible(reinterpret_cast<HWND>(settled.shadowHwnd)));
            QVERIFY(settled.syncSuspended);
        }
#endif
    }
    void widgetShadowFollowsPaintedSizeNotSizingProposal() {
#ifndef Q_OS_WIN
        QSKIP("Windows native modal resize presentation");
#else
        FramelessWindow window;window.setContent(new QLabel("Resize presentation"));
        window.resize(500,340);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;
        const WId id=window.winId();
        QVERIFY(controller.m_nativeShadowByTarget.contains(id));
        auto &state=controller.m_nativeShadowByTarget[id];
        HWND hwnd=reinterpret_cast<HWND>(id);RECT actual={};GetWindowRect(hwnd,&actual);
        const QRect before=state.lastTargetRect;
        QVERIFY(before.isValid());
        SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
        RECT proposed=actual;proposed.right+=57;proposed.bottom+=39;
        SendMessageW(hwnd,WM_SIZING,WMSZ_BOTTOMRIGHT,reinterpret_cast<LPARAM>(&proposed));
        MSG proposal={};proposal.hwnd=hwnd;proposal.message=WM_SIZING;
        proposal.wParam=WMSZ_BOTTOMRIGHT;proposal.lParam=reinterpret_cast<LPARAM>(&proposed);
        qintptr result=0;controller.nativeEventFilter(QByteArrayLiteral("windows_generic_MSG"),&proposal,&result);
        QCOMPARE(state.lastTargetRect,before);
        window.resize(620,420);
        QCOMPARE(state.lastTargetRect,before);
        QCoreApplication::processEvents();
        GetWindowRect(hwnd,&actual);
        QCOMPARE(state.lastTargetRect,QRect(actual.left,actual.top,actual.right-actual.left,actual.bottom-actual.top));
        SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
        QVERIFY(state.syncSuspended);
#endif
    }
    void activationRestacksSuspendedWidgetShadowWithoutRasterChanges() {
#ifndef Q_OS_WIN
        QSKIP("Windows independent layered shadow stacking");
#else
        FramelessWindow parent;parent.setContent(new QLabel("Parent"));parent.resize(600,440);parent.move(80,80);parent.show();
        FramelessWindow child(&parent);child.setContent(new QLabel("Child"));child.resize(400,300);child.move(900,600);child.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));QVERIFY(QTest::qWaitForWindowExposed(&child));
        QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;
        for(auto *window:{&child,&parent}){
            const WId id=window->winId();QVERIFY(controller.m_nativeShadowByTarget.contains(id));
            auto &state=controller.m_nativeShadowByTarget[id];QVERIFY(state.syncSuspended);QVERIFY(state.shown);
            const auto shadow=reinterpret_cast<HWND>(state.shadowHwnd),target=reinterpret_cast<HWND>(id);
            const auto bitmap=state.cachedBitmap;const auto size=state.cachedBitmapSize;
            const auto targetRect=state.lastTargetRect,shadowRect=state.lastShadowRect;
            for(UINT activation:{UINT(SWP_NOACTIVATE),UINT(0)}){
                QVERIFY(SetWindowPos(target,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER));
                QVERIFY(SetWindowPos(shadow,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER));
                QVERIFY(SetWindowPos(target,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|activation));
                QCOMPARE(GetWindow(target,GW_HWNDNEXT),shadow);
                QVERIFY(IsWindowVisible(shadow));QCOMPARE(state.cachedBitmap,bitmap);QCOMPARE(state.cachedBitmapSize,size);
                QCOMPARE(state.lastTargetRect,targetRect);QCOMPARE(state.lastShadowRect,shadowRect);QVERIFY(state.syncSuspended);
            }
        }
        child.move(120,120);QCoreApplication::processEvents();
        QVERIFY(WindowHierarchy::childIsMostlyInsideParent(child.windowHandle(),parent.windowHandle()));
        for(auto *window:{&child,&parent}){
            auto &state=controller.m_nativeShadowByTarget[window->winId()];
            const auto target=reinterpret_cast<HWND>(window->winId()),shadow=reinterpret_cast<HWND>(state.shadowHwnd);
            const auto bitmap=state.cachedBitmap;const auto bounds=state.lastShadowRect;
            SetActiveWindow(reinterpret_cast<HWND>((window==&child?parent:child).winId()));
            QVERIFY(SetWindowPos(shadow,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER));
            SetActiveWindow(target);
            QTRY_COMPARE(GetWindow(target,GW_HWNDNEXT),shadow);
            QCOMPARE(state.cachedBitmap,bitmap);QCOMPARE(state.lastShadowRect,bounds);
        }
#endif
    }
    void independentForegroundActivationCannotSplitTargetAndSuspendedShadow() {
#ifndef Q_OS_WIN
        QSKIP("Windows independent layered shadow stacking");
#else
        FramelessWindow target;target.setContent(new QLabel("Committed foreground"));target.resize(520,360);target.move(160,140);target.showSavedState();
        QWindow other;other.resize(480,320);other.setPosition(220,190);other.show();
        QVERIFY(QTest::qWaitForWindowExposed(&target));QVERIFY(QTest::qWaitForWindowExposed(&other));QTest::qWait(350);
        auto &controller=WindowServices::instance()->shadows;auto &state=controller.m_nativeShadowByTarget[target.winId()];QVERIFY(state.shown);QVERIFY(state.syncSuspended);
        const auto shadow=reinterpret_cast<HWND>(state.shadowHwnd),frame=reinterpret_cast<HWND>(target.winId()),peer=reinterpret_cast<HWND>(other.winId());
        const auto bitmap=state.cachedBitmap;const auto bitmapSize=state.cachedBitmapSize;const auto bounds=state.lastShadowRect,targetBounds=state.lastTargetRect;
        QVERIFY(SetWindowPos(shadow,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER));
        QVERIFY(SetWindowPos(peer,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER));
        QVERIFY(SetWindowPos(frame,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER));
        QTRY_COMPARE(GetWindow(frame,GW_HWNDNEXT),shadow);
        QCOMPARE(state.cachedBitmap,bitmap);QCOMPARE(state.cachedBitmapSize,bitmapSize);
        QCOMPARE(state.lastShadowRect,bounds);QCOMPARE(state.lastTargetRect,targetBounds);QVERIFY(state.syncSuspended);
#endif
    }
    void immutableShadowAssetSharesDecodedPixels() {
        extern void initializeAssets();
        initializeAssets();
        ExternalShadowController controller;
        controller.m_nativeShadowByTarget[1];controller.m_nativeShadowByTarget[2];
        auto &first=controller.m_nativeShadowByTarget[1];
        auto &second=controller.m_nativeShadowByTarget[2];
        const QUrl asset("qrc:/ui_runtime/resources/window_shadow.png");
        QVERIFY(controller.loadNativeShadowAsset(first,asset));
        QVERIFY(controller.loadNativeShadowAsset(second,asset));
        QCOMPARE(first.source.constBits(),second.source.constBits());
    }
    void oversizedBitmapShrinksOutsideLiveResize() {
#ifndef Q_OS_WIN
        QSKIP("Windows DIB cache contract");
#else
        ExternalShadowController controller;
        auto &state=controller.m_nativeShadowByTarget[1];
        QVERIFY(controller.ensureNativeShadowBitmap(state,QSize(1600,1200)));
        state.inSizeMove=true;
        QVERIFY(controller.ensureNativeShadowBitmap(state,QSize(500,400)));
        QCOMPARE(state.cachedBitmapSize,QSize(1600,1200));
        state.inSizeMove=false;
        QVERIFY(controller.ensureNativeShadowBitmap(state,QSize(500,400)));
        QCOMPARE(state.cachedBitmapSize,QSize(500,400));
#endif
    }
    void smallResizeReusesBitmap() {
#ifndef Q_OS_WIN
        QSKIP("Windows DIB cache contract");
#else
        ExternalShadowController controller;
        auto &state=controller.m_nativeShadowByTarget[1];
        QVERIFY(controller.ensureNativeShadowBitmap(state,QSize(800,600)));
        const auto bitmap=state.cachedBitmap;
        for(int i=0;i<10;++i){
            QVERIFY(controller.ensureNativeShadowBitmap(state,QSize(750,550)));
            QCOMPARE(state.cachedBitmap,bitmap);
        }
#endif
    }
    void growingResizeUsesReservedCapacityBeforeReplacingBitmap() {
#ifndef Q_OS_WIN
        QSKIP("Windows DIB cache contract");
#else
        ExternalShadowController controller;
        auto &state=controller.m_nativeShadowByTarget[1];state.inSizeMove=true;
        QVERIFY(controller.ensureNativeShadowBitmap(state,QSize(800,600),QSize(920,720)));
        const auto initial=state.cachedBitmap;QCOMPARE(state.cachedBitmapSize,QSize(920,720));
        for(int growth=5;growth<=120;growth+=5){
            QVERIFY(controller.ensureNativeShadowBitmap(state,QSize(800+growth,600+growth),QSize(920+growth,720+growth)));
            QCOMPARE(state.cachedBitmap,initial);QCOMPARE(state.cachedBitmapSize,QSize(920,720));
        }
        QVERIFY(controller.ensureNativeShadowBitmap(state,QSize(925,725),QSize(1045,845)));
        QCOMPARE(state.cachedBitmapSize,QSize(1045,845));
        const auto grown=state.cachedBitmap;
        QVERIFY(controller.ensureNativeShadowBitmap(state,QSize(800,600),QSize(920,720)));
        QCOMPARE(state.cachedBitmap,grown);QCOMPARE(state.cachedBitmapSize,QSize(1045,845));
#endif
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(ExternalShadowFadeTest)
#include "shadow_cache_test.moc"
