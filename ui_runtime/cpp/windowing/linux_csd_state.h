#pragma once
#include <QtGlobal>
#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE
#include <QAbstractNativeEventFilter>
#include <QMargins>
#include <QObject>
#include <QPointer>
#include <QWindow>

class LinuxCsdState final : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit LinuxCsdState(QWindow *window,QObject *parent);
    ~LinuxCsdState() override;
    Q_INVOKABLE bool startSystemMove(){return startSystemMove(m_window,38);}
    bool startSystemMove(QWindow *,int shadowInset);
    void setGtkFrameExtents(int left,int top,int right,int bottom);
    bool fromMaximized() const{return m_linuxSystemMoveFromMaximized;}
    bool active() const{return m_linuxSystemMoveActive;}
signals:
    void nativeSystemMoveActiveChanged();
    void nativeSystemMoveFinished();
protected:
    bool eventFilter(QObject *,QEvent *) override;
    bool nativeEventFilter(const QByteArray &,void *,qintptr *) override;
private:
    qreal effectiveDevicePixelRatio() const;
    QPointer<QWindow> m_window;
    QMargins m_gtkFrameExtents;
    int m_linuxCsdFullInset=38;
    bool m_clientSideShadowMode=true;
    bool m_linuxSystemMoveActive=false;
    bool m_linuxSystemMoveFromMaximized=false;
    bool m_linuxSystemMoveExtentsLocked=false;
};
#endif
