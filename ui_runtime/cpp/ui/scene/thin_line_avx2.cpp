#include "thin_line_raster.h"
#include <immintrin.h>
#include <algorithm>
#include <cmath>
namespace {
__m256 cdf8(__m256 t,float a,float b){const auto zero=_mm256_setzero_ps(),one=_mm256_set1_ps(1);
  if(a*b<.001f){float width=std::max(a,b);return _mm256_min_ps(one,_mm256_max_ps(zero,_mm256_mul_ps(_mm256_add_ps(t,_mm256_set1_ps(.5f*width)),_mm256_set1_ps(1/width))));}
  auto s=_mm256_add_ps(t,_mm256_set1_ps(.5f*(a+b))),p=_mm256_max_ps(s,zero),q=_mm256_max_ps(_mm256_sub_ps(s,_mm256_set1_ps(a)),zero),r=_mm256_max_ps(_mm256_sub_ps(s,_mm256_set1_ps(b)),zero),u=_mm256_max_ps(_mm256_sub_ps(s,_mm256_set1_ps(a+b)),zero);
  auto v=_mm256_mul_ps(_mm256_add_ps(_mm256_sub_ps(_mm256_sub_ps(_mm256_mul_ps(p,p),_mm256_mul_ps(q,q)),_mm256_mul_ps(r,r)),_mm256_mul_ps(u,u)),_mm256_set1_ps(1/(2*a*b)));
  return _mm256_min_ps(one,_mm256_max_ps(zero,v));
}
float cdf(float t,float a,float b){if(a*b<.001f){float width=std::max(a,b);return std::clamp((t+.5f*width)/width,0.f,1.f);}float s=t+.5f*(a+b),p=std::max(s,0.f),q=std::max(s-a,0.f),r=std::max(s-b,0.f),u=std::max(s-a-b,0.f);return std::clamp((p*p-q*q-r*r+u*u)/(2*a*b),0.f,1.f);}
quint32 blend(quint32 dst,quint32 rgb,int alpha){quint32 inverse=255-alpha,rb=(rgb&0xff00ff)*alpha+(dst&0xff00ff)*inverse+0x800080,g=(rgb&0xff00)*alpha+(dst&0xff00)*inverse+0x8000;const quint32 a=alpha*255+(dst>>24)*inverse+128;return (((a+(a>>8))>>8)<<24)|(((rb+((rb>>8)&0xff00ff))>>8)&0xff00ff)|(((g+((g>>8)&0xff00))>>8)&0xff00);}
}
void ThinLineRaster::drawAvx2(quint32 *pixels,int width,int height,int stride,float ax,float ay,float bx,float by,float radius,quint32 rgb,float alpha){
  const float dx=bx-ax,dy=by-ay,len=std::sqrt(dx*dx+dy*dy);if(len<1e-6f)return;
  const float tx=dx/len,ty=dy/len,nx=-ty,ny=tx,a=std::abs(nx),b=std::abs(ny),edge=radius+1;
  const int y0=std::max(0,int(std::floor(std::min(ay,by)-edge))),y1=std::min(height-1,int(std::ceil(std::max(ay,by)+edge)));
  const auto maskRB=_mm256_set1_epi32(0xff00ff),maskG=_mm256_set1_epi32(0xff00),sourceRB=_mm256_set1_epi32(rgb&0xff00ff),sourceG=_mm256_set1_epi32(rgb&0xff00),full=_mm256_set1_epi32(255);
  for(int y=y0;y<=y1;++y){float left=std::min(ax,bx)-edge,right=std::max(ax,bx)+edge;
    if(a>.0001f){float center=ax+(y+.5f-ay)*dx/dy,span=edge/a;left=std::max(left,center-span);right=std::min(right,center+span);}
    int x=std::max(0,int(std::floor(left))),x1=std::min(width-1,int(std::ceil(right)));auto row=pixels+y*stride;const float py=y+.5f-ay;
    for(;x<=x1;){float t0=(x+.5f-ax)*tx+py*ty,t7=(x+7.5f-ax)*tx+py*ty;
      if(std::min(t0,t7)>=0&&std::max(t0,t7)<=len){
        auto px=_mm256_add_ps(_mm256_set1_ps(x+.5f-ax),_mm256_setr_ps(0,1,2,3,4,5,6,7));
        auto distance=_mm256_add_ps(_mm256_mul_ps(px,_mm256_set1_ps(nx)),_mm256_set1_ps(py*ny));
        auto coverage=_mm256_sub_ps(cdf8(_mm256_sub_ps(_mm256_set1_ps(radius),distance),a,b),cdf8(_mm256_sub_ps(_mm256_set1_ps(-radius),distance),a,b));
        auto amounts=_mm256_cvtps_epi32(_mm256_min_ps(_mm256_set1_ps(255),_mm256_max_ps(_mm256_setzero_ps(),_mm256_mul_ps(coverage,_mm256_set1_ps(alpha*255)))));
        auto mask=_mm256_cmpgt_epi32(_mm256_set1_epi32(x1+1),_mm256_add_epi32(_mm256_set1_epi32(x),_mm256_setr_epi32(0,1,2,3,4,5,6,7)));
        auto inverse=_mm256_sub_epi32(full,amounts),dst=_mm256_maskload_epi32(reinterpret_cast<const int*>(row+x),mask);
        auto rb=_mm256_add_epi32(_mm256_add_epi32(_mm256_mullo_epi32(sourceRB,amounts),_mm256_mullo_epi32(_mm256_and_si256(dst,maskRB),inverse)),_mm256_set1_epi32(0x800080));
        auto g=_mm256_add_epi32(_mm256_add_epi32(_mm256_mullo_epi32(sourceG,amounts),_mm256_mullo_epi32(_mm256_and_si256(dst,maskG),inverse)),_mm256_set1_epi32(0x8000));
        rb=_mm256_and_si256(_mm256_srli_epi32(_mm256_add_epi32(rb,_mm256_and_si256(_mm256_srli_epi32(rb,8),maskRB)),8),maskRB);
        g=_mm256_and_si256(_mm256_srli_epi32(_mm256_add_epi32(g,_mm256_and_si256(_mm256_srli_epi32(g,8),maskG)),8),maskG);
        auto aOut=_mm256_add_epi32(_mm256_add_epi32(_mm256_mullo_epi32(amounts,full),
            _mm256_mullo_epi32(_mm256_srli_epi32(dst,24),inverse)),_mm256_set1_epi32(128));
        aOut=_mm256_slli_epi32(_mm256_srli_epi32(_mm256_add_epi32(aOut,_mm256_srli_epi32(aOut,8)),8),24);
        _mm256_maskstore_epi32(reinterpret_cast<int*>(row+x),mask,_mm256_or_si256(aOut,_mm256_or_si256(rb,g)));
        x+=8;
      }else{
        float px=x+.5f-ax,t=px*tx+py*ty,d=px*nx+py*ny,coverage;
        if(t>=0&&t<=len)coverage=cdf(radius-d,a,b)-cdf(-radius-d,a,b);
        else{float ox=px-tx*std::clamp(t,0.f,len),oy=py-ty*std::clamp(t,0.f,len),distance=std::sqrt(ox*ox+oy*oy);coverage=std::clamp(.5f+radius-distance,0.f,1.f)-std::clamp(.5f-radius-distance,0.f,1.f);}
        int value=int(std::clamp(coverage*alpha*255+.5f,0.f,255.f));if(value)row[x]=blend(row[x],rgb,value);++x;
      }
    }
  }
}
