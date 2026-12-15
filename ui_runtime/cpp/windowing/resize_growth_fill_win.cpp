#include "resize_growth_fill_win.h"
#include <DispatcherQueue.h>
#include <dwmapi.h>
#include <windows.ui.composition.interop.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.Desktop.h>
#include <winrt/Windows.UI.Composition.Core.h>
#include <winrt/Windows.UI.h>
#include <QDebug>
#include <array>
#include <QRegion>

namespace {
using namespace winrt;
using namespace Windows::UI::Composition;
using Windows::System::DispatcherQueue;
using Windows::System::DispatcherQueueController;

void ensureDispatcher(){
    if(DispatcherQueue::GetForCurrentThread())return;
    // One controller belongs to the UI thread and serves all its windows.
    static thread_local DispatcherQueueController controller{nullptr};
    static HMODULE module=LoadLibraryExW(L"CoreMessaging.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto create=module?reinterpret_cast<decltype(&CreateDispatcherQueueController)>(
        GetProcAddress(module,"CreateDispatcherQueueController")):nullptr;
    if(!create)throw hresult_error(E_NOINTERFACE);
    DispatcherQueueOptions options{sizeof(options),DQTYPE_THREAD_CURRENT,DQTAT_COM_NONE};
    check_hresult(create(options,reinterpret_cast<ABI::Windows::System::IDispatcherQueueController **>(put_abi(controller))));
}

class ComposedFill final : public ResizeGrowthFill {
    Core::CompositorController controller;
    Compositor compositor=controller.Compositor();
    bool visible=false;
    HWND host;
    CompositionRoundedRectangleGeometry contour=compositor.CreateRoundedRectangleGeometry();
    ShapeVisual shape=compositor.CreateShapeVisual();
    float inset=0.5f;
    float corner=0;
    QSize actualSize;
    Desktop::DesktopWindowTarget target{nullptr};
    ContainerVisual root=compositor.CreateContainerVisual();
    ContainerVisual perimeter=compositor.CreateContainerVisual();
    CompositionColorBrush stroke=compositor.CreateColorBrush();
    ContainerVisual layer=compositor.CreateContainerVisual();
    CompositionColorBrush ink=compositor.CreateColorBrush();
    std::array<SpriteVisual,4> bands{nullptr,nullptr,nullptr,nullptr};
public:
    explicit ComposedFill(HWND window):host(window){
        auto interop=compositor.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>();
        check_hresult(interop->CreateDesktopWindowTarget(window,TRUE,
            reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget **>(put_abi(target))));
        for(auto &band:bands){
            band=compositor.CreateSpriteVisual();
            band.IsHitTestVisible(false);band.Brush(ink);
            layer.Children().InsertAtTop(band);
        }

        perimeter.RelativeSizeAdjustment({1,1});
        root.IsHitTestVisible(false);
        layer.IsHitTestVisible(false);
        perimeter.IsHitTestVisible(false);
        shape.IsHitTestVisible(false);
        auto outlineShape=compositor.CreateSpriteShape(contour);
        outlineShape.StrokeBrush(stroke);
        outlineShape.StrokeThickness(1);
        shape.Shapes().Append(outlineShape);
        perimeter.Children().InsertAtTop(shape);
        root.Children().InsertAtTop(layer);
        root.Children().InsertAtTop(perimeter);
        perimeter.IsVisible(false);layer.IsVisible(false);target.Root(root);controller.Commit();
    }
    bool show(const QRect &lastFrame,const QRect &next,COLORREF color) noexcept override try{
        // The perimeter owns the outermost pixel. Cover only new client pixels
        // until the backing store has submitted the matching window size.

        const QRegion exposed=exposedSurface(lastFrame,next);
        if(exposed.isEmpty()){if(visible)hide();else controller.Commit();return false;}
        ink.Color({255,GetRValue(color),GetGValue(color),GetBValue(color)});
        layer.Size({float(next.width()),float(next.height())});
        size_t i=0;
        for(const QRect &rect:exposed){
            auto &band=bands.at(i++);
            band.Offset({float(rect.x()),float(rect.y()),0});
            band.Size({float(rect.width()),float(rect.height())});
            band.IsVisible(true);
        }
        while(i<bands.size())bands[i++].IsVisible(false);
        layer.IsVisible(true);controller.Commit();visible=true;return true;
    }catch(const winrt::hresult_error &error){
        qWarning()<<"window-growth fill failed"<<Qt::hex<<quint32(error.code().value);
        hide();return false;
    }
    void clientSize(QSize size) noexcept override try{
        if(size==actualSize)return;
        actualSize=size;
        root.Size({float(size.width()),float(size.height())});
        shape.Size(root.Size());
        contour.Offset({inset,inset});
        contour.Size({std::max(0.f,size.width()-2*inset),std::max(0.f,size.height()-2*inset)});
        contour.CornerRadius({corner,corner});
        controller.Commit();
    }catch(const winrt::hresult_error &){actualSize={};}
    bool outline(COLORREF color,bool enabled,float radius) noexcept override try{
        if(enabled){
            UINT framePixels=0;
            if(FAILED(DwmGetWindowAttribute(host,37,&framePixels,sizeof(framePixels))))framePixels=1;
            inset=float(framePixels)+0.5f;
            corner=std::max(0.f,radius-inset);
            RECT bounds{};
            if(!GetClientRect(host,&bounds))return false;
            actualSize={};clientSize(QSize(bounds.right,bounds.bottom));
        }
        stroke.Color({255,GetRValue(color),GetGValue(color),GetBValue(color)});
        perimeter.IsVisible(enabled);controller.Commit();return true;
    }catch(const winrt::hresult_error &){return false;}
    void hide() noexcept override try{if(visible){layer.IsVisible(false);controller.Commit();visible=false;}}
    catch(const winrt::hresult_error &error){qWarning()<<"window-resize fill hide failed"<<Qt::hex<<quint32(error.code().value);}
};
}

std::unique_ptr<ResizeGrowthFill> ResizeGrowthFill::create(HWND window){
    try{ensureDispatcher();return std::make_unique<ComposedFill>(window);}
    catch(const winrt::hresult_error &error){
        qWarning()<<"window-resize composition fill unavailable"<<Qt::hex<<quint32(error.code().value);
        return {};
    }
}
