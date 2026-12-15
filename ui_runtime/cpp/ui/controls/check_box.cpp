#include "check_box.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include "../theme/icons.h"
#include "popup_surface.h"
#include <QPainter>

CheckBox::CheckBox(const QString &text,QWidget *parent):QCheckBox(text,parent){
    PopupSurface::trackHover(this);
    setProperty("scaleManaged",true);setCursor(Qt::PointingHandCursor);
    const auto refresh=[this](int){setFont(Theme::font(Theme::settingsFontPixels()));setMinimumHeight(Theme::dp(32));updateGeometry();update();};
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,refresh);refresh(Theme::scalePercent());
    setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Fixed);
}
QSize CheckBox::sizeHint() const{
    if(text().isEmpty())return {Theme::dp(indicatorSize()+4),Theme::dp(32)};
    return {QFontMetrics(font()).horizontalAdvance(text())+Theme::dp((m_shape==Shape::Circle?32:30)+indicatorSize()-(m_shape==Shape::Circle?20:16)),Theme::dp(32)};
}
void CheckBox::paintEvent(QPaintEvent *){
    QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
    if(!isEnabled())painter.setOpacity(.42);
    const int side=Theme::dp(indicatorSize());
    const QRectF box(Theme::dp(2),(height()-side)/2.,side,side);
    const auto fill=isChecked()?Theme::accent:PopupSurface::pointerOver(this)?Theme::buttonHoverColor():Theme::inputFillColor();
    if(m_shape==Shape::Circle)
        PixelPaint::checkIndicator(painter,box,side/2.,isChecked(),fill,isChecked()?Theme::accent:PopupSurface::pointerOver(this)?Theme::text:Theme::inputOutlineColor(.5),Theme::primaryTextColor());
    else{
        PixelPaint::roundedSurface(painter,box,Theme::dp(3),fill,isChecked()?Theme::accent:Theme::outerOutlineColor());
        if(isChecked())Icons::paint(painter,box.adjusted(2,2,-2,-2),"check",Theme::primaryTextColor());
    }
    painter.setFont(font());painter.setPen(Theme::text);
    const int textStart=Theme::dp((m_shape==Shape::Circle?28:26)+indicatorSize()-(m_shape==Shape::Circle?20:16));
    painter.drawText(QRect(textStart,0,width()-textStart,height()),Qt::AlignLeft|Qt::AlignVCenter,text());
    if(hasFocus()&&window()->testAttribute(Qt::WA_KeyboardFocusChange))
        PixelPaint::roundedSurface(painter,QRectF(rect()),Theme::dp(3),Qt::transparent,Theme::accent);
}
