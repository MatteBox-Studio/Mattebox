#include "x11_shadow_surface.h"
#include <QWindow>

bool nativeShadowTargetReady(QWindow *target){
#ifdef FRAMELESS_NATIVE_HAS_XRENDER
    return !target||(target->isVisible()&&target->isExposed());
#else
    Q_UNUSED(target)
    return true;
#endif
}

#ifdef FRAMELESS_NATIVE_HAS_XRENDER
#include <X11/Xlib.h>
void configureX11ShadowRole(Display *display,Window shadow,Window target){
    XWindowAttributes attributes={};
    if(!XGetWindowAttributes(display,target,&attributes))return;
    XSetWindowAttributes settings={};settings.override_redirect=attributes.override_redirect;
    XChangeWindowAttributes(display,shadow,CWOverrideRedirect,&settings);
}
void uploadX11ShadowSurface(Display *display,Window window,XImage *image,const QSize &size,int depth){
    // Direct window drawing can be discarded on map, reparent or exposure.
    // The server retains this background reference after our local ID is freed,
    // and releases it on replacement or window destruction. No CPU cache remains.
    const Pixmap backing=XCreatePixmap(display,window,unsigned(size.width()),unsigned(size.height()),unsigned(depth));
    const GC gc=XCreateGC(display,backing,0,nullptr);
    XPutImage(display,backing,gc,image,0,0,0,0,unsigned(size.width()),unsigned(size.height()));
    XSetWindowBackgroundPixmap(display,window,backing);
    XClearWindow(display,window);
    XFreeGC(display,gc);
    XFreePixmap(display,backing);
}
#endif
