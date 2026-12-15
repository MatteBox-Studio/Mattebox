#include "linux_csd_state.h"
#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE
#include <QCoreApplication>
#include "linux_helpers.h"

LinuxCsdState::LinuxCsdState(QWindow *window,QObject *parent):QObject(parent),m_window(window){
    window->installEventFilter(this);QCoreApplication::instance()->installNativeEventFilter(this);
}
LinuxCsdState::~LinuxCsdState(){QCoreApplication::instance()->removeNativeEventFilter(this);}
qreal LinuxCsdState::effectiveDevicePixelRatio() const{return m_window?normalizedDpr(m_window->devicePixelRatio()):1.;}
bool LinuxCsdState::eventFilter(QObject *object,QEvent *event){
    if(object==m_window&&event->type()==QEvent::WindowStateChange){
        // The window manager has acknowledged the new state. Only now may
        // normal GTK extents replace the locked maximized-drag handoff.
        m_linuxSystemMoveExtentsLocked=false;
        const bool square=m_window->visibility()==QWindow::Maximized||m_window->visibility()==QWindow::FullScreen;
        const int inset=square?0:m_linuxCsdFullInset;
        setGtkFrameExtents(inset,inset,inset,inset);
    }
    return QObject::eventFilter(object,event);
}
#endif
