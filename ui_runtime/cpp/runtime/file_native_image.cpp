#include "file_native_image.h"
#include "file_exr_thumbnail.h"
#include "file_types.h"
#include "file_image_preview.h"
#include <QtMath>
QSize fileRadianceImageSize(const QString &path);
QImage fileRadianceThumbnail(const QString &path,int side,QVariantMap *diagnostics);
QImage fileExrPreview(const QString &path,int side,QVariantMap *diagnostics);
QImage fileRadiancePreview(const QString &path,int side,QVariantMap *diagnostics);
QImage fileExrPreviewRegion(const QString &path,const QRect &region,int side,QVariantMap *diagnostics,const std::atomic_bool *cancel);
QImage fileRadiancePreviewRegion(const QString &path,const QRect &region,int side,QVariantMap *diagnostics,const std::atomic_bool *cancel);
QSize FileNativeImage::previewSize(QSize source,int side){
  if(!source.isValid()||side<1||side>FileImagePreview::MaximumSide)return {};
  auto target=source.scaled(side,side,Qt::KeepAspectRatio).boundedTo(source);
  const qint64 pixels=qint64(target.width())*target.height();
  if(pixels>FileImagePreview::MaximumPixels){
    const qreal factor=qSqrt(qreal(FileImagePreview::MaximumPixels)/pixels);
    target=QSize(qMax(1,qFloor(target.width()*factor)),qMax(1,qFloor(target.height()*factor)));
  }
  return target.expandedTo(QSize(1,1));
}
QImage FileNativeImage::preview(const QString &path,int side,QVariantMap *diagnostics){
  if(side<1||side>FileImagePreview::MaximumSide)return {};
  return FileTypes::nativeImageCodec(path)==FileTypes::NativeImageCodec::Radiance?
      fileRadiancePreview(path,side,diagnostics):fileExrPreview(path,side,diagnostics);
}
QImage FileNativeImage::previewRegion(const QString &path,const QRect &region,int side,QVariantMap *diagnostics,const std::atomic_bool *cancel){
  if(region.isEmpty()||side<1||side>FileImagePreview::MaximumSide)return {};
  return FileTypes::nativeImageCodec(path)==FileTypes::NativeImageCodec::Radiance?
      fileRadiancePreviewRegion(path,region,side,diagnostics,cancel):fileExrPreviewRegion(path,region,side,diagnostics,cancel);
}
QSize FileNativeImage::size(const QString &path){
  return FileTypes::nativeImageCodec(path)==FileTypes::NativeImageCodec::Radiance?fileRadianceImageSize(path):fileExrImageSize(path);
}
QImage FileNativeImage::thumbnail(const QString &path,int side,QVariantMap *diagnostics){
  return FileTypes::nativeImageCodec(path)==FileTypes::NativeImageCodec::Radiance?fileRadianceThumbnail(path,side,diagnostics):fileExrThumbnail(path,side,diagnostics);
}
