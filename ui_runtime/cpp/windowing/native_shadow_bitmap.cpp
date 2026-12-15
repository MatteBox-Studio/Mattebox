#include "native_shadow_bitmap.h"
#include <QCoreApplication>
#include <QScopeGuard>
#include <QThread>
#include <cstring>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
qint64 &bytes(){static qint64 value=0;return value;}
qint64 area(QSize size){return qint64(size.width())*size.height();}
bool ownerThread(){return qApp&&QThread::currentThread()==qApp->thread();}
bool fits(QSize capacity,QSize minimum,bool live){
    return capacity.width()>=minimum.width()&&capacity.height()>=minimum.height()
        &&(live||area(capacity)<=area(minimum)*2);
}
}
qint64 NativeShadowBitmap::s_peakBytes=0;
NativeShadowBitmap::Ptr NativeShadowBitmap::create(QSize size){
#ifdef Q_OS_WIN
    if(!ownerThread()||size.width()<=0||size.height()<=0)return {};
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=size.width();info.bmiHeader.biHeight=-size.height();
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void *bits=nullptr;HDC screen=GetDC(nullptr);if(!screen)return {};
    const auto bitmap=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&bits,nullptr,0);ReleaseDC(nullptr,screen);
    if(!bitmap||!bits){if(bitmap)DeleteObject(bitmap);return {};}
    Ptr result(new NativeShadowBitmap);result->m_handle=quintptr(bitmap);result->m_bits=bits;result->m_capacity=size;
    bytes()+=area(size)*4;s_peakBytes=qMax(s_peakBytes,bytes());return result;
#else
    Q_UNUSED(size);return {};
#endif
}
NativeShadowBitmap::~NativeShadowBitmap(){
#ifdef Q_OS_WIN
    if(m_handle){DeleteObject(reinterpret_cast<HBITMAP>(m_handle));bytes()-=area(m_capacity)*4;}
#endif
}
NativeShadowBitmap::Ptr NativeShadowBitmap::writable(Ptr current,QSize minimum,bool live,QSize allocationSize){
    if(!ownerThread()||minimum.width()<=0||minimum.height()<=0)return {};
    if(current&&current.use_count()==1&&!current->m_selected&&fits(current->m_capacity,minimum,live)){
        return current;
    }
    // A transferred unpinned lease can retire before replacement allocation.
    // In-flight submissions retain their own strong pin and remain untouched.
    current.reset();return create(allocationSize.expandedTo(minimum));
}
bool NativeShadowBitmap::present(const Ptr &image,quintptr window,QRect geometry,QSize raster,qreal alpha){
#ifdef Q_OS_WIN
    if(!ownerThread()||!image||!window||raster.width()<=0||raster.height()<=0||!qIsFinite(alpha)||
        raster.width()>image->m_capacity.width()||raster.height()>image->m_capacity.height())return false;
    auto source=image;
    // A synchronous native callback can submit a second window while the first
    // bitmap is selected into a DC. GDI forbids selecting it twice: lend a private
    // snapshot for this exceptional nested submission, never mutate its owner.
    if(source->m_selected){
        auto copy=create(raster);if(!copy)return false;
        const auto sourceStride=size_t(source->m_capacity.width())*4;
        const auto rowBytes=size_t(raster.width())*4;
        const auto *sourcePixels=static_cast<const unsigned char *>(source->m_bits);
        auto *destinationPixels=static_cast<unsigned char *>(copy->m_bits);
        for(int row=0;row<raster.height();++row)
            std::memcpy(destinationPixels+size_t(row)*rowBytes,sourcePixels+size_t(row)*sourceStride,rowBytes);
        source=std::move(copy);
    }
    HDC dc=CreateCompatibleDC(nullptr);if(!dc)return false;
    const auto releaseDc=qScopeGuard([&]{DeleteDC(dc);});
    source->m_selected=true;const auto unselect=qScopeGuard([&]{source->m_selected=false;});
    const auto previous=SelectObject(dc,reinterpret_cast<HBITMAP>(source->m_handle));
    if(!previous||previous==HGDI_ERROR)return false;
    const auto restore=qScopeGuard([&]{SelectObject(dc,previous);});
    POINT destination{geometry.x(),geometry.y()},origin{0,0};SIZE size{raster.width(),raster.height()};
    BLENDFUNCTION blend{AC_SRC_OVER,0,BYTE(qBound(0,qRound(alpha*255.),255)),AC_SRC_ALPHA};
    return UpdateLayeredWindow(reinterpret_cast<HWND>(window),nullptr,&destination,&size,dc,&origin,0,&blend,ULW_ALPHA)!=FALSE;
#else
    Q_UNUSED(image);Q_UNUSED(window);Q_UNUSED(geometry);Q_UNUSED(raster);Q_UNUSED(alpha);return false;
#endif
}
qint64 NativeShadowBitmap::liveBytes(){return bytes();}
