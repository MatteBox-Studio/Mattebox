// Experimental bounded-row adaptation of Qt's qimagescale.cpp.
// Copyright (C) 2016 The Qt Company Ltd.
// Copyright (C) 2004, 2005 Daniel M. Duley, Carsten Haitzler and contributors,
// Willem Monsuwe <willem@stack.nl>.
// SPDX-License-Identifier: BSD-2-Clause AND Imlib2
// Source: dev/third_party/qtbase, commit 788a8c29, src/gui/painting/qimagescale.cpp.
// This prototype is not included in the application or its distributions.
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

#include <QImage>
#include <QDebug>
#include <QRandomGenerator>
#include <array>
#include <vector>
#include <algorithm>
#include "file_stream_scale.h"
#include "file_png_stream.h"
#include "file_bmp_stream.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QLockFile>
#include <QDir>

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
// Simulates a sequential row source. Its callback can later be supplied by a
// decoder or a bounded two-row cache; this test uses a QImage solely as input.
static QImage scale(const QImage &src,const QSize &target) {
    QImage out(target,src.format());const int sw=src.width(),sh=src.height(),dw=target.width(),dh=target.height();
    std::vector<Axis> xs;xs.reserve(dw);for(int x=0;x<dw;++x)xs.push_back(axis(sw,dw,x));
    for(int y=0;y<dh;++y){
        auto ya=axis(sh,dh,y);auto *dst=reinterpret_cast<QRgb *>(out.scanLine(y));
        if(ya.up){
            const auto *a=reinterpret_cast<const QRgb *>(src.constScanLine(ya.point));
            const auto *b=ya.alpha?reinterpret_cast<const QRgb *>(src.constScanLine(ya.point+1)):a;
            for(int x=0;x<dw;++x){const auto xa=xs[x];Pixel p{};
                if(xa.up){p=unpack(a[xa.point]);if(ya.alpha)p=mix(p,unpack(b[xa.point]),ya.alpha);
                    if(xa.alpha){auto right=unpack(a[xa.point+1]);if(ya.alpha)right=mix(right,unpack(b[xa.point+1]),ya.alpha);p=mix(p,right,xa.alpha);}}
                else {p=area(a,xa);if(ya.alpha)p=mix(p,area(b,xa),ya.alpha);for(auto &c:p)c>>=14;}
                dst[x]=pack(p);
            }
        }else if(xs[0].up){
            std::vector<Pixel> sum(sw);
            weights(ya,[&](int sy,int w){const auto *row=reinterpret_cast<const QRgb *>(src.constScanLine(sy));for(int x=0;x<sw;++x){auto p=unpack(row[x]);for(int c=0;c<4;++c)sum[x][c]+=p[c]*w;}});
            for(int x=0;x<dw;++x){const auto xa=xs[x];auto p=sum[xa.point];if(xa.alpha)p=mix(p,sum[xa.point+1],xa.alpha);for(auto &c:p)c>>=14;dst[x]=pack(p);}
        }else{
            std::vector<std::array<quint32,4>> sum(dw);
            weights(ya,[&](int sy,int w){const auto *row=reinterpret_cast<const QRgb *>(src.constScanLine(sy));for(int x=0;x<dw;++x){auto p=area(row,xs[x]);for(int c=0;c<4;++c)sum[x][c]+=(p[c]>>4)*w;}});
            for(int x=0;x<dw;++x){Pixel p{};for(int c=0;c<4;++c)p[c]=int(sum[x][c]>>24);dst[x]=pack(p);}
        }
    }
    return out;
}
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    QRandomGenerator random(314159);int failed=0,total=0;
    for(int sw=2;sw<=19;++sw)for(int sh=2;sh<=19;++sh)for(int dw=2;dw<=19;++dw)for(int dh=2;dh<=19;++dh){
        QImage src(sw,sh,QImage::Format_ARGB32_Premultiplied);
        for(int y=0;y<sh;++y)for(int x=0;x<sw;++x)src.setPixel(x,y,qPremultiply(random.generate()));
        auto actual=FileStreamScale::read(src.size(),{dw,dh},src.format(),[&](int y,QRgb *row){std::copy_n(reinterpret_cast<const QRgb *>(src.constScanLine(y)),sw,row);return true;},nullptr);
        auto expected=src.scaled(dw,dh,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);++total;
        if(actual!=expected){if(failed++<8)qWarning()<<"mismatch"<<src.size()<<QSize(dw,dh);}
    }
    QTemporaryDir tmp;
    for(const auto format:{QByteArray("png"),QByteArray("bmp")}){
        QImage original(101,83,format=="png"?QImage::Format_ARGB32_Premultiplied:QImage::Format_RGB32);
        for(int y=0;y<original.height();++y)for(int x=0;x<original.width();++x)
            original.setPixel(x,y,format=="png"?qPremultiply(random.generate()):qRgb(random.generate()&255,random.generate()&255,random.generate()&255));
        const QString path=tmp.filePath(QString::fromLatin1("test.")+QString::fromLatin1(format));
        if(!original.save(path,format.constData())){++failed;continue;}
        QImage decoded(path);decoded=decoded.convertToFormat(original.format());
        const QRect region(3,7,83,67);
        for(const QSize target:{QSize(39,31),QSize(100,31),QSize(39,99),QSize(100,99)}){
            auto expected=decoded.copy(region).scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
            auto actual=format=="png"?FilePngStream::readRegion(path,decoded.size(),region,target):FileBmpStream::readRegion(path,decoded.size(),region,target);
            ++total;if(actual!=expected){++failed;qWarning()<<"file mismatch"<<format<<target;}
        }
        if(format=="png"){
            QLockFile admission(QDir::temp().filePath("crf-image-preview-backing.lock"));
            if(admission.tryLock(0)){
                admission.unlock();FilePngStream::selectRegionBackingSource(path);FilePngStream::prepareRegionBacking(path,decoded.size());
                if(admission.tryLock(0)){++failed;qWarning()<<"backing was not admitted";admission.unlock();}
                else for(const QSize target:{QSize(39,31),QSize(100,31),QSize(39,99),QSize(100,99)}){
                    auto expected=decoded.copy(region).scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
                    auto actual=FilePngStream::readRegion(path,decoded.size(),region,target);++total;
                    if(actual!=expected){++failed;qWarning()<<"backing mismatch"<<target;}
                }
                FilePngStream::selectRegionBackingSource({});
                if(!admission.tryLock(0)){++failed;qWarning()<<"backing did not retire";}else admission.unlock();
            }else qWarning()<<"backing test skipped: another preview owns admission";
        }
        std::atomic_bool cancelled{true};
        auto actual=format=="png"?FilePngStream::readRegion(path,decoded.size(),region,QSize(39,31),&cancelled):FileBmpStream::readRegion(path,decoded.size(),region,QSize(39,31),&cancelled);
        ++total;if(!actual.isNull()){++failed;qWarning()<<"cancel failed"<<format;}
        QFile file(path);if(!file.open(QIODevice::ReadWrite)||!file.resize(file.size()-12)){++failed;continue;}file.close();
        actual=format=="png"?FilePngStream::readRegion(path,decoded.size(),region,QSize(39,31)):FileBmpStream::readRegion(path,decoded.size(),region,QSize(39,31));
        ++total;if(!actual.isNull()){++failed;qWarning()<<"truncation failed"<<format;}
    }
    QImage white(71,73,QImage::Format_RGB32);white.fill(Qt::white);
    auto scaledWhite=FileStreamScale::read(white.size(),QSize(13,11),white.format(),[&](int y,QRgb *row){std::copy_n(reinterpret_cast<const QRgb *>(white.constScanLine(y)),white.width(),row);return true;},nullptr);
    for(int y=0;y<scaledWhite.height();++y)for(int x=0;x<scaledWhite.width();++x){++total;if(qAlpha(scaledWhite.pixel(x,y))!=255)++failed;}
    qInfo()<<"cases"<<total<<"failures"<<failed;return failed?1:0;
}
