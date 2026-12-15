#include "activity_sweep.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QApplication>
#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QSet>
#include <QVariantAnimation>
#include <QWidget>

namespace {
bool presented(QWidget *target){
    return target&&target->isVisible()&&!target->window()->isMinimized()&&!target->visibleRegion().isEmpty();
}
class SweepClock final : public QObject {
public:
    QSet<ActivitySweep *> consumers;
    QVariantAnimation motion;
    SweepClock():QObject(qApp){
        setObjectName("sharedActivitySweepClock");
        motion.setStartValue(0.);motion.setEndValue(1.);motion.setDuration(1500);motion.setLoopCount(-1);
        connect(&motion,&QVariantAnimation::valueChanged,this,[this]{
            sync();for(auto *consumer:consumers)if(presented(consumer->target()))consumer->invalidate();
        });
        qApp->installEventFilter(this);
    }
    void sync(){
        bool visible=false;for(auto *consumer:consumers)visible|=presented(consumer->target());
        if(visible&&motion.state()!=QAbstractAnimation::Running)motion.start();
        else if(!visible&&motion.state()==QAbstractAnimation::Running)motion.stop();
    }
    bool eventFilter(QObject *object,QEvent *event) override{
        if(qobject_cast<QWidget *>(object))switch(event->type()){
        case QEvent::Show:case QEvent::Hide:case QEvent::Move:case QEvent::Resize:
        case QEvent::WindowStateChange:case QEvent::Paint:sync();break;
        default:break;
        }
        return false;
    }
};
QPointer<SweepClock> owner;
SweepClock *sweepClock(){if(!owner)owner=new SweepClock;return owner;}
}
ActivitySweep::ActivitySweep(QWidget *target):QObject(target){
    setObjectName("sharedActivitySweep");sweepClock()->consumers.insert(this);sweepClock()->sync();
}
ActivitySweep::~ActivitySweep(){if(owner){owner->consumers.remove(this);owner->sync();}}
QWidget *ActivitySweep::target() const{return static_cast<QWidget *>(parent());}
int ActivitySweep::activeConsumers(){int count=0;if(owner)for(auto *item:owner->consumers)count+=presented(item->target());return count;}
bool ActivitySweep::clockRunning(){return owner&&owner->motion.state()==QAbstractAnimation::Running;}
void ActivitySweep::setUpdateRegion(QWidget *host,const QRect &region){m_updateHost=host;m_updateRegion=region;}
void ActivitySweep::invalidate() const{
    if(m_updateHost&&!m_updateRegion.isEmpty())m_updateHost->update(m_updateRegion);
    else if(target())target()->update();
}
void ActivitySweep::paintPulse(QPainter &p,const QRectF &bounds,const QColor &color) const{
    if(!owner||!presented(target())||!color.isValid())return;
    const qreal t=qMin(1.,owner->motion.currentValue().toReal()/.70);
    const qreal eased=1.-qPow(1.-t,3);
    const qreal diameter=bounds.width()*(.8+1.05*eased);
    auto tint=color;tint.setAlphaF(color.alphaF()*.55*(1.-eased));
    const QRectF ripple(bounds.center()-QPointF(diameter/2,diameter/2),QSizeF(diameter,diameter));
    PixelPaint::circleSurface(p,ripple,tint,Qt::transparent);
}
void ActivitySweep::paint(QPainter &p,const QRectF &bounds,qreal radius,const QColor &carrier,qreal ratio,qreal minimumWidth) const{
    if(!owner||!presented(target()))return;
    PixelPaint::activitySweep(p,bounds,radius,carrier,owner->motion.currentValue().toReal(),ratio,minimumWidth);
}
