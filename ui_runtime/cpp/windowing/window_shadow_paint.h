#pragma once
#include <QRectF>
class QPainter;
namespace WindowShadowPaint {
enum class Profile { Window, Popup, Surface, Soft };
void paintGradient(QPainter &,const QRectF &body,qreal radius,qreal spread,qreal opacity);
void paint(QPainter &,const QRectF &outer,int inset,int radius,Profile profile=Profile::Window,qreal strength=1);
}
