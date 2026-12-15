#include "scale_slider.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionSlider>
#include "app_tool_tip.h"
#include "popup_surface.h"
#include <QCursor>
#include <QMouseEvent>

ScaleSlider::ScaleSlider(QWidget *parent,Purpose purpose) : QSlider(Qt::Horizontal, parent),m_purpose(purpose) {
  PopupSurface::trackHover(this);
  setProperty("scaleManaged", true);
  setProperty("scaleSliderLabels",purpose==Purpose::UiScale);
  setRange(85, 200);
  setSingleStep(5);
  setPageStep(10);
  setValue(Theme::scalePercent());
  setAttribute(Qt::WA_Hover);
  setFocusPolicy(Qt::StrongFocus);
  setAccessibleName(QString::fromUtf16(u"\u5b57\u4f53\u7f29\u653e"));
  connect(this, &QSlider::valueChanged, this, [this](int value) {
    if(m_purpose!=Purpose::Palette)return;
    const QString label = QStringLiteral("%1%").arg(m_purpose==Purpose::UiScale?QString::number(value):QString::number(value/10.,'f',1));
    setToolTip(label);
    if (isSliderDown()) AppToolTip::show(this,label);
  });
  sliderChange(SliderValueChange);
  connect(qobject_cast<Theme::Notifier *>(Theme::notifier()), &Theme::Notifier::scaleChanged, this, [this](int) {
    updateGeometry();
    update();
  });
}
void ScaleSlider::sliderChange(SliderChange change) {
  QSlider::sliderChange(change);
  if(change==SliderValueChange||change==SliderRangeChange)
    setToolTip(m_purpose!=Purpose::Palette?QString():
        QStringLiteral("%1%").arg(QString::number(value()/10.,'f',1)));
}
QSize ScaleSlider::sizeHint() const {
  return QSize(Theme::dp(240), qMax(QSlider::sizeHint().height(), Theme::dp(m_purpose==Purpose::UiScale?56:32)));
}
QSize ScaleSlider::minimumSizeHint() const {
  return QSize(qMax(QSlider::minimumSizeHint().width(), Theme::dp(80)), sizeHint().height());
}
QList<ScaleSlider::TickLabel> ScaleSlider::tickLabels() const{
  QList<TickLabel> result;
  if(m_purpose!=Purpose::UiScale)return result;
  QStyleOptionSlider option;initStyleOption(&option);
  auto first=option,last=option;first.sliderPosition=minimum();last.sliderPosition=maximum();
  const auto a=style()->subControlRect(QStyle::CC_Slider,&first,QStyle::SC_SliderHandle,this);
  const auto b=style()->subControlRect(QStyle::CC_Slider,&last,QStyle::SC_SliderHandle,this);
  const int start=qMin(a.center().x(),b.center().x()),span=qAbs(b.center().x()-a.center().x());
  QList<int> values{minimum()};if(maximum()!=minimum())values.append(maximum());
  if(minimum()==85&&maximum()==200)values.append({100,125,150,175});
  else for(int i=1;i<4;++i)values.append(int(qint64(minimum())+(qint64(maximum())-minimum())*i/4));
  const QFontMetrics metrics(Theme::font(Theme::settingsFontPixels()));
  const int gap=Theme::dp(4);
  for(int value:values){
    const auto text=QString::number(value);const int extent=metrics.horizontalAdvance(text);
    if(extent>width()||value<minimum()||value>maximum())continue;
    const int position=QStyle::sliderPositionFromValue(minimum(),maximum(),value,span,option.upsideDown);
    const int x=qBound(0,start+position-extent/2,width()-extent);
    const QRect bounds(x,height()-metrics.height(),extent,metrics.height());
    bool collision=false;
    for(const auto &placed:result)if(placed.value==value||placed.bounds.adjusted(-gap,0,gap,0).intersects(bounds)){collision=true;break;}
    if(!collision)result.append({value,text,bounds});
  }
  return result;
}
bool ScaleSlider::event(QEvent *event) {
  if(m_purpose!=Purpose::Palette&&event->type()==QEvent::ToolTipChange&&!toolTip().isEmpty())
    setToolTip({});
  if(m_purpose!=Purpose::Palette&&event->type()==QEvent::ToolTip){event->accept();return true;}
  if (event->type()==QEvent::HoverEnter || event->type()==QEvent::HoverLeave ||
      event->type()==QEvent::HoverMove) update();
  return QSlider::event(event);
}
void ScaleSlider::mousePressEvent(QMouseEvent *event) {
  if (m_frozenGesture && isSliderDown()) {
    QSlider::mousePressEvent(event);
    return;
  }
  QStyleOptionSlider option;
  initStyleOption(&option);
  QStyleOptionSlider first = option, last = option;
  first.sliderPosition = minimum();
  last.sliderPosition = maximum();
  const QRect a = style()->subControlRect(QStyle::CC_Slider, &first, QStyle::SC_SliderHandle, this);
  const QRect b = style()->subControlRect(QStyle::CC_Slider, &last, QStyle::SC_SliderHandle, this);
  const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
  // The style's endpoint handle centers define the usable groove, not the widget width.
  // Capture before native press can emit a value change and synchronously relayout us.
  m_globalTrackStart = mapToGlobal(QPoint(qMin(a.center().x(), b.center().x()), 0)).x();
  m_trackSpan = qAbs(b.center().x()-a.center().x());
  m_gestureMinimum = minimum();
  m_gestureMaximum = maximum();
  m_gestureUpsideDown = option.upsideDown;
  const bool onHandle = style()->hitTestComplexControl(QStyle::CC_Slider, &option,
                         event->position().toPoint(), this) == QStyle::SC_SliderHandle;
   m_pointerOffset = onHandle ? event->globalPosition().x()-mapToGlobal(handle.center()).x() : 0;
   if(onHandle&&event->button()==Qt::LeftButton){setSliderDown(true);m_frozenGesture=true;event->accept();update();return;}
   QSlider::mousePressEvent(event);
  m_frozenGesture = isSliderDown();
}
void ScaleSlider::mouseMoveEvent(QMouseEvent *event) {
  if (!m_frozenGesture || !isSliderDown()) {
    QSlider::mouseMoveEvent(event);
    return;
  }
   const qreal position = event->globalPosition().x()-m_pointerOffset-m_globalTrackStart;
   QStyleOptionSlider currentOption;initStyleOption(&currentOption);
   const QRect currentHandle=style()->subControlRect(QStyle::CC_Slider,&currentOption,QStyle::SC_SliderHandle,this);
   if(qRound(position)==mapToGlobal(currentHandle.center()).x()-m_globalTrackStart){event->accept();return;}
  const int pixel = qRound(qBound(qreal(0), position, qreal(m_trackSpan)));
  setSliderPosition(QStyle::sliderValueFromPosition(m_gestureMinimum, m_gestureMaximum,
                                                  pixel, m_trackSpan, m_gestureUpsideDown));
  event->accept();
}
void ScaleSlider::mouseReleaseEvent(QMouseEvent *event) {
   QSlider::mouseReleaseEvent(event);
   if(m_frozenGesture&&event->button()==Qt::LeftButton)setSliderDown(false);
  if (!isSliderDown()) m_frozenGesture = false;
}
void ScaleSlider::paintEvent(QPaintEvent *) {
  QStyleOptionSlider option;
  initStyleOption(&option);
  const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
  // Native geometry keeps the painted thumb aligned with QSlider's hit testing.
  QStyleOptionSlider first = option, last = option;
  first.sliderPosition = minimum();
  last.sliderPosition = maximum();
  const QRect a = style()->subControlRect(QStyle::CC_Slider, &first, QStyle::SC_SliderHandle, this);
  const QRect b = style()->subControlRect(QStyle::CC_Slider, &last, QStyle::SC_SliderHandle, this);
  const qreal start = qMin(a.center().x(), b.center().x());
  const qreal end = qMax(a.center().x(), b.center().x());
  const qreal cy = handle.center().y();
  QPainter p(this);
  const qreal ratio=p.deviceTransform().m22(),deviceOrigin=p.deviceTransform().dy();
  const int physicalThickness=qMax(1,qRound(Theme::dp(3)*ratio));
  const qreal trackTop=(qRound(deviceOrigin+cy*ratio-physicalThickness/2.)-deviceOrigin)/ratio;
  const qreal thickness=physicalThickness/ratio;
  p.setRenderHint(QPainter::Antialiasing);
  if (!isEnabled()) p.setOpacity(.42);
  PixelPaint::roundedSurface(p, QRectF(start, trackTop, end-start, thickness),
                             thickness/2, Theme::sliderTrackColor());
  const qreal origin = a.center().x();
  const qreal current = handle.center().x();
  PixelPaint::roundedSurface(p, QRectF(qMin(origin,current), trackTop,
                                     qAbs(current-origin), thickness), thickness/2, Theme::accent);
  const QColor tick=Theme::sliderTickColor();
  for(int i=0;i<(m_purpose==Purpose::UiScale?24:0);++i){
    const qreal x=start+(end-start)*i/23.;
    const qreal length=Theme::dp(i%2?7:10),width=Theme::dp(2);
    PixelPaint::roundedSurface(p,QRectF(x-width/2,cy-length/2,width,length),width/2,tick);
  }
  if(m_purpose==Purpose::UiScale){
    p.setFont(Theme::font(Theme::settingsFontPixels()));p.setPen(Theme::text);
    for(const auto &label:tickLabels())p.drawText(label.bounds,Qt::AlignCenter,label.text);
  }
  const qreal diameter = qMax(1., qMin(handle.width(), handle.height())*(m_purpose==Purpose::ViewZoom?2./3.:1.));
  const QRectF thumb(current-diameter/2, cy-diameter/2, diameter, diameter);
  PixelPaint::roundedSurface(p, thumb, diameter/2, Theme::surface);
  const qreal inset = Theme::dp(3);
  const QRectF dot = thumb.adjusted(inset,inset,-inset,-inset);
  const bool hovered=isEnabled()&&PopupSurface::pointerOver(this)&&thumb.contains(mapFromGlobal(PopupSurface::pointerPosition()));
  const QColor dotColor=isEnabled()&&isSliderDown()?Theme::accent.darker(120):hovered?Theme::accent.lighter(120):Theme::accent;
  PixelPaint::roundedSurface(p, dot, dot.width()/2, dotColor);
  if (hasFocus() && window()->testAttribute(Qt::WA_KeyboardFocusChange))
    PixelPaint::roundedSurface(p, QRectF(rect()).adjusted(1,1,-1,-1), Theme::dp(4),
                               Qt::transparent, Theme::accent);
}
