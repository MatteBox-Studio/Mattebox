#include "window_hierarchy.h"
#include <QCoreApplication>
#include <QUuid>
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

WindowHierarchy::WindowHierarchy(QObject *parent) : QObject(parent) {
    QCoreApplication::instance()->installNativeEventFilter(this);
}
WindowHierarchy::~WindowHierarchy() {
    if (QCoreApplication::instance())
        QCoreApplication::instance()->removeNativeEventFilter(this);
}
bool WindowHierarchy::registerWindow(QWindow *window, QWindow *parent) {
    if (!window || window == parent)
        return false;
    QSet<QWindow *> visited;
    for (auto *p = parent; p; p = qobject_cast<QWindow *>(qvariant_cast<QObject *>(p->property("parentWindow")))) {
        if (p == window || visited.contains(p))
            return false;
        visited.insert(p);
    }
    if (m_keysByWindow.contains(window))
        return false;
    const auto key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_keysByWindow.insert(window, key);
    m_windowsByKey.insert(key, window);
    window->setProperty("parentWindow", QVariant::fromValue(static_cast<QObject *>(parent)));
    window->setProperty("keepAboveParent", parent != nullptr);
#ifndef Q_OS_WIN
    // Publish the transient hint before the first native creation on Linux.
    if (parent)
        window->setTransientParent(parent);
#endif
    window->installEventFilter(this);
    if (parent) {
        connect(parent, &QObject::destroyed, window, [window] {
            window->setProperty("parentWindow", QVariant::fromValue(static_cast<QObject *>(nullptr)));
            window->setProperty("keepAboveParent", false);
            window->setTransientParent(nullptr);
        });
    }
    connect(window, &QObject::destroyed, this, [this, window] { unregisterWindow(window); });
    return true;
}
void WindowHierarchy::unregisterWindow(QWindow *window) {
    const auto key = m_keysByWindow.take(window);
    m_windowsByKey.remove(key);
}
bool WindowHierarchy::setNativeTopmost(QWindow *window,bool pinned){
#ifdef Q_OS_WIN
    if(!window)return false;
    const WId id=window->winId();const bool nested=m_pendingWindowsTopmost.contains(id);
    m_pendingWindowsTopmost.insert(id);
    const auto restore=qScopeGuard([&]{if(!nested)m_pendingWindowsTopmost.remove(id);});
    return SetWindowPos(reinterpret_cast<HWND>(id),pinned?HWND_TOPMOST:HWND_NOTOPMOST,
        0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
#else
    Q_UNUSED(window) Q_UNUSED(pinned)
    return false;
#endif
}
