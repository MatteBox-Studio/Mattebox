#include "raster_icons.h"
#include "icons.h"
#include <QImageReader>
#include <QCache>
#include <QPainter>
#include <QColorSpace>
#include <QCoreApplication>
#include <QThread>
#include <QPaintEngine>
#include <QObject>
#include <QSet>

namespace {
QHash<QString,std::weak_ptr<const QImage>> &sharedImages(){
  static QHash<QString,std::weak_ptr<const QImage>> images;return images;
}
QCache<QString,QPixmap> &rasters(){static QCache<QString,QPixmap> cache(512);return cache;}
QSet<QString> &persistentRasters(){static QSet<QString> keys;return keys;}
QHash<quintptr,QSet<QString>> &transientRasters(){static QHash<quintptr,QSet<QString>> keys;return keys;}
bool transientRaster(const QString &key){for(const auto &keys:transientRasters())if(keys.contains(key))return true;return false;}
void retainRaster(const QString &key,QObject *owner){
  if(!owner){if(transientRaster(key))persistentRasters().insert(key);return;}
  if(persistentRasters().contains(key))return;
  auto &owners=transientRasters();const auto id=quintptr(owner);
  if(rasters().contains(key)&&!transientRaster(key))return;
  if(!owners.contains(id))QObject::connect(owner,&QObject::destroyed,[](QObject *retired){
    auto &live=transientRasters();const auto keys=live.take(quintptr(retired));
    for(const auto &key:keys){
      bool retained=false;for(const auto &other:live)if(other.contains(key)){retained=true;break;}
      if(persistentRasters().contains(key)){if(!retained)persistentRasters().remove(key);continue;}
      if(!retained)rasters().remove(key);
    }
  });
  owners[id].insert(key);
}
void remember(const QString &key,const QPixmap &image){
  if(image.isNull())return;
  const qint64 bytes=qint64(image.width())*image.height()*qMax(1,image.depth()/8)+key.size()*2+128;
  rasters().insert(key,new QPixmap(image),int((bytes+1023)/1024));
}
QImage opticalCanvas(const QString &name,const QImage &source){
  if(source.isNull()||name!="plus")return source;
  QImage canvas(source.size(),QImage::Format_ARGB32_Premultiplied);canvas.setColorSpace(source.colorSpace());canvas.fill(Qt::transparent);
  const qreal x=source.width()*.05,y=source.height()*.05;
  QPainter painter(&canvas);painter.setRenderHint(QPainter::SmoothPixmapTransform);
  painter.drawImage(QRectF(source.rect()).adjusted(x,y,-x,-y),source);return canvas;
}
}

std::shared_ptr<const QImage> RasterIcons::sharedImage(const QString &path,QSize physicalSize,qreal dpr){
  if(!qApp||QThread::currentThread()!=qApp->thread()||!path.startsWith(":/")||!qIsFinite(dpr)||dpr<=0)return {};
  auto &images=sharedImages();
  for(auto it=images.begin();it!=images.end();)if(it.value().expired())it=images.erase(it);else ++it;
  const auto key=path+'|'+QString::number(physicalSize.width())+'x'+QString::number(physicalSize.height())+'|'+QString::number(dpr,'g',17);
  if(const auto found=images.value(key).lock())return found;
  QImage image;
  if(physicalSize.isValid()){
    const auto source=sharedImage(path);if(!source)return {};
    image=source->scaled(physicalSize,Qt::KeepAspectRatio,Qt::SmoothTransformation);
  }else image=QImage(path);
  if(image.isNull())return {};image.setDevicePixelRatio(dpr);
  std::shared_ptr<const QImage> result=std::make_shared<QImage>(std::move(image));
  if(images.size()<64)images.insert(key,result);return result;
}
qint64 RasterIcons::sharedImageBytes(){
  qint64 bytes=0;for(const auto &entry:sharedImages())if(const auto image=entry.lock())bytes+=image->sizeInBytes();return bytes;
}

QImage RasterIcons::visibleArtwork(const QImage &image){
  if(image.isNull()||!image.hasAlphaChannel())return image;
  const auto pixels=image.convertToFormat(QImage::Format_ARGB32);int left=image.width(),top=image.height(),right=-1,bottom=-1;
  for(int y=0;y<pixels.height();++y){const auto *row=reinterpret_cast<const QRgb *>(pixels.constScanLine(y));for(int x=0;x<pixels.width();++x)if(qAlpha(row[x])>8){left=qMin(left,x);right=qMax(right,x);top=qMin(top,y);bottom=qMax(bottom,y);}}
  if(right<left||bottom<top)return {};
  const QRect bounds(QPoint(left,top),QPoint(right,bottom));return bounds==image.rect()?image:image.copy(bounds);
}

