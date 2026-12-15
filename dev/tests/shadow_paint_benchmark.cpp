#include "ui/controls/popup_surface.h"
#include "ui/theme/theme.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QPainter>
#include <QDebug>
#include <QFile>
#include <QTextStream>

static void compactLayers(QPainter &p,const QRectF &body,qreal radius,qreal strength){
    struct Layer {qreal spread,opacity;};
    static constexpr Layer layers[]={{1,.020},{.80,.025},{.60,.035},{.40,.045},{.25,.055},{.125,.065}};
    p.save();p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);
    for(const auto &layer:layers){
        auto color=Theme::shadowColor();color.setAlphaF(strength*layer.opacity);p.setBrush(color);
        const qreal spread=Theme::tipShadowSpread()*layer.spread;
        p.drawRoundedRect(body.adjusted(-spread,-spread,spread,spread),radius+spread,radius+spread);
    }
    p.restore();
}
static void bitmapShadow(QPainter &p,const QRectF &body,const QImage &asset,qreal radius,qreal strength){
    const qreal spread=Theme::tipShadowSpread(),corner=spread+radius;
    const QRectF outer=body.adjusted(-spread,-spread,spread,spread);
    const qreal x[]={outer.left(),outer.left()+corner,outer.right()-corner,outer.right()};
    const qreal y[]={outer.top(),outer.top()+corner,outer.bottom()-corner,outer.bottom()};
    const int cut[]={0,48,112,160};p.save();p.setOpacity(strength*.38);p.setRenderHint(QPainter::SmoothPixmapTransform);
    for(int row=0;row<3;++row)for(int col=0;col<3;++col){
        if(row==1&&col==1)continue;
        p.drawImage(QRectF(x[col],y[row],x[col+1]-x[col],y[row+1]-y[row]),asset,QRectF(cut[col],cut[row],cut[col+1]-cut[col],cut[row+1]-cut[row]));
    }
    p.restore();
}
int main(int argc,char **argv){
    QApplication app(argc,argv);QFile input(QStringLiteral(FRAME_BENCH_ASSET));if(!input.open(QIODevice::ReadOnly))return 1;
    const auto encoded=input.readAll();QElapsedTimer load;load.start();
    const QImage asset=QImage::fromData(encoded);const qint64 decode=load.nsecsElapsed();
    if(asset.isNull())return 1;
    QFile file(QStringLiteral(FRAME_BENCH_OUTPUT "/shadow-benchmark.txt"));if(!file.open(QIODevice::WriteOnly))return 1;
    QTextStream report(&file);
    report<<"asset_decode_ns "<<decode<<" decoded_bytes "<<asset.sizeInBytes()<<'\n';
    for(qreal dpr:{1.,1.5,2.}){
        const QRectF body(Theme::dp(10),Theme::dp(10),Theme::dp(160),Theme::dp(36));
        QImage image(qCeil(Theme::dp(180)*dpr),qCeil(Theme::dp(56)*dpr),QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(dpr);
        for(int mode=0;mode<3;++mode){
            QElapsedTimer timer;timer.start();
            for(int i=0;i<2000;++i){
                image.fill(Qt::transparent);QPainter p(&image);
                if(mode==0)compactLayers(p,body,Theme::dp(6),.52);
                if(mode==1)PopupSurface::paintShadow(p,body,Theme::dp(6),.52);
                if(mode==2)bitmapShadow(p,body,asset,Theme::dp(6),.52);
            }
            report<<"dpr "<<dpr<<" mode "<<mode<<" ns_per_paint "<<timer.nsecsElapsed()/2000<<'\n';
            image.save(QStringLiteral(FRAME_BENCH_OUTPUT "/shadow-bench-%1-%2.png").arg(dpr).arg(mode));
            QImage matte(image.size(),QImage::Format_RGB32);matte.setDevicePixelRatio(dpr);matte.fill(Qt::white);
            {QPainter p(&matte);p.drawImage(QPoint(),image);p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);p.setBrush(Qt::white);p.drawRoundedRect(body,Theme::dp(6),Theme::dp(6));}
            matte.save(QStringLiteral(FRAME_BENCH_OUTPUT "/shadow-matte-%1-%2.png").arg(dpr).arg(mode));
        }
    }
}
