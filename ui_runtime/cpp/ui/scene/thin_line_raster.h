#pragma once
#include <QtGlobal>
namespace ThinLineRaster {
// Immediate, source-over, premultiplied ARGB32 destination. No allocation or state
// cache. Row bounds restrict work to the original round stroke's footprint.
void draw(quint32 *pixels,int width,int height,int stride,float ax,float ay,float bx,float by,float radius,quint32 rgb,float alpha);
void drawAvx2(quint32 *pixels,int width,int height,int stride,float ax,float ay,float bx,float by,float radius,quint32 rgb,float alpha);
bool avx2Available();
}
