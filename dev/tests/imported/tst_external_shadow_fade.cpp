#include <QtTest/QTest>
#include "external_shadow_controller.h"
#include "windowing/native_shadow_bitmap.h"
#ifdef Q_OS_WIN
#include <windows.h>
#endif

class ExternalShadowFadeTest : public QObject {
    Q_OBJECT
private slots:
    void minimizeFadeUsesTheWindowTransitionDuration() {
#ifndef Q_OS_WIN
        QSKIP("Windows native minimize transition; Linux policy is unchanged");
#else
        ExternalShadowController controller;
        QWindow target;
        target.resize(240,180);
        target.show();
        ShowWindow(reinterpret_cast<HWND>(target.winId()),SW_SHOWNOACTIVATE);
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        const auto asset=QUrl::fromLocalFile(QStringLiteral(SP_TEST_ROOT)
            + "/ui_runtime/resources/window_shadow.png");
        controller.setNativeShadow(&target,true,asset,38,0.5,8);
        auto &state=controller.m_nativeShadowByTarget[target.winId()];
        state.fadeAnimation->setCurrentTime(192);
        state.hiddenForMinimize=true;
        controller.startNativeShadowFade(target.winId(),false);
        QCOMPARE(state.fadeAnimation->duration(),192);
        state.fadeAnimation->setCurrentTime(192);
        QVERIFY(!IsWindowVisible(reinterpret_cast<HWND>(state.shadowHwnd)));
        controller.destroyNativeShadow(&target);
#endif
    }

    void restoredNativeVisibilityCancelsObsoleteHidingFade_data() {
        QTest::addColumn<int>("openingTime");
        QTest::addColumn<int>("hidingTime");
        for (int opening : {64, 192})
            for (int hiding : {0, 30, 89})
                QTest::newRow(qPrintable(QStringLiteral("open-%1-hide-%2").arg(opening).arg(hiding)))
                    << opening << hiding;
    }

    void restoredNativeVisibilityCancelsObsoleteHidingFade() {
#ifndef Q_OS_WIN
        QSKIP("Windows native visibility transition; Linux policy is unchanged");
#else
        QFETCH(int, openingTime);
        QFETCH(int, hidingTime);
        ExternalShadowController controller;
        QWindow target;
        target.resize(240, 180);
        target.setPosition(180, 180);
        target.show();
        const HWND hwnd = reinterpret_cast<HWND>(target.winId());
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        const auto asset = QUrl::fromLocalFile(QStringLiteral(SP_TEST_ROOT)
            + "/ui_runtime/resources/window_shadow.png");
        controller.setNativeShadow(&target, true, asset, 38, 0.5, 8);
        auto &state = controller.m_nativeShadowByTarget[target.winId()];
        state.fadeAnimation->setCurrentTime(openingTime);
        const auto helper = state.shadowHwnd;
        // Native style/title changes can hide the HWND while Qt's visible
        // property stays true. Restore it before the automatic fade completes.
        ShowWindow(hwnd, SW_HIDE);
        controller.syncNativeShadow(&target);
        QVERIFY(state.hidingFadeScheduled);
        state.fadeAnimation->setCurrentTime(hidingTime);
        const qreal restoreOpacity = state.hidingOpacityScale;
        QPointer<QVariantAnimation> obsolete(state.fadeAnimation);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        controller.syncNativeShadow(&target);
        QVERIFY(!state.hidingFadeScheduled);
        QCOMPARE(state.openingOpacityScale, restoreOpacity);
        if (obsolete)
            obsolete->setCurrentTime(90);
        if (state.fadeAnimation)
            state.fadeAnimation->setCurrentTime(192);
        QCOMPARE(state.shadowHwnd, helper);
        QCOMPARE(state.opacity, 0.5);
        QVERIFY(IsWindowVisible(reinterpret_cast<HWND>(helper)));
        controller.destroyNativeShadow(&target);
#endif
    }

