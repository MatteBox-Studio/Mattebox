"""Development-only, explicit import of audited upstream window sources.

Never executed by the application or implicitly during compilation. Source hashes
and narrowly defined adaptations are recorded so imports cannot silently drift.
"""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def digest(data):
    return hashlib.sha256(data).hexdigest()


def adapt_shadow_bitmaps(text, name):
    if name.endswith('.h'):
        text=text.replace('bool ensureNativeShadowBitmap(NativeShadowState &state, const QSize &minimumSize);',
            'bool ensureNativeShadowBitmap(NativeShadowState &state, const QSize &minimumSize, const QSize &allocationSize = {});')
        text=text.replace('    void presentCachedNativeShadow(NativeShadowState &state);',
            '    void presentCachedNativeShadow(NativeShadowState &state);\n    void retireIdleShadowWorkspace();')
        text=text.replace('#include <QtGui/QWindow>', '#include <QtGui/QWindow>\n#include <memory>\nclass NativeShadowBitmap;')
        text=text.replace('        quintptr cachedBitmap = 0;',
            '''        struct CommittedRaster {
            QImage source;
            QSize size;
            int margin = 0, padding = 0, overlap = 0;
            qreal opacity = 1.0;
        } committedRaster;
        std::shared_ptr<NativeShadowBitmap> bitmapOwner;
        // Non-owning aliases exist only during an active submission lease.
        quintptr cachedBitmap = 0;''')
        return text.replace('    bool m_nativeEventFilterInstalled = false;',
            '    std::shared_ptr<NativeShadowBitmap> m_shadowWorkspace;\n    bool m_nativeEventFilterInstalled = false;')
    marker='const QRect rect = opening ? nativeTargetRect(targetId) : live.lastTargetRect;'
    assert text.count(marker)==1
    text=text.replace(marker,'const QRect rect = opening && !live.syncSuspended ? nativeTargetRect(targetId) : live.lastTargetRect;')
    text=text.replace('#include "external_shadow_controller.h"', '#include "external_shadow_controller.h"\n#include "../native_shadow_bitmap.h"\n#include <QScopeGuard>')
    a=text.index('HBITMAP createDibForSize(');b=text.index('bool sizingEdgeTouchesLeft(',a)
    text=text[:a]+text[b:]
    a=text.index('bool ExternalShadowController::ensureNativeShadowBitmap(')
    b=text.index('bool ExternalShadowController::loadNativeShadowAsset(',a)
    text=text[:a]+'''bool ExternalShadowController::ensureNativeShadowBitmap(NativeShadowState &state, const QSize &minimumSize, const QSize &allocationSize) {
#ifdef Q_OS_WIN
    if (!state.bitmapOwner) state.bitmapOwner = std::move(m_shadowWorkspace);
    auto bitmap = NativeShadowBitmap::writable(std::move(state.bitmapOwner), minimumSize, state.inSizeMove || state.sizing, allocationSize);
    if (!bitmap) {
        state.cachedBitmap = 0; state.cachedBitmapBits = nullptr; state.cachedBitmapSize = QSize();
        return false;
    }
    state.bitmapOwner = std::move(bitmap);
    state.cachedBitmap = state.bitmapOwner->handle();
    state.cachedBitmapBits = state.bitmapOwner->bits();
    state.cachedBitmapSize = state.bitmapOwner->capacity();
    return true;
#else
    Q_UNUSED(state) Q_UNUSED(minimumSize) Q_UNUSED(allocationSize) return false;
#endif
}

'''+text[b:]
    text=text.replace('DeleteObject(reinterpret_cast<HBITMAP>(state.cachedBitmap));', 'state.bitmapOwner.reset();')
    marker='''        if (!ensureNativeShadowBitmap(state, cacheSize)) {'''
    replacement='''        const NativeShadowState::CommittedRaster recipe{state.source, shadowRect.size(),
            marginPx, guardPx, innerOverlapPx, state.opacity * opacityScale};
        if (!ensureNativeShadowBitmap(state, shadowRect.size(), cacheSize)) {'''
    assert text.count(marker)==1;text=text.replace(marker,replacement)
    marker='''        if (measureSizing)
            rasterNs = sizingClock.nsecsElapsed();'''
    assert text.count(marker)==1
    lease='''        const auto leased = state.bitmapOwner;
        const auto releaseLease = qScopeGuard([&] {
            if (state.bitmapOwner != leased) return;
            m_shadowWorkspace = std::move(state.bitmapOwner);
            state.cachedBitmap = 0;
            state.cachedBitmapBits = nullptr;
            state.cachedBitmapSize = QSize();
        });
'''
    render_marker='''        const QImage bitmap = renderNativeShadowBitmap('''
    assert text.count(render_marker)==1
    text=text.replace(render_marker,lease+'\n'+render_marker)
    a=text.index('        HDC screenDc = GetDC(nullptr);',text.index('const NativeShadowState::CommittedRaster recipe'))
    b=text.index('        if (measureSizing)\n            uploadNs',a)
    text=text[:a]+'''        const auto submitted = state.bitmapOwner;
        if (!NativeShadowBitmap::present(submitted, quintptr(shadow), shadowRect, shadowRect.size(), state.presentationOpacity)) return;
        if (!IsWindow(target) || !IsWindow(shadow) || state.bitmapOwner != submitted) return;
        state.committedRaster = recipe;
'''+text[b:]
    text=text.replace('!state.shown || !shadow || !IsWindow(shadow) || !state.cachedBitmap',
        '!state.shown || !shadow || !IsWindow(shadow) || state.committedRaster.source.isNull()')
    marker='''    SetWindowPos(shadow, stackBehind ? target : nullptr,
                 shadowRect.x(), shadowRect.y(), shadowRect.width(), shadowRect.height(),
                 baseFlags | (stackBehind ? 0 : SWP_NOZORDER) | showFlag);
    state.lastTargetRect = targetRect;'''
    assert text.count(marker)==1
    text=text.replace(marker,'''    // The layered pixel submission owns size. Restacking or moving the
    // committed surface must not trigger another resize transaction.
    if (!SetWindowPos(shadow, stackBehind ? target : nullptr,
                      shadowRect.x(), shadowRect.y(), 0, 0,
                      baseFlags | SWP_NOSIZE | (stackBehind ? 0 : SWP_NOZORDER) | showFlag))
        return;
    state.lastTargetRect = targetRect;''')
    marker = '    const UINT showFlag = state.shown ? 0 : SWP_SHOWWINDOW;\n    // The layered pixel submission'
    assert text.count(marker) == 1
    text = text.replace(marker, '    const UINT showFlag = shadowVisible ? 0 : SWP_SHOWWINDOW;\n    // The layered pixel submission')
    a=text.index('    HDC screenDc = GetDC(nullptr);',text.index('void ExternalShadowController::presentCachedNativeShadow('))
    b=text.index('#else',a)
    text=text[:a]+'''    const auto recipe = state.committedRaster;
    if (!ensureNativeShadowBitmap(state, recipe.size)) return;
    const auto leased = state.bitmapOwner;
    const auto releaseLease = qScopeGuard([&] {
        if (state.bitmapOwner != leased) return;
        m_shadowWorkspace = std::move(state.bitmapOwner);
        state.cachedBitmap = 0;
        state.cachedBitmapBits = nullptr;
        state.cachedBitmapSize = QSize();
    });
    NativeShadowState committed;
    committed.source = recipe.source;
    committed.opacity = recipe.opacity;
    const auto bitmap = renderNativeShadowBitmap(committed, recipe.size, recipe.margin,
        recipe.padding, recipe.overlap, 1.0,
        QImage(static_cast<uchar *>(state.cachedBitmapBits), recipe.size.width(), recipe.size.height(),
               state.cachedBitmapSize.width() * 4, QImage::Format_ARGB32_Premultiplied));
    if (bitmap.isNull()) return;
    const auto submitted = state.bitmapOwner;
    NativeShadowBitmap::present(submitted, quintptr(shadow), state.lastShadowRect,
        recipe.size, state.presentationOpacity);
'''+text[b:]
    marker='''    state.shadowHwnd = 0;
    state.shown = false;'''
    assert text.count(marker)==1
    text=text.replace(marker,'''    state.committedRaster = {};
'''+marker+'''
    // Destroying a window cancels its animation without a finished signal.
    state.openingFadeScheduled = false;
    state.hidingFadeScheduled = false;
    retireIdleShadowWorkspace();''')
    for spaces in ('            ','        '):
        marker=spaces+'state.cachedBitmapSize = QSize();\n'+spaces[:-4]+'});'
        assert text.count(marker)==1
        text=text.replace(marker,spaces+'state.cachedBitmapSize = QSize();\n'+spaces+'retireIdleShadowWorkspace();\n'+spaces[:-4]+'});')
    marker='''    state.hidingOpacityScale = 1.0;
}

void ExternalShadowController::hideNativeShadowForMinimize'''
    assert text.count(marker)==1
    text=text.replace(marker,marker.replace('\n}', '\n    retireIdleShadowWorkspace();\n}',1))
    marker='''            live.everShown = true;
            stopNativeShadowFade(live);'''
    assert text.count(marker)==1;text=text.replace(marker,marker+'\n            retireIdleShadowWorkspace();')
    marker='''        if (hasNativeShadow && !nativeShadowSyncSuspended)
            syncNativeRegisteredShadow(targetId, true, true);
        break;'''
    assert text.count(marker)==1;text=text.replace(marker,marker.replace('        break;','        if (hasNativeShadow) retireIdleShadowWorkspace();\n        break;'))
    text=text.replace('#include <utility>', '#include <utility>\n#include <optional>')
    marker='constexpr wchar_t kNativeShadowClassName[] = L"FramelessNativeShadowWindow";'
    text=text.replace(marker,marker+'\nstd::optional<bool> nativeArrangedState(WId targetId) {\n    using Query = BOOL(WINAPI *)(HWND);\n    static const auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "IsWindowArranged"));\n    if (query) return query(reinterpret_cast<HWND>(targetId)) != FALSE;\n    return std::nullopt;\n}\n')
    for marker in ('    const QRect rect = nativeWindowRect(target);\n    const QRect area = nativeWorkAreaForRect(rect);',
                   '    const QRect rect = nativeTargetRect(targetId);\n    const QRect area = nativeWorkAreaForRect(rect);'):
        assert text.count(marker)==1
        text=text.replace(marker,'#ifdef Q_OS_WIN\n    if (const auto arranged = nativeArrangedState(targetId)) return *arranged;\n#endif\n'+marker)
    return text


