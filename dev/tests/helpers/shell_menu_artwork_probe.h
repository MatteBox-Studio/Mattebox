#pragma once

#include <QBuffer>
#include <QIcon>
#include <QImage>
#include <QRect>
#include <QVariantMap>

namespace ShellMenuArtworkProbe {
inline QVariantMap withArtwork(QVariantMap row){
    QImage artwork(8,8,QImage::Format_ARGB32);
    artwork.fill(Qt::magenta);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if(buffer.open(QIODevice::WriteOnly)&&artwork.save(&buffer,"PNG"))
        row.insert("icon",QString::fromLatin1(bytes.toBase64()));
    return row;
}

inline QSize footprint(const QIcon &icon,int size){
    const auto image=icon.pixmap(size,size).toImage();
    QRect ink;
    for(int y=0;y<image.height();++y)
        for(int x=0;x<image.width();++x)
            if(image.pixelColor(x,y).alpha()>8)ink=ink.united(QRect(x,y,1,1));
    return (QSizeF(ink.size())/image.devicePixelRatio()).toSize();
}
}