    void explicitHidingFadeIsNotCanceledByVisibilitySync_data() {
        QTest::addColumn<bool>("automaticFirst");
        QTest::newRow("explicit-close") << false;
        QTest::newRow("automatic-promoted-to-close") << true;
    }

    void explicitHidingFadeIsNotCanceledByVisibilitySync() {
#ifndef Q_OS_WIN
        QSKIP("Windows explicit closing fade; Linux policy is unchanged");
#else
        QFETCH(bool, automaticFirst);
        ExternalShadowController controller;
        QWindow target;
        target.resize(240, 180);
        target.show();
        const HWND hwnd = reinterpret_cast<HWND>(target.winId());
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        const auto asset = QUrl::fromLocalFile(QStringLiteral(SP_TEST_ROOT)
            + "/ui_runtime/resources/window_shadow.png");
        controller.setNativeShadow(&target, true, asset, 38, 0.5, 8);
        auto &state = controller.m_nativeShadowByTarget[target.winId()];
        state.fadeAnimation->setCurrentTime(192);
        if (automaticFirst) {
            ShowWindow(hwnd, SW_HIDE);
            controller.syncNativeShadow(&target);
            QVERIFY(state.hidingForTargetVisibility);
        }
        controller.fadeOutNativeShadow(&target);
        QVERIFY(!state.hidingForTargetVisibility);
        auto *closing = state.fadeAnimation.data();
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        controller.syncNativeShadow(&target);
        QCOMPARE(state.fadeAnimation.data(), closing);
        QVERIFY(state.hidingFadeScheduled);
        closing->setCurrentTime(90);
        QVERIFY(!state.shown);
        QVERIFY(!IsWindowVisible(reinterpret_cast<HWND>(state.shadowHwnd)));
        controller.destroyNativeShadow(&target);
#endif
    }

    void resizedBitmapMatchesReferencePixels() {
#ifndef Q_OS_WIN
        QSKIP("Windows DIB storage; Linux raster path remains shared");
#else
        ExternalShadowController controller;
        QWindow target;
        target.resize(240, 180);
        target.show();
        ShowWindow(reinterpret_cast<HWND>(target.winId()), SW_SHOWNOACTIVATE);
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        const auto asset = QUrl::fromLocalFile(QStringLiteral(SP_TEST_ROOT)
            + "/ui_runtime/resources/window_shadow.png");
        controller.setNativeShadow(&target, true, asset, 38, 1.0, 8);
        auto &state = controller.m_nativeShadowByTarget[target.winId()];
        QVERIFY(state.fadeAnimation);
        state.fadeAnimation->setCurrentTime(192);
        state.inSizeMove = true; // Exercise padded DIB stride and reuse.
        for (const QSize size : {QSize(301, 227), QSize(243, 183), QSize(327, 251)}) {
            target.resize(size);
            for (qreal opacity : {1.0, 0.45}) {
                controller.setNativeShadow(&target, true, asset, 38, opacity, 8);
                controller.syncNativeShadow(&target);
                const HWND shadow = reinterpret_cast<HWND>(state.shadowHwnd);
                RECT actualRect{};
                QVERIFY(GetWindowRect(shadow, &actualRect));
                QCOMPARE(QRect(actualRect.left, actualRect.top,
                               actualRect.right - actualRect.left, actualRect.bottom - actualRect.top),
                         state.lastShadowRect);
                QVERIFY(IsWindowVisible(shadow));
                QCOMPARE(GetWindow(shadow, GW_HWNDPREV), reinterpret_cast<HWND>(target.winId()));
                const auto scale = [&](int value) { return controller.dpiScaled(value, target.winId()); };
                const QImage reference = controller.renderNativeShadowBitmap(
                    state, state.lastBitmapSize, scale(38), scale(12), scale(19));
                QVERIFY(!reference.isNull());
                QVERIFY(controller.m_shadowWorkspace->capacity().width() > reference.width());
                QImage actual(static_cast<uchar *>(controller.m_shadowWorkspace->bits()),
                              reference.width(), reference.height(), controller.m_shadowWorkspace->capacity().width() * 4,
                              QImage::Format_ARGB32_Premultiplied);
                QCOMPARE(actual, reference);
            }
        }
        controller.destroyNativeShadow(&target);
#endif
    }

