#include "smooth_scroll.h"
#include "file_viewport_fade.h"
#include "pointer_input.h"
#include "../theme/theme.h"
#include <QAbstractScrollArea>
#include <QEvent>
#include <QScrollBar>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QSignalBlocker>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QApplication>
#include <QWindow>
#include <QAbstractItemView>
#include <QScrollArea>
#include <QBoxLayout>
#include <limits>
void SmoothScroll::install(QAbstractScrollArea *area){
    if(!area->findChild<QObject *>("sharedWheelScroll",Qt::FindDirectChildrenOnly))
        new SmoothScroll(area);
}
QMetaObject::Connection SmoothScroll::observeUserIntent(QAbstractScrollArea *area,QObject *receiver,std::function<void()> callback){
    install(area);
    auto *owner=area->findChild<SmoothScroll *>("sharedWheelScroll",Qt::FindDirectChildrenOnly);
    return connect(owner,&SmoothScroll::userScrollRequested,receiver,std::move(callback));
}
void SmoothScroll::install(QAbstractScrollArea *area,Qt::Orientation primaryAxis){
    install(area);area->setProperty("sharedHorizontalWheel",primaryAxis==Qt::Horizontal);
}
void SmoothScroll::setDragActive(QAbstractScrollArea *area,bool active){
    install(area);auto *owner=dynamic_cast<SmoothScroll *>(area->findChild<QObject *>("sharedWheelScroll",Qt::FindDirectChildrenOnly));
    if(!owner||owner->m_dragActive==active)return;owner->m_dragActive=active;
    owner->stop();
    if(auto *view=qobject_cast<QAbstractItemView *>(area)){
        if(active){owner->m_nativeAutoScroll=view->hasAutoScroll();view->setAutoScroll(false);}
        else view->setAutoScroll(owner->m_nativeAutoScroll);
    }
    if(active){owner->m_dragPosition=area->viewport()->rect().center();qApp->installEventFilter(owner);}
    else qApp->removeEventFilter(owner);
    PointerInput::setExternalDragWheelRoute(area,area->viewport(),active);
}
void SmoothScroll::setDragPosition(QAbstractScrollArea *area,QPoint position){
    auto *owner=dynamic_cast<SmoothScroll *>(area->findChild<QObject *>("sharedWheelScroll",Qt::FindDirectChildrenOnly));
    if(!owner||!owner->m_dragActive)return;owner->m_dragPosition=position;owner->updateDragMotion();
}
bool SmoothScroll::dragActive(QAbstractScrollArea *area){
    auto *owner=dynamic_cast<SmoothScroll *>(area->findChild<QObject *>("sharedWheelScroll",Qt::FindDirectChildrenOnly));return owner&&owner->m_dragActive;
}
SmoothScroll::SmoothScroll(QAbstractScrollArea *area):QObject(area),m_area(area){
    setObjectName("sharedWheelScroll");
    area->installEventFilter(this);area->viewport()->installEventFilter(this);
    m_axes[0].bar=area->verticalScrollBar();m_axes[1].bar=area->horizontalScrollBar();
    for(auto &axis:m_axes){
        axis.animation.setParent(this);
        axis.animation.setDuration(Theme::wheelAnimationMs);
        axis.animation.setEasingCurve(QEasingCurve::OutCubic);
        axis.bar->installEventFilter(this);
        connect(axis.bar,&QScrollBar::actionTriggered,this,[this](int){emit userScrollRequested();});
        connect(axis.bar,&QScrollBar::sliderPressed,this,&SmoothScroll::userScrollRequested);
        connect(&axis.animation,&QVariantAnimation::valueChanged,this,[&axis](const QVariant &value){
            if(!axis.bar)return;
            QScopedValueRollback<bool> writing(axis.writing,true);
            axis.bar->setValue(qRound(value.toReal()));
        });
        connect(axis.bar,&QScrollBar::valueChanged,this,[this,&axis]{
            if(!axis.writing&&!m_rebasing){axis.animation.stop();if(m_dragActive)updateDragMotion();}
        });
        connect(axis.bar,&QScrollBar::sliderPressed,&axis.animation,&QVariantAnimation::stop);
        connect(axis.bar,&QScrollBar::rangeChanged,this,[this,&axis]{
            if(m_rebasing)return;
            if(axis.target<axis.bar->minimum()||axis.target>axis.bar->maximum()){
                if(axis.completion&&axis.animation.state()==QAbstractAnimation::Running){
                    // Viewport chrome can change the legal range during the
                    // reveal itself. Finish at the new endpoint, not mid-list.
                    axis.target=qBound(qreal(axis.bar->minimum()),axis.target,qreal(axis.bar->maximum()));
                    const QSignalBlocker updating(&axis.animation);
                    axis.animation.setEndValue(axis.target);
                }else axis.animation.stop();
            }
            if(m_dragActive)updateDragMotion();
        });
    }
    connect(area->verticalScrollBar(),&QScrollBar::valueChanged,this,[this](int value){
        if(m_tailWriting||!m_layoutContent||!m_layoutTail||m_tailHeight<=0)return;
        const int released=qMax(0,m_tailScroll-value);m_tailScroll=value;if(!released)return;
        const QScopedValueRollback<bool> writing(m_tailWriting,true);
        m_tailHeight=qMax(0,m_tailHeight-released);
        m_layoutTail->changeSize(0,m_tailHeight,QSizePolicy::Minimum,QSizePolicy::Fixed);
        if(auto *layout=m_layoutContent->layout()){
            layout->invalidate();const int height=layout->minimumSize().height();m_layoutContent->setMinimumHeight(height);layout->activate();
            if(!m_tailHeight&&m_tailConstraint>=0){layout->setSizeConstraint(QLayout::SizeConstraint(m_tailConstraint));m_tailConstraint=-1;}
            m_layoutContent->updateGeometry();
        }
    });
}
void SmoothScroll::scrollTo(QAbstractScrollArea *area,Qt::Orientation orientation,int value,QObject *context,std::function<void(bool)> finished){
    install(area);
    auto *owner=dynamic_cast<SmoothScroll *>(area->findChild<QObject *>("sharedWheelScroll",Qt::FindDirectChildrenOnly));
    auto &axis=owner->m_axes[orientation==Qt::Vertical?0:1];
    axis.animation.stop();QObject::disconnect(axis.completion);QObject::disconnect(axis.interruption);
    axis.target=qBound(axis.bar->minimum(),value,axis.bar->maximum());
    if(axis.bar->value()==qRound(axis.target)){finished(true);return;}
    axis.completion=QObject::connect(&axis.animation,&QVariantAnimation::finished,context,[finished]{finished(true);},Qt::SingleShotConnection);
    axis.interruption=QObject::connect(&axis.animation,&QVariantAnimation::stateChanged,context,[&axis,finished](QAbstractAnimation::State state){
        if(state==QAbstractAnimation::Stopped&&axis.animation.currentTime()<axis.animation.duration())finished(false);
    });
    const qreal start=axis.bar->value();
    {
        const QSignalBlocker configuring(&axis.animation);
        axis.animation.setDuration(320);axis.animation.setEasingCurve(QEasingCurve::OutCubic);
        axis.animation.setStartValue(start);axis.animation.setEndValue(axis.target);
    }
    axis.animation.start();
}
void SmoothScroll::cancelProgrammaticScroll(QAbstractScrollArea *area){
    if(!area)return;
    auto *owner=area->findChild<SmoothScroll *>("sharedWheelScroll",Qt::FindDirectChildrenOnly);
    if(!owner)return;
    for(auto &axis:owner->m_axes)if(axis.completion){axis.animation.stop();QObject::disconnect(axis.completion);QObject::disconnect(axis.interruption);}
}
void SmoothScroll::preserveMotionDuring(QAbstractScrollArea *area,const std::function<void()> &mutation){
    const QPointer<SmoothScroll> owner=area?area->findChild<SmoothScroll *>("sharedWheelScroll",Qt::FindDirectChildrenOnly):nullptr;
    if(!owner||owner->m_rebasing){mutation();return;}
    struct Motion {bool running=false;int value=0,time=0;QVariant start,end;};
    Motion saved[2];
    for(int i=0;i<2;++i){const auto &axis=owner->m_axes[i];saved[i]={axis.animation.state()==QAbstractAnimation::Running,axis.bar->value(),axis.animation.currentTime(),axis.animation.startValue(),axis.animation.endValue()};}
    owner->m_rebasing=true;const auto rebasing=qScopeGuard([owner]{if(owner)owner->m_rebasing=false;});mutation();if(!owner)return;
    for(int i=0;i<2;++i){auto &axis=owner->m_axes[i];const auto &before=saved[i];if(!before.running)continue;
        const int delta=axis.bar->value()-before.value;const qreal target=before.end.toReal()+delta;
        if(target<axis.bar->minimum()||target>axis.bar->maximum()){axis.animation.stop();continue;}
        const QSignalBlocker configuring(&axis.animation);axis.target=target;
        axis.animation.setStartValue(before.start.toReal()+delta);axis.animation.setEndValue(target);axis.animation.setCurrentTime(before.time);
    }
}
void SmoothScroll::preserveViewportDuringLayout(QWidget *content,const std::function<void()> &mutation){
    QScrollArea *area=nullptr;
    for(auto *parent=content?content->parentWidget():nullptr;parent;parent=parent->parentWidget())if((area=qobject_cast<QScrollArea *>(parent)))break;
    auto *layout=content?qobject_cast<QBoxLayout *>(content->layout()):nullptr;
    if(!area||area->widget()!=content||!layout){mutation();return;}
    install(area);auto *owner=area->findChild<SmoothScroll *>("sharedWheelScroll",Qt::FindDirectChildrenOnly);
    if(owner->m_layoutContent!=content){
        owner->m_layoutContent=content;owner->m_layoutTail=nullptr;owner->m_tailHeight=0;owner->m_tailConstraint=-1;
        auto *tail=new QSpacerItem(0,0,QSizePolicy::Minimum,QSizePolicy::Fixed);
        // Keep compensation before a caller's terminal expanding stretch. That
        // stretch must not distribute reclaimed height above the compensation.
        int index=layout->count();
        while(index>0&&layout->itemAt(index-1)->spacerItem())--index;
        layout->insertSpacerItem(index,tail);owner->m_layoutTail=tail;
    }
    const int position=area->verticalScrollBar()->value();
    const int previousExtent=qMax(content->height(),layout->minimumSize().height());
    const QScopedValueRollback<bool> writing(owner->m_tailWriting,true);
    if(owner->m_tailConstraint<0)owner->m_tailConstraint=int(layout->sizeConstraint());
    layout->setSizeConstraint(QLayout::SetNoConstraint);
    content->setMinimumHeight(qMax(content->minimumHeight(),position+area->viewport()->height()));
    mutation();owner->m_layoutTail->changeSize(0,0,QSizePolicy::Minimum,QSizePolicy::Fixed);
    const auto layouts=content->findChildren<QLayout *>();
    for(auto it=layouts.crbegin();it!=layouts.crend();++it){(*it)->invalidate();(*it)->activate();}
    layout->invalidate();layout->activate();
    const int natural=layout->minimumSize().height();
    owner->m_tailHeight=qMax(0,qMax(previousExtent,position+area->viewport()->height())-natural);owner->m_tailScroll=position;
    owner->m_layoutTail->changeSize(0,owner->m_tailHeight,QSizePolicy::Minimum,QSizePolicy::Fixed);layout->invalidate();layout->activate();
    content->setMinimumHeight(natural+owner->m_tailHeight);content->updateGeometry();
    if(!owner->m_tailHeight){layout->setSizeConstraint(QLayout::SizeConstraint(owner->m_tailConstraint));owner->m_tailConstraint=-1;}
    area->verticalScrollBar()->setValue(position);
}
void SmoothScroll::stop(){for(auto &axis:m_axes){axis.animation.stop();QObject::disconnect(axis.completion);QObject::disconnect(axis.interruption);}}
void SmoothScroll::updateDragMotion(){
    if(!m_dragActive)return;
    const qreal margin=Theme::dp(40),speed=Theme::dp(900);
    for(int i=0;i<2;++i){
        auto &axis=m_axes[i];if(!axis.bar)continue;
        const int point=i?m_dragPosition.x():m_dragPosition.y();
        const auto *view=qobject_cast<QAbstractItemView *>(m_area);const auto body=view?FileViewportFade::bodyViewportRect(view):m_area->viewport()->rect();
        const int edgeStart=i?body.left():body.top(),edgeEnd=i?body.right()+1:body.bottom()+1;
        const qreal velocity=point<edgeStart+margin?-speed*qBound(0.,(edgeStart+margin-point)/margin,1.):
            point>edgeEnd-margin?speed*qBound(0.,(point-edgeEnd+margin)/margin,1.):0.;
        const int target=velocity<0?axis.bar->minimum():axis.bar->maximum();
        if(qFuzzyIsNull(velocity)||target==axis.bar->value()||axis.bar->minimum()==axis.bar->maximum()){
            axis.animation.stop();axis.dragVelocity=0;continue;
        }
        if(axis.animation.state()==QAbstractAnimation::Running&&qFuzzyCompare(axis.dragVelocity,velocity)&&axis.target==target)continue;
        const qreal start=axis.bar->value();axis.animation.stop();axis.dragVelocity=velocity;axis.target=target;
        {
            const QSignalBlocker configuring(&axis.animation);
            axis.animation.setEasingCurve(QEasingCurve::Linear);
            const auto duration=qAbs((target-start)/velocity)*1000.;
            axis.animation.setDuration(int(qBound(16.,duration,double(std::numeric_limits<int>::max()))));
            axis.animation.setStartValue(start);axis.animation.setEndValue(qreal(target));
        }
        axis.animation.start();
    }
}
qreal SmoothScroll::horizontalWheelDelta(const QWheelEvent &event,qreal step){
    if(event.modifiers().testFlag(Qt::ControlModifier))return 0;
    const auto pixel=event.pixelDelta();if(!pixel.isNull())return -(pixel.x()?pixel.x():pixel.y());
    const auto angle=event.angleDelta();return -(angle.x()?angle.x():angle.y())/120.*step;
}
bool SmoothScroll::eventFilter(QObject *watched,QEvent *event){
    if(m_dragActive&&event->type()==QEvent::Wheel&&watched!=m_area->viewport()){
        auto *widget=qobject_cast<QWidget *>(watched);auto *host=m_area->parentWidget();
        auto *window=qobject_cast<QWindow *>(watched);auto *wheel=static_cast<QWheelEvent *>(event);
        const bool hostWindow=window&&window==m_area->window()->windowHandle()&&m_area->window()->rect().contains(m_area->window()->mapFromGlobal(wheel->globalPosition().toPoint()));
        if(hostWindow||(widget&&host&&(widget==host||host->isAncestorOf(widget)))){
            auto *wheel=static_cast<QWheelEvent *>(event);const auto global=wheel->globalPosition();
            QWheelEvent projected(QPointF(m_area->viewport()->mapFromGlobal(global.toPoint())),global,wheel->pixelDelta(),wheel->angleDelta(),wheel->buttons(),wheel->modifiers(),wheel->phase(),wheel->inverted());
            // Execute the same scroll owner once, not a second view-specific wheel path.
            const bool handled=eventFilter(m_area->viewport(),&projected);event->setAccepted(handled);return handled;
        }
    }
    if(watched!=m_area&&watched!=m_area->viewport()&&watched!=m_axes[0].bar&&watched!=m_axes[1].bar)return false;
    if(event->type()==QEvent::Hide||event->type()==QEvent::MouseButtonPress||event->type()==QEvent::KeyPress){
        if(event->type()==QEvent::KeyPress){
            const int key=static_cast<QKeyEvent *>(event)->key();
            if(key==Qt::Key_Up||key==Qt::Key_Down||key==Qt::Key_Left||key==Qt::Key_Right||key==Qt::Key_PageUp||key==Qt::Key_PageDown||key==Qt::Key_Home||key==Qt::Key_End)
                emit userScrollRequested();
        }
        stop();return false;
    }
    if(event->type()!=QEvent::Wheel)return false;
    auto *wheel=static_cast<QWheelEvent *>(event);
    if(!wheel->modifiers().testFlag(Qt::ControlModifier)&&(!wheel->angleDelta().isNull()||!wheel->pixelDelta().isNull()))emit userScrollRequested();
    const bool primaryHorizontal=m_area->property("sharedHorizontalWheel").toBool();
    if(primaryHorizontal&&!wheel->pixelDelta().isNull()&&!wheel->modifiers().testFlag(Qt::ControlModifier)){
        stop();auto *bar=m_axes[1].bar.data();if(!bar||bar->maximum()<=bar->minimum())return false;
        bar->setValue(bar->value()+qRound(horizontalWheelDelta(*wheel,Theme::wheelStep*Theme::scaleFactor())));wheel->accept();return true;
    }
    if(wheel->modifiers().testFlag(Qt::ControlModifier)||(!m_dragActive&&!wheel->pixelDelta().isNull())){
        stop();return false; // Preserve zoom routing and native touchpad momentum.
    }
    const bool horizontal=primaryHorizontal||watched==m_axes[1].bar||wheel->modifiers().testFlag(Qt::ShiftModifier)
                           ||(!wheel->angleDelta().y()&&wheel->angleDelta().x())
                           ||(m_dragActive&&!wheel->pixelDelta().y()&&wheel->pixelDelta().x());
    auto &axis=m_axes[horizontal?1:0];
    if(!axis.bar||!m_area->isEnabled()||axis.bar->isSliderDown())return false;
    const int angle=horizontal&&wheel->angleDelta().x()?wheel->angleDelta().x():wheel->angleDelta().y();
    const auto pixel=wheel->pixelDelta();
    if(!angle&&pixel.isNull())return false;
    const qreal distance=m_dragActive&&!pixel.isNull()?-(horizontal&&pixel.x()?pixel.x():pixel.y()):-angle/120.0*Theme::wheelStep*Theme::scaleFactor();
    if(m_dragActive){
        stop();axis.bar->setValue(qBound(axis.bar->minimum(),axis.bar->value()+qRound(distance),axis.bar->maximum()));updateDragMotion();wheel->accept();return true;
    }
    const bool continuing=axis.animation.state()==QAbstractAnimation::Running;
    const bool sameDirection=axis.direction*distance>0;
    const qreal base=continuing&&sameDirection?axis.target:axis.bar->value();
    const qreal target=qBound(qreal(axis.bar->minimum()),base+distance,qreal(axis.bar->maximum()));
    if(qFuzzyCompare(target+1,base+1)&&!continuing)return false;
    const qreal start=axis.bar->value();axis.animation.stop();axis.direction=distance;axis.target=target;
    {
        const QSignalBlocker configuring(&axis.animation);
        axis.animation.setDuration(Theme::wheelAnimationMs);axis.animation.setEasingCurve(QEasingCurve::OutCubic);
        axis.animation.setStartValue(start);axis.animation.setEndValue(target);
    }
    axis.animation.start();wheel->accept();return true;
}
