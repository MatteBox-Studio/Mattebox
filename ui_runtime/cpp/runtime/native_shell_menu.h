#pragma once
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shobjidl.h>
#include <QString>
#include <QImage>
#include <QScopeGuard>
#include <algorithm>
namespace NativeShellMenu {
inline void initialize(IContextMenu3 *third,IContextMenu2 *second,HMENU submenu,int position){
    LRESULT result=0;
    if(third)third->HandleMenuMsg2(WM_INITMENUPOPUP,reinterpret_cast<WPARAM>(submenu),MAKELPARAM(position,FALSE),&result);
    else if(second)second->HandleMenuMsg(WM_INITMENUPOPUP,reinterpret_cast<WPARAM>(submenu),MAKELPARAM(position,FALSE));
}
inline QImage callbackArtwork(IContextMenu3 *third,IContextMenu2 *second,HMENU menu,const MENUITEMINFOW &item){
    if(item.hbmpItem!=HBMMENU_CALLBACK||(!third&&!second))return {};
    const auto message=[&](UINT id,LPARAM data){LRESULT result=0;return third?third->HandleMenuMsg2(id,0,data,&result):second->HandleMenuMsg(id,0,data);};
    MEASUREITEMSTRUCT measure{};measure.CtlType=ODT_MENU;measure.itemID=item.wID;measure.itemData=item.dwItemData;
    if(FAILED(message(WM_MEASUREITEM,reinterpret_cast<LPARAM>(&measure)))||!measure.itemWidth||!measure.itemHeight||measure.itemWidth>256||measure.itemHeight>256)return {};
    const int width=int(measure.itemWidth),height=int(measure.itemHeight);
    HDC dc=CreateCompatibleDC(nullptr);if(!dc)return {};
    const auto releaseDc=qScopeGuard([&]{DeleteDC(dc);});
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void *bits=nullptr;HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);if(!bitmap||!bits){if(bitmap)DeleteObject(bitmap);return {};}
    const auto releaseBitmap=qScopeGuard([&]{DeleteObject(bitmap);});
    const auto old=SelectObject(dc,bitmap);if(!old||old==HGDI_ERROR)return {};
    const auto restore=qScopeGuard([&]{SelectObject(dc,old);});
    const auto count=width*height;auto *pixels=static_cast<quint32 *>(bits);
    QImage black(width,height,QImage::Format_ARGB32),white(width,height,QImage::Format_ARGB32);
    if(black.isNull()||white.isNull())return {};
    DRAWITEMSTRUCT draw{};draw.CtlType=ODT_MENU;draw.itemID=item.wID;draw.itemData=item.dwItemData;draw.hwndItem=reinterpret_cast<HWND>(menu);draw.hDC=dc;draw.rcItem={0,0,width,height};draw.itemAction=ODA_DRAWENTIRE;
    for(int pass=0;pass<2;++pass){
        std::fill_n(pixels,count,pass?0x00ffffffu:0u);
        if(FAILED(message(WM_DRAWITEM,reinterpret_cast<LPARAM>(&draw))))return {};
        GdiFlush();auto &image=pass?white:black;std::copy_n(pixels,count,reinterpret_cast<quint32 *>(image.bits()));
    }
    QImage result(width,height,QImage::Format_ARGB32_Premultiplied);if(result.isNull())return {};
    auto *out=reinterpret_cast<quint32 *>(result.bits());const auto *b=reinterpret_cast<const quint32 *>(black.constBits()),*w=reinterpret_cast<const quint32 *>(white.constBits());
    bool visible=false;
    for(int i=0;i<count;++i){
        const int ba=qAlpha(b[i]),wa=qAlpha(w[i]);int alpha;
        if(ba&&ba==wa)alpha=ba;
        else {const int delta=std::max({qRed(w[i])-qRed(b[i]),qGreen(w[i])-qGreen(b[i]),qBlue(w[i])-qBlue(b[i])});alpha=255-std::clamp(delta,0,255);}
        const int red=std::min(qRed(b[i]),alpha),green=std::min(qGreen(b[i]),alpha),blue=std::min(qBlue(b[i]),alpha);
        out[i]=qRgba(red,green,blue,alpha);visible|=alpha!=0;
    }
    return visible?result:QImage();
}
template<typename Convert> QString artwork(const MENUITEMINFOW &item,Convert convert){
    const auto primary=convert(item.hbmpItem);
    return primary.isEmpty()?convert(item.hbmpUnchecked):primary;
}
}
#endif
