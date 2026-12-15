#pragma once

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QRect>
#include <QtCore/QSize>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtCore/QVariantAnimation>
#include <QtCore/QAbstractNativeEventFilter>
#include <QtGui/QImage>
#include <QtGui/QColor>
#include <QtGui/QWindow>
#include <memory>
class NativeShadowBitmap;

#include "qt_compat.h"

class ExternalShadowController : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    explicit ExternalShadowController(QObject *parent = nullptr);
    ~ExternalShadowController() override;

    Q_INVOKABLE void registerShadowWindow(QObject *shadowWindow, QObject *targetWindow, int shadowMargin = 0);
    Q_INVOKABLE void stackShadowBehind(QObject *shadowWindow, QObject *targetWindow, int shadowMargin = 0);
    Q_INVOKABLE void syncShadowWindow(QObject *shadowWindow, QObject *targetWindow, int shadowMargin);
    Q_INVOKABLE void stackShadowOnly(QObject *shadowWindow, QObject *targetWindow);
    Q_INVOKABLE void setNativeShadow(QObject *targetWindow, bool enabled, const QUrl &assetUrl, int shadowMargin, qreal opacity, int cornerRadius, const QColor &centerColor = QColor());
    Q_INVOKABLE void syncNativeShadow(QObject *targetWindow);
    void contractNativeShadowToCommittedBounds(QObject *targetWindow);
    void syncNativeShadowPosition(QObject *targetWindow);
    void stackNativeShadow(QObject *targetWindow);
    Q_INVOKABLE void shrinkNativeShadowBitmap(QObject *targetWindow);
    Q_INVOKABLE void setNativeShadowSyncSuspended(QObject *targetWindow, bool suspended);
    Q_INVOKABLE void setNativeShadowPresentationOpacity(QObject *targetWindow, qreal opacity);
    Q_INVOKABLE void fadeOutNativeShadow(QObject *targetWindow);
    Q_INVOKABLE void destroyNativeShadow(QObject *targetWindow);
    Q_INVOKABLE void setNativeShadowForHwnd(const QString &targetHwnd, bool enabled, const QUrl &assetUrl, int shadowMargin, qreal opacity, int cornerRadius, const QColor &centerColor = QColor());
    Q_INVOKABLE void syncNativeShadowForHwnd(const QString &targetHwnd);
    Q_INVOKABLE void fadeOutNativeShadowForHwnd(const QString &targetHwnd);
    Q_INVOKABLE void destroyNativeShadowForHwnd(const QString &targetHwnd);
    Q_INVOKABLE bool isSnappedHwnd(const QString &targetHwnd) const;
    Q_INVOKABLE bool isSnapped(QObject *window) const;

    bool nativeEventFilter(const QByteArray &eventType, void *message, SpNativeEventResult *result) override;

private:
    friend class ExternalShadowFadeTest;
    struct NativeShadowState {
        QPointer<QWindow> target;
        quintptr targetHwnd = 0;
        quintptr shadowHwnd = 0;
        QUrl assetUrl;
        QImage source;
        QRect lastTargetRect;
        QRect lastShadowRect;
        QSize lastBitmapSize;
        QSize cachedBitmapSize;
        struct CommittedRaster {
            QImage source;
            QSize size;
            int margin = 0, padding = 0, overlap = 0;
            qreal opacity = 1.0;
        } committedRaster;
        std::shared_ptr<NativeShadowBitmap> bitmapOwner;
        // Non-owning aliases exist only during an active submission lease.
        quintptr cachedBitmap = 0;
        void *cachedBitmapBits = nullptr;
        int margin = 0;
        qreal opacity = 1.0;
        qreal presentationOpacity = 1.0;
        int cornerRadius = 0;
        QColor centerColor;
        bool enabled = false;
        bool shown = false;
        bool inSizeMove = false;
        bool sizing = false;
        int sizingEdge = 0;
        bool everShown = false;
        QPointer<QVariantAnimation> fadeAnimation;
        bool openingFadeScheduled = false;
        qreal openingOpacityScale = 1.0;
        bool hidingFadeScheduled = false;
        bool hidingForTargetVisibility = false;
        qreal hidingOpacityScale = 1.0;
        bool hiddenForMinimize = false;
        bool syncSuspended = false;
    };

    static QWindow *asWindow(QObject *object);
    static quintptr parseHwnd(const QString &value);
    static WId nativeTargetId(const NativeShadowState &state);
    static QRect nativeWindowRect(QWindow *window);
    static QRect nativeTargetRect(WId targetId);
    static QRect nativeWorkAreaForRect(const QRect &rect);
    static bool rectLooksSnapped(const QRect &rect, const QRect &workArea);
    void ensureNativeEventFilter();
    void syncRegisteredShadow(WId targetId, bool stackBehind);
    void applyShadowWindowStyles(QWindow *shadowWindow) const;
    void syncShadow(QWindow *shadowWindow, QWindow *targetWindow, int shadowMargin, bool stackBehind);
    void stackShadow(QWindow *shadowWindow, QWindow *targetWindow) const;
    void syncNativeRegisteredShadow(WId targetId, bool stackBehind, bool forceRepaint = false);
    void syncNativeRegisteredShadow(WId targetId, const QRect &targetRect, bool stackBehind, bool forceRepaint);
    void hideNativeShadow(NativeShadowState &state);
    void hideNativeShadowForMinimize(NativeShadowState &state);
    void destroyNativeShadowState(NativeShadowState &state);
    bool ensureNativeShadowWindow(NativeShadowState &state);
    bool loadNativeShadowAsset(NativeShadowState &state, const QUrl &assetUrl);
    bool ensureNativeShadowBitmap(NativeShadowState &state, const QSize &minimumSize, const QSize &allocationSize = {});
    bool shouldShowNativeShadow(const NativeShadowState &state) const;
    QImage renderNativeShadowBitmap(const NativeShadowState &state, const QSize &size, int marginPx, int outerPaddingPx, int innerOverlapPx, qreal opacityScale = 1.0, QImage storage = {}) const;
    void updateNativeShadowBitmap(NativeShadowState &state, const QRect &targetRect, bool stackBehind, bool forceRepaint);
    void presentCachedNativeShadow(NativeShadowState &state);
    void retireIdleShadowWorkspace();
    void stopNativeShadowFade(NativeShadowState &state);
    void startNativeShadowFade(WId targetId, bool opening);
    void startHidingFade(WId targetId, bool automatic = false);
    static QRect nativeTargetRect(QWindow *window);
    static int dpiScaled(int value, QWindow *window);
    static int dpiScaled(int value, WId targetId);

    QHash<WId, QPointer<QWindow>> m_targetById;
    QHash<WId, QPointer<QWindow>> m_shadowByTarget;
    QHash<WId, int> m_marginByTarget;
    QHash<WId, QRect> m_lastShadowGeometryByTarget;
    QHash<WId, NativeShadowState> m_nativeShadowByTarget;
    std::shared_ptr<NativeShadowBitmap> m_shadowWorkspace;
    bool m_nativeEventFilterInstalled = false;
};


