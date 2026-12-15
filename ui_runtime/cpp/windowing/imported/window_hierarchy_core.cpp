#include "../window_hierarchy.h"
#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QScopedValueRollback>
#include <QtGui/QWindow>
#include <algorithm>
#include <cwchar>
#include <functional>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#if defined(FRAMELESS_NATIVE_HAS_XCB)
#include <xcb/xcb.h>
#endif
#include "native_window_owner_linux_p.h"
namespace {
#ifdef Q_OS_WIN
constexpr wchar_t kNativeShadowClassName[] = L"FramelessNativeShadowWindow";

bool nativeWindowsShareStackBand(HWND first, HWND second) {
    return ((GetWindowLongPtrW(first, GWL_EXSTYLE)
             ^ GetWindowLongPtrW(second, GWL_EXSTYLE)) & WS_EX_TOPMOST) == 0;
}

HWND nativeWindowStackBottom(HWND target) {
    if (!IsWindow(target))
        return target;
    const HWND candidate = GetWindow(target, GW_HWNDNEXT);
    if (!IsWindow(candidate))
        return target;
    wchar_t className[64] = {};
    if (!GetClassNameW(candidate, className, 64)
        || wcscmp(className, kNativeShadowClassName) != 0) {
        return target;
    }
    DWORD targetPid = 0;
    DWORD candidatePid = 0;
    GetWindowThreadProcessId(target, &targetPid);
    GetWindowThreadProcessId(candidate, &candidatePid);
    return targetPid != 0 && targetPid == candidatePid ? candidate : target;
}

bool nativeWindowIsAbove(const QWindow *upper, const QWindow *lower) {
    if (!upper || !lower)
        return false;
    const HWND upperHwnd = reinterpret_cast<HWND>(upper->winId());
    const HWND lowerHwnd = reinterpret_cast<HWND>(lower->winId());
    if (!IsWindow(upperHwnd) || !IsWindow(lowerHwnd) || upperHwnd == lowerHwnd)
        return false;
    for (HWND candidate = upperHwnd; candidate;
         candidate = GetWindow(candidate, GW_HWNDNEXT)) {
        if (candidate == lowerHwnd)
            return true;
    }
    return false;
}

#endif

QWindow *configuredParentWindow(const QWindow *window) {
    if (!window)
        return nullptr;
    return qobject_cast<QWindow *>(
        qvariant_cast<QObject *>(window->property("parentWindow")));
}

bool syncNativeWindowOwner(QWindow *window, QWindow *desiredOwner) {
#ifdef Q_OS_WIN
    if (!window)
        return false;
    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    HWND desiredHwnd = desiredOwner
        ? reinterpret_cast<HWND>(desiredOwner->winId())
        : nullptr;
    if (!IsWindow(hwnd) || GetWindow(hwnd, GW_OWNER) == desiredHwnd)
        return false;
    SetLastError(ERROR_SUCCESS);
    SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(desiredHwnd));
    return GetLastError() == ERROR_SUCCESS && GetWindow(hwnd, GW_OWNER) == desiredHwnd;
#elif defined(Q_OS_LINUX) && defined(FRAMELESS_NATIVE_HAS_X11_SHAPE)
    return syncX11TransientOwner(window, desiredOwner);
#else
    Q_UNUSED(window)
    Q_UNUSED(desiredOwner)
    return false;
#endif
}

