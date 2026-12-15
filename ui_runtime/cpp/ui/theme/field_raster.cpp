#include "theme.h"
#include "theme_appearance.h"
#include "pixel_paint.h"
#include <QPainter>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QWidget>

#include <QPaintEngine>
#include <QPainterPath>
#include <cmath>
#include <array>
#include <QtCore/qsimd.h>
#ifdef __SSE2__
#include <emmintrin.h>
#endif

namespace {
constexpr int tileWidth=128,tileHeight=16;
constexpr int fieldSize=128;
struct Composite {
    QImage image;quint64 backgroundKey=0,surfaceKey=0;QSize rootSize;QRectF bounds,sampleBounds;
};
struct Scratch {
    QImage precise,output;
    std::array<Composite,2> composites;
    int next=0;
    QImage sceneBackground;
    qint64 sceneSource=0;
    int sceneShade=-1;
};
Scratch &scratch(){static thread_local Scratch value;return value;}
bool ensureWorkTiles(Scratch &buffers){
    if(buffers.precise.isNull())buffers.precise=QImage(tileWidth,tileHeight,QImage::Format_RGBA64_Premultiplied);
    if(buffers.output.isNull())buffers.output=QImage(tileWidth,tileHeight,QImage::Format_ARGB32_Premultiplied);
    return !buffers.precise.isNull()&&!buffers.output.isNull();
}
const Composite &composite(Scratch &buffers,const QImage &background,const QImage &surface,
                        const QSize &rootSize,const QRectF &bounds){
    for(const auto &entry:buffers.composites)
        if(entry.backgroundKey==background.cacheKey()&&entry.surfaceKey==surface.cacheKey()&&entry.rootSize==rootSize&&entry.bounds==bounds)return entry;
    auto &entry=buffers.composites[buffers.next];buffers.next=1-buffers.next;
    if(entry.image.isNull())entry.image=QImage(fieldSize,fieldSize,QImage::Format_RGBA64_Premultiplied);
    entry.sampleBounds=bounds.intersected(QRectF(QPointF(),rootSize));
    const auto sample=entry.sampleBounds;
    const qreal sx=(fieldSize-1)/sample.width(),sy=(fieldSize-1)/sample.height();
    const QTransform mapping(sx,0,0,sy,.5-sample.left()*sx,.5-sample.top()*sy);
    QBrush root(background);QTransform rootTransform;rootTransform.scale(rootSize.width()/48.,rootSize.height()/48.);
    root.setTransform(rootTransform*mapping);
    QBrush front(surface);front.setTransform(Theme::surfaceBrush(bounds).transform()*mapping);
    {
        QPainter painter(&entry.image);painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setCompositionMode(QPainter::CompositionMode_Source);painter.fillRect(entry.image.rect(),root);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);painter.fillRect(entry.image.rect(),front);
    }
    entry.backgroundKey=background.cacheKey();entry.surfaceKey=surface.cacheKey();entry.rootSize=rootSize;entry.bounds=bounds;
    return entry;
}
const std::array<quint16,4096> &threshold(){
    static const auto values=[]{
        std::array<quint16,4096> result{};
        for(int y=0;y<64;++y)for(int x=0;x<64;++x){
            quint32 value=quint32(x)*0x9e3779b9U+quint32(y)*0x85ebca6bU+0x68bc21ebU;
            value^=value>>16;value*=0x7feb352dU;value^=value>>15;value*=0x846ca68bU;value^=value>>16;
            // Bilinear RGBA64 sampling truncates a constant by up to two 16-bit units.
            // Keep those residuals from becoming isolated full 8-bit steps.
            result[y*64+x]=quint16(2+value%253);
        }
        return result;
    }();
    return values;
}
QBrush fieldBrush(const QPainter &p,QBrush brush){
    if(brush.style()!=Qt::TexturePattern)return brush;
    bool valid=false;const auto device=p.deviceTransform();
    const auto delta=QTransform::fromTranslate(1./65536,1./65536);
    const auto sampling=(delta*brush.transform()*device).inverted(&valid);
    if(!valid||!sampling.isAffine())return brush;
    // Match Qt's full-span horizontal increments while keeping its first
    // pixel and per-row sampling intact. Dirty spans then share that lattice.
    const auto step=[](qreal value){const auto fixed=qint64(value*65536);return fixed/65536.+(fixed>0?1e-12:fixed<0?-1e-12:0);};
    const auto xStep=step(sampling.m11()),yStep=step(sampling.m12());
    const qreal firstX=qFloor(device.map(QPointF()).x())+.5;
    const QTransform aligned(xStep,yStep,sampling.m21(),sampling.m22(),
        sampling.dx()+(sampling.m11()-xStep)*firstX,
        sampling.dy()+(sampling.m12()-yStep)*firstX);
    const auto mapped=aligned.inverted(&valid);if(!valid)return brush;
    brush.setTransform(delta.inverted()*mapped*device.inverted());return brush;
}

