#pragma once
#include <QRect>
#include <QString>
#include <QPainterPath>
class QWidget;

namespace AppToolTip {
enum class Placement { Auto,Above,Below,Left,Right };
struct Layout {QRect geometry;QRect body;QPoint arrow;Placement placement;};
Layout layout(const QRect &anchor,QSize body,const QRect &available,Placement preferred=Placement::Auto);
QPainterPath outline(const Layout &);
void install();
void show(QWidget *source,const QString &text,QRect anchor={},Placement preferred=Placement::Auto);
void hide();
void targetGeometryChanged(QWidget *source);
}
