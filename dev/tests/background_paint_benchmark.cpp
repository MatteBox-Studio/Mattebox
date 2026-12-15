#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QElapsedTimer>
#include <QDebug>
#include <QRadialGradient>

static void field(QPainter &p,QSizeF size,int hue){
    p.save();p.scale(size.width(),size.height());
    p.fillRect(QRectF(0,0,1,1),QColor(248,248,248));
    const QPointF centers[]={{-.1,.08},{1.12,.32},{.35,1.15}};
    for(int i=0;i<3;++i){
        QRadialGradient gradient(centers[i],1.25);
        auto tint=QColor::fromHsv((hue+i*35)%360,180,255);tint.setAlpha(15);
        gradient.setColorAt(0,tint);tint.setAlpha(0);gradient.setColorAt(1,tint);
        p.fillRect(QRectF(0,0,1,1),gradient);
    }
    p.restore();
}

static void paintTexture(QImage &target,const QImage &texture){
    QBrush brush(texture);QTransform transform;transform.scale(1280./47,800./47);transform.translate(-.5,-.5);brush.setTransform(transform);
    QPainter painter(&target);painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.fillRect(QRectF(0,0,1280,800),brush);
}

int main(int argc,char **argv){
    QGuiApplication app(argc,argv);
    for(qreal dpr:{1.,1.5,2.}){
        QImage target(QSize(1280*dpr,800*dpr),QImage::Format_RGB32);
        target.setDevicePixelRatio(dpr);
        for(bool changing:{false,true})for(int mode=0;mode<3;++mode){
            QImage texture(48,48,mode==2?QImage::Format_RGBX64:QImage::Format_RGB32);
            const auto prepare=[&](int step){
                if(mode){QPainter painter(&texture);field(painter,texture.size(),step);}
            };
            prepare(210);
            if(mode==2){
                QImage reference(target.size(),target.format());reference.setDevicePixelRatio(dpr);
                paintTexture(target,texture);paintTexture(reference,texture.convertToFormat(QImage::Format_RGB32));
                qint64 changed=0;
                for(int y=0;y<target.height();++y){
                    const auto *a=reinterpret_cast<const QRgb *>(target.constScanLine(y));
                    const auto *b=reinterpret_cast<const QRgb *>(reference.constScanLine(y));
                    for(int x=0;x<target.width();++x)changed+=a[x]!=b[x];
                }
                qInfo()<<"rgbx64_readback_changed_vs_rgb32"<<changed<<"dpr"<<dpr;
            }
            QElapsedTimer timer;timer.start();
            constexpr int iterations=160;
            for(int i=0;i<iterations;++i){
                if(changing)prepare(i);
                if(mode)paintTexture(target,texture);
                else {QPainter painter(&target);field(painter,QSizeF(1280,800),changing?i:210);}
            }
            qInfo().nospace()<<"dpr="<<dpr<<" changing="<<changing<<" mode="<<(mode==2?"field48-rgbx64":mode?"field48-rgb32":"full-resolution-radial3")
                <<" ns_per_paint="<<timer.nsecsElapsed()/iterations<<" retained_extra_bytes="<<(mode?texture.sizeInBytes():0);
        }
    }
}
