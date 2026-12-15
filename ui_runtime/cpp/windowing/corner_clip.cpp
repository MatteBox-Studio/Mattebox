#include "corner_clip.h"
#include "window_shadow_paint.h"
#include <QPainter>
#include <QPainterPath>
#include <QWindow>
#include <QBackingStore>
#include <QImage>
#include <QDebug>
#include "../ui/theme/pixel_paint.h"
#include "../ui/theme/theme.h"
#include "../ui/theme/theme_appearance.h"
#ifdef Q_OS_WIN
#include <windows.h>
#endif

CornerClip::CornerClip(QWidget *parent,bool insideSystemBorder,bool nativeCorners):QWidget(parent),m_nativeCorners(nativeCorners),m_insideSystemBorder(insideSystemBorder) {
    setObjectName("roundedCornerClip");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    auto *appearance=ThemeAppearance::instance();
    connect(appearance,&ThemeAppearance::transitionStarted,this,[this]{
        m_transitionOutline=Theme::windowOutlineColor();m_transitionProgress=0;
    });
    connect(appearance,&ThemeAppearance::transitionProgress,this,[this](qreal progress){
        m_transitionProgress=progress;update();
    });
}
void CornerClip::synchronize(const QRect &body,int radius,int inlineShadowInset) {
    if(m_body==body&&m_radius==radius&&m_inlineShadowInset==inlineShadowInset&&geometry()==parentWidget()->rect())return;
    m_body=body;m_radius=radius;m_inlineShadowInset=inlineShadowInset;setGeometry(parentWidget()->rect());
    if(body.isEmpty()){hide();return;}
    const int extent=radius+2;
    QRegion corners=QRegion(rect())-QRegion(body.adjusted(2,2,-2,-2));
    for(const QPoint position:{body.topLeft(),QPoint(body.right()-extent+1,body.top()),
        QPoint(body.left(),body.bottom()-extent+1),QPoint(body.right()-extent+1,body.bottom()-extent+1)})
        corners+=QRect(position,QSize(extent,extent));
    setMask(corners);show();raise();update();
}
void CornerClip::paintEvent(QPaintEvent *) {
    QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
    if(!m_nativeCorners&&(m_radius>0||m_inlineShadowInset>0)){
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        QPainterPath outside;outside.setFillRule(Qt::OddEvenFill);
        // Cover the last physical pixel at fractional DPI; antialias only
        // the rounded inner edge, not the bounding rectangle.
        outside.addRect(QRectF(rect()).adjusted(-2,-2,2,2));
        outside.addRoundedRect(QRectF(m_body),m_radius,m_radius);
        p.fillPath(outside,Qt::white);
        // Clearing square child content must not erase the inline shadow
        // underneath the rounded notch. No second native surface is needed.
        if(m_inlineShadowInset>0){
            p.setCompositionMode(QPainter::CompositionMode_DestinationOver);
            WindowShadowPaint::paint(p,QRectF(rect()),m_inlineShadowInset,m_radius);
        }
    }
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    QColor outline=Theme::windowOutlineColor();
    if(m_transitionProgress<1&&m_transitionOutline.isValid()){
        const auto blend=[this](int from,int to){return qRound(from+(to-from)*m_transitionProgress);};
        outline=QColor(blend(m_transitionOutline.red(),outline.red()),blend(m_transitionOutline.green(),outline.green()),
            blend(m_transitionOutline.blue(),outline.blue()),blend(m_transitionOutline.alpha(),outline.alpha()));
    }
    QRectF outlineBounds(m_body);
#ifdef Q_OS_WIN
    // Only the square system-shadow fallback needs to reconcile the native
    // client extent with QWidget's rounded logical size at fractional DPI.
    auto *nativeWindow=window()->windowHandle();
    if((m_nativeCorners||m_radius==0)&&m_inlineShadowInset==0&&m_body==rect()&&nativeWindow
        &&nativeWindow->property("_frameSynchronizeSystemResize").toBool()){
        RECT client{};
        if(GetClientRect(reinterpret_cast<HWND>(window()->internalWinId()),&client)){
            const qreal ratio=devicePixelRatioF();
            if(ratio>0){outlineBounds.setWidth((client.right-client.left)/ratio);
                        outlineBounds.setHeight((client.bottom-client.top)/ratio);}
            if(qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES")){
                static int entries=0;
                if(entries++<300){
                    auto *store=window()->backingStore();
                    const auto *image=store?dynamic_cast<const QImage *>(store->paintDevice()):nullptr;
                    qInfo()<<"window-outline-geometry"<<"native"<<QSize(client.right-client.left,client.bottom-client.top)
                           <<"logical"<<rect().size()<<"backing"<<(image?image->size():QSize())
                           <<"ratio"<<ratio<<"clip"<<p.clipBoundingRect();
                }
            }
        }
    }
#endif
    if(m_insideSystemBorder){
        const qreal pixel=1.0/devicePixelRatioF();
        outlineBounds.adjust(pixel,pixel,-pixel,-pixel);
    }
    PixelPaint::roundedSurface(p,outlineBounds,m_radius,Qt::transparent,outline);
    p.end();
#ifdef Q_OS_WIN
    if(qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES")&&m_radius==0&&m_inlineShadowInset==0){
        static int entries=0;
        if(entries++<300){
            RECT native{};auto *store=window()->backingStore();
            auto *image=store?dynamic_cast<QImage *>(store->paintDevice()):nullptr;
            if(image&&GetClientRect(reinterpret_cast<HWND>(window()->internalWinId()),&native)){
                const int x=native.right-native.left,y=(native.bottom-native.top)/2;
                if(x>2&&y<image->height()&&x<=image->width())
                    qInfo()<<"window-outline-backing"<<"native-width"<<x<<"image"<<image->size()
                           <<"outer"<<image->pixelColor(x-1,y)<<"inner"<<image->pixelColor(x-2,y);
            }
        }
    }
#endif
    if(qEnvironmentVariableIsSet("WIDGETS_VERIFY_FRAME_ALPHA")&&window()->backingStore()){
        auto *image=dynamic_cast<QImage *>(window()->backingStore()->paintDevice());
        if(image){
            const qreal dpr=image->devicePixelRatio();int holes=0,samples=0;
            for(int x:{m_body.left()+8,m_body.right()-8})for(int y=m_body.top()+250;y<m_body.bottom()-80;y+=8){
                const QPoint point(qRound(x*dpr),qRound(y*dpr));
                if(image->rect().contains(point)){++samples;holes+=image->pixelColor(point).alpha()!=255;}
            }
            qInfo()<<"widgets-alpha"<<image->size()<<window()->size()<<"holes"<<holes<<"samples"<<samples;
        }
    }
}
