#include "status_badge.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QPainter>

namespace {
// 角标只有一个字号档，compact 只影响内边距和是否画底。
QFont badgeFont(){return Theme::font(Theme::auxiliaryFontPixels(),QFont::DemiBold);}
}

StatusBadge::StatusBadge(const QString &text,State state,QWidget *parent):QWidget(parent),m_text(text),m_state(state){
    setAccessibleName(text);setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{updateGeometry();update();});
}
void StatusBadge::setState(State state){if(m_state!=state){m_state=state;update();}}
QSize StatusBadge::measure(const QString &text,bool compact){return {QFontMetrics(badgeFont()).horizontalAdvance(text)+Theme::dp(compact?16:27),Theme::dp(21)};}
QSize StatusBadge::sizeHint()const{return measure(m_text,m_compact);}
void StatusBadge::paintEvent(QPaintEvent *){
    QPainter p(this);paint(p,rect(),m_text,m_state,m_compact);
}
void StatusBadge::paint(QPainter &p,const QRectF &bounds,const QString &text,State state,bool compact){
    p.save();p.setRenderHint(QPainter::Antialiasing);
    const auto color=state==State::Online?Theme::statusSuccessTextColor():Theme::statusErrorTextColor();
    auto fill=color;fill.setAlpha(30);auto outline=color;outline.setAlpha(100);
    if(!compact)PixelPaint::roundedSurface(p,bounds,bounds.height()/2.,fill,outline);
    const auto font=badgeFont();p.setFont(font);
    const qreal side=Theme::dp(6);
    const auto dot=PixelPaint::circleSurface(p,QRectF(bounds.left()+Theme::dp(compact?0:7),bounds.center().y()-side/2,side,side),color,Qt::transparent);
    // Use the same baseline calculation for drawing and ink alignment.
    // AlignVCenter would independently center the font line box.
    if(!text.isEmpty()){
        const auto ink=QFontMetricsF(font,p.device()).tightBoundingRect(text);
        const auto label=bounds.adjusted(Theme::dp(compact?14:18),0,compact?0:-Theme::dp(7),0);
        p.setClipRect(label,Qt::IntersectClip);
        p.setPen(color);
        p.drawText(QPointF(label.left(),dot.center().y()-ink.center().y()),text);
    }
    p.restore();
}
