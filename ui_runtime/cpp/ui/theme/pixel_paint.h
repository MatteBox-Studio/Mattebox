#pragma once
#include <QColor>
#include <QRectF>
#include <functional>
class QPainter;
class QPainterPath;
class QBrush;
class QFont;
class QString;
class QWidget;

// UI outlines use physical backing-store coordinates, including painter offset.
// Logical icon strokes and soft shadows deliberately retain their own artwork.
class QIcon;
namespace PixelPaint {
void artworkShadow(QPainter &,const QRectF &,const QIcon &);
void perspectiveHighlight(QPainter &,const QRectF &,qreal radius,const QPointF &position,
                          QColor tint={},qreal reach=1.5,qreal horizontalStretch=1.);
int centeredGlyphShift(const QWidget *owner,QChar glyph,qreal nativeBaseline);
int centeredGlyphShift(const QWidget *owner,QChar glyph,qreal nativeBaseline,const QRectF &line,const QFont &font);
void activitySweep(QPainter &,const QRectF &,qreal radius,const QColor &carrier,qreal phase,qreal ratio=.48,qreal minimumWidth=32);
enum class ButtonMaterial { Flat, Glass, ClearGlass };
inline bool isGlassMaterial(ButtonMaterial material){return material==ButtonMaterial::Glass||material==ButtonMaterial::ClearGlass;}
struct ButtonState {
    bool enabled=true, hovered=false, pressed=false, selected=false, emphasized=false;
};
QColor glassButton(QPainter &,const QRectF &,qreal radius,const QColor &accent,const ButtonState &,
                   ButtonMaterial material=ButtonMaterial::Glass);
qint64 materialCacheBytes();
qreal materialRadius(const QRectF &,qreal flatRadius,ButtonMaterial);
QRectF containedSurfacePixels(const QPainter &,const QRectF &);
QRectF alignedWidgetBounds(const QWidget *,const QRectF &);
void clipToPhysicalEdge(QPainter &,const QRectF &,Qt::Edge);
enum class BoundsMode { Contained, WidgetClip };
void outlinedPath(QPainter &,const QPainterPath &,const QColor &fill,const QColor &outline);
void outlinedPath(QPainter &,const QPainterPath &fillPath,const QPainterPath &edgePath,const QColor &fill,const QColor &outline);
void roundedSurface(QPainter &,const QRectF &,qreal radius,const QColor &fill,
                    const QColor &outline=Qt::transparent);
void roundedSurfaceBrush(QPainter &,const QRectF &,qreal radius,const QBrush &fill,
                         const QColor &outline=Qt::transparent,
                         BoundsMode mode=BoundsMode::Contained);
void separator(QPainter &,QPointF start,QPointF end,const QColor &);
// 直线（1px 发丝线之外的实线，如擦除竖线、时间轴入/出点线、播放头）：
// 横/竖线按物理像素填矩形，不用画笔配方；斜线才在内部用画笔兜底。
// 页面不准自己写 QPen/drawLine，统一走这里。
void line(QPainter &,QPointF start,QPointF end,const QColor &,qreal width=1);
// 虚线路径（套索预览线）：画笔配方只留在这里，页面只传路径和颜色。
void dashedPath(QPainter &,const QPainterPath &,const QColor &,qreal width=1);
void edgeFade(QPainter &,const QRectF &,bool down,const std::function<void(QPainter &,const QRectF &)> &background,bool stronger=false);
void edgeFade(QPainter &,const QRectF &,Qt::Orientation,bool increasing,const std::function<void(QPainter &,const QRectF &)> &,bool stronger=false);
QRectF circleSurface(QPainter &,const QRectF &,const QColor &fill,const QColor &outline);
QRectF circleSurfaceBrush(QPainter &,const QRectF &,const QBrush &fill,const QBrush &outline);
void statusCircle(QPainter &,const QRectF &,qreal ringWidth,const QColor &fill,const QColor &ring);
void clipCircle(QPainter &,const QRectF &);
void clipRounded(QPainter &,const QRectF &,qreal radius);
void checkIndicator(QPainter &,const QRectF &,qreal radius,bool checked,
                    const QColor &fill,const QColor &outline,const QColor &glyph);
enum class CheckGlyphKind { Indicator, Command };
void checkGlyph(QPainter &,const QRectF &,const QColor &,CheckGlyphKind kind=CheckGlyphKind::Indicator);
void chevron(QPainter &,const QRectF &,Qt::ArrowType,const QColor &);
enum class RowSpacing { File, Menu, Control, Record };
void menuRow(QPainter &,const QRectF &,bool selected,bool hovered,RowSpacing spacing=RowSpacing::File);
void menuCheck(QPainter &,const QRectF &slot,const QRectF &textBounds,
               const QFont &,const QString &,bool enabled=true,bool checked=true);
// Logical-width rings belong to interactive artwork rather than UI hairlines.
void artworkRing(QPainter &,QPointF center,qreal radius,qreal width,const QColor &);
}
