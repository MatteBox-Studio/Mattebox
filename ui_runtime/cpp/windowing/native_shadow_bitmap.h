#pragma once
#include <QRect>
#include <QSize>
#include <memory>

// GUI-thread pixel ownership only. The controller retains window/presentation
// state; this owner retains no windows, timers, or strongly cached idle rasters.
class NativeShadowBitmap final {
public:
    using Ptr=std::shared_ptr<NativeShadowBitmap>;
    ~NativeShadowBitmap();
    NativeShadowBitmap(const NativeShadowBitmap &)=delete;
    NativeShadowBitmap &operator=(const NativeShadowBitmap &)=delete;
    quintptr handle()const{return m_handle;}
    void *bits()const{return m_bits;}
    QSize capacity()const{return m_capacity;}
    static Ptr writable(Ptr,QSize minimum,bool liveResize,QSize allocationSize={});
    static bool present(const Ptr &,quintptr window,QRect geometry,QSize raster,qreal alpha);
    static qint64 liveBytes();
private:
    friend class ExternalShadowFadeTest;
    NativeShadowBitmap()=default;
    static Ptr create(QSize);
    static qint64 s_peakBytes;
    quintptr m_handle=0;
    void *m_bits=nullptr;
    QSize m_capacity;
    bool m_selected=false;
};
