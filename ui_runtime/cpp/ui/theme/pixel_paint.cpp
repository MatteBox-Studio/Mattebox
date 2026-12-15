#include "pixel_paint.h"
#include <QPainterPath>
#include "theme.h"
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QCache>
#include <QIcon>
#include <QWidget>
#include <limits>
#include <cmath>

void PixelPaint::edgeFade(QPainter &painter,const QRectF &bounds,bool down,const std::function<void(QPainter &,const QRectF &)> &background,bool stronger){
    edgeFade(painter,bounds,Qt::Vertical,down,background,stronger);
}
void PixelPaint::edgeFade(QPainter &painter,const QRectF &bounds,Qt::Orientation axis,bool increasing,const std::function<void(QPainter &,const QRectF &)> &background,bool stronger){
    if(bounds.isEmpty())return;
    const bool horizontal=axis==Qt::Horizontal;
    const int steps=qMax(2,qCeil((horizontal?bounds.width():bounds.height())*painter.device()->devicePixelRatioF()));
    const qreal opacity=painter.opacity(),extent=(horizontal?bounds.width():bounds.height())/steps;
    for(int row=0;row<steps;++row){
        const QRectF stripe=horizontal?QRectF(bounds.left()+row*extent,bounds.top(),extent,bounds.height()):QRectF(bounds.left(),bounds.top()+row*extent,bounds.width(),extent);
        painter.save();painter.setClipRect(stripe,Qt::IntersectClip);
        const qreal weight=qreal(row)/(steps-1),alpha=increasing?weight:1.-weight;
        painter.setOpacity(opacity*(stronger?1.-(1.-alpha)*(1.-alpha):alpha));
        background(painter,stripe);painter.restore();
    }
}