void paintThemeBrushes(QPainter &p,const QRectF &bounds,const QWidget *owner,const QRectF &surface,qreal radius,bool drawOutline){
    if(surface.isEmpty()){p.fillRect(bounds,Theme::backgroundBrush(owner));return;}
    auto background=Theme::backgroundBrush(owner);bool resolvedSurface=false;
    if(Theme::dark&&owner&&!ThemeAppearance::nightCardGradient){
        auto *appearance=ThemeAppearance::instance();const auto &selected=appearance->preciseBackground(true);
        if(&selected!=&appearance->preciseBackground()){
            background=QBrush(selected.pixelColor(0,0));resolvedSurface=true;
        }
    }
    if(radius>=0){
        if(Theme::dark&&owner)PixelPaint::roundedSurfaceBrush(p,bounds,radius,background,Qt::transparent,PixelPaint::BoundsMode::WidgetClip);
        PixelPaint::roundedSurfaceBrush(p,bounds,radius,resolvedSurface?QBrush(Qt::NoBrush):Theme::surfaceBrush(surface),drawOutline?Theme::surfaceOutlineColor():QColor(Qt::transparent),PixelPaint::BoundsMode::WidgetClip);
    }else{
        if(Theme::dark)p.fillRect(bounds,background);
        if(!resolvedSurface)p.fillRect(bounds,fieldBrush(p,Theme::surfaceBrush(surface)));
    }
}
void quantize(const QRgba64 *source,QRgb *output,int begin,int end,int phaseX,int phaseY,bool opaque){
    const auto *rounds=threshold().data()+(quint32(phaseY)&63)*64;
    int x=begin;
#ifdef __SSE2__
    const auto alphaMask=_mm_set_epi16(-1,0,0,0,-1,0,0,0);
    for(;x+1<end;x+=2){
        const auto value=_mm_loadu_si128(reinterpret_cast<const __m128i *>(source+x));
        const int a=rounds[quint32(x+phaseX)&63],b=rounds[quint32(x+phaseX+1)&63];
        auto colors=_mm_adds_epu16(value,_mm_set_epi16(b,b,b,b,a,a,a,a));
        // floor(v/257) == (v - (v >> 8)) >> 8 for every unsigned 16-bit value.
        colors=_mm_srli_epi16(_mm_sub_epi16(colors,_mm_srli_epi16(colors,8)),8);
        if(!opaque){
            auto alpha=_mm_shufflehi_epi16(_mm_shufflelo_epi16(value,_MM_SHUFFLE(3,3,3,3)),_MM_SHUFFLE(3,3,3,3));
            alpha=_mm_adds_epu16(alpha,_mm_set1_epi16(128));
            alpha=_mm_srli_epi16(_mm_sub_epi16(alpha,_mm_srli_epi16(alpha,8)),8);
            colors=_mm_min_epi16(_mm_or_si128(_mm_andnot_si128(alphaMask,colors),_mm_and_si128(alphaMask,alpha)),alpha);
        }
        // Swap R/B while channels are still 16-bit; packing then yields BGRA.
        colors=_mm_shufflehi_epi16(_mm_shufflelo_epi16(colors,_MM_SHUFFLE(3,0,1,2)),_MM_SHUFFLE(3,0,1,2));
        auto pixels=_mm_packus_epi16(colors,_mm_setzero_si128());
        if(opaque)pixels=_mm_or_si128(pixels,_mm_set1_epi32(int(0xff000000U)));
        _mm_storel_epi64(reinterpret_cast<__m128i *>(output+x),pixels);
    }
#endif
    for(;x<end;++x){
        const auto value=source[x];const quint32 round=rounds[quint32(x+phaseX)&63];
        if(opaque)output[x]=qRgb((value.red()+round)/257,(value.green()+round)/257,(value.blue()+round)/257);
        else{
            const quint32 alpha=(value.alpha()+128U)/257;
            output[x]=qRgba(qMin(alpha,(value.red()+round)/257),qMin(alpha,(value.green()+round)/257),qMin(alpha,(value.blue()+round)/257),alpha);
        }
    }
}
}