def outputs(source):
    result = {}
    evidence = {}
    def read(relative):
        raw = (source / relative).read_bytes()
        evidence[relative] = digest(raw)
        return raw.decode('utf-8').replace('\r\n', '\n')
    prefix = 'ui_runtime/cpp/frameless_native/src/'
    for name in ('external_shadow_controller.cpp', 'external_shadow_controller.h',
                 'native_client_geometry_win.h', 'native_window_owner_linux_p.h'):
        text = read(prefix + name).replace('    QML_ELEMENT\n', '')
        if name == 'external_shadow_controller.h':
            marker = '    Q_INVOKABLE void syncNativeShadow(QObject *targetWindow);'
            assert text.count(marker) == 1
            text = text.replace(marker, marker+'\n    void contractNativeShadowToCommittedBounds(QObject *targetWindow);\n    void syncNativeShadowPosition(QObject *targetWindow);\n    void stackNativeShadow(QObject *targetWindow);')
        if name == 'external_shadow_controller.cpp':
            text = text.replace('#include "external_shadow_controller.h"', '#include "external_shadow_controller.h"\n#include "../native_shadow_platform.h"')
            marker = '''bool mirrorNativeShadowOwner(HWND shadow, HWND target) {'''
            assert text.count(marker) == 1
            marker = '''    EnableWindow(hwnd, FALSE);
    state.shadowHwnd = reinterpret_cast<quintptr>(hwnd);'''
            assert text.count(marker) == 1
            text = text.replace(marker, '''    EnableWindow(hwnd, FALSE);
    NativeShadowPlatform::excludeFromTaskbar(quintptr(hwnd));
    state.shadowHwnd = reinterpret_cast<quintptr>(hwnd);''')
            marker = '''    if (hwnd && IsWindow(hwnd))
        DestroyWindow(hwnd);'''
            assert text.count(marker) == 1
            text = text.replace(marker, '''    if (hwnd && IsWindow(hwnd)) {
        // Cloak before the body transition; SW_HIDE can lag one DWM frame.
        const BOOL cloaked = TRUE; DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloaked, sizeof(cloaked));
        ShowWindow(hwnd, SW_HIDE);
        DestroyWindow(hwnd); DwmFlush();
    }''')
            marker = '''    if (state.cachedBitmap && state.cachedBitmapBits
        && state.cachedBitmapSize.width() >= minimumSize.width()'''
            replacement = '''    const qint64 capacity = qint64(state.cachedBitmapSize.width()) * state.cachedBitmapSize.height();
    const qint64 demand = qint64(minimumSize.width()) * minimumSize.height();
    // Keep live-resize slack and small oscillations; release substantially
    // oversized idle buffers at the existing synchronous resize-end repaint.
    const bool oversizedIdle = !state.inSizeMove && !state.sizing && capacity > demand * 2;
    if (!oversizedIdle && state.cachedBitmap && state.cachedBitmapBits
        && state.cachedBitmapSize.width() >= minimumSize.width()'''
            assert marker in text
            text = text.replace(marker,replacement)
            marker = '''        GC gc = XCreateGC(display, shadow, 0, nullptr);
        XResizeWindow(display, shadow, unsigned(shadowRect.width()), unsigned(shadowRect.height()));
        XPutImage(display, shadow, gc, ximage, 0, 0, 0, 0,
                  unsigned(bitmap.width()), unsigned(bitmap.height()));
        XFreeGC(display, gc);'''
            replacement = '''        uploadX11ShadowSurface(display, shadow, ximage, bitmap.size(), depth);'''
            assert marker in text
            text = text.replace(marker,replacement)
            text = text.replace('#include "external_shadow_controller.h"', '#include "external_shadow_controller.h"\n#include "../x11_shadow_surface.h"')
            marker = '    applyX11ManagedShadowHints(display, shadow, target);'
            assert text.count(marker) == 1
            text = text.replace(marker, '    configureX11ShadowRole(display, shadow, target);\n' + marker)
            marker = 'bool ExternalShadowController::shouldShowNativeShadow(const NativeShadowState &state) const {\n'
            assert text.count(marker) == 1
            text = text.replace(marker, marker+'    if (!nativeShadowTargetReady(state.target))\n        return false;\n')
            marker = '        && !state.hidingFadeScheduled) {\n        startNativeShadowFade(targetId, true);'
            assert text.count(marker) == 1
            text = text.replace(marker, '        && !state.hidingFadeScheduled && !(state.target && state.target->property("instantPopupSurface").toBool())) {\n        startNativeShadowFade(targetId, true);')
            marker = '''    state.lastBitmapSize = QSize();

    QString path;'''
            replacement = '''    state.lastBitmapSize = QSize();
    // Immutable resource assets share pixels across live window states.
    // No extra global cache survives the last state, and local-file reload
    // semantics are deliberately left unchanged.
    if (assetUrl.scheme() == QLatin1String("qrc")) {
        for (auto it = m_nativeShadowByTarget.cbegin(); it != m_nativeShadowByTarget.cend(); ++it) {
            if (it.value().assetUrl == assetUrl && !it.value().source.isNull()) {
                state.source = it.value().source;
                return true;
            }
        }
    }

    QString path;'''
            assert marker in text
            text = text.replace(marker,replacement)
        if name.startswith('external_shadow_controller.'):
            text=adapt_shadow_bitmaps(text,name)
        if name == 'external_shadow_controller.cpp':
            text = text.replace('    case WM_EXITSIZEMOVE:\n', '    case WM_CANCELMODE:\n    case WM_EXITSIZEMOVE:\n')
        result['ui_runtime/cpp/windowing/imported/' + name] = text.encode('utf-8')
    result['ui_runtime/cpp/windowing/imported/qt_compat.h'] = b'#pragma once\n#include <QtGlobal>\nusing SpNativeEventResult = qintptr;\n'
    header = read(prefix + 'native_widget_host_agent.h')
    header = header.replace('#include <QtQuick/QQuickItem>', '#include <QtCore/QObject>')
    header = header.replace('public QQuickItem', 'public QObject').replace('QQuickItem *parent', 'QObject *parent')
    header = header.replace('    QML_ELEMENT\n', '').replace('    void componentComplete() override;\n', '')
    result['ui_runtime/cpp/windowing/imported/native_widget_host_agent.h'] = header.encode('utf-8')
    native = read(prefix + 'native_widget_host_agent.cpp')
    native = native.replace('QQuickItem *parent', 'QObject *parent').replace(': QQuickItem(parent)', ': QObject(parent)')
    start = native.index('void NativeWidgetHostAgent::componentComplete()')
    end = native.index('void NativeWidgetHostAgent::installFilter()', start)
    native = native[:start] + native[end:]
    start = native.index('bool NativeWidgetHostAgent::captionHitTest(')
    end = native.index('QVariantMap NativeWidgetHostAgent::sanitizeButtonRect', start)
    native = native[:start] + 'bool NativeWidgetHostAgent::captionHitTest(qreal x, qreal y) const {\n    Q_UNUSED(x) Q_UNUSED(y)\n    return false; // Caption input is exclusively owned by QWindowKit.\n}\n\n' + native[end:]
    main_agent = read(prefix + 'native_window_agent.cpp')
    assert '缩放过程中保持圆角 region' in main_agent
    native = native.replace('        clearWindowRegion(false);\n        emit nativeSizeMoveStarted();',
                            '        applyWindowRegion(false);\n        emit nativeSizeMoveStarted();')
    native = native.replace('    case WM_SIZING:\n        fillHostWindowBackground();',
        '    case WM_SIZING:\n        if (msg->lParam) {\n            const auto *r = reinterpret_cast<RECT *>(msg->lParam);\n            applyWindowRegionForNativeSize(r->right-r->left, r->bottom-r->top, false);\n        }')
    # The real QWidget backing store owns background painting. Do not copy the
    # old embedded-QML host's redundant full-window GDI fill on every move.
    native = native.replace('        fillHostWindowBackground();\n', '')
    native = native.replace('if (!m_inNativeSizeMove) {', '{')
    old = '''    if (SetWindowRgn(hwnd, region, redraw ? TRUE : FALSE)) {
        m_lastRegionSize = size;
        m_lastRegionRadius = radius;
        return;
    }
    DeleteObject(region);'''
    new = '''    // SetWindowRgn synchronously dispatches geometry messages. Publish the
    // cache first so reentrant notifications cannot submit the same region.
    const QSize previousSize = m_lastRegionSize;
    const int previousRadius = m_lastRegionRadius;
    m_lastRegionSize = size;
    m_lastRegionRadius = radius;
    if (SetWindowRgn(hwnd, region, redraw ? TRUE : FALSE))
        return;
    m_lastRegionSize = previousSize;
    m_lastRegionRadius = previousRadius;
    DeleteObject(region);'''
    assert old in native
    native = native.replace(old,new)
    marker = '    const bool square = m_cornerRadius <= 0 || m_maximized || m_fullScreen || m_snapped || IsZoomed(hwnd);'
    assert marker in native
    native = native.replace(marker, '''    // Rectangular Widgets hosts need no native region. SetWindowRgn inside
    // WINDOWPOS notifications introduces nested size messages before Qt sees
    // the committed client geometry; alpha corners belong to CornerClip.
    if (m_cornerRadius <= 0) {
        clearWindowRegion(redraw);
        return;
    }
''' + marker)
    old = '''    SetWindowRgn(reinterpret_cast<HWND>(host), nullptr, redraw ? TRUE : FALSE);
    m_lastRegionSize = QSize();
    m_lastRegionRadius = -1;'''
    new = '''    if (!m_lastRegionSize.isValid() && m_lastRegionRadius < 0)
        return;
    const QSize previousSize = m_lastRegionSize;
    const int previousRadius = m_lastRegionRadius;
    m_lastRegionSize = QSize();
    m_lastRegionRadius = -1;
    if (!SetWindowRgn(reinterpret_cast<HWND>(host), nullptr, redraw ? TRUE : FALSE)) {
        m_lastRegionSize = previousSize;
        m_lastRegionRadius = previousRadius;
    }'''
    assert old in native
    native = native.replace(old,new)
    start = native.index('    case WM_NCRBUTTONDOWN:', native.index('bool NativeWidgetHostAgent::nativeEventFilter'))
    end = native.index('    default:', start)
    native = native[:start] + native[end:]
    # WidgetWindowAgent owns the complete native input state machine. Retain
    # the upstream host's geometry/clipping/background implementation, not a second
    # copy of QWindowKit's hit-test/button handling.
    start = native.index('    switch (msg->message) {', native.index('bool NativeWidgetHostAgent::nativeEventFilter'))
    end = native.index('    switch (msg->message) {', start + 1)
    native = native[:start] + native[end:]
    # QWidget owns erase/backing-store presentation; QWindowKit owns non-client
    # calculation. Consuming either here bypasses the Widgets host contract.
    start = native.index('    case WM_ERASEBKGND:', native.index('bool NativeWidgetHostAgent::nativeEventFilter'))
    end = native.index('    case WM_ENTERSIZEMOVE:', start)
    native = native[:start] + native[end:]
    old = '''    case WM_EXITSIZEMOVE:
        m_inNativeSizeMove = false;
        applyWindowRegion(false);
        emit nativeSizeMoveFinished();
        break;'''
    new = '''    case WM_CANCELMODE:
    case WM_EXITSIZEMOVE:
        if (m_inNativeSizeMove) {
            m_inNativeSizeMove = false;
            applyWindowRegion(false);
            emit nativeSizeMoveFinished();
        }
        break;
'''
    assert old in native
    native = native.replace(old, new)
    result['ui_runtime/cpp/windowing/imported/native_widget_host_agent.cpp'] = native.encode('utf-8')
    for name in ('tst_external_shadow_fade.cpp', 'tst_native_client_geometry.cpp'):
        text = read('dev/tests/native/' + name)
        text = text.replace('../../../ui_runtime/cpp/frameless_native/src/', '')
        text = text.replace('/ui_runtime/resources/images/window_shadow.png', '/ui_runtime/resources/window_shadow.png')
        if name == 'tst_external_shadow_fade.cpp':
            text=text.replace('#include "external_shadow_controller.h"',
                '#include "external_shadow_controller.h"\n#include "windowing/native_shadow_bitmap.h"')
            marker='''private slots:
'''
            assert text.count(marker)==1
            text=text.replace(marker,'''private slots:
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

''')
            # Preserve pixel, stride, fade-monotonicity and no-raster canary
            # assertions against the leased workspace, not retired state aliases.
            text=text.replace('state.cachedBitmapBits','controller.m_shadowWorkspace->bits()')
            text=text.replace('state.cachedBitmapSize','controller.m_shadowWorkspace->capacity()')
            # Canary sampling needs an active lease. Idle no-repaint is covered
            # separately by the native DIB high-water counter in ShadowCacheTests.
            marker='''        controller.syncNativeShadow(&target);
        QVERIFY(controller.m_shadowWorkspace->bits());'''
            assert text.count(marker)==1
            text=text.replace(marker,'''        state.inSizeMove = true;
        controller.updateNativeShadowBitmap(state, state.lastTargetRect, true, true);
        QVERIFY(controller.m_shadowWorkspace);
        QVERIFY(controller.m_shadowWorkspace->bits());''')
        result['dev/tests/imported/' + name] = text.encode('utf-8')
    shadow = source / 'ui_runtime/resources/images/window_shadow.png'
    evidence[str(shadow.relative_to(source)).replace('\\', '/')] = digest(shadow.read_bytes())
    result['ui_runtime/resources/window_shadow.png'] = shadow.read_bytes()
    for variant in ('light','dark'):
        for name in ('pin','pin-filled','minimize','maximize','restore','close','sun','moon','home','settings','about','menu','chevron-left','chevron-right'):
            relative=f'ui_runtime/resources/icons/ui/{variant}/{name}.png'
            raw=(source/relative).read_bytes()
            evidence[relative]=digest(raw)
            result[relative]=raw

    text = read(prefix + 'native_child_window_manager.cpp')
    helpers = text[text.index('namespace {'):text.index('NativeChildWindowManager::NativeChildWindowManager')]
    methods = text[text.index('bool NativeChildWindowManager::eventFilter'):text.index('void NativeChildWindowManager::closeChild')]
    include = '#include "../window_hierarchy.h"\n#include <QtCore/QCoreApplication>\n#include <QtCore/QEvent>\n#include <QtCore/QScopedValueRollback>\n#include <QtGui/QWindow>\n#include <algorithm>\n#include <cwchar>\n#include <functional>\n#ifdef Q_OS_WIN\n#include <windows.h>\n#endif\n#if defined(FRAMELESS_NATIVE_HAS_XCB)\n#include <xcb/xcb.h>\n#endif\n#include "native_window_owner_linux_p.h"\n'
    combined = include + helpers + methods
    combined = combined.replace('NativeChildWindowManager::', 'WindowHierarchy::').replace('QQuickWindow', 'QWindow')
    old = 'QMetaObject::invokeMethod(window, "syncNativeShadowNow", Qt::DirectConnection);'
    assert combined.count(old) == 1
    combined = combined.replace(old, 'emit shadowSyncRequested(window);')
    marker = 'HWND nativeWindowStackBottom(HWND target) {'
    assert combined.count(marker) == 1
    combined = combined.replace(marker, '''bool nativeWindowsShareStackBand(HWND first, HWND second) {
    return ((GetWindowLongPtrW(first, GWL_EXSTYLE)
             ^ GetWindowLongPtrW(second, GWL_EXSTYLE)) & WS_EX_TOPMOST) == 0;
}

''' + marker)
    marker = '    if (IsWindow(hwnd) && IsWindow(siblingHwnd)) {'
    assert combined.count(marker) == 1
    combined = combined.replace(marker, marker + '''
        // Relative insertion across bands silently promotes or demotes a window.
        if (!nativeWindowsShareStackBand(hwnd, siblingHwnd))
            return;''')
    marker = '        auto *position = reinterpret_cast<WINDOWPOS *>(msg->lParam);'
    assert combined.count(marker) == 1
    combined = combined.replace(marker, marker + '''
        // Explicit pin/unpin commands take precedence over overlap constraints.
        if (m_pendingWindowsTopmost.contains(reinterpret_cast<WId>(msg->hwnd))
            || position->hwndInsertAfter == HWND_TOPMOST || position->hwndInsertAfter == HWND_NOTOPMOST)
            return false;''')
    marker = '                || IsIconic(lowestAttachedChild)) {'
    assert combined.count(marker) == 1
    combined = combined.replace(marker, '''                || IsIconic(lowestAttachedChild)
                || !nativeWindowsShareStackBand(msg->hwnd, lowestAttachedChild)) {''')
    marker = '                if (!IsWindow(childHwnd))'
    assert combined.count(marker) == 1
    combined = combined.replace(marker, '                if (!IsWindow(childHwnd) || !nativeWindowsShareStackBand(msg->hwnd, childHwnd))')
    marker = '    refreshForNativeWindowId(reinterpret_cast<WId>(msg->hwnd), false);\n#elif'
    assert combined.count(marker) == 1
    combined = combined.replace(marker, '''    refreshForNativeWindowId(reinterpret_cast<WId>(msg->hwnd), false);
    // An OLE drop can raise a peer without a matching Qt activation change.
    // A later explicit press must promote this branch without restacking peers.
    const auto pointerWindows = m_windowsByKey;
    for (auto it = pointerWindows.cbegin(); it != pointerWindows.cend(); ++it) {
        auto *child = qobject_cast<QWindow *>(it.value().data());
        if (!child || child->winId() != reinterpret_cast<WId>(msg->hwnd))
            continue;
        auto *parent = configuredParentWindow(child);
        if (!parent || !parent->isVisible() || !child->isVisible()
            || nativeWindowIsAbove(child, parent))
            break;
        auto anchors = m_windowsActivationAnchors;
        anchors.insert(parent->winId(), child->winId());
        QScopedValueRollback<QHash<WId, WId>> activationScope(m_windowsActivationAnchors, anchors);
        child->setProperty("parentStackedAboveDetachedChild", false);
        stackNativeWindowBelow(parent, child);
        break;
    }
#elif''')
    start = combined.index('    QWindow *rootWindow = activatedWindow;', combined.index('void WindowHierarchy::promoteWindowHierarchy'))
    end = combined.index('    // Promote from the deepest descendants upward.', start)
    combined = combined[:start] + '''    // Activation belongs to the requested branch, not its logical root.
    // Ancestors and sibling branches may be behind another application and
    // must keep that placement. Existing descendant overlap constraints still
    // apply recursively within this branch, at any nesting depth.
    QWindow *rootWindow = activatedWindow;
    if (!rootWindow)
        return;
''' + combined[end:]
    marker = '    const qint64 childArea = qint64(childRect.width()) * qint64(childRect.height());'
    assert combined.count(marker) == 1
    combined = combined.replace(marker, '''    if (childRect.width() > parentRect.width() || childRect.height() > parentRect.height())
        return false;
''' + marker)
    result['ui_runtime/cpp/windowing/imported/window_hierarchy_core.cpp'] = combined.encode('utf-8')

    text = read(prefix + 'native_window_agent_linux.cpp')
    # These helpers already accept QWindow; exclude the QQuickItem mouse-grab
    # adapter and the NativeWindowAgent member implementations below it.
    text = text[text.index('Display *sharedXDisplay()'):text.index('void releaseQtMouseGrab')]
    include = '#include "../linux_helpers.h"\n#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE\n#include <QtCore/QRegularExpression>\n#include <QtCore/QSettings>\n#include <QtCore/QDir>\n#include <QtCore/QDebug>\n#include <QtGui/QGuiApplication>\n#include <QtGui/QScreen>\n#include <QtGui/qguiapplication_platform.h>\n#include <cmath>\n'
    include = include.replace('#include "../linux_helpers.h"\n', '')
    include += '#include "../linux_helpers.h"\n'
    result['ui_runtime/cpp/windowing/imported/linux_helpers_core.cpp'] = (include + text + '\n#endif\n').encode('utf-8')

    third_party = source / 'dev/third_party/qwindowkit'
    for path in sorted(third_party.rglob('*')):
        if not path.is_file() or '.git' in path.parts:
            continue
        rel = path.relative_to(third_party).as_posix()
        # Include the complete existing offline CMake toolchain and license.
        raw = path.read_bytes()
        evidence['dev/third_party/qwindowkit/' + rel] = digest(raw)
        if rel == 'src/core/contexts/win32windowcontext.cpp':
            content = raw.decode('utf-8').replace('\r\n','\n')
            old = '''        WindowsNativeEventFilter::lastMessageContext = ctx;
        const auto &contextCleaner = qScopeGuard([]() {
            WindowsNativeEventFilter::lastMessageContext = nullptr; //
        });'''
            new = '''        // Native clipping can dispatch nested messages before Qt calculates
        // the outer client rectangle. Restore the caller's context, not null.
        auto *previousContext = WindowsNativeEventFilter::lastMessageContext;
        WindowsNativeEventFilter::lastMessageContext = ctx;
        const auto &contextCleaner = qScopeGuard([previousContext]() {
            WindowsNativeEventFilter::lastMessageContext = previousContext;
        });'''
            assert old in content
            content = content.replace(old,new)
            marker = '        if (max && !full) {'
            replacement = '''        // An alpha raster host owns its complete HWND bitmap and reserves
        // native overhang inside that bitmap. Keep upstream frame handling for other
        // rendering paths, without carving a frame out of the alpha bitmap.
        const bool alphaRaster=m_windowHandle&&m_windowHandle->surfaceType()==QSurface::RasterSurface&&
            m_windowHandle->format().alphaBufferSize()>0;
        if (max && !full && !alphaRaster) {'''
            assert content.count(marker) == 1
            content = content.replace(marker,replacement)
            marker = '        if (max || full) {'
            replacement = '''        // Maximized alpha raster buffers must cover the complete HWND, including
        // the off-screen resize overhang. Carving even the two-pixel taskbar gap
        // makes Qt infer a conventional frame and desynchronizes its raster size.
        // Fullscreen and non-alpha hosts retain the upstream taskbar reveal policy.
        if ((max || full) && !(alphaRaster && max && !full)) {'''
            assert content.count(marker) == 1
            content = content.replace(marker,replacement)
            marker = '            const quint64 keyState = getKeyState();'
            replacement = '''            quint64 keyState = getKeyState();
            // Queued non-client presses can be processed after physical release.
            // Their button state belongs to the message, not the current cursor.
            switch(myMsg){
                case WM_NCLBUTTONDOWN:case WM_NCLBUTTONDBLCLK:keyState|=MK_LBUTTON;break;
                case WM_NCLBUTTONUP:keyState&=~quint64(MK_LBUTTON);break;
                case WM_NCRBUTTONDOWN:case WM_NCRBUTTONDBLCLK:keyState|=MK_RBUTTON;break;
                case WM_NCRBUTTONUP:keyState&=~quint64(MK_RBUTTON);break;
                case WM_NCMBUTTONDOWN:case WM_NCMBUTTONDBLCLK:keyState|=MK_MBUTTON;break;
                case WM_NCMBUTTONUP:keyState&=~quint64(MK_MBUTTON);break;
                default:break;
            }'''
            assert content.count(marker) == 1
            content = content.replace(marker,replacement)
            marker = '''                const auto xButtonMask = GET_XBUTTON_WPARAM(wParam);
                return MAKEWPARAM(keyState, xButtonMask);'''
            replacement = '''                const auto xButtonMask = GET_XBUTTON_WPARAM(wParam);
                const quint64 bit=xButtonMask==XBUTTON1?MK_XBUTTON1:MK_XBUTTON2;
                if(myMsg==WM_NCXBUTTONUP)keyState&=~bit;else keyState|=bit;
                return MAKEWPARAM(keyState, xButtonMask);'''
            assert content.count(marker) == 1
            content = content.replace(marker,replacement)
            raw = content.encode('utf-8')
        if rel == 'src/core/contexts/qtwindowcontext.cpp':
            content = raw.decode('utf-8').replace('\r\n','\n')
            content = content.replace('#include <QtCore/QDebug>', '#include <QtCore/QDebug>\n#include <QtCore/QMargins>\n#include <QtCore/QVariant>')
            marker = '    static Qt::CursorShape calculateCursorShape'
            helper = '''    static QRect contentFrameRect(const QWindow *window) {
        return QRect(QPoint(), window->size()).marginsRemoved(
            window->property("qwk-frame-margins").value<QMargins>());
    }

'''
            assert content.count(marker) == 1
            content = content.replace(marker, helper + marker)
            marker = '''        const int x = pos.x();
        const int y = pos.y();'''
            assert content.count(marker) == 2
            content = content.replace(marker, '''        const QRect frame = contentFrameRect(window);
        const int x = pos.x() - frame.x();
        const int y = pos.y() - frame.y();''')
            content = content.replace('const int w = window->width();', 'const int w = frame.width();')
            content = content.replace('const int h = window->height();', 'const int h = frame.height();')
            content = content.replace('(window->width() - kDefaultResizeBorderThickness)', '(frame.width() - kDefaultResizeBorderThickness)')
            content = content.replace('(window->height() - kDefaultResizeBorderThickness)', '(frame.height() - kDefaultResizeBorderThickness)')
            marker = '''                    case PreparingMove: {
                        startSystemMove(window);'''
            replacement = '''                    case PreparingMove: {
                        bool handledByHost = false;
                        if (auto *handler = window->property("qwk-system-move-handler").value<QObject *>())
                            QMetaObject::invokeMethod(handler, "startSystemMove", Qt::DirectConnection,
                                                      Q_RETURN_ARG(bool, handledByHost));
                        if (!handledByHost) startSystemMove(window);'''
            assert content.count(marker) == 1
            content = content.replace(marker,replacement)
            raw = content.encode('utf-8')
        result['dev/third_party/qwindowkit/' + rel] = raw
    manifest = {'format': 1, 'source': str(source), 'source_sha256': evidence,
                'output_sha256': {key: digest(data) for key, data in result.items()},
                'adaptations': ['Remove QML registration marker only from shadow header',
                    'QQuickWindow to QWindow in existing hierarchy helpers and state machine',
                    'Replace QML shadow-sync invocation with a typed Qt signal',
                    'Extract existing QWindow-only Linux helpers',
                    'Keep QWidget backing-store erase and QWindowKit non-client calculation as sole owners',
                    'Restore nested QWindowKit native-message context instead of unconditionally clearing it',
                    'Publish native region cache before synchronous SetWindowRgn to prevent reentrant resubmission',
                    'Remove redundant rectangular regions for alpha-backed Widgets hosts; clear tracked regions before native notification reentry',
                    'Shrink shadow DIB capacity above twice the idle demand; preserve live-resize reuse',
                    'Share immutable qrc shadow image pixels across live states without a persistent global cache',
                    'Adjust test includes and asset root; preserve test bodies']}
    result['ui_runtime/cpp/windowing/imported/manifest.json'] = (json.dumps(manifest, indent=2) + '\n').encode('utf-8')
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--source', type=Path, default=ROOT.parent / 'reference')
    parser.add_argument('--check', action='store_true')
    parser.add_argument('--assets-only', action='store_true', help='Update icon assets without rewriting platform sources')
    parser.add_argument('--shadow-only', action='store_true', help='Update only the audited shadow backend and its manifest')
    parser.add_argument('--hierarchy-only', action='store_true', help='Update only the audited hierarchy backend and its manifest')
    parser.add_argument('--qt-context-only', action='store_true', help='Update only the inset-aware Qt context')
    parser.add_argument('--windows-context-only', action='store_true', help='Update only the whole-HWND alpha raster context')
    parser.add_argument('--native-interaction-only', action='store_true', help='Update native interaction lifecycle backends')
    args = parser.parse_args()
    expected = outputs(args.source.resolve())
    if args.native_interaction_only:
        names = ['ui_runtime/cpp/windowing/imported/native_widget_host_agent.cpp',
                 'ui_runtime/cpp/windowing/imported/external_shadow_controller.cpp']
        manifest_name = 'ui_runtime/cpp/windowing/imported/manifest.json'
        current = json.loads((ROOT / manifest_name).read_text(encoding='utf-8'))
        generated = json.loads(expected[manifest_name].decode('utf-8'))
        for name in names:
            current['output_sha256'][name] = digest(expected[name])
        for name in ('ui_runtime/cpp/frameless_native/src/native_widget_host_agent.cpp',
                     'ui_runtime/cpp/frameless_native/src/external_shadow_controller.cpp'):
            if current['source_sha256'][name] != generated['source_sha256'][name]:
                raise ValueError('Native interaction source differs from the pinned import: ' + name)
        current['adaptations'] = [item for item in current['adaptations'] if item not in (
            'Release native size-move ownership on cancellation and recover on a fresh uncaptured press',
            'Release native size-move ownership on cancellation and recover on a fresh press')]
        adaptation = 'Release native size-move ownership on cancellation'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        expected = {name: expected[name] for name in names} | {manifest_name: (json.dumps(current, indent=2)+'\n').encode('utf-8')}
    if args.hierarchy_only:
        name = 'ui_runtime/cpp/windowing/imported/window_hierarchy_core.cpp'
        manifest_name = 'ui_runtime/cpp/windowing/imported/manifest.json'
        current = json.loads((ROOT / manifest_name).read_text(encoding='utf-8'))
        generated = json.loads(expected[manifest_name].decode('utf-8'))
        current['output_sha256'][name] = digest(expected[name])
        source_name = 'ui_runtime/cpp/frameless_native/src/native_child_window_manager.cpp'
        current['source_sha256'][source_name] = generated['source_sha256'][source_name]
        adaptation = 'Preserve explicit Windows topmost bands during hierarchy promotion and overlap constraints'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        adaptation = 'Restore an explicitly pressed child branch after in-process OLE activation without promoting unrelated peers'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        adaptation = 'Scope native activation promotion to the requested subtree without raising ancestors or sibling branches'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        adaptation = 'Allow parent activation whenever a child exceeds either parent dimension'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        expected = {name: expected[name], manifest_name: (json.dumps(current, indent=2)+'\n').encode('utf-8')}
    if args.windows_context_only:
        name = 'dev/third_party/qwindowkit/src/core/contexts/win32windowcontext.cpp'
        manifest_name = 'ui_runtime/cpp/windowing/imported/manifest.json'
        current = json.loads((ROOT / manifest_name).read_text(encoding='utf-8'))
        generated = json.loads(expected[manifest_name].decode('utf-8'))
        current['output_sha256'][name] = digest(expected[name])
        current['source_sha256'][name] = generated['source_sha256'][name]
        adaptation = 'Keep maximized alpha raster clients whole-HWND, including auto-hide taskbar edges; retain fullscreen and non-alpha policy'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        expected = {name: expected[name], manifest_name: (json.dumps(current, indent=2)+'\n').encode('utf-8')}
    if args.shadow_only:
        name = 'ui_runtime/cpp/windowing/imported/external_shadow_controller.cpp'
        header = 'ui_runtime/cpp/windowing/imported/external_shadow_controller.h'
        manifest_name = 'ui_runtime/cpp/windowing/imported/manifest.json'
        current = json.loads((ROOT / manifest_name).read_text(encoding='utf-8'))
        adaptation = 'Opacity animation preserves the last presented geometry while native geometry synchronization is suspended'
        if adaptation not in current['adaptations']:current['adaptations'].append(adaptation)
        adaptation = 'Keep successful layered submission as the sole size owner and reconcile committed position independently'
        if adaptation not in current['adaptations']:current['adaptations'].append(adaptation)
        current['output_sha256'][name] = digest(expected[name])
        current['output_sha256'][header] = digest(expected[header])
        test = 'dev/tests/imported/tst_external_shadow_fade.cpp'
        current['output_sha256'][test] = digest(expected[test])
        adaptation = 'Retain X11 shadow pixels through the internal server-background surface uploader'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        adaptation = 'Expose committed shrink contraction through the same shadow owner; implementation remains in shadow_presentation.cpp'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        adaptation = 'Reuse one leased variable-size native shadow workspace; retain successful raster recipes per window and replay exact pixels for constant-alpha submission'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        adaptation = 'Expose allocation-free committed Windows shadow restacking through shadow_presentation while geometry synchronization is suspended'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        expected = {name: expected[name], header: expected[header], test: expected[test], manifest_name: (json.dumps(current, indent=2)+'\n').encode('utf-8')}
    if args.qt_context_only:
        name = 'dev/third_party/qwindowkit/src/core/contexts/qtwindowcontext.cpp'
        manifest_name = 'ui_runtime/cpp/windowing/imported/manifest.json'
        current = json.loads((ROOT / manifest_name).read_text(encoding='utf-8'))
        current['output_sha256'][name] = digest(expected[name])
        adaptation = 'Qt context resize/cursor hit tests share the host content-frame margins'
        if adaptation not in current['adaptations']:
            current['adaptations'].append(adaptation)
        expected = {name: expected[name], manifest_name: (json.dumps(current, indent=2)+'\n').encode('utf-8')}
    if args.assets_only:
        manifest_name = 'ui_runtime/cpp/windowing/imported/manifest.json'
        current = json.loads((ROOT / manifest_name).read_text(encoding='utf-8'))
        generated = json.loads(expected[manifest_name].decode('utf-8'))
        expected = {name: data for name, data in expected.items()
                    if name.startswith('ui_runtime/resources/icons/')}
        for group in ('output_sha256', 'source_sha256'):
            for name in list(current[group]):
                if name.startswith('ui_runtime/resources/icons/') and name not in expected:
                    del current[group][name]
        for name, data in expected.items():
            current['output_sha256'][name] = digest(data)
            current['source_sha256'][name] = generated['source_sha256'][name]
        expected[manifest_name] = (json.dumps(current, indent=2) + '\n').encode('utf-8')
    changed = []
    for name, data in expected.items():
        target = ROOT / name
        if target.exists() and target.read_bytes() == data:
            continue
        changed.append(name)
        if not args.check:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
    if args.check and changed:
        raise SystemExit('Window import drift: ' + ', '.join(changed[:12]))
    print(('Verified' if args.check else 'Imported') + f' {len(expected)} source/assets; no reference files modified.')


if __name__ == '__main__':
    main()
