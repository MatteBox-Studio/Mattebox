#pragma once
#include <QPixmap>
#include <QColor>
#include <memory>
#include <functional>
class QPainter;
class QObject;
namespace RasterIcons {
// Immutable qrc artwork; only live consumers own pixels, not this weak index.
std::shared_ptr<const QImage> sharedImage(const QString &path,QSize physicalSize={},qreal dpr=1.);
qint64 sharedImageBytes();
qint64 memoryBytes();
QPixmap pixmap(const QString &name,bool dark,int logicalSize,qreal dpr,QObject *transientOwner=nullptr);
QPixmap symbol(const QString &name,bool dark,int pixels,const QColor &color,QObject *transientOwner=nullptr,bool fitMenuInk=false);
// 裁掉图片四周全透明的边，只留看得见的部分（第 27 轮 Linux 首跑补：
// 这个实现原来只在 Icons::visibleArtwork（frame_ui 的 icons.cpp）里，
// frame_theme 的 RasterIcons::symbol 也调它——低层调高层，链接时只链
// frame_theme 的目标（比如 ShadowPaintBenchmark）就找不到符号。
// 实现挪到这里（frame_theme），Icons::visibleArtwork 只留转发，
// 两边的调用者都不用改）。
QImage visibleArtwork(const QImage &image);
bool paintFileArtwork(QPainter &,const QRectF &,int kind,bool dark,const std::function<void(QPainter &,const QRectF &)> &,
                      QObject *transientOwner=nullptr);
}
