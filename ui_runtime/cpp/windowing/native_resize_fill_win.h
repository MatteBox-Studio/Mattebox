#pragma once

#ifdef Q_OS_WIN
#include <windows.h>

// Keep accepted client pixels at the same screen coordinates. Exclude the
// old perimeter so a displaced border pixel cannot become retained content.
inline bool resizeRetainedClient(const RECT &previous,const RECT &next,RECT &retained){
    RECT source=previous,destination=next;
    InflateRect(&source,-1,-1);
    InflateRect(&destination,-1,-1);
    return IntersectRect(&retained,&source,&destination)!=FALSE;
}

// Submit an opaque 32-bit pixel, rather than generating pixels with a GDI
// brush whose unused high byte can become zero on an alpha-capable surface.
inline bool fillNativeResizeRect(HDC dc, const RECT &rect, COLORREF color)
{
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0)
        return true;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = 1;
    info.bmiHeader.biHeight = -1;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    const DWORD pixel = 0xff000000u | (DWORD(GetRValue(color)) << 16)
        | (DWORD(GetGValue(color)) << 8) | DWORD(GetBValue(color));
    const int copied = StretchDIBits(dc, rect.left, rect.top, width, height,
        0, 0, 1, 1, &pixel, &info, DIB_RGB_COLORS, SRCCOPY);
    return copied != 0 && copied != GDI_ERROR;
}
#endif
