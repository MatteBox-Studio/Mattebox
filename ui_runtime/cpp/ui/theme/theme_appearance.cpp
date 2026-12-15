#include "theme_appearance.h"
#include "theme.h"
#include "theme_spectrum.h"
#include <QApplication>
#include <QEvent>
#include <QPointer>
#include <QSettings>
#include <QDebug>
#include "../../runtime/runtime_paths.h"
#include "../../runtime/update/launcher_theme.h"
#include <QWidget>
#include <cmath>
#include <array>
#include <algorithm>

namespace {
void saveLauncherAppearance(){
    NativeUpdate::LauncherTheme style;
    const auto background=Theme::surface;
    const auto rgb=[&](const QColor &color){
        const qreal alpha=color.alphaF();
        return NativeUpdate::LauncherRgb{
            static_cast<unsigned char>(qRound(color.red()*alpha+background.red()*(1-alpha))),
            static_cast<unsigned char>(qRound(color.green()*alpha+background.green()*(1-alpha))),
            static_cast<unsigned char>(qRound(color.blue()*alpha+background.blue()*(1-alpha)))};
    };
    style.background=rgb(background);style.border=rgb(Theme::surfaceOutlineColor());
    style.track=rgb(Theme::sliderTrackColor());style.accent=rgb(Theme::accent);
    style.text=rgb(Theme::text);style.muted=rgb(Theme::disabledTextColor());style.status=style.muted;
    style.font=Theme::font().families().join(',').toUtf8().toStdString();
    std::string error;
    if(!NativeUpdate::saveLauncherTheme(std::filesystem::u8path(RuntimePaths::applicationRoot().toUtf8().constData()),style,&error))
        qWarning()<<"Cannot save committed launcher appearance:"<<QString::fromStdString(error);
}
const auto previewEvent=QEvent::Type(QEvent::registerEventType());
constexpr qreal nightBackgroundChroma=.55;
constexpr qreal nightFoundationTint=1./6.;
constexpr qreal nightDecorativeVariation=3.0;
constexpr bool nightMulticolorDecoration=true;
constexpr int nightMulticolorBlend=58982; // 90% of the authored decoration.
constexpr int nightFoundationLift=3;
QRgba64 liftedNightFoundation(QRgba64 color){
    const auto channel=[](int value){return quint16(qMin(65535,value+nightFoundationLift*257));};
    return QRgba64::fromRgba64(channel(color.red()),channel(color.green()),channel(color.blue()),color.alpha());
}
QColor backgroundTone(const QColor &color,bool night){
    if(!night)return color;
    return QColor::fromHslF(qMax(0.,color.hslHueF()),qMin(1.,color.hslSaturationF()*nightBackgroundChroma),color.lightnessF());
}
QColor nightSurfaceColor(const QColor &color){
    const int neutral=(qMax(color.red(),qMax(color.green(),color.blue()))+
        qMin(color.red(),qMin(color.green(),color.blue())))/2;
    const auto channel=[&](int value){return qMin(255,(value*7+neutral+4)/8+Theme::nightSurfaceLift);};
    return QColor(channel(color.red()),channel(color.green()),channel(color.blue()));
}
QColor mix(const QColor &a,const QColor &b,qreal amount){
    return QColor::fromRgbF(a.redF()*(1-amount)+b.redF()*amount,
        a.greenF()*(1-amount)+b.greenF()*amount,a.blueF()*(1-amount)+b.blueF()*amount);
}
QString key(bool night,const char *name){return QString("theme/%1%2").arg(night?"dark":"light",name);}
QColor surfaceTone(const QColor &neutral,const QColor &accent,bool night,qreal brightness){
    // Change hue/chroma without adding a gray overlay or raising the day white ceiling.
    const qreal saturation=accent.hsvSaturationF()*(night?.20+.22*qMax(0.,-brightness):.15);
    const qreal lightness=night?neutral.lightnessF():qBound(0.,
        neutral.lightnessF()-(.015-.010*qAbs(brightness)),1.);
    const auto material=night?Theme::nightMaterialAccent(accent):accent;
    const auto tint=QColor::fromRgb(QColor::fromHslF(qMax(0.,material.hslHueF()),saturation,lightness).rgb());
    return night?mix(neutral,tint,nightFoundationTint):tint;
}
using FieldWeights=std::array<std::array<quint16,3>,48*48>;
const FieldWeights &fieldWeights(){
    static const FieldWeights weights=[]{
        FieldWeights result;
        for(int y=0;y<48;++y)for(int x=0;x<48;++x){
            const qreal u=(x+.5)/48.,v=(y+.5)/48.;
            const auto falloff=[&](qreal cx,qreal cy,qreal sx,qreal sy){
                return std::exp(-((u-cx)*(u-cx)*sx+(v-cy)*(v-cy)*sy));
            };
            // Unequal elliptical lobes avoid a uniform three-way color sweep.
            // Geometry is immutable: exponentials run once, never during preview.
            const qreal a=falloff(-.1,.08,2.7,1.4)+.24*falloff(.68,.74,10,6);
            const qreal b=.88*falloff(1.12,.32,1.7,3.6)+.20*falloff(.20,.55,8,9);
            const qreal c=.76*falloff(.35,1.15,3.9,1.3)+.12*falloff(.82,.05,9,8),sum=a+b+c;
            const int first=qRound(a/sum*65535),second=qRound(b/sum*65535);
            result[y*48+x]={quint16(first),quint16(second),quint16(65535-first-second)};
        }
        return result;
    }();
    return weights;
}
void updateField(QImage &image,const std::array<QColor,3> &colors){
    if(image.size()!=QSize(48,48))image=QImage(48,48,QImage::Format_RGB32);
    const auto &weights=fieldWeights();
    for(int y=0;y<48;++y){
        auto *row=reinterpret_cast<QRgb *>(image.scanLine(y));
        for(int x=0;x<48;++x){
            const auto &w=weights[y*48+x];
            const auto channel=[&](int a,int b,int c){return (a*w[0]+b*w[1]+c*w[2]+32767)/65535;};
            row[x]=qRgb(channel(colors[0].red(),colors[1].red(),colors[2].red()),
                channel(colors[0].green(),colors[1].green(),colors[2].green()),
                channel(colors[0].blue(),colors[1].blue(),colors[2].blue()));
        }
    }
}
void updateSurfaceField(QImage &image,const QImage &background,const QColor &base){
    static const auto weights=[]{
        std::array<quint16,48*48> result{};
        for(int y=0;y<48;++y)for(int x=0;x<48;++x){
            const qreal t=qBound(0.,((x+y)/94.-.20)/.80,1.);
            result[y*48+x]=quint16(qRound(t*t*(3-2*t)*65535));
        }
        return result;
    }();
    const auto format=QImage::Format_RGB32;
    if(image.size()!=QSize(48,48)||image.format()!=format)image=QImage(48,48,format);
    for(int y=0;y<48;++y){
        auto *row=reinterpret_cast<QRgb *>(image.scanLine(y));
        const auto *back=reinterpret_cast<const QRgb *>(background.constScanLine(y));
        for(int x=0;x<48;++x){
            const QColor behind=QColor::fromRgb(back[x]);
            const int blend=(weights[y*48+x]*235+127)/255;
            const auto channel=[&](int foreground,int tail){
                return (foreground*(65535-blend)+tail*blend+32767)/65535;
            };
            row[x]=qPremultiply(qRgba(channel(base.red(),behind.red()),
                channel(base.green(),behind.green()),channel(base.blue(),behind.blue()),255));
        }
    }
}
void updatePreciseFields(QImage &background,QImage &surface,QImage &horizontal,QImage &cardUnderlay,
                         const std::array<QColor,3> &colors,const QColor &base){
    for(auto *image:{&background,&surface})if(image->size()!=QSize(48,48))
        *image=QImage(48,48,QImage::Format_RGBA64_Premultiplied);
    if(cardUnderlay.isNull())cardUnderlay=QImage(48,48,QImage::Format_RGBA64_Premultiplied);
    const auto head=QRgba64::fromArgb32(base.rgb());
    std::array<int,3> commonChroma{};
    if constexpr(nightMulticolorDecoration){
        // Separate neutral foundation, weak common tint and local decorative
        // contrast. Signed RGB subtraction can invent complementary hues, so only
        // intensity uses the local contrast; hue follows the positive palette mix.
        // Geometry totals are immutable and shared by every preview/window.
        static const auto totals=[]{std::array<quint64,3> result{};
            for(const auto &w:fieldWeights())for(int i=0;i<3;++i)result[i]+=w[i];return result;}();
        const auto mean=[&](int a,int b,int c){return int((quint64(a)*257*totals[0]+quint64(b)*257*totals[1]+quint64(c)*257*totals[2]+65535*48*48/2)/(65535*48*48));};
        const std::array<int,3> common={mean(colors[0].red(),colors[1].red(),colors[2].red()),
            mean(colors[0].green(),colors[1].green(),colors[2].green()),mean(colors[0].blue(),colors[1].blue(),colors[2].blue())};
        const int neutral=(*std::min_element(common.begin(),common.end())+*std::max_element(common.begin(),common.end()))/2;
        commonChroma={common[0]-neutral,common[1]-neutral,common[2]-neutral};
    }
    const auto foundation=Theme::background.rgba64();
    const auto ambientColor=Theme::accent.rgba64();
    static const auto topAmbientCoverage=[] {
        std::array<quint16,48*48> result{};
        for(int y=0;y<48;++y)for(int x=0;x<48;++x){
            const qreal dx=((x+.5)/48.-.50)/.60;
            const qreal dy=((y+.5)/48.+.10)/.34;
            const qreal fade=qMax(0.,1.-std::hypot(dx,dy)/.72);
            result[y*48+x]=quint16(qRound(65535*.105*fade));
        }
        return result;
    }();
    const auto foreground=QRgba64::fromRgba64(head.red(),head.green(),head.blue(),26214).premultiplied();
    static const auto decorationCoverage=[]{
        std::array<std::array<quint16,3>,48*48> result{};
        const std::array<QPointF,3> centers={QPointF(.17,.24),QPointF(.82,.30),QPointF(.64,.87)};
        constexpr qreal cutoff=.01831563888873418; // exp(-4), zero at the bounded perimeter.
        for(int y=0;y<48;++y)for(int x=0;x<48;++x)for(int i=0;i<3;++i){
            const qreal dx=((x+.5)/48.-centers[i].x())/.448,dy=((y+.5)/48.-centers[i].y())/.357;
            const qreal distance=dx*dx+dy*dy;
            result[y*48+x][i]=quint16(qRound(65535*(distance<1?qMax(0.,(std::exp(-4*distance)-cutoff)/(1-cutoff)):0.)));
        }
        return result;
    }();
    for(int y=0;y<48;++y){
        auto *back=reinterpret_cast<QRgba64 *>(background.scanLine(y));
        auto *front=reinterpret_cast<QRgba64 *>(surface.scanLine(y));
        auto *card=reinterpret_cast<QRgba64 *>(cardUnderlay.scanLine(y));
        for(int x=0;x<48;++x){
            const auto &coverage=decorationCoverage[y*48+x];
            const auto strongest=std::max_element(coverage.begin(),coverage.end());
            const int blendWeight=int((quint64(nightMulticolorBlend)*(*strongest)+32767)/65535);
            if(blendWeight>0){
                back[x]=colors[strongest-coverage.begin()].rgba64();
                const int localNeutral=(qMax(back[x].red(),qMax(back[x].green(),back[x].blue()))+
                    qMin(back[x].red(),qMin(back[x].green(),back[x].blue())))/2;
                const std::array<int,3> local={int(back[x].red())-localNeutral,int(back[x].green())-localNeutral,int(back[x].blue())-localNeutral};
                const int localMagnitude=qMax(qAbs(local[0]),qMax(qAbs(local[1]),qAbs(local[2])));
                std::array<qreal,3> intensity{};
                for(int i=0;i<3;++i)intensity[i]=commonChroma[i]*nightFoundationTint+(local[i]-commonChroma[i])*nightDecorativeVariation;
                const auto extrema=std::minmax_element(intensity.begin(),intensity.end());
                const qreal lightness=qBound(0.,localNeutral+(*extrema.first+*extrema.second)/2.,65535.);
                const qreal magnitude=qMin((*extrema.second-*extrema.first)/2.,qMin(lightness,65535-lightness));
                const qreal gain=localMagnitude?magnitude/localMagnitude:0.;
                const auto channel=[&](int component){return quint16(qRound(lightness+component*gain));};
                back[x]=QRgba64::fromRgba64(channel(local[0]),channel(local[1]),channel(local[2]),65535);
                const auto blend=[&](int plain,int decorated){return quint16(
                    (quint64(plain)*(65535-blendWeight)+quint64(decorated)*blendWeight+32767)/65535);};
                back[x]=QRgba64::fromRgba64(blend(foundation.red(),back[x].red()),
                    blend(foundation.green(),back[x].green()),blend(foundation.blue(),back[x].blue()),65535);
            }else back[x]=foundation;
            back[x]=liftedNightFoundation(back[x]);
            const auto ambient=topAmbientCoverage[y*48+x];
            if(ambient){
                const auto blend=[ambient](quint16 base,quint16 tint){
                    return quint16((quint64(base)*(65535-ambient)+quint64(tint)*ambient+32767)/65535);
                };
                back[x]=QRgba64::fromRgba64(blend(back[x].red(),ambientColor.red()),
                    blend(back[x].green(),ambientColor.green()),blend(back[x].blue(),ambientColor.blue()),65535);
            }
            if constexpr(ThemeAppearance::nightCardGradient){
                const qreal progress=(x+y)/94.;
                const quint16 alpha=quint16(qRound(65535*(1.-.60*progress)));
                card[x]=back[x];
                front[x]=QRgba64::fromRgba64(head.red(),head.green(),head.blue(),alpha).premultiplied();
            }else {card[x]=head;front[x]=foreground;}
        }
    }
    if(horizontal.size()!=QSize(48,1))horizontal=QImage(48,1,QImage::Format_RGBA64_Premultiplied);
    auto *strip=reinterpret_cast<QRgba64 *>(horizontal.scanLine(0));
    for(int x=0;x<48;++x)strip[x]=reinterpret_cast<const QRgba64 *>(surface.constScanLine(x))[x];
}
void quantizeField(QImage &destination,const QImage &source,QImage::Format format){
    if(destination.size()!=source.size()||destination.format()!=format)destination=QImage(source.size(),format);
    for(int y=0;y<source.height();++y){
        auto *out=reinterpret_cast<QRgb *>(destination.scanLine(y));
        const auto *in=reinterpret_cast<const QRgba64 *>(source.constScanLine(y));
        for(int x=0;x<source.width();++x)out[x]=in[x].toArgb32();
    }
}
}
ThemeAppearance::ThemeAppearance(QObject *parent):QObject(parent){}
ThemeAppearance *ThemeAppearance::instance(){
    static QPointer<ThemeAppearance> owner;
    if(!owner)owner=new ThemeAppearance(qApp);
    return owner;
}
void ThemeAppearance::beginTransition(){
    m_transitionActive=true;emit transitionStarted();
}
void ThemeAppearance::setTransitionProgress(qreal progress){
    if(m_transitionActive)emit transitionProgress(qBound<qreal>(0,progress,1));
}
void ThemeAppearance::endTransition(){
    if(!m_transitionActive)return;
    emit transitionProgress(1);m_transitionActive=false;emit transitionFinished();
}
QColor ThemeAppearance::primary(bool night) const{return m_primary[int(night)];}
QList<QColor> ThemeAppearance::colorPresets(bool night) const{
    auto settings=RuntimePaths::settings();
    const auto name=key(night,"ColorPresets");
    QList<QColor> result;
    if(!settings.contains(name)){
        result.append(night?QColor("#2690BD"):defaultPrimary(false));
        result.append(QColor(night?"#62B451":"#499852"));
    }else{
        const auto values=settings.value(name).toStringList();
        for(int i=0;i<qMin(5,int(values.size()));++i){
            const QColor color(values[i]);
            result.append(color.isValid()?QColor::fromRgb(color.rgb()):QColor());
        }
    }
    while(result.size()<5)result.append(QColor());
    return result;
}
void ThemeAppearance::setColorPresets(bool night,const QList<QColor> &colors){
    QStringList values;
    for(int i=0;i<5;++i){
        const QColor color=colors.value(i);
        values.append(color.isValid()?color.name(QColor::HexRgb).toUpper():QString());
    }
    auto settings=RuntimePaths::settings();
    settings.setValue(key(night,"ColorPresets"),values);
    settings.sync();
    if(settings.status()!=QSettings::NoError){qWarning()<<"Cannot save color presets:"<<settings.status();return;}
    emit colorPresetsChanged(night);
}
qreal ThemeAppearance::brightness(bool night) const{return m_brightness[int(night)];}
bool ThemeAppearance::colorButtonVisible() const{return m_visible;}
void ThemeAppearance::initialize(){
    auto settings=RuntimePaths::settings();
    const qreal card=settings.value(key(true,"CardBrightness"),defaultCardBrightness()).toDouble();
    m_cardBrightness=std::isfinite(card)?qBound(0.,card,1.):defaultCardBrightness();
    for(bool night:{false,true}){
        const QColor color(settings.value(key(night,"PrimaryColor"),defaultPrimary(night).name()).toString());
        m_primary[int(night)]=color.isValid()?color:defaultPrimary(night);
        const auto value=settings.value(key(night,"SurfaceBrightness"),defaultBrightness(night)).toDouble();
        m_brightness[int(night)]=std::isfinite(value)?qBound(minimumBrightness(night),value,maximumBrightness(night)):defaultBrightness(night);
    }
    m_visible=settings.value("ui/showColorButton",true).toBool();
    const bool overridden=qEnvironmentVariableIsSet("WIDGETS_THEME");
    const QString mode=overridden?qEnvironmentVariable("WIDGETS_THEME"):settings.value("theme/mode","light").toString();
    Theme::setDark(overridden?mode!="light":mode=="dark");
    applyColors();
    saveLauncherAppearance();
}
void ThemeAppearance::preview(const QColor &color,qreal brightness,qreal cardBrightness){
    if(!color.isValid()||!std::isfinite(brightness))return;
    // Display RGB buckets avoid invalidating the UI for sub-channel HSV noise.
    m_pendingPrimary=QColor::fromRgb(color.rgb());
    m_pendingBrightness=qRound(qBound(minimumBrightness(Theme::dark),brightness,maximumBrightness(Theme::dark))*1000)/1000.;
    m_pendingCardBrightness=Theme::dark&&std::isfinite(cardBrightness)?qBound(0.,cardBrightness,1.):m_cardBrightness;
    m_pending=true;
    if(!m_posted){m_posted=true;QCoreApplication::postEvent(this,new QEvent(previewEvent));}
}
bool ThemeAppearance::event(QEvent *event){
    if(event->type()==previewEvent){m_posted=false;flushPreview();return true;}
    return QObject::event(event);
}
void ThemeAppearance::flushPreview(){
    if(!m_pending)return;
    m_pending=false;
    const int mode=int(Theme::dark);
    if(m_primary[mode]==m_pendingPrimary&&qFuzzyCompare(1+m_brightness[mode],1+m_pendingBrightness)&&m_cardBrightness==m_pendingCardBrightness)return;
    m_primary[mode]=m_pendingPrimary;m_brightness[mode]=m_pendingBrightness;
    m_cardBrightness=m_pendingCardBrightness;
    applyColors();
}
void ThemeAppearance::commit(){
    flushPreview();
    auto settings=RuntimePaths::settings();
    settings.setValue("theme/mode",Theme::dark?"dark":"light");
    settings.setValue(key(Theme::dark,"PrimaryColor"),primary(Theme::dark).name(QColor::HexRgb).toUpper());
    settings.setValue(key(Theme::dark,"SurfaceBrightness"),brightness(Theme::dark));
    if(Theme::dark)settings.setValue(key(true,"CardBrightness"),m_cardBrightness);
    settings.sync();
    if(settings.status()==QSettings::NoError)saveLauncherAppearance();
    else qWarning()<<"Cannot commit appearance settings:"<<settings.fileName()<<settings.status();
}
void ThemeAppearance::cancel(const QColor &color,qreal brightness,qreal cardBrightness){
    m_pending=false;m_primary[int(Theme::dark)]=color;m_brightness[int(Theme::dark)]=brightness;
    if(Theme::dark&&std::isfinite(cardBrightness))m_cardBrightness=qBound(0.,cardBrightness,1.);
    applyColors();
}
void ThemeAppearance::setColorButtonVisible(bool visible){
    if(m_visible==visible)return;m_visible=visible;
    RuntimePaths::settings().setValue("ui/showColorButton",visible);emit colorButtonVisibilityChanged(visible);
}
void ThemeAppearance::applyColors(){
    Theme::accent=primary(Theme::dark);
    Theme::primaryText=Theme::filledButtonTextColor(Theme::accent);
    const qreal value=brightness(Theme::dark);
    const QColor base(Theme::dark?"#202020":"#fcfcfc");
    const QColor panel(Theme::dark?"#303030":"#ffffff");
    // Keep the authored multicolor field while giving day cards a clear
    // luminance step from the clean window foundation.
    Theme::background=mix(base,QColor(Theme::dark?(value<0?"#000000":"#3b3b3b"):
        (value<0?"#e9ebef":"#ffffff")),qAbs(value));
    const QColor neutralSurface=mix(panel,QColor(Theme::dark?(value<0?"#0d0d0d":"#505050"):
        (value<0?"#f5f5f7":"#ffffff")),qAbs(value));
    Theme::surface=surfaceTone(neutralSurface,Theme::accent,Theme::dark,value);
    if(Theme::dark){
        Theme::surface=nightSurfaceColor(Theme::surface);
        m_nightInputBase=Theme::surface;
    }
    if(Theme::dark&&m_cardBrightness!=0){
        const int lift=qRound(nightCardMaximumLift*m_cardBrightness);
        const auto base=Theme::surface;
        Theme::surface=QColor(qMin(255,base.red()+lift),qMin(255,base.green()+lift),qMin(255,base.blue()+lift));
    }
    {
        const qreal darkest=qBound(0.,(-value-.65)/.35,1.);
        const qreal strength=Theme::dark?.036+.039*darkest*darkest*(3-2*darkest):.065;
        auto spectrum=Theme::accentSpectrum(Theme::dark?Theme::nightMaterialAccent(Theme::accent):Theme::accent,Theme::dark?.60:1.);
        const QColor neutral=Theme::background;
        const auto tint=backgroundTone(mix(neutral,spectrum[0],strength),Theme::dark);
        Theme::background=Theme::dark?mix(neutral,tint,nightFoundationTint):QColor::fromRgb(tint.rgb());
        if(Theme::dark){
            spectrum=Theme::nightDecorativeSpectrum(Theme::accent,.72);
        }
        const std::array<QColor,3> colors={backgroundTone(mix(neutral,spectrum[1],strength),Theme::dark),
            backgroundTone(mix(neutral,spectrum[2],strength*(Theme::dark?1.:.82)),Theme::dark),
            backgroundTone(mix(neutral,spectrum[3],strength*.60),Theme::dark)};
        const std::array<QRgb,3> key={colors[0].rgb(),colors[1].rgb(),colors[2].rgb()};
        bool changed=m_backgroundImage.isNull()||key!=m_backgroundKey;
        if(m_backgroundImage.isNull()||key!=m_backgroundKey){
            // Release the brush before writing to preserve a unique bounded buffer.
            if(!Theme::dark){
                Theme::backgroundField=QBrush();updateField(m_backgroundImage,colors);
                Theme::backgroundField=QBrush(m_backgroundImage);
            }
            m_backgroundKey=key;
        }
        const std::array<QRgb,5> surfaceKey={key[0],key[1],key[2],Theme::surface.rgb(),Theme::dark?Theme::accent.rgb():0};
        if(m_surfaceImage.isNull()||surfaceKey!=m_surfaceKey||m_surfaceNight!=Theme::dark){
            changed=true;
            if(!Theme::dark){
                Theme::surfaceField=QBrush();
                updateSurfaceField(m_surfaceImage,m_backgroundImage,Theme::surface);
                Theme::surfaceField=QBrush(m_surfaceImage);
                Theme::surfaceHorizontalField=QBrush();
                if(m_surfaceHorizontalImage.size()!=QSize(48,1)||m_surfaceHorizontalImage.format()!=m_surfaceImage.format())
                    m_surfaceHorizontalImage=QImage(48,1,m_surfaceImage.format());
                auto *row=reinterpret_cast<QRgb *>(m_surfaceHorizontalImage.scanLine(0));
                for(int x=0;x<48;++x)row[x]=m_surfaceImage.pixel(x,x);
                Theme::surfaceHorizontalField=QBrush(m_surfaceHorizontalImage);
            }
            m_surfaceKey=surfaceKey;m_surfaceNight=Theme::dark;
        }
        if(Theme::dark){
            if(changed||m_preciseBackground.isNull()){
                updatePreciseFields(m_preciseBackground,m_preciseSurface,m_preciseHorizontal,m_preciseCardUnderlay,colors,Theme::surface);
                // One high-precision producer also owns the bounded legacy fallback.
                Theme::backgroundField=QBrush();Theme::surfaceField=QBrush();Theme::surfaceHorizontalField=QBrush();
                quantizeField(m_backgroundImage,m_preciseBackground,QImage::Format_RGB32);
                quantizeField(m_surfaceImage,m_preciseSurface,QImage::Format_ARGB32_Premultiplied);
                quantizeField(m_surfaceHorizontalImage,m_preciseHorizontal,QImage::Format_ARGB32_Premultiplied);
                Theme::backgroundField=QBrush(m_backgroundImage);Theme::surfaceField=QBrush(m_surfaceImage);
                Theme::surfaceHorizontalField=QBrush(m_surfaceHorizontalImage);
            }
        }else{m_preciseBackground=QImage();m_preciseSurface=QImage();m_preciseHorizontal=QImage();m_preciseCardUnderlay=QImage();}
    }
    if(Theme::dark)Theme::background=QColor::fromRgba64(liftedNightFoundation(Theme::background.rgba64()));
    Theme::selection=Theme::accent==QColor("#106ebe")?QColor(Theme::dark?"#184567":"#eaf3fd"):
        mix(Theme::dark?Theme::surface:QColor(Qt::white),Theme::accent,Theme::dark?.32:.10);
    if(Theme::dark){
        const auto readable=[&](QColor color,qreal contrast){
            const qreal limit=(Theme::relativeLuminance(Theme::text)+.05)/contrast-.05;
            while(Theme::relativeLuminance(color)>limit)color=color.darker(102);
            return color;
        };
        Theme::hover=readable(mix(Theme::surface,Theme::accent,.30),6.);
        Theme::pressed=readable(mix(Theme::surface,Theme::accent,.44),5.);
        Theme::selection=readable(mix(Theme::surface,Theme::accent,.52),4.5);
    }else{
        const qreal dim=qMax(0.,-value);
        Theme::hover=mix(Theme::surface,Theme::accent,.07+.05*dim);
        if(dim>0)Theme::selection=mix(Theme::surface,Theme::accent,.10+.12*dim);
    }
    const auto palette=Theme::palette();if(qApp->palette()!=palette)qApp->setPalette(palette);
    for(auto *widget:QApplication::allWidgets()){
        const auto colors=Theme::palette(widget);if(widget->palette()!=colors)widget->setPalette(colors);
        if(widget->isVisible())widget->update();
    }
    emit changed();
}
