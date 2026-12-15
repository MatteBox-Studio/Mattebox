#pragma once
#include <QMargins>
#include <QSize>
#include <QString>
#include <QWindow>
#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>
Display *sharedXDisplay();
bool canUseX11Shape();
qreal normalizedDpr(qreal);
int nativeCornerRadiusPx(int, qreal);
int nativePx(int, qreal);
QSize nativeSizePx(const QSize &, qreal);
QSize x11WindowSizePx(Display *, Window);
bool dprTraceEnabled();
XRectangle makeRect(short, short, unsigned short, unsigned short);
void setGtkFrameExtentsForWindow(QWindow *, const QMargins &, qreal);
void setX11NormalWindowTypeForDesktop(QWindow *);
bool sendNetWmMoveResize(QWindow *);
#endif
// X11 合成器在不在：查 _NET_WM_CM_S<屏> 有没有人认领。没合成器时
// 半透明像素没地方合成，alpha=0 的地方在屏幕上就是黑的，圆角外
// 和悬浮提示气泡外都会露黑底，调用方要靠窗口裁形（mask）躲开。
// 声明放宏外面：frame_theme 等目标没拿到 FRAMELESS_NATIVE_HAS_X11_SHAPE
// 宏（只有 frame_windowing 有），靠宏判断的调用方会误判“有合成器”，
// 裁形永远不执行（2026-12-11 实测黑底裁不掉就是这个原因）。
// 非 X11 平台实现直接返回 true（Windows/Wayland 透明正常）。
bool x11CompositorRunning();
