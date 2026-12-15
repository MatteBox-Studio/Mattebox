#pragma once

#include <QtCore/QRect>

// WM_NCCALCSIZE can carry the previous maximized rectangle after the OS has
// already cleared WS_MAXIMIZE. Retain that exact frame through the handoff;
// release it on the first actual normal rectangle, not on the style change.
class NativeClientGeometryState {
public:
    QRect constrain(const QRect &proposed, const QRect &work, bool zoomed, bool iconic)
    {
        if (zoomed && !iconic && proposed.contains(work)) {
            m_maximizedFrame = proposed;
            m_workArea = work;
        }
        if (!m_maximizedFrame.isEmpty() && proposed == m_maximizedFrame && work == m_workArea)
            return proposed.intersected(work);
        if (!iconic && !zoomed) {
            m_maximizedFrame = {};
            m_workArea = {};
        }
        return proposed;
    }
    void reset() { m_maximizedFrame = {}; m_workArea = {}; }

private:
    QRect m_maximizedFrame;
    QRect m_workArea;
};

#ifdef Q_OS_WIN
#include <windows.h>

inline void constrainMaximizedClientToWorkArea(HWND hwnd, RECT *client,
                                               NativeClientGeometryState &state)
{
    if (!client)
        return;
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
        return;
    // The OS window retains its resize frame outside rcWork; frameless content
    // must not inherit that invisible frame as usable client space.
    const QRect proposed(client->left, client->top,
                         client->right - client->left, client->bottom - client->top);
    const RECT &area = monitor.rcWork;
    const QRect work(area.left, area.top, area.right - area.left, area.bottom - area.top);
    const QRect clipped = state.constrain(proposed, work, IsZoomed(hwnd), IsIconic(hwnd));
    client->left = clipped.x();
    client->top = clipped.y();
    client->right = clipped.x() + clipped.width();
    client->bottom = clipped.y() + clipped.height();
}
#endif
