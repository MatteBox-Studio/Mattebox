#pragma once
class QWindow;
bool nativeShadowTargetReady(QWindow *);
#ifdef FRAMELESS_NATIVE_HAS_XRENDER
#include <QSize>
struct _XDisplay;
struct _XImage;
void uploadX11ShadowSurface(_XDisplay *,unsigned long,_XImage *,const QSize &,int depth);
void configureX11ShadowRole(_XDisplay *,unsigned long shadow,unsigned long target);
#endif
