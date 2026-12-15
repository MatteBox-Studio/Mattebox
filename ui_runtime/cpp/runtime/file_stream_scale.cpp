// Bounded-row adaptation of Qt's qimagescale.cpp.
// Copyright (C) 2016 The Qt Company Ltd.
// Copyright (C) 2004, 2005 Daniel M. Duley, Carsten Haitzler and contributors,
// Willem Monsuwe <willem@stack.nl>.
// SPDX-License-Identifier: BSD-2-Clause AND Imlib2
// Source: dev/third_party/qtbase, commit 788a8c29, src/gui/painting/qimagescale.cpp.
// The full Imlib2 license is in dev/third_party/qt_stream_scale/NOTICE.txt.
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
// 1. Redistributions of source code must retain the above copyright notice,
//    this list of conditions and the following disclaimer.
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
// THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR IMPLIED
// WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO
// EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS;
// OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
// WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
// OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF
// ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "file_stream_scale.h"
#include <array>
#include <vector>
#include <algorithm>

using Pixel = std::array<int, 4>;
static Pixel unpack(QRgb p) { return {qRed(p),qGreen(p),qBlue(p),qAlpha(p)}; }
static Pixel mix(const Pixel &a,const Pixel &b,int weight) {
    Pixel out{};for(int c=0;c<4;++c)out[c]=(a[c]*(256-weight)+b[c]*weight)>>8;return out;
}
static QRgb pack(const Pixel &p) { return qRgba(p[0],p[1],p[2],p[3]); }
struct Axis { int point,alpha,step; bool up; };
static Axis axis(int source,int target,int output) {
    const bool up=target>=source;
    const qint64 inc=(qint64(source)<<16)/target;
    const qint64 value=(up?0x8000LL*source/target-0x8000:0)+inc*output;
    const int point=int(std::max(qint64(0),value>>16));
    if(up) return {point,point>=source-1||value<0?0:int((value>>8)&255),0,true};
    const int cp=int(((qint64(target)<<14)+source-1)/source);
    return {point,int(((0x10000-(value&0xffff))*cp)>>16),cp,false};
}
template<class F> static void weights(const Axis &a,F f) {
    f(a.point,a.alpha);int rest=(1<<14)-a.alpha;int position=a.point;
    while(rest>a.step){++position;f(position,a.step);rest-=a.step;}
    ++position;if(rest)f(position,rest);
}
static Pixel area(const QRgb *row,const Axis &x) {
    Pixel total{};weights(x,[&](int at,int w){const auto p=unpack(row[at]);for(int c=0;c<4;++c)total[c]+=p[c]*w;});return total;
}
QImage FileStreamScale::read(const QSize &source,const QSize &target,QImage::Format format,const ReadRow &reader,const std::atomic_bool *cancel) {
    if (!source.isValid() || source.width()>1048576 || source.height()>1048576 ||
        !target.isValid() || target.width()>16384 || target.height()>16384 ||
        qint64(target.width())*target.height()>16*1024*1024 || !reader ||
        (format!=QImage::Format_RGB32 && format!=QImage::Format_ARGB32_Premultiplied)) return {};
    QImage out;out=QImage(target,format);if(out.isNull())return {};
    const int sw=source.width(),sh=source.height(),dw=target.width(),dh=target.height();
    const bool xUp=dw>=sw,yUp=dh>=sh;
    std::vector<QRgb> rows[2];rows[0].resize(sw);const int rowCount=yUp&&xUp?2:1;if(rowCount==2)rows[1].resize(sw);
    int indices[2]={-1,-1};int nextSlot=0;
    auto rowAt=[&](int y)->const QRgb * {
        if(y<0||y>=sh||(cancel&&cancel->load()))return nullptr;
        for(int i=0;i<rowCount;++i)if(indices[i]==y){nextSlot=rowCount==2?1-i:0;return rows[i].data();}
        const int slot=nextSlot;nextSlot=rowCount==2?1-nextSlot:0;
        if(!reader(y,rows[slot].data()))return nullptr;
        indices[slot]=y;return rows[slot].data();
    };
    std::vector<Axis> xs;xs.reserve(dw);for(int x=0;x<dw;++x)xs.push_back(axis(sw,dw,x));
    std::vector<Pixel> verticalSum;
    std::vector<std::array<quint32,4>> areaSum;
    if(!yUp){if(xUp)verticalSum.resize(sw);else areaSum.resize(dw);}
    std::vector<Pixel> filtered[2];int filteredIndex[2]={-1,-1},filteredSlot=0;
    auto filteredRow=[&](int y)->const Pixel * {
        for(int i=0;i<2;++i)if(filteredIndex[i]==y){filteredSlot=1-i;return filtered[i].data();}
        const auto *row=rowAt(y);if(!row)return nullptr;
        const int slot=filteredSlot;filteredSlot=1-slot;filtered[slot].resize(dw);
        for(int x=0;x<dw;++x)filtered[slot][x]=area(row,xs[x]);
        filteredIndex[slot]=y;return filtered[slot].data();
    };
    for(int y=0;y<dh;++y){
        if(cancel&&cancel->load())return {};
        auto ya=axis(sh,dh,y);auto *dst=reinterpret_cast<QRgb *>(out.scanLine(y));
        if(ya.up&&!xUp){
            const auto *a=filteredRow(ya.point);if(!a)return {};
            const auto *b=ya.alpha?filteredRow(ya.point+1):a;if(!b)return {};
            for(int x=0;x<dw;++x){auto p=ya.alpha?mix(a[x],b[x],ya.alpha):a[x];for(auto &c:p)c>>=14;dst[x]=pack(p);}
        }else if(ya.up){
            const auto *a=rowAt(ya.point);if(!a)return {};
            const auto *b=ya.alpha?rowAt(ya.point+1):a;if(!b)return {};
            for(int x=0;x<dw;++x){const auto xa=xs[x];Pixel p{};
                if(xa.up){p=unpack(a[xa.point]);if(ya.alpha)p=mix(p,unpack(b[xa.point]),ya.alpha);
                    if(xa.alpha){auto right=unpack(a[xa.point+1]);if(ya.alpha)right=mix(right,unpack(b[xa.point+1]),ya.alpha);p=mix(p,right,xa.alpha);}}
                else {p=area(a,xa);if(ya.alpha)p=mix(p,area(b,xa),ya.alpha);for(auto &c:p)c>>=14;}
                dst[x]=pack(p);
            }
        }else if(xs[0].up){
            std::fill(verticalSum.begin(),verticalSum.end(),Pixel{});
            bool ok=true;weights(ya,[&](int sy,int w){if(!ok)return;const auto *row=rowAt(sy);if(!row){ok=false;return;}for(int x=0;x<sw;++x){auto p=unpack(row[x]);for(int c=0;c<4;++c)verticalSum[x][c]+=p[c]*w;}});if(!ok)return {};
            for(int x=0;x<dw;++x){const auto xa=xs[x];auto p=verticalSum[xa.point];if(xa.alpha)p=mix(p,verticalSum[xa.point+1],xa.alpha);for(auto &c:p)c>>=14;dst[x]=pack(p);}
        }else{
            std::fill(areaSum.begin(),areaSum.end(),std::array<quint32,4>{});
            bool ok=true;weights(ya,[&](int sy,int w){if(!ok)return;const auto *row=rowAt(sy);if(!row){ok=false;return;}for(int x=0;x<dw;++x){auto p=area(row,xs[x]);for(int c=0;c<4;++c)areaSum[x][c]+=quint32(p[c]>>4)*quint32(w);}});if(!ok)return {};
            for(int x=0;x<dw;++x){Pixel p{};for(int c=0;c<4;++c)p[c]=int(areaSum[x][c]>>24);dst[x]=pack(p);}
        }
    }
    return out;
}
