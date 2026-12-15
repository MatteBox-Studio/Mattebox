#pragma once
#include <QColor>
#include <array>
#include <cmath>

namespace Theme {
inline QColor nightMaterialAccent(const QColor &accent){
    const qreal hue=qMax(0.,accent.hslHueF())*360.;
    const auto smooth=[](qreal value){value=qBound(0.,value,1.);return value*value*(3-2*value);};
    const qreal shift=20*smooth((hue-165)/30)*(1-smooth((hue-220)/35));
    return QColor::fromHslF(std::fmod(hue+shift,360.)/360.,accent.hslSaturationF(),accent.lightnessF(),accent.alphaF());
}
// One hue family owns both the home field and optical control materials.
inline std::array<QColor,4> accentSpectrum(const QColor &accent,qreal hueSpread=1.){
    const qreal hue=qMax(0.,accent.hsvHueF()),saturation=accent.hsvSaturationF();
    std::array<QColor,4> colors;
    const std::array<qreal,4> offsets={0.,-.10,.085,.21};
    for(size_t i=0;i<colors.size();++i)
        colors[i]=QColor::fromHsvF(std::fmod(hue+offsets[i]*hueSpread+1.,1.),saturation,1.);
    return colors;
}
inline std::array<QColor,4> nightDecorativeSpectrum(const QColor &accent,qreal hueSpread){
    return accentSpectrum(accent,hueSpread);
}
}
