#pragma once
#include <QWidget>
#include <QPointer>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <QElapsedTimer>
#include <array>
#include <functional>
#include <QWKWidgets/widgetwindowagent.h>
#include "imported/native_widget_host_agent.h"

class ResizeGrowthFill;
class TitleBar;
class CornerClip;
class LinuxCsdState;
class QAction;
class QMenu;
class FramelessWindow : public QWidget {
    Q_OBJECT
public:
    explicit FramelessWindow(QWidget *logicalParent = nullptr);
    ~FramelessWindow() override;
    void setContent(QWidget *content);
    void setInitialSize(QSize preferred);
    QWidget *content() const { return m_content; }
    TitleBar *titleBar() const { return m_titleBar; }
    void setStateKey(const QString &key,QSize restoreMinimum={});
    void prepareSavedPresentationGeometry();
    void showSavedState();
    void rememberPlacement(){saveState();}
    Q_SLOT void showMaximized();
    Q_SLOT void showNormal();
    Q_SLOT void showMinimized();
    void prepareSuspension();
    void hideToTray();
    void showPreparedFromTray();
    void requestPresentationFrame();
    void toggleMaximized();
    void restoreFromMinimized();
    void toggleFullScreen();
    void setPinned(bool pinned);
    bool customChrome() const { return m_customChrome; }
    bool externalWindowShadow() const { return m_externalShadow; }
    bool nativeSystemBorder() const { return m_nativeSystemBorder; }
    int shadowInset() const;
    void registerTitleCommand(QWidget *widget);
    bool isTitleCaption(QPoint globalPosition) const;
    bool beginTitleCommandMove(QPoint pressGlobal);
    void showTitleSystemMenu(QPoint globalPosition);
    using TitleMenuFactory=std::function<QMenu *(QWidget *,QAction *,QPoint)>;
    void setTitleMenuAction(QAction *action,TitleMenuFactory factory);
    void requestResourceSettlement(){m_resourceSettlementPending=true;update();}
signals:
    void presentationAboutToSuspend();
    void windowCloseAccepted();
    void resourceSettlementReady();
protected:
    bool event(QEvent *) override;
    bool nativeEvent(const QByteArray &,void *,qintptr *) override;
    void childEvent(QChildEvent *) override;
    bool eventFilter(QObject *,QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void changeEvent(QEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void closeEvent(QCloseEvent *) override;
private:
    QPointer<CornerClip> m_cornerClip;
    QPointer<QAction> m_titleMenuAction;
    QPointer<QMenu> m_titlePopup;
    TitleMenuFactory m_titleMenuFactory;
    void ensureNativeWindow();
    void syncShell();
    void syncShadowPresentation();
    void commitPresentedFrame(QSize logicalSize,QSize nativeSize);
    void syncPresentedShadowStack();
    void rememberTitleMoveAnchor(QPointF pressGlobal);
    qreal m_titleMoveAnchorY=-1;
#ifdef Q_OS_WIN
    std::unique_ptr<ResizeGrowthFill> m_growthFill;
    void syncNativeContour();
    bool m_composedResizeOutline=false;
    bool m_growthFillVisible=false;
    bool m_nativeLiveResize=false;
    QRect m_growthProposedRect;
    void setNativeFrameFlat(bool flat);
    bool m_nativeMoveInProgress=false;
    bool m_resizingArrangedWindow=false;
    QRect m_arrangedResizeOrigin;
#endif
    void saveState();
    void applyWindowState(Qt::WindowStates state);
    void updateBodyMask();
    QWK::WidgetWindowAgent *m_agent;
    NativeWidgetHostAgent *m_native;
    TitleBar *m_titleBar;
    QWidget *m_body;
    QVBoxLayout *m_outer;
    QVBoxLayout *m_bodyLayout;
    QPointer<QWidget> m_content;
    QPointer<QWindow> m_registeredWindow;
    QPointer<QWidget> m_logicalParent;
    QString m_stateKey;
    Qt::WindowStates m_savedState = Qt::WindowNoState;
    Qt::WindowStates m_beforeFullScreen = Qt::WindowNoState;
    QRect m_normalPlacement;
    QRect m_preparationNormalGeometry;
    bool m_customChrome = true;
    bool m_externalShadow = false;
    bool m_flatNativeFrame=false;
    bool m_nativeSystemBorder = false;
    bool m_pinned = false;
    bool m_syncing = false;
    bool m_stateTransition = false;
    bool m_suspensionPrepared = false;
    bool m_presentationFrameQueued = false;
    bool m_exposureMapped = false;
    bool m_initialPlacementPending=false;
    bool m_resourceSettlementPending=false;
    bool m_resourceSettlementQueued=false;
    LinuxCsdState *m_linuxCsd=nullptr;
    QSize m_presentedSize;
    QSize m_presentedNativeSize;
    QRect m_nativeClientBeforeResize;
    QColor m_nativeResizeFill;
    QColor m_nativeResizeOutline;
    std::array<quint32,4> m_nativeResizeEdgeColors{};
    std::array<quint32,4> m_nativeResizeObservedEdgeColors{};
    std::array<quint64,12> m_nativeResizeStatistics{};
    bool m_nativeResizeStatisticsActive=false;
    bool m_nativeOutlineRepainting=false;
    int m_resizeDiagnosticMessages=0;
    QElapsedTimer m_resizeLatency;
    QElapsedTimer m_contentPaintTime;
};