void stackNativeWindowBelow(QWindow *window, QWindow *sibling) {
#ifdef Q_OS_WIN
    if (!window || !sibling)
        return;
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    const HWND siblingHwnd = reinterpret_cast<HWND>(sibling->winId());
    if (IsWindow(hwnd) && IsWindow(siblingHwnd)) {
        // Relative insertion across bands silently promotes or demotes a window.
        if (!nativeWindowsShareStackBand(hwnd, siblingHwnd))
            return;
        SetWindowPos(hwnd, nativeWindowStackBottom(siblingHwnd), 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
#elif defined(Q_OS_LINUX) && defined(FRAMELESS_NATIVE_HAS_X11_SHAPE)
    stackX11WindowBelow(window, sibling);
#else
    Q_UNUSED(window)
    Q_UNUSED(sibling)
#endif
}
}

bool WindowHierarchy::eventFilter(QObject *watched, QEvent *event) {
    const QEvent::Type eventType = event ? event->type() : QEvent::None;
#ifdef Q_OS_WIN
    if ((eventType == QEvent::Move || eventType == QEvent::Resize)
        && m_keysByWindow.contains(watched)) {
        if (auto *movedChild = qobject_cast<QWindow *>(watched))
            refreshWindowOwner(movedChild);
    }
#endif
#ifdef Q_OS_WIN
    const bool pointerActivation = eventType == QEvent::MouseButtonPress
                                   || eventType == QEvent::NonClientAreaMouseButtonPress;
#else
    const bool pointerActivation = false;
#endif
    if (eventType == QEvent::WindowActivate
        || pointerActivation) {
        if (auto *activatedWindow = qobject_cast<QWindow *>(watched)) {
            if (m_keysByWindow.contains(activatedWindow)) {
                activatedWindow->setProperty("parentStackedAboveDetachedChild", false);
                refreshWindowOwner(activatedWindow);
            }
#ifdef Q_OS_WIN
            // Ordinary in-process activation only refreshes the overlap
            // relationship. Promoting every peer here makes any click on the
            // main window restack all independent children and visibly flash.
            refreshChildrenForActivatedParent(activatedWindow, false);
#else
            // X11 raises the newly focused peer itself. Reordering during the
            // matching button press prevents that press reaching Qt Quick.
            refreshChildrenForActivatedParent(activatedWindow, false);
#endif
        }
    }
    return QObject::eventFilter(watched, event);
}

bool WindowHierarchy::nativeEventFilter(const QByteArray &eventType,
                                                  void *message,
                                                  SpNativeEventResult *result) {
    Q_UNUSED(result)
#ifdef Q_OS_WIN
    if (eventType != "windows_generic_MSG" && eventType != "windows_dispatcher_MSG")
        return false;
    MSG *msg = static_cast<MSG *>(message);
    if (!msg || !msg->hwnd)
        return false;

    if (msg->message == WM_SYSCOMMAND
        && (msg->wParam & 0xFFF0) == SC_RESTORE) {
        // Taskbar restore begins before Qt emits WindowActivate. Commit the
        // parent/child order while the parent is still iconic so DWM never
        // presents one frame with the parent above an attached child.
        const WId nativeId = reinterpret_cast<WId>(msg->hwnd);
        m_pendingWindowsRestore.insert(nativeId);
        refreshForNativeWindowId(nativeId, true);
        return false;
    }
    if (msg->message == WM_ACTIVATEAPP && msg->wParam) {
        // Windows broadcasts this event to every top-level window of the
        // activating thread. Only the actual foreground recipient owns the
        // promotion; treating peers as activation targets subsequently demotes
        // the clicked detached branch during the same broadcast.
        if (msg->hwnd == GetForegroundWindow())
            refreshForNativeWindowId(reinterpret_cast<WId>(msg->hwnd), true);
        return false;
    }
    if (msg->message == WM_ACTIVATE && LOWORD(msg->wParam) != WA_INACTIVE) {
        // In-process peer switches must keep their existing relative Z order.
        // Cross-process promotion is already handled by WM_ACTIVATEAPP.
        refreshForNativeWindowId(reinterpret_cast<WId>(msg->hwnd), false);
        return false;
    }

    if (msg->message == WM_WINDOWPOSCHANGING && msg->lParam) {
        auto *position = reinterpret_cast<WINDOWPOS *>(msg->lParam);
        // Explicit pin/unpin commands take precedence over overlap constraints.
        if (m_pendingWindowsTopmost.contains(reinterpret_cast<WId>(msg->hwnd))
            || position->hwndInsertAfter == HWND_TOPMOST || position->hwndInsertAfter == HWND_NOTOPMOST)
            return false;
        const WId nativeId = reinterpret_cast<WId>(msg->hwnd);
        const bool restoringWindow = m_pendingWindowsRestore.contains(nativeId)
            || (position->flags & SWP_SHOWWINDOW) != 0
            || IsIconic(msg->hwnd);
        if (((position->flags & SWP_NOZORDER) == 0 || restoringWindow)
            && (position->flags & SWP_HIDEWINDOW) == 0) {
            // During a hierarchy promotion, the activated branch must remain
            // above its ancestors even when its overlap is detached. Constrain
            // the parent's pending native insertion before Windows commits it.
            HWND lowestAttachedChild = reinterpret_cast<HWND>(
                m_windowsActivationAnchors.value(nativeId, 0));
            if (!IsWindow(lowestAttachedChild) || !IsWindowVisible(lowestAttachedChild)
                || IsIconic(lowestAttachedChild)
                || !nativeWindowsShareStackBand(msg->hwnd, lowestAttachedChild)) {
                lowestAttachedChild = nullptr;
            }
            const auto windows = m_windowsByKey;
            for (auto it = windows.cbegin(); it != windows.cend(); ++it) {
                auto *childWindow = qobject_cast<QWindow *>(it.value().data());
                QWindow *parentWindow = configuredParentWindow(childWindow);
                if (!childWindow || !parentWindow
                    || parentWindow->winId() != reinterpret_cast<WId>(msg->hwnd)) {
                    continue;
                }
                refreshWindowOwner(childWindow);
                if (!childWindow->property("parentOverlapAttached").toBool()
                    || !childWindow->isVisible()
                    || childWindow->visibility() == QWindow::Minimized) {
                    continue;
                }
                const HWND childHwnd = reinterpret_cast<HWND>(childWindow->winId());
                if (!IsWindow(childHwnd) || !nativeWindowsShareStackBand(msg->hwnd, childHwnd))
                    continue;
                if (!lowestAttachedChild) {
                    lowestAttachedChild = childHwnd;
                    continue;
                }
                for (HWND candidate = lowestAttachedChild; candidate;
                     candidate = GetWindow(candidate, GW_HWNDNEXT)) {
                    if (candidate == childHwnd) {
                        lowestAttachedChild = childHwnd;
                        break;
                    }
                }
            }
            if (lowestAttachedChild) {
                position->hwndInsertAfter = nativeWindowStackBottom(lowestAttachedChild);
                position->flags &= ~SWP_NOZORDER;
            }
            if (restoringWindow)
                m_pendingWindowsRestore.remove(nativeId);
        }
        return false;
    }
    if (msg->message != WM_MOUSEACTIVATE
        && msg->message != WM_LBUTTONDOWN
        && msg->message != WM_NCLBUTTONDOWN)
        return false;
    refreshForNativeWindowId(reinterpret_cast<WId>(msg->hwnd), false);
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
#elif defined(Q_OS_LINUX) && defined(FRAMELESS_NATIVE_HAS_XCB)
    if (eventType != QByteArrayLiteral("xcb_generic_event_t") || !message)
        return false;
    auto *event = static_cast<xcb_generic_event_t *>(message);
    const uint8_t responseType = event->response_type & ~0x80;
    if (responseType == XCB_FOCUS_IN) {
        const auto nativeWindow = reinterpret_cast<xcb_focus_in_event_t *>(event)->event;
        refreshForNativeWindowId(static_cast<WId>(nativeWindow), false);
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
#endif
    return false;
}

void WindowHierarchy::refreshForNativeWindowId(WId nativeId,
                                                        bool promoteWindowGroup) {
    if (!nativeId)
        return;
    const auto windows = m_windowsByKey;
    QWindow *activatedWindow = nullptr;
    QWindow *parentWindowForId = nullptr;
    for (auto it = windows.cbegin(); it != windows.cend(); ++it) {
        auto *childWindow = qobject_cast<QWindow *>(it.value().data());
        if (!childWindow)
            continue;
        if (childWindow->winId() == nativeId) {
            activatedWindow = childWindow;
            break;
        }
        QWindow *parentWindow = configuredParentWindow(childWindow);
        if (parentWindow && parentWindow->winId() == nativeId)
            parentWindowForId = parentWindow;
    }
    if (!activatedWindow)
        activatedWindow = parentWindowForId;
    if (!activatedWindow)
        return;
    if (m_keysByWindow.contains(activatedWindow)) {
        if (promoteWindowGroup)
            activatedWindow->setProperty("parentStackedAboveDetachedChild", false);
        refreshWindowOwner(activatedWindow);
    }
    if (promoteWindowGroup)
        promoteWindowHierarchy(activatedWindow);
    else
        refreshChildrenForActivatedParent(activatedWindow, false);
}

void WindowHierarchy::promoteWindowHierarchy(QWindow *activatedWindow) {
#ifdef Q_OS_WIN
    // Activation belongs to the requested branch, not its logical root.
    // Ancestors and sibling branches may be behind another application and
    // must keep that placement. Existing descendant overlap constraints still
    // apply recursively within this branch, at any nesting depth.
    QWindow *rootWindow = activatedWindow;
    if (!rootWindow)
        return;
    // Promote from the deepest descendants upward. Each parent's existing
    // overlap rule then inserts it below its attached children and shadows.
    // The visited set also makes a malformed parent chain harmless.
    const auto windows = m_windowsByKey;
    QHash<WId, int> zOrderSnapshot;
    int zOrder = 0;
    for (HWND hwnd = GetTopWindow(nullptr); hwnd; hwnd = GetWindow(hwnd, GW_HWNDNEXT))
        zOrderSnapshot.insert(reinterpret_cast<WId>(hwnd), zOrder++);
    QSet<QWindow *> visited;
    std::function<void(QWindow *)> promoteChildren =
        [&](QWindow *parentWindow) {
            if (!parentWindow || visited.contains(parentWindow))
                return;
            visited.insert(parentWindow);
            for (auto it = windows.cbegin(); it != windows.cend(); ++it) {
                auto *childWindow = qobject_cast<QWindow *>(it.value().data());
                if (childWindow && configuredParentWindow(childWindow) == parentWindow)
                    promoteChildren(childWindow);
            }
            refreshChildrenForActivatedParent(parentWindow, true, &zOrderSnapshot);
        };
    promoteChildren(rootWindow);
#else
    Q_UNUSED(activatedWindow)
#endif
}

void WindowHierarchy::refreshWindowOwner(QWindow *window) {
    if (!window)
        return;
    QWindow *parentWindow = configuredParentWindow(window);
    const bool keepAboveParent = window->property("keepAboveParent").toBool();
    const bool parentRelationshipAttached = keepAboveParent
        && childIsMostlyInsideParent(window, parentWindow);
    window->setProperty("parentOverlapAttached", parentRelationshipAttached);
    if (parentRelationshipAttached)
        window->setProperty("parentStackedAboveDetachedChild", false);
#ifdef Q_OS_WIN
    // A native owner removes an otherwise independent window from the taskbar
    // and gives it owned-window minimize semantics. Keep the Windows windows
    // truly independent; the overlap relationship is enforced only by Z-order.
    QWindow *desiredOwner = nullptr;
#else
    QWindow *desiredOwner = parentRelationshipAttached ? parentWindow : nullptr;
#endif
    bool changed = false;
    if (window->transientParent() != desiredOwner) {
        window->setTransientParent(desiredOwner);
        changed = true;
    }
    changed = syncNativeWindowOwner(window, desiredOwner) || changed;
    if (changed)
        emit shadowSyncRequested(window);
}

void WindowHierarchy::refreshChildrenForActivatedParent(
    QWindow *parentWindow, bool promoteWindowGroup,
    const QHash<WId, int> *zOrderSnapshot) {
    if (!parentWindow)
        return;
#ifndef Q_OS_WIN
    Q_UNUSED(zOrderSnapshot)
#endif
#ifdef Q_OS_WIN
    QList<QWindow *> attachedChildren;
    QList<QWindow *> detachedChildren;
#endif
    const auto windows = m_windowsByKey;
    for (auto it = windows.cbegin(); it != windows.cend(); ++it) {
        auto *childWindow = qobject_cast<QWindow *>(it.value().data());
        if (!childWindow || configuredParentWindow(childWindow) != parentWindow)
            continue;
#ifndef Q_OS_WIN
        const bool wasAttached = childWindow->property("parentOverlapAttached").toBool();
#endif
        refreshWindowOwner(childWindow);
        const bool isAttached = childWindow->property("parentOverlapAttached").toBool();
#ifdef Q_OS_WIN
        if (!childWindow->isVisible()
            || childWindow->visibility() == QWindow::Minimized) {
            continue;
        }
        const bool isActivationBranch = m_windowsActivationAnchors.value(
            parentWindow->winId(), 0) == childWindow->winId();
        if (isAttached || isActivationBranch)
            attachedChildren.append(childWindow);
        else
            detachedChildren.append(childWindow);
#else
        const bool detachedDuringRefresh = wasAttached && !isAttached;
        const bool alreadyStacked = childWindow
                                        ->property("parentStackedAboveDetachedChild")
                                        .toBool();
        if (!isAttached && !alreadyStacked
            && (promoteWindowGroup || detachedDuringRefresh)) {
            stackNativeWindowBelow(childWindow, parentWindow);
            childWindow->setProperty("parentStackedAboveDetachedChild", true);
        }
#endif
    }
#ifdef Q_OS_WIN
    if (promoteWindowGroup && (!attachedChildren.isEmpty() || !detachedChildren.isEmpty())) {
        // Windows does not raise these independent taskbar windows as an owned
        // group. Promote attached peers in their existing order before placing
        // the parent below them, otherwise a stale child can keep the entire SP
        // group behind the application that was previously in the foreground.
        const auto originallyAbove = [zOrderSnapshot](QWindow *lhs, QWindow *rhs) {
            if (zOrderSnapshot && zOrderSnapshot->contains(lhs->winId())
                && zOrderSnapshot->contains(rhs->winId())) {
                return zOrderSnapshot->value(lhs->winId())
                    < zOrderSnapshot->value(rhs->winId());
            }
            return nativeWindowIsAbove(lhs, rhs);
        };
        std::sort(attachedChildren.begin(), attachedChildren.end(), originallyAbove);
        std::sort(detachedChildren.begin(), detachedChildren.end(), originallyAbove);
        for (auto it = attachedChildren.crbegin(); it != attachedChildren.crend(); ++it)
            (*it)->raise();
        parentWindow->raise();
        for (auto it = detachedChildren.crbegin(); it != detachedChildren.crend(); ++it)
            stackNativeWindowBelow(*it, parentWindow);
        for (auto *childWindow : attachedChildren)
            stackNativeWindowBelow(parentWindow, childWindow);
    }
#endif
}

bool WindowHierarchy::childIsMostlyInsideParent(
    const QWindow *window, const QWindow *parentWindow) {
    if (!window || !parentWindow)
        return false;
    const QRect childRect = window->geometry();
    const QRect parentRect = parentWindow->geometry();
    if (!childRect.isValid() || !parentRect.isValid())
        return true;
    if (childRect.width() > parentRect.width() || childRect.height() > parentRect.height())
        return false;
    const qint64 childArea = qint64(childRect.width()) * qint64(childRect.height());
    const QRect overlap = childRect.intersected(parentRect);
    const qint64 overlapArea = overlap.isValid()
        ? qint64(overlap.width()) * qint64(overlap.height())
        : 0;
    return childArea > 0 && overlapArea * 3 > childArea * 2;
}

