#pragma once
#include <QImage>
#include <functional>
#include <atomic>

namespace FileStreamScale {
using ReadRow = std::function<bool(int, QRgb *)>;
QImage read(const QSize &source, const QSize &target, QImage::Format format,
            const ReadRow &readRow, const std::atomic_bool *cancel);
}
