#pragma once
#include <QtGlobal>
class QWidget;
class QPainter;
class QPainterPath;
class QRegion;
class QRectF;
class QPoint;
class QEvent;
namespace PopupSurface {
// Prepare before native handle creation; Windows alpha requires frameless.
enum class Input { Interactive,Passive };
void prepare(QWidget *,Input input=Input::Interactive);
// Ancestor clipping, without subtracting opaque children from their host.
bool hasVisibleGeometry(const QWidget *);
void focusEditor(QWidget *);
void setEditorComposition(QWidget *,bool composing);
bool consumeCompositionKey(QWidget *,QEvent *);
void reconcileAnchorHover(QWidget *);
void reconcileContentHover(QWidget *,const QPoint &globalPosition);
void setNativePointerOwner(QWidget *,bool active);
void trackPointerOcclusion(QWidget *);
bool acceptsPointer(const QWidget *,const QPoint &globalPosition);
bool pointerOver(const QWidget *);
QPoint pointerPosition();
QPoint pointerPositionForEvent(QEvent *);
QPoint pointerPositionForWindowBoundary(QEvent *);
bool pointerOver(const QWidget *,const QPoint &globalPosition);
void trackHover(QWidget *);
void trackInputOutline(QWidget *);
qreal inputOutlineProgress(const QWidget *);
void paintShadow(QPainter &,const QRectF &,qreal radius,qreal strength);
// 没合成器（无合成器的 X11/Xvfb）时半透明像素没地方合成：气泡/卡片
// 外面 alpha=0 的区域在屏幕上是黑的，围着圆角一圈黑底。把窗口裁成
// 轮廓形状，轮廓外根本不属于这个窗口。有合成器/Windows 不裁，
// 阴影和透明照常。轮廓用控件自己的坐标。
void clipOutlineWithoutCompositor(QWidget *,const QPainterPath &);
void clipRegionWithoutCompositor(QWidget *,const QRegion &);
bool compositorAvailable();
}
