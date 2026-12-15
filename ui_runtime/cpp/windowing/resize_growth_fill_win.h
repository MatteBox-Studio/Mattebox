#pragma once
#include <memory>
#include <windows.h>

#include <QRect>
#include <QRegion>
class ResizeGrowthFill {
public:
    // DesktopWindowTarget uses HWND-local coordinates even when its origin moves.
    static QRegion exposedSurface(const QRect &previous,const QRect &next) {
        const auto interior=[](QSize size){return QRect(QPoint(),size).adjusted(1,1,-1,-1);};
        return QRegion(interior(next.size())).subtracted(interior(previous.size()));
    }
    static std::unique_ptr<ResizeGrowthFill> create(HWND window);
    virtual ~ResizeGrowthFill() = default;
    virtual bool show(const QRect &lastFrame,const QRect &next,COLORREF color) noexcept = 0;
    virtual bool outline(COLORREF color,bool visible,float radius=0) noexcept = 0;
    virtual void clientSize(QSize size) noexcept = 0;
    virtual void hide() noexcept = 0;
};