    void unchangedSizeNotificationDoesNotRepaintCachedBitmap() {
#ifndef Q_OS_WIN
        QSKIP("Windows native size-message contract; Linux policy is unchanged");
#else
        ExternalShadowController controller;
        QWindow target;
        target.resize(240, 180);
        target.setPosition(180, 180);
        target.show();
        ShowWindow(reinterpret_cast<HWND>(target.winId()), SW_SHOWNOACTIVATE);
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        const auto asset = QUrl::fromLocalFile(QStringLiteral(SP_TEST_ROOT)
            + "/ui_runtime/resources/window_shadow.png");
        controller.setNativeShadow(&target, true, asset, 38, 1.0, 8);
        auto &state = controller.m_nativeShadowByTarget[target.winId()];
        QVERIFY(state.fadeAnimation);
        state.fadeAnimation->setCurrentTime(192);
        state.inSizeMove = true;
        controller.updateNativeShadowBitmap(state, state.lastTargetRect, true, true);
        QVERIFY(controller.m_shadowWorkspace);
        QVERIFY(controller.m_shadowWorkspace->bits());
        // A canary in the backing cache detects a redundant raster/copy without
        // adding counters to production. Never upload the canary as a frame.
        auto *pixel = static_cast<QRgb *>(controller.m_shadowWorkspace->bits());
        const QRgb original = *pixel;
        const QRgb canary = original ^ 0x00010101;
        *pixel = canary;
        MSG message = {};
        message.hwnd = reinterpret_cast<HWND>(target.winId());
        message.message = WM_SIZE;
        message.wParam = SIZE_RESTORED;
        SpNativeEventResult result = 0;
        controller.nativeEventFilter("windows_generic_MSG", &message, &result);
        const bool cacheUntouched = *pixel == canary;
        *pixel = original;
        QVERIFY(cacheUntouched);
        const QSize oldSize = state.lastBitmapSize;
        target.resize(300, 220);
        controller.syncNativeShadow(&target);
        QVERIFY(state.lastBitmapSize.width() > oldSize.width());
        QVERIFY(state.lastBitmapSize.height() > oldSize.height());
        controller.setNativeShadow(&target, true, asset, 38, 0.5, 8);
        QCOMPARE(state.opacity, 0.5);
        QVERIFY(state.shown);
        controller.destroyNativeShadow(&target);
#endif
    }

    void cancellationReleasesAnimation() {
        ExternalShadowController controller;
        ExternalShadowController::NativeShadowState state;
        auto *animation = new QVariantAnimation(&controller);
        state.fadeAnimation = animation;
        animation->setStartValue(0.0);
        animation->setEndValue(1.0);
        animation->start();
        QPointer<QVariantAnimation> guard(animation);
        controller.stopNativeShadowFade(state);
        QVERIFY(state.fadeAnimation.isNull());
        QCOMPARE(animation->state(), QAbstractAnimation::Stopped);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(guard.isNull());
    }

