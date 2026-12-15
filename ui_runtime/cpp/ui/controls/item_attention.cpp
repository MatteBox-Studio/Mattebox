#include "item_attention.h"
#include "file_viewport_fade.h"
#include "smooth_scroll.h"
#include "../theme/pixel_paint.h"
#include <QPainter>
#include <QScrollBar>
#include <QAbstractItemView>
#include <QItemSelectionModel>
#include <QEvent>
#include <QSet>
#include <limits>

namespace {
ItemAttention *active(const QAbstractItemView *view){
    return view?static_cast<ItemAttention *>(view->property("itemAttentionOwner").value<QObject *>()):nullptr;
}
}
ItemAttention::ItemAttention(QAbstractItemView *view,QList<QPersistentModelIndex> items,bool allowScroll,Resolve resolve)
    :QObject(view->viewport()),m_view(view),m_root(view->rootIndex()),m_items(std::move(items)),m_motion(this){
    setObjectName("itemAttention");
    view->setProperty("itemAttentionOwner",QVariant::fromValue<QObject *>(this));
    view->viewport()->installEventFilter(this);
    connect(view->model(),&QAbstractItemModel::modelAboutToBeReset,this,[this,rebind=bool(resolve)]{
        if(!rebind){retire();return;}
        m_rebinding=true;m_motion.pause();m_items.clear();
    });
    if(resolve)connect(view->model(),&QAbstractItemModel::modelReset,this,[this,resolve=std::move(resolve),allowScroll]{
        if(!m_rebinding||!m_view||active(m_view)!=this)return;
        m_rebinding=false;
        for(const auto &index:resolve())if(index.isValid()&&index.model()==m_view->model()&&m_items.size()<64)m_items.append(index.siblingAtColumn(0));
        if(m_items.isEmpty()){retire();return;}
        m_root=m_view->rootIndex();
        if(m_motion.state()==QAbstractAnimation::Paused)m_motion.resume();
        else start(allowScroll);
    },Qt::QueuedConnection);
    connect(view->model(),&QObject::destroyed,this,[this]{retire();});
    m_motion.setDuration(1000);m_motion.setLoopCount(2);
    m_motion.setStartValue(0.);m_motion.setKeyValueAt(.5,1.);m_motion.setEndValue(0.);
    m_motion.setEasingCurve(QEasingCurve::Linear);
    connect(&m_motion,&QVariantAnimation::valueChanged,this,[this]{
        if(!m_view||m_view->rootIndex()!=m_root||!m_view->isVisible()){retire();return;}
        m_view->viewport()->update();
        FileViewportFade::invalidateHeader(m_view);
    });
    connect(&m_motion,&QVariantAnimation::finished,this,[this]{retire();});
    start(allowScroll);
}
void ItemAttention::start(bool allowScroll){
    if(!m_view||m_items.isEmpty())return;
    QRect rect;int nearest=std::numeric_limits<int>::max();
    const auto viewport=FileViewportFade::bodyViewportRect(m_view);
    for(const auto &item:m_items){
        const auto candidate=m_view->visualRect(item);if(candidate.isEmpty())continue;
        const int distance=candidate.intersects(viewport)?0:qAbs(candidate.center().y()-viewport.center().y());
        if(distance<nearest){nearest=distance;rect=candidate;if(!distance)break;}
    }
    if(rect.isEmpty()){retire();return;}
    if(allowScroll&&!viewport.contains(rect)){
        auto *bar=m_view->verticalScrollBar();
        const int target=bar->value()+rect.center().y()-viewport.center().y();
        SmoothScroll::scrollTo(m_view,Qt::Vertical,target,this,[this](bool){
            if(m_rebinding)return;
            if(!m_view||active(m_view)!=this||m_view->rootIndex()!=m_root){retire();return;}
            start(false);
        });
    }else m_motion.start();
}
void ItemAttention::retire(){
    m_motion.stop();
    if(m_view&&active(m_view)==this){m_view->setProperty("itemAttentionOwner",{});m_view->viewport()->update();}
    m_items.clear();deleteLater();
}
bool ItemAttention::eventFilter(QObject *,QEvent *event){
    if(event->type()==QEvent::Hide)retire();
    return false;
}
void ItemAttention::reveal(QAbstractItemView *view,const QModelIndexList &indexes,bool allowScroll,Resolve resolve){
    if(!view)return;
    if(auto *previous=active(view))previous->retire();
    SmoothScroll::cancelProgrammaticScroll(view);
    if(!view->isVisible())return;
    QList<QPersistentModelIndex> admitted;QSet<QPersistentModelIndex> seen;
    for(const auto &index:indexes){
        const QPersistentModelIndex item=index.siblingAtColumn(0);
        if(!item.isValid()||item.model()!=view->model()||seen.contains(item))continue;
        seen.insert(item);admitted.append(item);if(admitted.size()==64)break;
    }
    if(admitted.isEmpty())return;
    view->doItemsLayout();
    new ItemAttention(view,std::move(admitted),allowScroll,std::move(resolve));
}
qreal ItemAttention::opacity(const QAbstractItemView *view,const QModelIndex &index){
    const auto *owner=active(view);
    if(!owner||owner->m_motion.state()!=QAbstractAnimation::Running||view->rootIndex()!=owner->m_root||!owner->m_items.contains(index.siblingAtColumn(0)))return 0.;
    return owner->m_motion.currentValue().toReal();
}

void ItemAttention::paint(QPainter &p,const QAbstractItemView *view,const QModelIndex &index,const QRectF &bounds){
    const qreal value=opacity(view,index);if(value<=0)return;
    const bool selected=view->selectionModel()&&view->selectionModel()->isRowSelected(index.row(),index.parent());
    p.save();p.setOpacity(p.opacity()*value);PixelPaint::menuRow(p,bounds,!selected,selected);p.restore();
}
