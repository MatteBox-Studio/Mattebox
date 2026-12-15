#include "window_shadow_paint.h"
#include "../ui/theme/theme.h"
#include <QPainter>
#include <QImage>
#include <QPainterPath>
#include <QtMath>

namespace {
void paintFalloff(QPainter &p,const QRectF &body,qreal radius,qreal spread,qreal opacity,bool softTail){
    if(body.isEmpty()||spread<=0||opacity<=0)return;
    const qreal l=body.left(),r=body.right(),t=body.top(),b=body.bottom();
    radius=qBound(qreal(0),radius,qMin(body.width(),body.height())/2);
    const auto stops=[&](QGradient &gradient,qreal inner){
        if(inner>0){auto color=Theme::shadowColor();color.setAlphaF(opacity);gradient.setColorAt(0,color);}
        // Decay immediately from the surface, retaining a soft transparent tail.
        for(int i=0;i<=16;++i){
            const qreal distance=qreal(i)/16;
            qreal falloff=(qExp(-3*distance)-qExp(-3.0))/(1-qExp(-3.0));
            if(softTail){
                const qreal tail=qBound(0.,(1.-distance)*2.,1.);
                falloff*=tail*tail*(3.-2.*tail);
            }
            auto color=Theme::shadowColor();color.setAlphaF(opacity*falloff);
            gradient.setColorAt(inner+(1-inner)*distance,color);
        }
    };
    const auto edge=[&](QRectF rect,QPointF from,QPointF to){QLinearGradient gradient(from,to);stops(gradient,0);p.fillRect(rect,gradient);};
    edge({l+radius,t-spread,body.width()-2*radius,spread},{0,t},{0,t-spread});
    edge({l+radius,b,body.width()-2*radius,spread},{0,b},{0,b+spread});
    edge({l-spread,t+radius,spread,body.height()-2*radius},{l,0},{l-spread,0});
    edge({r,t+radius,spread,body.height()-2*radius},{r,0},{r+spread,0});
    const auto corner=[&](QRectF rect,QPointF center){QRadialGradient gradient(center,radius+spread);stops(gradient,radius/(radius+spread));p.fillRect(rect,gradient);};
    corner({l-spread,t-spread,radius+spread,radius+spread},{l+radius,t+radius});
    corner({r-radius,t-spread,radius+spread,radius+spread},{r-radius,t+radius});
    corner({l-spread,b-radius,radius+spread,radius+spread},{l+radius,b-radius});
    corner({r-radius,b-radius,radius+spread,radius+spread},{r-radius,b-radius});
}
}
void WindowShadowPaint::paintGradient(QPainter &p,const QRectF &body,qreal radius,qreal spread,qreal opacity){
    paintFalloff(p,body,radius,spread,opacity,false);
}
void WindowShadowPaint::paint(QPainter &p,const QRectF &outer,int inset,int radius,Profile profile,qreal strength){
    if(inset<=0||outer.isEmpty())return;
    if(profile==Profile::Soft){
        const QRectF body=outer.adjusted(inset,inset,-inset,-inset);
        const qreal opacity=qBound(qreal(0),Theme::popupShadowOpacity()*.72*strength,qreal(1));
        if(body.isEmpty()||opacity<=0)return;
        QColor color=Theme::shadowColor();color.setAlphaF(opacity);
        QPainterPath interior;interior.addRoundedRect(body,radius,radius);
        QPainterPath outside;outside.addRect(outer);outside=outside.subtracted(interior);
        p.save();p.setClipPath(outside,Qt::IntersectClip);
        paintFalloff(p,body,radius,inset,opacity,true);
        p.restore();p.fillPath(interior,color);
        return;
    }
    static const QImage image(":/ui_runtime/resources/window_shadow.png");
    if(image.isNull())return;
    // Preserve the complete inner corner, as in the reference CSD shadow layer.
    const int nominalCorner=qMin(image.width()/2,inset+radius+2);
    // A collapsing surface can be thinner than two corner slices. Keep the
    // target nine-patch disjoint instead of compositing top and bottom twice.
    const int corner=qMin(nominalCorner,qFloor(qMin(outer.width(),outer.height())/2));
    const bool compact=profile!=Profile::Window;
    // Compact popups map the complete asset falloff, not just its faint tail.
    const int sourceInset=compact?48:inset;
    const int sourceCorner=compact?qMin(image.width()/2,sourceInset+radius+2):nominalCorner;
    // All eight popup slices use the corner transform; the body covers overdraw.
    const qreal edge=compact?corner:qMin(inset,corner);
    const int sourceEdge=compact?sourceCorner:sourceInset;
    const qreal opacity=profile==Profile::Surface?Theme::surfaceShadowOpacity():
        profile==Profile::Popup?Theme::popupShadowOpacity():Theme::windowShadowOpacity();
    if(opacity<=0||strength<=0)return;
    p.save();p.setOpacity(qBound(qreal(0),p.opacity()*opacity*strength,qreal(1)));
    p.setRenderHint(QPainter::SmoothPixmapTransform,false);
    for(int y:{0,1})for(int x:{0,1}){
        const QRectF source(x?image.width()-sourceCorner:0,y?image.height()-sourceCorner:0,sourceCorner,sourceCorner);
        const QRectF target(x?outer.right()-corner:outer.left(),y?outer.bottom()-corner:outer.top(),corner,corner);
        p.drawImage(target,image,source);
    }
    const qreal middle=qMax(0.,outer.width()-corner*2);
    const qreal vertical=qMax(0.,outer.height()-corner*2);
    const int sourceMiddle=image.width()-sourceCorner*2;
    if(middle>0&&sourceMiddle>0){
        p.drawImage(QRectF(outer.left()+corner,outer.top(),middle,edge),image,QRectF(sourceCorner,0,sourceMiddle,sourceEdge));
        p.drawImage(QRectF(outer.left()+corner,outer.bottom()-edge,middle,edge),image,
                    QRectF(sourceCorner,image.height()-sourceEdge,sourceMiddle,sourceEdge));
    }
    if(vertical>0&&sourceMiddle>0){
        p.drawImage(QRectF(outer.left(),outer.top()+corner,edge,vertical),image,QRectF(0,sourceCorner,sourceEdge,sourceMiddle));
        p.drawImage(QRectF(outer.right()-edge,outer.top()+corner,edge,vertical),image,
                    QRectF(image.width()-sourceEdge,sourceCorner,sourceEdge,sourceMiddle));
    }
    p.restore();
}
