#include "native_bitmap_image.h"

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

QImage NativeBitmapImage::fromHandle(void *handle,int maximumSide){
#ifdef Q_OS_WIN
    const auto bitmap=static_cast<HBITMAP>(handle);
    BITMAP info{};
    if(!bitmap||maximumSide<=0||!GetObjectW(bitmap,sizeof(info),&info)||info.bmWidth<=0||info.bmHeight<=0||
       info.bmWidth>maximumSide||info.bmHeight>maximumSide)return {};
    QImage image(info.bmWidth,info.bmHeight,QImage::Format_ARGB32_Premultiplied);
    if(image.isNull())return {};
    BITMAPINFO format{};format.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);format.bmiHeader.biWidth=info.bmWidth;
    format.bmiHeader.biHeight=-info.bmHeight;format.bmiHeader.biPlanes=1;format.bmiHeader.biBitCount=32;format.bmiHeader.biCompression=BI_RGB;
    HDC screen=GetDC(nullptr);if(!screen)return {};
    const int copied=GetDIBits(screen,bitmap,0,UINT(info.bmHeight),image.bits(),&format,DIB_RGB_COLORS);
    ReleaseDC(nullptr,screen);if(copied!=info.bmHeight)return {};
    bool hasAlpha=false;
    if(info.bmBitsPixel==32)for(int y=0;y<image.height()&&!hasAlpha;++y){
        const auto *line=reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for(int x=0;x<image.width();++x)if(qAlpha(line[x])){hasAlpha=true;break;}
    }
    if(!hasAlpha)image.reinterpretAsFormat(QImage::Format_RGB32);
    return image;
#else
    Q_UNUSED(handle);Q_UNUSED(maximumSide);return {};
#endif
}
