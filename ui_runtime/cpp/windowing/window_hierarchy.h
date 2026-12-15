#pragma once
#include <QAbstractNativeEventFilter>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QWindow>
#include <QVariant>
#include "imported/qt_compat.h"

// Owns logical top-level relationships only, not page creation or page data.
class WindowHierarchy final : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit WindowHierarchy(QObject *parent = nullptr);
    ~WindowHierarchy() override;
    bool registerWindow(QWindow *window, QWindow *logicalParent = nullptr);
    void unregisterWindow(QWindow *window);
    bool setNativeTopmost(QWindow *window,bool pinned);
    static bool childIsMostlyInsideParent(const QWindow *window, const QWindow *parent);
signals:
    void shadowSyncRequested(QWindow *window);
protected:
    bool eventFilter(QObject *, QEvent *) override;
    bool nativeEventFilter(const QByteArray &, void *, SpNativeEventResult *) override;
private:
    void refreshForNativeWindowId(WId, bool);
    void promoteWindowHierarchy(QWindow *);
    void refreshWindowOwner(QWindow *);
    void refreshChildrenForActivatedParent(QWindow *, bool, const QHash<WId, int> * = nullptr);
    QHash<QString, QPointer<QObject>> m_windowsByKey;
    QHash<QObject *, QString> m_keysByWindow;
    QSet<WId> m_pendingWindowsRestore;
    QSet<WId> m_pendingWindowsTopmost;
    QHash<WId, WId> m_windowsActivationAnchors;
};
