// Imported by import_smoke_input.py; do not edit.
// Adaptation: explicit wheel keyboard modifiers on the same QPA stream.
// Reference SHA256: e8df34a471f47a5bc99aa455fe18e6a7d2511e8b72631c4295423ecb72cdd421
#pragma once
#include <QCoreApplication>
#include <QCursor>
#include <QScopeGuard>
#include <QPointer>
#include <QWindow>
#include <QMouseEvent>
#include <QWheelEvent>
#include <qpa/qwindowsysteminterface.h>
#include <private/qhighdpiscaling_p.h>

// Acceptance input only. QPA delivery follows QtTest's QWindow mouse route;
// it does not assign control state, invoke actions or move the desktop pointer.
// Native desktop probes retain their existing OS delivery and evidence class.
class RuntimeSmokeInput {
public:
    explicit RuntimeSmokeInput(bool native) : m_native(native) {}
    bool native() const { return m_native; }
    bool wheelPreservedSystemCursor() const { return m_wheelCursorPreserved; }
    void cursor(const QPoint &point) const {
        if (m_native) QCursor::setPos(point);
    }
    void activate(QWindow *window) {
        if (!window) return;
        if (m_native) { window->raise(); window->requestActivate(); return; }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        QWindowSystemInterface::handleFocusWindowChanged(window);
#else
        QWindowSystemInterface::handleWindowActivated(window);
#endif
        QWindowSystemInterface::handleApplicationStateChanged(Qt::ApplicationActive);
        QWindowSystemInterface::sendWindowSystemEvents(QEventLoop::ExcludeUserInputEvents);
    }
    void mouse(QWindow *window, QEvent::Type type, const QPointF &local,
               Qt::MouseButton button = Qt::NoButton, Qt::MouseButtons buttons = Qt::NoButton,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        if (!window) return;
        const auto global = window->mapToGlobal(local.toPoint());
        if (m_native) {
            QMouseEvent event(type, local, global, button, buttons, modifiers);
            QCoreApplication::sendEvent(window, &event);
            return;
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const auto nativeGlobal = QHighDpi::toNativeGlobalPosition(global, window);
#else
        const auto nativeGlobal = QHighDpi::toNativePixels(global, window);
#endif
        if (m_entered != window) {
            if (m_entered) QWindowSystemInterface::handleLeaveEvent(m_entered);
            m_entered = window;
            QWindowSystemInterface::handleEnterEvent(window,
                QHighDpi::toNativeLocalPosition(local, window), nativeGlobal);
            QWindowSystemInterface::sendWindowSystemEvents(QEventLoop::ExcludeUserInputEvents);
        }
        m_timestamp += 10;
        QWindowSystemInterface::handleMouseEvent<QWindowSystemInterface::SynchronousDelivery>(
            window, m_timestamp, QHighDpi::toNativeLocalPosition(local, window),
            nativeGlobal, buttons, button, type, modifiers);
        // Match QtTest's default click separation without sleeping or changing
        // production animation/timer behavior.
        if (type == QEvent::MouseButtonRelease) m_timestamp += 500;
    }
    bool wheel(QWindow *window, const QPointF &local, const QPoint &angleDelta,
               const QPoint &pixelDelta = {}, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        if (!window) return false;
        const auto cursorBefore = m_native ? QPoint() : QCursor::pos();
        const auto cursorObservation = qScopeGuard([this, cursorBefore] {
            if (!m_native && QCursor::pos() != cursorBefore) m_wheelCursorPreserved = false;
        });
        const auto global = window->mapToGlobal(local.toPoint());
        if (m_native) {
            QWheelEvent event(local, global, pixelDelta, angleDelta,
                Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
            event.setTimestamp(m_timestamp += 10);
            QCoreApplication::sendEvent(window, &event);
            return event.isAccepted();
        }
        // Wheel delivery must use the same QPA owner, pointer position and
        // monotonic event clock as clicks. Direct zero-timestamp QWheelEvents
        // bypass that input stream after a popup or window switch.
        mouse(window, QEvent::MouseMove, local);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const auto nativeGlobal = QHighDpi::toNativeGlobalPosition(global, window);
#else
        const auto nativeGlobal = QHighDpi::toNativePixels(global, window);
#endif
        QWindowSystemInterface::handleWheelEvent(window, m_timestamp += 10,
            QHighDpi::toNativeLocalPosition(local, window), nativeGlobal,
            pixelDelta, angleDelta, modifiers);
        // The non-template wheel QPA entry queues user input. Excluding it
        // leaves the event undelivered until an unrelated event-loop turn.
        return QWindowSystemInterface::sendWindowSystemEvents(QEventLoop::AllEvents);
    }
private:
    bool m_native;
    bool m_wheelCursorPreserved = true;
    QPointer<QWindow> m_entered;
    ulong m_timestamp = 0;
};
