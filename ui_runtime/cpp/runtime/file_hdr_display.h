#pragma once
#include <QtGlobal>
#include <ImfChromaticities.h>
#include <cmath>
#include <exception>
namespace HdrDisplay {
inline int displayByte(float value){
  if(!std::isfinite(value)||value<=0)return 0;
  const double v=qMin(double(value),1.e6);
  const double mapped=qBound(0.,v*(2.51*v+.03)/(v*(2.43*v+.59)+.14),1.);
  const double srgb=mapped<=.0031308?12.92*mapped:1.055*std::pow(mapped,1./2.4)-.055;
  return qBound(0,qRound(srgb*255),255);
}
inline bool chromaticities(const Imf::Chromaticities &chroma,Imath::M44f &transform,Imath::V3f *weights=nullptr){
  if(!(chroma.white.y>0))return false;
  try {
    const auto sourceToXYZ=Imf::RGBtoXYZ(chroma,1);const Imf::Chromaticities target;
    const Imath::M44f bradford(.8951f,-.7502f,.0389f,0,.2664f,1.7135f,-.0685f,0,-.1614f,.0367f,1.0296f,0,0,0,0,1);
    const Imath::V3f sourceWhite(chroma.white.x/chroma.white.y,1,(1-chroma.white.x-chroma.white.y)/chroma.white.y);
    const Imath::V3f targetWhite(target.white.x/target.white.y,1,(1-target.white.x-target.white.y)/target.white.y);
    const auto from=sourceWhite*bradford,to=targetWhite*bradford;Imath::M44f ratio;
    ratio[0][0]=to.x/from.x;ratio[1][1]=to.y/from.y;ratio[2][2]=to.z/from.z;
    const auto result=sourceToXYZ*bradford*ratio*bradford.inverse()*Imf::XYZtoRGB(target,1);
    for(int y=0;y<4;++y)for(int x=0;x<4;++x)if(!std::isfinite(result[y][x]))return false;
    transform=result;if(weights)*weights={sourceToXYZ[0][1],sourceToXYZ[1][1],sourceToXYZ[2][1]};return true;
  }catch(const std::exception &){return false;}
}
}
