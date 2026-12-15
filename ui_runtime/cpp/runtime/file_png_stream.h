#pragma once
#include <QImage>
#include <QSize>
#include <QRect>
#include <QString>
#include <atomic>
class QRunnable;
class QThreadPool;

namespace FilePngStream {
// Takes ownership whether the existing backing lane accepts the task or not.
bool tryStartBacking(QThreadPool &pool,QRunnable *task);
void selectRegionBackingSource(const QString &path);
void prepareRegionBacking(const QString &path,const QSize &source);
QImage read(const QString &path,const QSize &source,const QSize &target,const std::atomic_bool *cancel=nullptr);
QImage readRegion(const QString &path,const QSize &source,const QRect &region,const QSize &target,const std::atomic_bool *cancel=nullptr,bool untaggedOnly=false);
}
