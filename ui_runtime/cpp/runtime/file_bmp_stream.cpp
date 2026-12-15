#include "file_bmp_stream.h"
#include "file_stream_scale.h"
#include <QFile>
#include <QtEndian>
#include <cstring>

namespace FileBmpStream {
QImage readRegion(const QString &path,const QSize &source,const QRect &region,const QSize &target,
                  const std::atomic_bool *cancel){
    if(!source.isValid()||source.width()>1048576||source.height()>1048576||!target.isValid()||
       target.width()>16384||target.height()>16384||region.isEmpty()||!QRect(QPoint(),source).contains(region)||
       qint64(target.width())*target.height()>16*1024*1024||qint64(region.width())*4>4*1024*1024)return {};
    QFile file(path);if(!file.open(QIODevice::ReadOnly))return {};
    const auto header=file.read(54);if(header.size()!=54)return {};
    const auto *p=reinterpret_cast<const uchar *>(header.constData());
    const auto u16=[&](int offset){return qFromLittleEndian<quint16>(p+offset);};
    const auto u32=[&](int offset){return qFromLittleEndian<quint32>(p+offset);};
    const auto width=u32(18),encodedHeight=u32(22);
    const bool topDown=(encodedHeight&0x80000000u)!=0;
    const quint32 height=topDown?quint32(0)-encodedHeight:encodedHeight;
    if(p[0]!='B'||p[1]!='M'||u32(14)!=40||width!=quint32(source.width())||height!=quint32(source.height())||
       u16(26)!=1||(u16(28)!=24&&u16(28)!=32)||u32(30)!=0||u32(46)!=0)return {};
    const int bytesPerPixel=u16(28)/8;
    const qint64 offset=u32(10),stride=(qint64(width)*bytesPerPixel+3)&~qint64(3);
    if(offset<54||stride>file.size()||offset>file.size()-stride*qint64(source.height()))return {};
    QByteArray bytes(qsizetype(region.width())*bytesPerPixel,Qt::Uninitialized);
    QImage output;
    output=FileStreamScale::read(region.size(),target,QImage::Format_RGB32,[&](int y,QRgb *pixels){
        const int sy=region.y()+y,stored=topDown?sy:source.height()-1-sy;
        if(!file.seek(offset+qint64(stored)*stride+qint64(region.x())*bytesPerPixel)||file.read(bytes.data(),bytes.size())!=bytes.size())return false;
        const auto *input=reinterpret_cast<const uchar *>(bytes.constData());
        for(int x=0;x<region.width();++x){const auto *pixel=input+x*bytesPerPixel;pixels[x]=qRgb(pixel[2],pixel[1],pixel[0]);}
        return true;
    },cancel);
    return output;
}
}
