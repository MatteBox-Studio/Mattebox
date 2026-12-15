#include "thin_line_raster.h"
#include <algorithm>
#include <cmath>
#if defined(STARFIELD_AVX2) && defined(_MSC_VER)
#include <intrin.h>
#endif
bool ThinLineRaster::avx2Available(){
#if defined(STARFIELD_AVX2) && defined(_MSC_VER)
  static const bool available=[]{
    int values[4];
    __cpuidex(values,0,0);
    if(values[0]<7)return false;
    __cpuidex(values,1,0);
    if((values[2]&((1<<27)|(1<<28)))!=((1<<27)|(1<<28))||(_xgetbv(0)&6)!=6)return false;
    __cpuidex(values,7,0);
    return (values[1]&(1<<5))!=0;
  }();
  return available;
#elif defined(STARFIELD_AVX2)
  return __builtin_cpu_supports("avx2");
#else
  return false;
#endif
}
namespace {
float cdf(float t,float a,float b){if(a*b<.001f)return std::clamp((t+.5f*std::max(a,b))/std::max(a,b),0.f,1.f);float s=t+.5f*(a+b);float p=std::max(s,0.f),q=std::max(s-a,0.f),r=std::max(s-b,0.f),u=std::max(s-a-b,0.f);return std::clamp((p*p-q*q-r*r+u*u)/(2*a*b),0.f,1.f);}
quint32 blend(quint32 dst,quint32 rgb,int alpha){const quint32 inverse=255-alpha;quint32 rb=(rgb&0xff00ff)*alpha+(dst&0xff00ff)*inverse+0x800080;rb=(rb+((rb>>8)&0xff00ff))>>8;quint32 g=(rgb&0xff00)*alpha+(dst&0xff00)*inverse+0x8000;g=(g+((g>>8)&0xff00))>>8;const quint32 a=alpha*255+(dst>>24)*inverse+128;return (((a+(a>>8))>>8)<<24)|(rb&0xff00ff)|(g&0xff00);}
}
void ThinLineRaster::draw(quint32 *pixels,int width,int height,int stride,float ax,float ay,float bx,float by,float radius,quint32 rgb,float alpha){
  #ifdef STARFIELD_AVX2
  if(avx2Available()){drawAvx2(pixels,width,height,stride,ax,ay,bx,by,radius,rgb,alpha);return;}
  #endif
  const float dx=bx-ax,dy=by-ay,len=std::sqrt(dx*dx+dy*dy);if(len<1e-6f)return;
  const float tx=dx/len,ty=dy/len,nx=-ty,ny=tx,a=std::abs(nx),b=std::abs(ny),edge=radius+1;
  const int y0=std::max(0,int(std::floor(std::min(ay,by)-edge))),y1=std::min(height-1,int(std::ceil(std::max(ay,by)+edge)));
  for(int y=y0;y<=y1;++y){float left=std::min(ax,bx)-edge,right=std::max(ax,bx)+edge;
    if(a>.0001f){float center=ax+(y+.5f-ay)*dx/dy,span=edge/a;left=std::max(left,center-span);right=std::min(right,center+span);}
    int x0=std::max(0,int(std::floor(left))),x1=std::min(width-1,int(std::ceil(right)));auto row=pixels+y*stride;
    for(int x=x0;x<=x1;++x){float px=x+.5f-ax,py=y+.5f-ay,t=px*tx+py*ty,d=px*nx+py*ny,coverage;
      if(t>=0&&t<=len)coverage=cdf(radius-d,a,b)-cdf(-radius-d,a,b);
      else{float ox=px-tx*std::clamp(t,0.f,len),oy=py-ty*std::clamp(t,0.f,len),distance=std::sqrt(ox*ox+oy*oy);coverage=std::clamp(.5f+radius-distance,0.f,1.f)-std::clamp(.5f-radius-distance,0.f,1.f);}
      int value=int(std::clamp(coverage*alpha*255+.5f,0.f,255.f));if(value)row[x]=blend(row[x],rgb,value);
    }
  }
}
