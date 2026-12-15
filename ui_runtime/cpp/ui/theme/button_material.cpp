#include "pixel_paint.h"
#include "theme.h"
#include "theme_spectrum.h"
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QCache>
#include <cmath>

namespace {
QCache<QString,QPixmap> &materialRasters(){
    static QCache<QString,QPixmap> cache(2048);return cache;
}
QColor mix(const QColor &a,const QColor &b,qreal amount){
    return QColor::fromRgbF(a.redF()*(1-amount)+b.redF()*amount,
        a.greenF()*(1-amount)+b.greenF()*amount,a.blueF()*(1-amount)+b.blueF()*amount);
}
qreal clamp(qreal value){return qBound(0.,value,1.);}
qreal smooth(qreal value){value=clamp(value);return value*value*(3-2*value);}
struct Rgb {
    qreal r,g,b;
    explicit Rgb(const QColor &c):r(c.redF()),g(c.greenF()),b(c.blueF()){}
    Rgb(qreal red,qreal green,qreal blue):r(red),g(green),b(blue){}
    Rgb blend(const Rgb &other,qreal amount) const {
        return {r+(other.r-r)*amount,g+(other.g-g)*amount,b+(other.b-b)*amount};
    }
    Rgb dim(qreal amount) const{return {r*amount,g*amount,b*amount};}
    QRgb pixel(qreal alpha) const{
        return qPremultiply(qRgba(qRound(clamp(r)*255),qRound(clamp(g)*255),
            qRound(clamp(b)*255),qRound(clamp(alpha)*255)));
    }
};
qreal power8(qreal value){value*=value;value*=value;return value*value;}
struct Optics {
    QColor left,middle,right,cyan,rose;
    qreal radius,bevel,gain,alpha;
    bool clear,reverseLight;
};
QImage opticalSurface(QSize size,const Optics &material){
    QImage image(size,QImage::Format_ARGB32_Premultiplied);
    if(image.isNull())return image;
    const Rgb left(material.left),middle(material.middle),right(material.right),cyan(material.cyan),rose(material.rose),white(Qt::white);
    const qreal halfW=size.width()/2.,halfH=size.height()/2.;
    const qreal radius=qMin(material.radius,qMin(halfW,halfH));
    for(int y=0;y<size.height();++y){
        auto *row=reinterpret_cast<QRgb *>(image.scanLine(y));
        const qreal py=y+.5-halfH,ty=(y+.5)/size.height();
        for(int x=0;x<size.width();++x){
            const qreal px=x+.5-halfW,tx=(x+.5)/size.width();
            const qreal qx=std::abs(px)-(halfW-radius),qy=std::abs(py)-(halfH-radius);
            const qreal ox=qMax(0.,qx),oy=qMax(0.,qy);
            const qreal outside=ox==0?oy:oy==0?ox:std::hypot(ox,oy);
            const qreal distance=outside+qMin(qMax(qx,qy),0.)-radius;
            const qreal coverage=clamp(.5-distance);
            if(coverage==0){row[x]=0;continue;}
            const qreal position=clamp((tx+.10*ty)/1.01);
            Rgb color=position<.5?left.blend(middle,smooth(position*2)):
                middle.blend(right,smooth((position-.5)*2));
            const qreal depth=qMax(0.,-distance);
            const qreal spread=qMin(size.width(),size.height())*.30;
            if(depth>=spread){row[x]=material.clear?0:color.pixel(coverage*material.alpha);continue;}
            qreal nx=0,ny=0;
            if(outside>0){nx=ox/outside;ny=oy/outside;}
            else if(qx>qy)nx=1;else ny=1;
            if(px<0)nx=-nx;if(py<0)ny=-ny;
            const qreal lightX=material.reverseLight?1-tx:tx,lightY=material.reverseLight?1-ty:ty;
            const qreal lightNX=material.reverseLight?-nx:nx,lightNY=material.reverseLight?-ny:ny;
            const qreal secondary=material.reverseLight?.32:1.;
            const qreal reach=clamp(1-(lightX-.06)*1.15);
            const qreal footprint=reach*reach*(.75+.25*(1-lightY));
            const qreal backFootprint=.18+.82*smooth((lightX-.32)/.68);
            qreal attenuation=clamp(1-depth/spread);
            attenuation=attenuation*attenuation*attenuation;
            const qreal halo=clamp(attenuation*(.26*qMax(0.,-lightNY)*footprint+
                secondary*(.85*qMax(0.,lightNY)+.20*qMax(0.,lightNX))*backFootprint)*material.gain);
            qreal specular=0,backReflection=0;
            {
                // The normal relaxes continuously into the plane. A finite
                // bevel cutoff would leave a visible inner contour in clear glass.
                const qreal slope=std::exp(-depth/(material.bevel*.45));
                const qreal nz=std::sqrt(qMax(0.,1-slope*slope));
                const qreal key=clamp(-.25*lightNX*slope-.48*lightNY*slope+.8408*nz);
                const qreal back=clamp(.38*lightNX*slope+.58*lightNY*slope+.7206*nz);
                const qreal edgeFade=attenuation;
                const qreal key8=power8(key);
                // A narrow specular core and a wider roughness lobe share
                // the contour normal, not a uniform linear edge gradient.
                specular=clamp((1.8*key8*key8*key8+.20*key8)*footprint*material.gain*edgeFade);
                const qreal back8=power8(back);
                backReflection=clamp(back8*back*back*.90*backFootprint*material.gain*edgeFade*secondary);
            }
            const qreal reflection=clamp(specular+backReflection*.70+halo*.75);
            const qreal roseWeight=clamp((-lightNX+lightNY)*.55+.15)*(1-smooth((lightX-.15)/.70));
            const Rgb light=cyan.blend(rose,roseWeight).blend(white,.82+.18*specular);
            // Both materials composite exactly the same light. ClearGlass
            // differs only by omitting the underlying face, never by a rim.
            const qreal transmission=reflection+material.alpha*(1-reflection);
            if(transmission==0){row[x]=0;continue;}
            color=color.blend(light,reflection/transmission);
            row[x]=color.pixel(coverage*transmission);
        }
    }
    return image;
}
}