    void openingIsMonotonicAndInterruptedFadesCannotReturn() {
#ifndef Q_OS_WIN
        QSKIP("Windows native layered-window fade; Linux policy is unchanged");
#else
        ExternalShadowController controller;
        QWindow target;
        target.resize(240, 180);
        target.setPosition(180, 180);
        target.show();
        // The test runner can have STARTF_USESHOWWINDOW/SW_HIDE. Explicitly
        // expose this test-owned HWND without activating the user's desktop.
        ShowWindow(reinterpret_cast<HWND>(target.winId()), SW_SHOWNOACTIVATE);
        QVERIFY(QTest::qWaitForWindowExposed(&target));
        const auto asset = QUrl::fromLocalFile(QStringLiteral(SP_TEST_ROOT)
            + "/ui_runtime/resources/window_shadow.png");
        const auto id = target.winId();
        for (int cycle = 0; cycle < 8; ++cycle) {
            controller.setNativeShadow(&target, true, asset, 38, 1.0, 8);
            auto &state = controller.m_nativeShadowByTarget[id];
            auto *animation = state.fadeAnimation.data();
            QVERIFY(animation);
            QCOMPARE(state.openingOpacityScale, 0.0);
            qreal previous = 0.0;
            int previousAlpha = 0;
            for (int elapsed : {1, 24, 48, 72, 96}) {
                animation->setCurrentTime(elapsed);
                QVERIFY(state.openingOpacityScale >= previous);
                previous = state.openingOpacityScale;
                QVERIFY(controller.m_shadowWorkspace->bits());
                const auto *pixels = static_cast<const QRgb *>(controller.m_shadowWorkspace->bits());
                int maximumAlpha = 0;
                for (int y = 0; y < state.lastBitmapSize.height(); ++y)
                    for (int x = 0; x < state.lastBitmapSize.width(); ++x)
                        maximumAlpha = qMax(maximumAlpha,
                            qAlpha(pixels[y * controller.m_shadowWorkspace->capacity().width() + x]));
                QVERIFY(maximumAlpha >= previousAlpha);
                previousAlpha = maximumAlpha;
            }
            QVERIFY(previousAlpha > 0);
            QPointer<QVariantAnimation> oldOpening(animation);
            controller.fadeOutNativeShadow(&target);
            QVERIFY(state.hidingFadeScheduled);
            QCOMPARE(state.hidingOpacityScale, previous);
            QCOMPARE(oldOpening->state(), QAbstractAnimation::Stopped);
            state.fadeAnimation->setCurrentTime(30);
            QVERIFY(state.hidingOpacityScale < previous);
            QPointer<QVariantAnimation> oldHiding(state.fadeAnimation);
            controller.setNativeShadow(&target, false, asset, 38, 1.0, 8);
            QVERIFY(!state.shown);
            QVERIFY(state.fadeAnimation.isNull());
            controller.setNativeShadow(&target, true, asset, 38, 1.0, 8);
            auto *replacement = state.fadeAnimation.data();
            QVERIFY(replacement);
            replacement->setCurrentTime(80);
            const qreal expected = state.openingOpacityScale;
            oldOpening->setCurrentTime(170);
            oldHiding->setCurrentTime(90);
            QCOMPARE(state.openingOpacityScale, expected);
            QVERIFY(state.shown);
            QPointer<QVariantAnimation> replacementGuard(replacement);
            controller.destroyNativeShadow(&target);
            QVERIFY(!controller.m_nativeShadowByTarget.contains(id));
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QVERIFY(oldOpening.isNull());
            QVERIFY(oldHiding.isNull());
            QVERIFY(replacementGuard.isNull());
        }
        QCOMPARE(controller.findChildren<QVariantAnimation *>().size(), 0);
        controller.setNativeShadow(&target, true, asset, 38, 1.0, 8);
        auto &state = controller.m_nativeShadowByTarget[id];
        state.fadeAnimation->setCurrentTime(192);
        QCOMPARE(state.openingOpacityScale, 1.0);
        QVERIFY(state.everShown);
        QVERIFY(state.fadeAnimation.isNull());
        controller.fadeOutNativeShadow(&target);
        state.fadeAnimation->setCurrentTime(90);
        QVERIFY(!state.shown);
        QVERIFY(state.fadeAnimation.isNull());
        controller.destroyNativeShadow(&target);
        target.hide();
#endif
    }
};

QTEST_MAIN(ExternalShadowFadeTest)
#include "tst_external_shadow_fade.moc"