namespace {
qreal glyphInkCenter(const QFont &font,QChar glyph,qreal dpr,int dpi,qreal nativeBaseline){
    // Cache only optical metrics. The temporary generic glyph image is released.
    static QCache<QString,qreal> centers(64);
    const qreal phase=nativeBaseline*dpr-std::floor(nativeBaseline*dpr);
    const QString key=font.key()+QString(":%1:%2:%3:%4").arg(glyph.unicode()).arg(dpr).arg(dpi).arg(phase);
    if(auto *cached=centers.object(key))return *cached;
    const QFontMetrics metrics(font);const int pad=metrics.height();
    QImage image(QSize(qCeil((metrics.horizontalAdvance(glyph)+2*pad)*dpr),qCeil(4*pad*dpr)),QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
    const qreal baseline=(qCeil((pad+metrics.ascent())*dpr)+phase)/dpr;
    {QPainter painter(&image);painter.setFont(font);painter.setPen(Qt::white);painter.drawText(QPointF(pad,baseline),QString(glyph));}
    int top=image.height(),bottom=-1;
    for(int y=0;y<image.height();++y){
        const auto *pixels=reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for(int x=0;x<image.width();++x)if(qAlpha(pixels[x])>16){top=qMin(top,y);bottom=qMax(bottom,y);}
    }
    const qreal center=bottom<top?0:(top+bottom+1)/(2*dpr)-baseline;
    centers.insert(key,new qreal(center));return center;
}
QRectF alignedBounds(const QTransform &transform,const QRectF &bounds,PixelPaint::BoundsMode mode){
    const QRectF pixels=transform.mapRect(bounds);
    // Match Qt's rectangular widget/opaque-child clip. Inward floor/ceil can
    // move a hairline into an opaque child's excluded region at fractional DPI.
    if(mode==PixelPaint::BoundsMode::WidgetClip)
        return QRectF(QPointF(qRound(pixels.left()),qRound(pixels.top())),
                      QPointF(qRound(pixels.right()),qRound(pixels.bottom())));
    return QRectF(QPointF(std::ceil(pixels.left()-1e-6),std::ceil(pixels.top()-1e-6)),
                  QPointF(std::floor(pixels.right()+1e-6),std::floor(pixels.bottom()+1e-6)));
}
}
QRectF PixelPaint::containedSurfacePixels(const QPainter &p,const QRectF &bounds){
    return alignedBounds(p.deviceTransform(),bounds,BoundsMode::Contained);
}
QRectF PixelPaint::alignedWidgetBounds(const QWidget *widget,const QRectF &bounds){
    const qreal ratio=widget->devicePixelRatioF();const QPoint origin=widget->mapTo(widget->window(),QPoint());
    QTransform transform;transform.scale(ratio,ratio);transform.translate(origin.x(),origin.y());
    return transform.inverted().mapRect(alignedBounds(transform,bounds,BoundsMode::WidgetClip));
}
void PixelPaint::clipToPhysicalEdge(QPainter &p,const QRectF &bounds,Qt::Edge edge){
    const auto transform=p.deviceTransform();bool valid=false;const auto inverse=transform.inverted(&valid);if(!valid)return;
    auto band=alignedBounds(transform,bounds,BoundsMode::WidgetClip);
    if(edge==Qt::TopEdge)band.setHeight(qMin(qreal(1),band.height()));
    else if(edge==Qt::BottomEdge)band.setTop(qMax(band.top(),band.bottom()-1));
    else if(edge==Qt::LeftEdge)band.setWidth(qMin(qreal(1),band.width()));
    else band.setLeft(qMax(band.left(),band.right()-1));
    p.setClipRect(inverse.mapRect(band),Qt::IntersectClip);
}
int PixelPaint::centeredGlyphShift(const QWidget *owner,QChar glyph,qreal baseline){
    const qreal dpr=owner->devicePixelRatioF();
    const int origin=owner->mapTo(owner->window(),QPoint()).y();
    const auto center=[&](int shift){return baseline-shift+
        glyphInkCenter(owner->font(),glyph,dpr,owner->logicalDpiY(),origin+baseline-shift);};
    const qreal delta=center(0)-owner->height()/2.;
    qreal best=std::numeric_limits<qreal>::max();int result=0;
    // Integer text margins choose the closest physical glyph-raster phase.
    for(int shift=qFloor(delta)-1;shift<=qCeil(delta)+1;++shift){
        const qreal error=qAbs(center(shift)-owner->height()/2.);
        if(error<best){best=error;result=shift;}
    }
    return result;
}
int PixelPaint::centeredGlyphShift(const QWidget *owner,QChar glyph,qreal baseline,const QRectF &line,const QFont &font){
    const qreal dpr=owner->devicePixelRatioF();
    const int origin=owner->mapTo(owner->window(),QPoint()).y();
    const auto center=[&](int shift){return baseline-shift+
        glyphInkCenter(font,glyph,dpr,owner->logicalDpiY(),origin+baseline-shift);};
    const qreal delta=center(0)-line.center().y();
    qreal best=std::numeric_limits<qreal>::max();int result=0;
    // Integer text margins choose the closest physical glyph-raster phase.
    for(int shift=qFloor(delta)-1;shift<=qCeil(delta)+1;++shift){
        const qreal error=qAbs(center(shift)-line.center().y());
        if(error<best){best=error;result=shift;}
    }
    return result;
}
qreal PixelPaint::materialRadius(const QRectF &bounds,qreal flatRadius,ButtonMaterial material){
    const qreal side=qMin(bounds.width(),bounds.height());
    return isGlassMaterial(material)?qMin(side/2,qMax(flatRadius,side*.23)):flatRadius;
}
void PixelPaint::menuRow(QPainter &p,const QRectF &bounds,bool selected,bool hovered,RowSpacing spacing){
    if(!selected&&!hovered)return;
    if(spacing==RowSpacing::Record){
        const auto transform=p.deviceTransform();bool valid=false;const auto inverse=transform.inverted(&valid);if(!valid)return;
        auto physical=alignedBounds(transform,bounds,BoundsMode::WidgetClip);
        const int gap=qMax(2,qRound(2*std::hypot(transform.m21(),transform.m22())));
        physical.adjust(0,gap/2,0,-(gap-gap/2));
        roundedSurfaceBrush(p,inverse.mapRect(physical),Theme::surfaceRadius(),QBrush(selected?Theme::selection:Theme::rowHoverColor()),Qt::transparent,BoundsMode::WidgetClip);return;
    }
    if(spacing==RowSpacing::Control){
        roundedSurfaceBrush(p,bounds.adjusted(Theme::dp(2),Theme::dp(2),-Theme::dp(2),-Theme::dp(2)),Theme::actionRadius(),
            QBrush(selected?Theme::selection:Theme::rowHoverColor()),Qt::transparent,BoundsMode::Contained);return;
    }
    const auto transform=p.deviceTransform();bool valid=false;const auto inverse=transform.inverted(&valid);
    if(!valid)return;
    // File rows allocate one fixed physical gap instead of rounding each edge.
    // Menu rows already receive their host's inset bounds.
    auto physical=alignedBounds(transform,bounds,BoundsMode::WidgetClip);
    const int horizontal=spacing==RowSpacing::Menu?0:qMax(2,qRound(2*std::hypot(transform.m11(),transform.m12())));
    const int vertical=spacing==RowSpacing::Menu?0:qMax(2,qRound(2*std::hypot(transform.m21(),transform.m22())));
    physical.adjust(horizontal/2,vertical/2,-(horizontal-horizontal/2),-(vertical-vertical/2));
    const auto hoverFill=spacing==RowSpacing::Menu?Theme::hover:Theme::rowHoverColor();
    roundedSurfaceBrush(p,inverse.mapRect(physical),Theme::surfaceRadius(),
        QBrush(selected?Theme::selection:hoverFill),Qt::transparent,BoundsMode::WidgetClip);
}
void PixelPaint::menuCheck(QPainter &p,const QRectF &slot,const QRectF &textBounds,
                          const QFont &font,const QString &text,bool enabled,bool checked){
    const qreal side=qMax(qreal(0),qMin(qreal(Theme::menuCheckDiameter()),qMin(slot.width(),slot.height())-2*Theme::dp(2)));
    const QFontMetricsF metrics(font,p.device());const auto ink=metrics.tightBoundingRect(text.section('\t',0,0));
    const qreal baseline=textBounds.top()+(textBounds.height()-metrics.height())/2+metrics.ascent();
    const QPointF center(slot.center().x(),text.isEmpty()?slot.center().y():baseline+ink.center().y());
    const QRectF bounds(center-QPointF(side/2,side/2),QSizeF(side,side));
    p.save();p.setRenderHint(QPainter::Antialiasing);
    if(!enabled)p.setOpacity(p.opacity()*.42);
    checkIndicator(p,bounds,side/2,checked,checked?QColor("#0078d4"):QColor(Qt::transparent),
        checked?QColor("#0078d4"):Theme::text,Qt::white);p.restore();
}
void PixelPaint::clipCircle(QPainter &p,const QRectF &bounds){
    // Qt rasterizes the clip using the current geometry hint, not the image filtering hint.
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.addEllipse(bounds);
    p.setClipPath(path,Qt::IntersectClip);
}
void PixelPaint::clipRounded(QPainter &p,const QRectF &bounds,qreal radius){QPainterPath path;path.addRoundedRect(bounds,radius,radius);p.setClipPath(path,Qt::IntersectClip);}
void PixelPaint::statusCircle(QPainter &p,const QRectF &bounds,qreal ringWidth,const QColor &fill,const QColor &ring){
    const auto transform=p.deviceTransform();bool valid=false;const auto inverse=transform.inverted(&valid);if(!valid)return;
    const auto physical=transform.mapRect(bounds);const qreal side=qRound(qMin(physical.width(),physical.height()));
    const QRectF outer(qRound(physical.center().x()-side/2),qRound(physical.center().y()-side/2),side,side);
    const qreal width=qMax(1.,std::round(ringWidth*std::hypot(transform.m11(),transform.m12())));
    QPainterPath outside;outside.addEllipse(outer);QPainterPath inside;inside.addEllipse(outer.adjusted(width,width,-width,-width));
    p.save();p.setRenderHint(QPainter::Antialiasing);p.fillPath(inverse.map(outside),ring);p.fillPath(inverse.map(inside),fill);p.restore();
}
QRectF PixelPaint::circleSurface(QPainter &p,const QRectF &bounds,const QColor &fill,const QColor &outline){
        return circleSurfaceBrush(p,bounds,QBrush(fill),outline.alpha()&&outline!=fill?QBrush(outline):QBrush());
}
QRectF PixelPaint::circleSurfaceBrush(QPainter &p,const QRectF &bounds,const QBrush &fill,const QBrush &outline){
        const auto transform=p.deviceTransform();bool valid=false;const auto inverse=transform.inverted(&valid);
        if(!valid)return {};
        const auto physical=transform.mapRect(bounds);const qreal side=std::floor(qMin(physical.width(),physical.height()));
        const QRectF circle(qRound(physical.center().x()-side/2.),qRound(physical.center().y()-side/2.),side,side);
        QPainterPath shape;shape.addEllipse(circle);p.save();p.setRenderHint(QPainter::Antialiasing);
        p.fillPath(inverse.map(shape),fill);
        if(outline.style()!=Qt::NoBrush){
            QPainterPath ring=shape;ring.setFillRule(Qt::OddEvenFill);ring.addEllipse(circle.adjusted(1,1,-1,-1));
            p.fillPath(inverse.map(ring),outline);
        }
        p.restore();return inverse.mapRect(circle);
}
void PixelPaint::checkIndicator(QPainter &p,const QRectF &bounds,qreal radius,bool checked,
                                const QColor &fill,const QColor &outline,const QColor &glyph){
    QRectF artwork=bounds;
    if(radius>=qMin(bounds.width(),bounds.height())/2.)artwork=circleSurface(p,bounds,fill,outline);
    else roundedSurface(p,bounds,radius,fill,outline);
    if(checked)checkGlyph(p,artwork,glyph);
}
void PixelPaint::checkGlyph(QPainter &p,const QRectF &bounds,const QColor &color,CheckGlyphKind kind){
    p.save();p.translate(bounds.center());const qreal scale=qMin(bounds.width(),bounds.height())/20.;p.scale(scale,scale);
    p.setRenderHint(QPainter::Antialiasing);p.setBrush(Qt::NoBrush);
    const bool command=kind==CheckGlyphKind::Command;
    p.setPen(QPen(color,command?1.4:1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    const qreal extent=command?1.4:1.;
    QPainterPath path;path.moveTo(-5*extent,0);path.lineTo(-extent,3*extent);path.lineTo(5*extent,-4*extent);p.drawPath(path);p.restore();
}
void PixelPaint::outlinedPath(QPainter &p,const QPainterPath &path,const QColor &fill,const QColor &outline){outlinedPath(p,path,path,fill,outline);}
void PixelPaint::outlinedPath(QPainter &p,const QPainterPath &path,const QPainterPath &edgePath,const QColor &fill,const QColor &outline){
    const auto transform=p.deviceTransform();bool ok=false;const auto inverse=transform.inverted(&ok);
    if(!ok)return;
    p.save();p.setRenderHint(QPainter::Antialiasing);p.fillPath(path,fill);
    if(outline.alpha()||p.compositionMode()!=QPainter::CompositionMode_SourceOver){
        const auto physical=transform.map(path);const auto physicalEdge=&path==&edgePath?physical:transform.map(edgePath);
        QPainterPathStroker stroker;stroker.setWidth(2);stroker.setJoinStyle(Qt::RoundJoin);
        p.fillPath(inverse.map(stroker.createStroke(physicalEdge).intersected(physical)),outline);
    }p.restore();
}
void PixelPaint::roundedSurface(QPainter &p,const QRectF &bounds,qreal radius,
                               const QColor &fill,const QColor &outline){
    roundedSurfaceBrush(p,bounds,radius,fill.alpha()?QBrush(fill):QBrush(Qt::NoBrush),outline);
}
void PixelPaint::roundedSurfaceBrush(QPainter &p,const QRectF &bounds,qreal radius,
                                    const QBrush &fill,const QColor &outline,BoundsMode mode){
    const QTransform transform=p.deviceTransform();
    bool invertible=false;const auto inverse=transform.inverted(&invertible);
    if(!invertible||bounds.isEmpty())return;
    const QRectF outer=alignedBounds(transform,bounds,mode);
    if(outer.isEmpty())return;
    const qreal rx=qMin(outer.width()/2,qMax(0.,radius*std::hypot(transform.m11(),transform.m12())));
    const qreal ry=qMin(outer.height()/2,qMax(0.,radius*std::hypot(transform.m21(),transform.m22())));
    QPainterPath shape;shape.addRoundedRect(outer,rx,ry);
    p.save();p.setRenderHint(QPainter::Antialiasing);
    if(fill.style()==Qt::TexturePattern)p.setRenderHint(QPainter::SmoothPixmapTransform);
    if(fill.style()!=Qt::NoBrush)p.fillPath(inverse.map(shape),fill);
    if(outline.alpha()){
        QPainterPath ring=shape;ring.setFillRule(Qt::OddEvenFill);
        const QRectF inner=outer.adjusted(1,1,-1,-1);
        if(!inner.isEmpty())ring.addRoundedRect(inner,qMax(0.,rx-1),qMax(0.,ry-1));
        p.fillPath(inverse.map(ring),outline);
    }
    p.restore();
}
void PixelPaint::separator(QPainter &p,QPointF start,QPointF end,const QColor &color){
    const auto transform=p.deviceTransform();bool invertible=false;
    const auto inverse=transform.inverted(&invertible);if(!invertible)return;
    const QPointF a=transform.map(start),b=transform.map(end);
    QRectF physical;
    if(qFuzzyCompare(a.y()+1,b.y()+1))
        physical=QRectF(qRound(qMin(a.x(),b.x())),qRound(a.y()),qRound(std::abs(b.x()-a.x())),1);
    else if(qFuzzyCompare(a.x()+1,b.x()+1))
        physical=QRectF(qRound(a.x()),qRound(qMin(a.y(),b.y())),1,qRound(std::abs(b.y()-a.y())));
    else return;
    // A hairline at a one-DIP widget's centre can round outside its clip.
    QRectF viewport=transform.mapRect(QRectF(p.viewport()));
    if(p.hasClipping())viewport=viewport.intersected(transform.mapRect(p.clipBoundingRect()));
    if(viewport.isEmpty())return;
    // Only rounding at the actual boundary may snap inward. Offscreen geometry
    // must stay offscreen instead of becoming a persistent viewport-edge line.
    const bool horizontal=qFuzzyCompare(a.y()+1,b.y()+1);
    const qreal axis=horizontal?a.y():a.x();
    const qreal begin=horizontal?viewport.top():viewport.left();
    const qreal endAxis=horizontal?viewport.bottom():viewport.right();
    if(axis<begin-.5||axis>endAxis+.5)return;
    const auto clippedAxis=[](qreal value,qreal begin,qreal end){
        // Match Qt's rasterized rectangular clip, rather than shrinking it a
        // second time. Inward ceil/floor can remove a one-pixel clip entirely.
        const qreal first=qRound(begin);
        const qreal last=qMax(first,qreal(qRound(end)-1));
        return qBound(first,value,last);
    };
    if(qFuzzyCompare(a.y()+1,b.y()+1))
        physical.moveTop(clippedAxis(physical.top(),viewport.top(),viewport.bottom()));
    else
        physical.moveLeft(clippedAxis(physical.left(),viewport.left(),viewport.right()));
    p.save();p.setRenderHint(QPainter::Antialiasing,false);
    p.fillRect(inverse.mapRect(physical),color);p.restore();
}
void PixelPaint::line(QPainter &p,QPointF start,QPointF end,const QColor &color,qreal width){
    const auto transform=p.deviceTransform();bool invertible=false;
    const auto inverse=transform.inverted(&invertible);if(!invertible)return;
    const QPointF a=transform.map(start),b=transform.map(end);
    const qreal scale=std::hypot(transform.m11(),transform.m12());
    const qreal w=qMax<qreal>(1.,qRound(width*scale));
    QRectF physical;
    if(qFuzzyCompare(a.y()+1,b.y()+1))
        physical=QRectF(qRound(qMin(a.x(),b.x())),qRound(a.y()-w/2),
                        qRound(std::abs(b.x()-a.x())),w);
    else if(qFuzzyCompare(a.x()+1,b.x()+1))
        physical=QRectF(qRound(a.x()-w/2),qRound(qMin(a.y(),b.y())),
                        w,qRound(std::abs(b.y()-a.y())));
    else {
        // 斜线：页面里没有斜线，这里只作兜底（画笔配方只留在这里）。
        p.save();p.setPen(QPen(color,width));p.drawLine(start,end);p.restore();
        return;
    }
    p.save();p.setRenderHint(QPainter::Antialiasing,false);
    p.fillRect(inverse.mapRect(physical),color);p.restore();
}
void PixelPaint::dashedPath(QPainter &p,const QPainterPath &path,const QColor &color,qreal width){
    p.save();p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color,width,Qt::DashLine));p.setBrush(Qt::NoBrush);
    p.drawPath(path);p.restore();
}
void PixelPaint::artworkRing(QPainter &p,QPointF center,qreal radius,qreal width,const QColor &color){
    p.save();p.setRenderHint(QPainter::Antialiasing);p.setBrush(Qt::NoBrush);
    p.setPen(QPen(color,width));p.drawEllipse(center,radius,radius);p.restore();
}
void PixelPaint::chevron(QPainter &p,const QRectF &rect,Qt::ArrowType direction,const QColor &color){
    p.save();p.translate(rect.center());const qreal scale=qMin(rect.width(),rect.height())/20.;p.scale(scale,scale);
    p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(color,1.2));p.setBrush(Qt::NoBrush);
    if(direction==Qt::RightArrow)p.rotate(-90);else if(direction==Qt::LeftArrow)p.rotate(90);else if(direction==Qt::UpArrow)p.rotate(180);
    QPainterPath path;path.moveTo(-5,-2.5);path.lineTo(0,2.5);path.lineTo(5,-2.5);p.drawPath(path);p.restore();
}

void PixelPaint::artworkShadow(QPainter &p,const QRectF &bounds,const QIcon &icon){
    if(icon.isNull()||bounds.isEmpty())return;
    p.save();p.setOpacity(p.opacity()*.055);
    for(qreal x:{-.6,0.,.6}){
        p.save();p.translate(Theme::dp(x),Theme::dp(1));
        icon.paint(&p,bounds.toRect(),Qt::AlignCenter,QIcon::Disabled);p.restore();
    }
    p.restore();
}