void PixelPaint::perspectiveHighlight(QPainter &p,const QRectF &bounds,qreal radius,const QPointF &position,QColor tint,qreal reach,qreal horizontalStretch){
    if(bounds.isEmpty()||p.opacity()<=0)return;
    const auto device=p.deviceTransform();
    QRect area=device.mapRect(bounds).toAlignedRect();
    if(p.hasClipping())area&=device.mapRect(p.clipBoundingRect()).toAlignedRect();
    const auto clip=p.paintEngine()->systemClip();
    if(!clip.isEmpty())area&=clip.boundingRect();
    if(area.isEmpty())return;
    auto &buffers=scratch();if(!ensureWorkTiles(buffers))return;

    QRadialGradient glow(position,qMax(1.,qMin(bounds.width(),bounds.height())*reach));
    static const auto coverage=[] {
        std::array<qreal,17> values{};
        const qreal floor=std::exp(-4.);
        for(int i=0;i<=16;++i)values[i]=(std::exp(-4.*i/16)-floor)/(1-floor);
        return values;
    }();
    if(!tint.isValid())tint=QColor(255,255,255,Theme::dark?16:30);
    const bool white=tint.red()==255&&tint.green()==255&&tint.blue()==255;
    for(int i=0;i<=16;++i)glow.setColorAt(i/16.,QColor::fromRgbF(tint.redF(),tint.greenF(),tint.blueF(),p.opacity()*tint.alphaF()*coverage[i]));
    QBrush glowBrush(glow);
    if(horizontalStretch!=1.){
        QTransform stretch;
        stretch.translate(position.x(),position.y());
        stretch.scale(horizontalStretch,1.);
        stretch.translate(-position.x(),-position.y());
        glowBrush.setTransform(stretch);
    }
    QPainterPath shape;shape.addRoundedRect(bounds,radius,radius);
    p.save();p.resetTransform();p.setOpacity(1);
    bool valid=false;const auto inverse=p.deviceTransform().inverted(&valid);
    if(!valid){p.restore();return;}
    QPainter work(&buffers.precise);work.setRenderHint(QPainter::Antialiasing);
    const auto &rounds=threshold();
    for(int top=area.top();top<=area.bottom();top+=tileHeight)for(int left=area.left();left<=area.right();left+=tileWidth){
        const QRect tile=area.intersected(QRect(left,top,tileWidth,tileHeight));
        if(!clip.isEmpty()&&!clip.intersects(tile))continue;
        work.resetTransform();work.setCompositionMode(QPainter::CompositionMode_Source);
        work.fillRect(buffers.precise.rect(),Qt::transparent);
        work.setWorldTransform(device*QTransform::fromTranslate(-left,-top));
        work.setCompositionMode(QPainter::CompositionMode_SourceOver);
        work.fillPath(shape,glowBrush);
        for(int y=0;y<tile.height();++y){
            const auto *source=reinterpret_cast<const QRgba64 *>(buffers.precise.constScanLine(y));
            auto *output=reinterpret_cast<QRgb *>(buffers.output.scanLine(y));
            if(!white){
                quantize(source,output,0,tile.width(),left,top+y,false);
                continue;
            }
            for(int x=0;x<tile.width();++x){
                const int alpha=(source[x].alpha()+rounds[((top+y)&63)*64+((left+x)&63)])/257;
                output[x]=qRgba(alpha,alpha,alpha,alpha);
            }
        }
        p.drawImage(inverse.mapRect(QRectF(tile)),buffers.output,QRectF(0,0,tile.width(),tile.height()));
    }
    p.restore();
}

qsizetype Theme::fieldRasterScratchBytes(){
    const auto &buffers=scratch();qsizetype result=buffers.precise.sizeInBytes()+buffers.output.sizeInBytes()+buffers.sceneBackground.sizeInBytes();
    for(const auto &entry:buffers.composites)result+=entry.image.sizeInBytes();return result;
}

