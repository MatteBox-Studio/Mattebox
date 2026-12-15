#pragma once

inline void verifyHorizontalFieldEndpoints(const QImage &image,const QImage &field,bool night){
    for(const int x:{0,899}){
        const int corner=x==0?0:47;
        const QRgb actual=image.pixel(x,80),expected=qPremultiply(field.pixelColor(corner,corner).rgba());
        // Smooth sampling and premultiplied RGB8 rounding at translucent night endpoints.
        const int tolerance=night?2:0;
        for(int shift:{0,8,16,24})
            QVERIFY(qAbs(int((actual>>shift)&255)-int((expected>>shift)&255))<=tolerance);
    }
}
