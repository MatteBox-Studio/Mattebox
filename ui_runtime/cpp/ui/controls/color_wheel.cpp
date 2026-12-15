#include "color_wheel.h"
#include "pointer_input.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include "../theme/raster_icons.h"
#include <QPainter>
#include <QMouseEvent>
#include <QKeyEvent>
#include <cmath>

ColorWheel::ColorWheel(QWidget *parent):QWidget(parent),m_source(RasterIcons::sharedImage(":/ui_runtime/resources/color_wheel.png")){
    PointerInput::bindCancellation(this,[this]{m_dragging=false;unsetCursor();});
    setObjectName("paletteWheel");setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(QString::fromUtf16(u"\u8272\u76f8\u4e0e\u9971\u548c\u5ea6"));
    setProperty("scaleManaged",true);
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{setFixedSize(sizeHint());});
    setFixedSize(sizeHint());
}
QSize ColorWheel::sizeHint() const{return {Theme::dp(222),Theme::dp(222)};}
QRectF ColorWheel::discRect() const{
    const int margin=Theme::dp(12);return QRectF(rect()).adjusted(margin,margin,-margin,-margin);
}
void ColorWheel::setColor(const QColor &color){
    if(color.hsvHueF()>=0)m_hue=color.hsvHueF();m_saturation=color.hsvSaturationF();update();
}
void ColorWheel::paintEvent(QPaintEvent *){
    const QSize physical=qRound(discRect().width()*devicePixelRatioF())*QSize(1,1);
    if(m_source&&(!m_scaled||m_scaled->size()!=physical||m_scaled->devicePixelRatio()!=devicePixelRatioF()))
        m_scaled=RasterIcons::sharedImage(":/ui_runtime/resources/color_wheel.png",physical,devicePixelRatioF());
    QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
    if(m_scaled)painter.drawImage(discRect(),*m_scaled);
    const qreal radius=discRect().width()/2.-Theme::dp(3),angle=m_hue*2*3.141592653589793;
    const QPointF marker=QRectF(rect()).center()+QPointF(std::cos(angle),std::sin(angle))*radius*m_saturation;
    PixelPaint::artworkRing(painter,marker,Theme::dp(12),Theme::dp(1),Theme::dark?Qt::black:QColor("#666666"));
    PixelPaint::artworkRing(painter,marker,Theme::dp(9),Theme::dp(2),Qt::white);
}
void ColorWheel::pick(QPointF position){
    const QPointF delta=position-QRectF(rect()).center();
    const qreal radius=discRect().width()/2.-Theme::dp(3),distance=std::hypot(delta.x(),delta.y());
    if(!containsDisc(position))return;
    m_hue=std::atan2(delta.y(),delta.x())/(2*3.141592653589793);if(m_hue<0)m_hue+=1;
    m_saturation=qBound(0.,distance/radius,1.);emit picked(m_hue,m_saturation);update();
}
void ColorWheel::mousePressEvent(QMouseEvent *event){
    if(event->button()==Qt::LeftButton&&containsDisc(event->position())){
        m_dragging=true;setFocus();pick(event->position());event->accept();
    }else QWidget::mousePressEvent(event);
}
bool ColorWheel::containsDisc(QPointF point) const{
    const auto delta=point-QRectF(rect()).center();
    return std::hypot(delta.x(),delta.y())<=discRect().width()/2.-Theme::dp(3);
}
void ColorWheel::mouseMoveEvent(QMouseEvent *event){
    setCursor(containsDisc(event->position())?Qt::CrossCursor:Qt::ArrowCursor);
    if(m_dragging&&(event->buttons()&Qt::LeftButton))pick(event->position());
    event->accept();
}
void ColorWheel::leaveEvent(QEvent *event){unsetCursor();QWidget::leaveEvent(event);}
void ColorWheel::mouseReleaseEvent(QMouseEvent *event){
    if(event->button()==Qt::LeftButton&&m_dragging){m_dragging=false;emit gestureFinished();event->accept();}
    else QWidget::mouseReleaseEvent(event);
}
void ColorWheel::keyPressEvent(QKeyEvent *event){
    if(event->key()==Qt::Key_Left||event->key()==Qt::Key_Right)m_hue=std::fmod(m_hue+(event->key()==Qt::Key_Right?.01:.99),1.);
    else if(event->key()==Qt::Key_Up||event->key()==Qt::Key_Down)m_saturation=qBound(0.,m_saturation+(event->key()==Qt::Key_Up?.02:-.02),1.);
    else {QWidget::keyPressEvent(event);return;}
    emit picked(m_hue,m_saturation);emit gestureFinished();update();
}
