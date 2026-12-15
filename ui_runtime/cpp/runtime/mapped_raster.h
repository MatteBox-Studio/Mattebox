#pragma once
#include <QImage>

namespace MappedRaster {
enum class Domain { ThumbnailSource, PageReveal, ImagePreview };
QImage allocate(QSize size,QImage::Format format,qint64 byteLimit,Domain domain);
qint64 liveBytes(Domain domain);
}
