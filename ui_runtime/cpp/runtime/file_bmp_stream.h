#pragma once
#include <QImage>
#include <QRect>
#include <QString>
#include <atomic>

namespace FileBmpStream {
QImage readRegion(const QString &path,const QSize &source,const QRect &region,const QSize &target,
                  const std::atomic_bool *cancel=nullptr);
}