void Theme::paintField(QPainter &p,const QRectF &bounds,const QWidget *owner,const QRectF &surface,qreal radius,bool drawOutline){
    if(dark&&owner&&!surface.isEmpty()){
        for(auto *widget=owner;widget;widget=widget->parentWidget()){
            const auto mode=widget->property("sharedSurfaceNightGradient");
            if(!mode.isValid())continue;
            if(!mode.toBool()){
                const QColor base=Theme::surface;
                const QColor fill(qMax(0,base.red()-2),qMax(0,base.green()-2),qMax(0,base.blue()-2),base.alpha());
                if(radius>=0)PixelPaint::roundedSurfaceBrush(p,bounds,radius,fill,drawOutline?Theme::surfaceOutlineColor():QColor(Qt::transparent),PixelPaint::BoundsMode::WidgetClip);
                else p.fillRect(bounds,fill);
                return;
            }
            break;
        }
    }
    QElapsedTimer timing;
    if(starfieldDiagnosticsEnabled())timing.start();
    const auto record=qScopeGuard([&]{
        if(timing.isValid()){
            auto &total=surface.isEmpty()?starfieldFieldTiming.rootNs:starfieldFieldTiming.surfaceNs;
            total+=timing.nsecsElapsed();
        }
    });
    auto &buffers=scratch();
    if(!dark){
        buffers={};p.save();if(radius<0)p.setRenderHint(QPainter::SmoothPixmapTransform);
        paintThemeBrushes(p,bounds,owner,surface,radius,drawOutline);p.restore();return;
    }
    if(owner&&surface.isEmpty()){
        const int shade=qRound(owner->window()->property("starfieldBackgroundStrength").toReal()*255);
        if(shade==255){
            p.fillRect(bounds,Qt::black);
            return;
        }
        if(shade>0){
            // Resolve a small tinted copy of the same themed field.
            auto brush=Theme::backgroundBrush(owner);
            const QColor nearBlack(0,0,0,shade);
            const auto source=brush.textureImage();
            if(source.isNull()){
                const auto base=brush.color();
                const auto mix=[shade](int value,int target){return (value*(255-shade)+target*shade+127)/255;};
                p.fillRect(bounds,QColor(mix(base.red(),0),mix(base.green(),0),mix(base.blue(),0)));
            }else{
                if(buffers.sceneSource!=source.cacheKey()||buffers.sceneShade!=shade){
                    buffers.sceneBackground=source.copy();
                    QPainter sample(&buffers.sceneBackground);
                    sample.fillRect(buffers.sceneBackground.rect(),nearBlack);
                    buffers.sceneSource=source.cacheKey();
                    buffers.sceneShade=shade;
                }
                QBrush shaded(buffers.sceneBackground);
                shaded.setTransform(brush.transform());
                p.fillRect(bounds,shaded);
            }
            return;
        }
    }
    if(!ThemeAppearance::nightCardGradient||!owner||surface.isEmpty()){
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        paintThemeBrushes(p,bounds,owner,surface,radius,drawOutline);
        p.restore();
        return;
    }
    auto *appearance=ThemeAppearance::instance();
    const auto &background=appearance->preciseBackground();
    const auto device=p.deviceTransform();bool invertible=false;const auto inverse=device.inverted(&invertible);
    if(background.isNull()||!invertible||device.m11()<=0||device.m22()<=0||!qFuzzyIsNull(device.m12())||!qFuzzyIsNull(device.m21())){
        p.save();p.setRenderHint(QPainter::SmoothPixmapTransform);paintThemeBrushes(p,bounds,owner,surface,radius,drawOutline);p.restore();return;
    }
    QRect area=device.mapRect(bounds).toAlignedRect();
    area=area.intersected(device.mapRect(QRectF(p.window())).toAlignedRect());
    if(p.hasClipping())area=area.intersected(device.mapRect(p.clipBoundingRect()).toAlignedRect());
    const QRegion systemClip=p.paintEngine()->systemClip();
    if(!systemClip.isEmpty())area=area.intersected(systemClip.boundingRect());
    if(area.isEmpty())return;
    if(!ensureWorkTiles(buffers)){paintThemeBrushes(p,bounds,owner,surface,radius,drawOutline);return;}
    QBrush root(background);auto rootTransform=Theme::backgroundBrush(owner).transform();
    if(!owner){rootTransform=QTransform();rootTransform.scale(bounds.width()/48.,bounds.height()/48.);}
    root.setTransform(rootTransform);
    QBrush foreground;
    {
        const auto mapping=Theme::surfaceBrush(surface);
        foreground=QBrush(appearance->preciseSurface(mapping.textureImage().height()==1));
        foreground.setTransform(mapping.transform());
    }
    const QPoint origin=owner?owner->mapTo(owner->window(),QPoint()):QPoint();
    QBrush combined;
    QRectF compositeInterior;
    if(foreground.style()!=Qt::NoBrush&&surface.translated(origin).intersects(QRectF(QPointF(),owner->window()->size()))){
        const auto &entry=composite(buffers,background,foreground.textureImage(),owner->window()->size(),surface.translated(origin));
        combined=QBrush(entry.image);const auto sample=entry.sampleBounds.translated(-origin);
        QTransform mapping;mapping.translate(sample.left(),sample.top());
        mapping.scale(sample.width()/(fieldSize-1),sample.height()/(fieldSize-1));mapping.translate(-.5,-.5);
        combined.setTransform(mapping);
        const auto size=owner->window()->size();
        compositeInterior=QRectF(size.width()/96.,size.height()/96.,
            size.width()*47./48.,size.height()*47./48.).translated(-origin);
    }
    const int phaseX=qRound(origin.x()*device.m11()-device.dx()),phaseY=qRound(origin.y()*device.m22()-device.dy());
    const QRectF body=device.mapRect(bounds).adjusted(2,2,-2,-2);
    const qreal rx=radius*device.m11()+2,ry=radius*device.m22()+2;
    p.save();p.setClipRect(bounds,Qt::IntersectClip);p.setClipRect(inverse.mapRect(QRectF(area)),Qt::IntersectClip);
    QPainter work(&buffers.precise);work.setRenderHint(QPainter::SmoothPixmapTransform);
    for(int top=int(std::floor((area.top()+phaseY)/double(tileHeight)))*tileHeight-phaseY;top<=area.bottom();top+=tileHeight)for(int left=int(std::floor((area.left()+phaseX)/double(tileWidth)))*tileWidth-phaseX;left<=area.right();left+=tileWidth){
        const int width=tileWidth,height=tileHeight;
        const QRect pixels(left,top,width,height);const QRectF logical=inverse.mapRect(QRectF(pixels));
        if(!systemClip.isEmpty()&&!systemClip.intersects(pixels))continue;
        QRegion tileClip(pixels.intersected(area));
        if(!systemClip.isEmpty())tileClip&=systemClip;
        const QRect active=tileClip.boundingRect();
        const bool opaque=radius<0||(body.contains(QRectF(pixels))&&
            ((pixels.top()>=body.top()+ry&&pixels.bottom()+1<=body.bottom()-ry)||
             (pixels.left()>=body.left()+rx&&pixels.right()+1<=body.right()-rx)));
        {
            work.resetTransform();work.setClipping(false);work.setCompositionMode(QPainter::CompositionMode_SourceOver);
            if(!opaque){work.setCompositionMode(QPainter::CompositionMode_Source);work.fillRect(buffers.precise.rect(),Qt::transparent);work.setCompositionMode(QPainter::CompositionMode_SourceOver);}
            // Keep each scanline's sampling origin/length invariant across dirty partitions.
            work.setClipRect(QRect(0,active.top()-top,tileWidth,active.height()));
            auto transform=device;transform.setMatrix(device.m11(),device.m12(),device.m13(),device.m21(),device.m22(),device.m23(),device.dx()-left,device.dy()-top,device.m33());
            work.setWorldTransform(transform);
            if(!opaque){
                PixelPaint::roundedSurfaceBrush(work,bounds,radius,root,Qt::transparent,PixelPaint::BoundsMode::WidgetClip);
                PixelPaint::roundedSurfaceBrush(work,bounds,radius,foreground,Qt::transparent,PixelPaint::BoundsMode::WidgetClip);
            }else{
                // The root texture repeats beyond its endpoint pixel centers.
                // Do not prefilter that wrap discontinuity through the baked field.
                const bool baked=combined.style()!=Qt::NoBrush&&compositeInterior.contains(logical);
                work.setCompositionMode(QPainter::CompositionMode_Source);work.fillRect(logical,baked?combined:root);
                if(foreground.style()!=Qt::NoBrush&&!baked){work.setCompositionMode(QPainter::CompositionMode_SourceOver);work.fillRect(logical,foreground);}
            }
        }
        for(int y=active.top()-top;y<=active.bottom()-top;++y){
            const auto *source=reinterpret_cast<const QRgba64 *>(buffers.precise.constScanLine(y));
            auto *output=reinterpret_cast<QRgb *>(buffers.output.scanLine(y));
            quantize(source,output,active.left()-left,active.right()-left+1,left+phaseX,top+y+phaseY,opaque);
        }
        p.drawImage(logical,buffers.output,QRectF(0,0,width,height));
    }
    p.restore();
    if(drawOutline&&radius>=0)PixelPaint::roundedSurfaceBrush(p,bounds,radius,QBrush(Qt::NoBrush),Theme::surfaceOutlineColor(),PixelPaint::BoundsMode::WidgetClip);
}