QColor PixelPaint::glassButton(QPainter &p,const QRectF &bounds,qreal radius,
                              const QColor &accent,const ButtonState &state,ButtonMaterial material){
    const bool clear=material==ButtonMaterial::ClearGlass;
    const bool active=state.enabled;
    const bool down=active&&state.pressed,hover=active&&state.hovered;
    const auto spectrum=Theme::accentSpectrum(accent);
    auto colors=spectrum;
    const qreal chroma=active?(state.emphasized?.80:state.selected?.76:.68)+(hover?.025:0):.06;
    const qreal ambient=clamp(Theme::relativeLuminance(Theme::surface));
    const qreal value=qBound(0.,(active?(Theme::dark?.985+.01*ambient:1.):(Theme::dark?.63:.88))+
        (hover?.02:0)-(active&&state.selected?.02:0)-(down?.035:0),1.);
    for(auto &color:colors){
        color=QColor::fromHsvF(color.hsvHueF(),qMin(chroma,color.hsvSaturationF()*chroma/.92),value);
    }
    const auto faceColor=[&](int a,int b,qreal amount,qreal saturation){
        const qreal hue=std::fmod(spectrum[a].hsvHueF()+
            std::remainder(spectrum[b].hsvHueF()-spectrum[a].hsvHueF(),1.)*amount+1.,1.);
        saturation=qMin(saturation,spectrum[0].hsvSaturationF()*saturation/.92);
        QColor color=QColor::fromHsvF(hue,saturation,value);
        // Only custom hues too dark for readable text need a chroma limit.
        // Do not wash the default blue/cyan face or decorative prism colors.
        if(Theme::relativeLuminance(color)<.22){
            qreal low=0,high=saturation;
            for(int i=0;i<8;++i){const qreal middle=(low+high)/2;
                if(Theme::relativeLuminance(QColor::fromHsvF(hue,middle,value))>=.22)low=middle;else high=middle;}
            color=QColor::fromHsvF(hue,low,value);
        }
        return color;
    };
    const QColor reflectionCyan=faceColor(1,0,.50,chroma*1.04);
    const qreal faceChroma=(active?(Theme::dark?.48:.42):.025)*(state.emphasized?1.:state.selected?.95:.80);
    const qreal lightness=clamp((Theme::dark?.27+.025*ambient:.85+.02*(ambient-.5))+
        (hover?.012:0)+(active&&state.selected?(Theme::dark?.018:-.018):0)-(down?.025:0));
    const qreal baseHue=qMax(0.,spectrum[0].hsvHueF());
    const auto toneFace=[&](int index,qreal dayLift){
        const qreal hue=std::fmod(baseHue+std::remainder(qMax(0.,spectrum[index].hsvHueF())-baseHue,1.)*.30+1.,1.);
        return QColor::fromHslF(hue,
        qMin(faceChroma,spectrum[index].hsvSaturationF()*faceChroma/.92),clamp(lightness+(Theme::dark?0:dayLift)));};
    const QColor left=toneFace(1,.13),middle=toneFace(0,.08),right=toneFace(3,.04);
    QColor brightest=left;
    for(const auto &color:{middle,right})if(Theme::relativeLuminance(color)>Theme::relativeLuminance(brightest))brightest=color;
    QColor foreground=Theme::filledButtonTextColor(brightest,active);
    const auto contrast=[](const QColor &foreground,const QColor &color){
        const qreal a=Theme::relativeLuminance(foreground),b=Theme::relativeLuminance(color);
        return (qMax(a,b)+.05)/(qMin(a,b)+.05);
    };
    const auto minimumContrast=[&](const QColor &text){return qMin(contrast(text,left),qMin(contrast(text,middle),contrast(text,right)));};
    if(minimumContrast(foreground)<4.7)
        foreground=minimumContrast(Qt::white)>minimumContrast(Qt::black)?Qt::white:Qt::black;
    if(clear)foreground=active?Theme::text:Theme::disabledTextColor();
    const auto transform=p.deviceTransform();bool valid=false;
    const auto inverse=transform.inverted(&valid);
    if(!valid||bounds.isEmpty())return foreground;
    const auto pixels=containedSurfacePixels(p,bounds);
    const QSize size(qRound(pixels.width()),qRound(pixels.height()));
    if(size.isEmpty())return foreground;
    const qreal scale=qMin(std::hypot(transform.m11(),transform.m12()),std::hypot(transform.m21(),transform.m22()));
    const qreal corner=materialRadius(bounds,radius,ButtonMaterial::Glass)*scale;
    const qreal bevel=qMax(1.5,qMin(size.width(),size.height())*.115);
    const qreal gain=(!active?.15:down?.56:state.selected?1.25:hover?1.12:1.)*(Theme::dark?1.05:1.15);
    const qreal alpha=clear?0.:
        (Theme::dark?.50:.70)*(active?1.:.60);
    const Optics optics{left,middle,right,mix(reflectionCyan,Qt::white,.18),
        mix(colors[3],Qt::white,.18),corner,bevel,gain,alpha,clear,!Theme::dark};
    const QString key=QString("frame-glass-optics-14:%1:%2:%3:%4:%5:%6:%7:%8:%9:%10:%11:%12:%13:%14")
        .arg(size.width()).arg(size.height()).arg(qRound(corner*256)).arg(qRound(bevel*256))
        .arg(optics.left.rgba()).arg(optics.middle.rgba()).arg(optics.right.rgba()).arg(optics.cyan.rgba()).arg(optics.rose.rgba())
        .arg(qRound(gain*1000)).arg(qRound(alpha*1000)).arg(active).arg(clear).arg(optics.reverseLight);
    QPixmap surface;
    auto &cache=materialRasters();
    if(auto *cached=cache.object(key))surface=*cached;
    else {
        surface=QPixmap::fromImage(opticalSurface(size,optics));
        if(!surface.isNull()){
            const qint64 bytes=qint64(surface.width())*surface.height()*qMax(1,surface.depth()/8)+key.size()*2+128;
            cache.insert(key,new QPixmap(surface),int((bytes+1023)/1024));
        }
    }
    if(surface.isNull())return foreground;
    p.save();p.setRenderHint(QPainter::SmoothPixmapTransform,false);
    p.drawPixmap(inverse.mapRect(pixels),surface,QRectF(surface.rect()));p.restore();
    return foreground;
}
qint64 PixelPaint::materialCacheBytes(){return materialRasters().totalCost()*1024LL;}
void PixelPaint::activitySweep(QPainter &p,const QRectF &bounds,qreal radius,const QColor &carrier,qreal phase,qreal ratio,qreal minimumWidth){
    const qreal span=qMax(qreal(Theme::dp(qMax(0.,minimumWidth))),bounds.width()*qBound(0.,ratio,1.));
    const qreal left=bounds.left()-span+(bounds.width()+span)*qBound(0.,phase,1.);
    const QColor accent=Theme::relativeLuminance(carrier)<.5?QColor(Qt::white):Theme::accent;
    QColor base=accent;base.setAlphaF(Theme::dark?.14:.10);
    QColor peak=accent;peak.setAlphaF(Theme::dark?.68:.58);
    QColor clear=accent;clear.setAlpha(0);
    QLinearGradient light(left,0,left+span,0);light.setColorAt(0,clear);light.setColorAt(.48,peak);light.setColorAt(1,clear);
    QPainterPath clip;clip.addRoundedRect(bounds,radius,radius);
    p.save();p.setClipPath(clip,Qt::IntersectClip);p.fillRect(bounds,base);p.fillRect(bounds,light);p.restore();
}