QPixmap RasterIcons::symbol(const QString &name,bool dark,int pixels,const QColor &color,QObject *transientOwner,bool fitMenuInk){
  pixels=qMax(1,pixels);
  const QString path=QString(":/ui_runtime/resources/icons/ui/%1/%2.png").arg(dark?"dark":"light",name);
  const QString key=QString("frame-symbol:%1:%2:%3:%4").arg(path).arg(pixels).arg(color.rgba()).arg(fitMenuInk);
  retainRaster(key,transientOwner);
  if(auto *image=rasters().object(key))return *image;
  QImageReader reader(path);if(!fitMenuInk)reader.setScaledSize(QSize(pixels,pixels));
  QImage decoded=reader.read();if(decoded.isNull())return {};
  decoded=decoded.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  if(fitMenuInk){
    // The overlapping window frames need breathing room after trimming the source padding.
    const int inkLimit=name==QLatin1String("restore")?qMax(1,qRound(pixels*.80)):pixels;
    const auto artwork=RasterIcons::visibleArtwork(decoded).scaled(inkLimit,inkLimit,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    if(artwork.isNull())return {};
    decoded=QImage(pixels,pixels,QImage::Format_ARGB32_Premultiplied);
    decoded.fill(Qt::transparent);
    QPainter painter(&decoded);
    painter.drawImage(QPoint((pixels-artwork.width())/2,(pixels-artwork.height())/2),artwork);
  }else decoded=opticalCanvas(name,decoded);
  {QPainter painter(&decoded);painter.setCompositionMode(QPainter::CompositionMode_SourceIn);painter.fillRect(decoded.rect(),color);}
  auto image=QPixmap::fromImage(decoded);remember(key,image);return image;
}

QPixmap RasterIcons::pixmap(const QString &name,bool dark,int logicalSize,qreal dpr,QObject *transientOwner){
  const QString path=QString(":/ui_runtime/resources/icons/ui/%1/%2.png").arg(dark?"dark":"light",name);
  const int pixels=qMax(1,qRound(logicalSize*dpr));
  const QString key=QString("widgets-raster:%1:%2").arg(path).arg(pixels);
  retainRaster(key,transientOwner);
  if(auto *image=rasters().object(key))return *image;
  QImageReader reader(name=="chevron-down"?QString(":/ui_runtime/resources/icons/ui/%1/chevron-right.png").arg(dark?"dark":"light"):path);
  reader.setScaledSize(QSize(pixels,pixels));
  QImage decoded=reader.read();
  if(name=="chevron-down")decoded=decoded.transformed(QTransform().rotate(90));
  decoded=opticalCanvas(name,decoded);
  auto image=QPixmap::fromImage(decoded);
  remember(key,image);
  return image;
}
qint64 RasterIcons::memoryBytes(){return rasters().totalCost()*1024LL;}

bool RasterIcons::paintFileArtwork(QPainter &p,const QRectF &rect,int kind,bool dark,
                                   const std::function<void(QPainter &,const QRectF &)> &draw,QObject *transientOwner){
  if(!qApp||QThread::currentThread()!=qApp->thread()||p.paintEngine()->type()!=QPaintEngine::Raster||
     p.opacity()!=1||p.compositionMode()!=QPainter::CompositionMode_SourceOver)return false;
  const auto transform=p.deviceTransform();
  if(transform.type()>QTransform::TxScale||transform.m11()<=0||transform.m11()!=transform.m22())return false;
  const auto artwork=transform.mapRect(rect);
  // The original vector extends below its nominal box. Preserve that overhang.
  const auto pixels=artwork.adjusted(-2,-2,2,artwork.height()*.12+2).toAlignedRect();
  if(pixels.isEmpty()||pixels.width()>128||pixels.height()>128)return false;
  const auto local=artwork.translated(-pixels.topLeft());
  const QString key=QStringLiteral("file:%1:%2:%3:%4:%5:%6")
      .arg(kind).arg(dark).arg(local.x(),0,'g',17).arg(local.y(),0,'g',17)
      .arg(local.width(),0,'g',17).arg(local.height(),0,'g',17);
  retainRaster(key,transientOwner);
  QPixmap image;
  if(const auto *cached=rasters().object(key))image=*cached;
  else{
    image=QPixmap(pixels.size());image.fill(Qt::transparent);
    {
      QPainter raster(&image);
      raster.setTransform(QTransform(transform.m11(),0,0,transform.m22(),local.x(),local.y()));
      draw(raster,QRectF(QPointF(),rect.size()));
    }
    remember(key,image);
  }
  p.drawPixmap(transform.inverted().mapRect(QRectF(pixels)),image,QRectF(image.rect()));
  return true;
}
