#pragma once
#include <QImage>
#include <QVariantMap>
#include <QString>
#include <QRect>
#include <atomic>
namespace FileNativeImage {
QSize size(const QString &path);
// Shared preview demand: decoder output, not a thumbnail cache admission.
QSize previewSize(QSize source,int side);
QImage preview(const QString &path,int side,QVariantMap *diagnostics=nullptr);
QImage previewRegion(const QString &path,const QRect &region,int side,QVariantMap *diagnostics=nullptr,const std::atomic_bool *cancel=nullptr);
QImage thumbnail(const QString &path,int side,QVariantMap *diagnostics=nullptr);
}
