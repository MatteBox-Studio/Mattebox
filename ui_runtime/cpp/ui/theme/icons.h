#pragma once
#include "theme.h"
#include <QPainter>
#include <QIcon>
#include <QVariantMap>
class QObject;

namespace Icons {
QStringList names();
bool archiveName(const QString &name);
QImage visibleArtwork(const QImage &image);
QIcon nativeMenuIcon(const QVariantMap &metadata);
QIcon shellCommandIcon(const QVariantMap &metadata);
qint64 nativeMenuIconCacheBytes();
QIcon glyph(const QString &name);
// 图标的宽高比（宽 / 高）：时间轴运输图标按此确定图形宽度，避免三角被横向压扁。
qreal transportGlyphAspect(const QString &name);
void paint(QPainter &p, const QRectF &rect, const QString &name,
           const QColor &color = Theme::text,QObject *transientOwner=nullptr,bool fitMenuInk=false);
void zip(QPainter &p, QPointF origin);
void file(QPainter &p, const QRectF &rect, bool folder, const QString &name = {},QObject *transientOwner=nullptr);
} // namespace Icons
