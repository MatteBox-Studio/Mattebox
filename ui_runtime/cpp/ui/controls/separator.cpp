#include "separator.h"
#include "../theme/pixel_paint.h"
#include "../theme/theme.h"
#include <QPainter>

Separator::Separator(Qt::Orientation orientation,QWidget *parent):QWidget(parent),m_orientation(orientation){
  setAttribute(Qt::WA_TransparentForMouseEvents);setFocusPolicy(Qt::NoFocus);
  setSizePolicy(orientation==Qt::Horizontal?QSizePolicy::Expanding:QSizePolicy::Fixed,
                orientation==Qt::Horizontal?QSizePolicy::Fixed:QSizePolicy::Expanding);
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{updateGeometry();update();});
}
QSize Separator::sizeHint() const{
  return m_orientation==Qt::Horizontal?QSize(Theme::dp(160),Theme::dp(12)):QSize(Theme::dp(12),Theme::dp(32));
}
void Separator::paintEvent(QPaintEvent *){
  QPainter painter(this);auto color=Theme::dividerColor();color.setAlphaF(color.alphaF()*m_strength);
  PixelPaint::separator(painter,m_orientation==Qt::Vertical?QPointF(width()/2.,0):QPointF(0,height()/2.),
    m_orientation==Qt::Vertical?QPointF(width()/2.,height()):QPointF(width(),height()/2.),color);
}
