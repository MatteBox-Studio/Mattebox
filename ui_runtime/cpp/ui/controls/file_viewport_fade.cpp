#include "file_viewport_fade.h"
#include "surface.h"
#include "file_tree.h"
#include "selection_band.h"
#include "popup_surface.h"
#include "../models/file_model.h"
#include <QMouseEvent>
#include <QWindow>
#include "../theme/pixel_paint.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include <QAbstractItemView>
#include <QHeaderView>
#include <QTreeView>
#include <QTableView>
#include <QPainter>
#include <QAbstractItemDelegate>
#include <QStyleOptionViewItem>
#include <QItemSelectionModel>
#include <QPointer>
#include <QScrollBar>
#include <QEvent>
#include <QResizeEvent>
#include <QBoxLayout>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QImage>

namespace {
void paintCompositedFade(QPainter &painter,QWidget *owner,bool down,bool surface){
    const qreal ratio=owner->devicePixelRatioF()*1.0;
    const QSize physical(qCeil(owner->width()*ratio),qCeil(owner->height()*ratio));
    if(physical.isEmpty()||qint64(physical.width())*physical.height()*4>16*1024*1024)return;
    QImage background(physical,QImage::Format_ARGB32_Premultiplied);
    if(background.isNull())return;
    background.setDevicePixelRatio(ratio);background.fill(Qt::transparent);
    {QPainter source(&background);if(surface)Surface::paintBackground(source,owner->rect(),owner);else Theme::paintField(source,owner->rect(),owner);}
    PixelPaint::edgeFade(painter,owner->rect(),down,[&background](QPainter &p,const QRectF &){p.drawImage(QPointF(),background);},true);
}
class PageFadeBand final:public QWidget {
    bool m_top;
public:
    PageFadeBand(QScrollArea *area,bool top):QWidget(area),m_top(top){
        setObjectName(top?"pageFadeTop":"pageFadeBottom");setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);setAutoFillBackground(false);
    }
protected:
    void paintEvent(QPaintEvent *)override{
        QPainter painter(this);
        paintCompositedFade(painter,this,!m_top,false);
    }
};
class PageFadeOwner final:public QObject {
    QScrollArea *m_area;QPointer<PageFadeBand> m_top,m_bottom;
    void updateBands(){
        auto *viewport=m_area->viewport();auto *bar=m_area->verticalScrollBar();
        const int height=qMin(Theme::headerHeight(),viewport->height()/2);
        const auto update=[&](QPointer<PageFadeBand> &band,bool top,bool needed){
            if(!needed||height<=0){delete band.data();band.clear();return;}
            if(!band)band=new PageFadeBand(m_area,top);
            const QPoint origin=viewport->mapTo(m_area,QPoint(0,top?0:viewport->height()-height));
            band->setGeometry(QRect(origin,QSize(viewport->width(),height)));band->raise();band->show();band->update();
        };
        const bool visible=m_area->isVisible();
        update(m_top,true,visible&&bar->value()>bar->minimum());
        update(m_bottom,false,visible&&bar->value()<bar->maximum());
    }
public:
    explicit PageFadeOwner(QScrollArea *area):QObject(area),m_area(area){
        setObjectName("sharedPageFadeOwner");area->installEventFilter(this);area->viewport()->installEventFilter(this);
        connect(area->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{updateBands();});
        connect(area->verticalScrollBar(),&QScrollBar::rangeChanged,this,[this]{updateBands();});
        connect(ThemeAppearance::instance(),&ThemeAppearance::changed,this,[this]{updateBands();});
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{updateBands();});
    }
protected:
    bool eventFilter(QObject *,QEvent *event)override{
        if(event->type()==QEvent::Resize||event->type()==QEvent::Show||event->type()==QEvent::Hide||event->type()==QEvent::Move)updateBands();
        return false;
    }
};
// Keep the layout slot (including wrapping footer height and spacing) intact.
// The widget alone overdraws the slot, underneath its sibling controls.
class ViewSlot final:public QWidgetItem {
    QPointer<QWidget> m_footer;
public:
    ViewSlot(QWidget *view,QWidget *footer):QWidgetItem(view),m_footer(footer){}
    void setGeometry(const QRect &slot)override{
        QRect extended=slot;
        if(m_footer&&!m_footer->isHidden()){
            const auto *host=widget()->parentWidget();
            extended.setBottom(host->contentsRect().bottom()-host->layout()->contentsMargins().bottom());
        }
        widget()->setProperty("fileBodySlot",slot);
        QWidgetItem::setGeometry(extended);
    }
};
// Siblings of the viewport, not viewport children: native scroll-copy cannot
// translate their pixels or their geometry. Only ordinary QWidget composition
// combines these stationary masks with the real rows beneath them.
class EdgeMask final:public QWidget {
    bool m_top;
    QAbstractItemView *m_view;
public:
    EdgeMask(QAbstractItemView *view,bool top):QWidget(view),m_top(top),m_view(view){
        setObjectName(top?"fileViewportFadeTop":"fileViewportFadeBottom");
        setAttribute(Qt::WA_TransparentForMouseEvents);setFocusPolicy(Qt::NoFocus);
        setAutoFillBackground(false);
    }
protected:
    void paintEvent(QPaintEvent *)override{
        QPainter painter(this);
        if(m_top){const int end=qBound(0,mapFromGlobal(m_view->viewport()->mapToGlobal(QPoint())).y(),height());if(end)Surface::paintBackground(painter,QRect(0,0,width(),end),this);}
        if(m_top&&m_view->model()){
            auto *viewport=m_view->viewport();const auto offset=mapFromGlobal(viewport->mapToGlobal(QPoint()));
            const int end=qBound(0,offset.y(),height());
            if(end>0&&m_view->verticalScrollBar()->value()>m_view->verticalScrollBar()->minimum()&&m_view->verticalScrollBar()->value()-m_view->verticalScrollBar()->minimum()<height()){
                const auto first=m_view->indexAt(QPoint(viewport->width()/2,0));
                if(first.isValid()){
                    const auto rect=m_view->visualRect(first);
                    painter.save();painter.setClipRect(QRect(0,0,width(),end));painter.translate(offset.x(),offset.y());
                    if(auto *tree=qobject_cast<FileTree *>(m_view)){
                        const int left=tree->header()->sectionViewportPosition(tree->treePosition());
                        tree->paintProjectedBranches(&painter,QRect(left,rect.top(),qMax(0,rect.left()-left),rect.height()),first);
                    }
                    for(int column=0;column<m_view->model()->columnCount(first.parent());++column){
                        const auto cell=first.siblingAtColumn(column);const auto bounds=m_view->visualRect(cell);if(bounds.isEmpty())continue;
                        QStyleOptionViewItem option;option.initFrom(m_view);option.widget=m_view;option.rect=bounds;option.font=m_view->font();
                        option.state&=~(QStyle::State_MouseOver|QStyle::State_Selected|QStyle::State_HasFocus);
                        if(m_view->selectionModel()&&m_view->selectionModel()->isSelected(cell))option.state|=QStyle::State_Selected;
                        m_view->itemDelegateForIndex(cell)->paint(&painter,option,cell);
                    }
                    if(auto *tree=qobject_cast<FileTree *>(m_view))tree->paintDisclosureAnimation(&painter,QRect(0,-end,viewport->width(),end));
                    painter.restore();
                }
            }
        }
        paintCompositedFade(painter,this,!m_top,true);
    }
};
class FadeOwner final:public QObject {
    QAbstractItemView *m_view;
    QPointer<QHeaderView> m_header;
    QPointer<QWidget> m_footer;
    EdgeMask *m_top,*m_bottom;
    bool m_arranging=false;
    bool m_updatingViewport=false;
    bool m_settingRange=false;
    QPersistentModelIndex m_pressed;
    QPointer<QWindow> m_window;
    QPointer<QWidget> m_cover;
    QPointer<QAbstractItemModel> m_model;
    QPointer<QItemSelectionModel> m_selection;
    QList<QMetaObject::Connection> m_modelConnections;
    QMetaObject::Connection m_selectionConnection;
    QPoint m_pointer;
    QModelIndex footerIndex(const QPoint &global)const{
        if(!m_footer||!m_bottom->isVisible()||!PopupSurface::acceptsPointer(m_footer,global))return {};
        auto *window=m_footer->window();
        if(window->childAt(window->mapFromGlobal(global))!=m_footer)return {};
        return m_view->indexAt(m_view->viewport()->mapFromGlobal(global));
    }
    void hover(const QModelIndex &index){
        const auto id=index.data(FileModel::IdentityRole).toString();
        if(m_view->property("projectedHoverFileIdentity").toString()==id)return;
        m_view->setProperty("projectedHoverFileIdentity",id);
        m_view->viewport()->update();
    }
    void fitScrollRange(){
        const QRect slot=m_view->property("fileBodySlot").toRect();
        if(m_settingRange||!slot.isValid()||!m_footer||!m_view->model())return;
        auto *model=m_view->model();const auto root=m_view->rootIndex();
        auto last=model->index(model->rowCount(root)-1,0,root);
        if(auto *tree=qobject_cast<QTreeView *>(m_view)){
            while(last.isValid()&&tree->isExpanded(last)&&model->rowCount(last)>0)
                last=model->index(model->rowCount(last)-1,0,last);
        }
        if(!last.isValid())return;
        const QRect row=m_view->visualRect(last.siblingAtColumn(m_view->property("fileNameColumn").toInt()));
        if(row.isEmpty())return;
        auto *bar=m_view->verticalScrollBar();
        const int bodyHeight=slot.height()-m_view->viewport()->y();
        // QTableView publishes rangeChanged before applying the scrollbar
        // offset to its row header. Use section length, not that stale offset.
        const auto *table=qobject_cast<QTableView *>(m_view);
        const int contentHeight=table?table->verticalHeader()->length():bar->value()+row.bottom()+1;
        const int maximum=qMax(0,contentHeight-bodyHeight);
        const QScopedValueRollback<bool> guard(m_settingRange,true);
        if(bar->maximum()!=maximum)bar->setMaximum(maximum);
    }
public:
    explicit FadeOwner(QAbstractItemView *view):QObject(view),m_view(view),
        m_top(new EdgeMask(view,true)),m_bottom(new EdgeMask(view,false)){
        setObjectName("sharedFileFadeOwner");view->installEventFilter(this);view->viewport()->installEventFilter(this);
        connect(view->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{visibility();m_top->update();});
        connect(view->verticalScrollBar(),&QScrollBar::rangeChanged,this,[this]{if(!m_updatingViewport){fitScrollRange();visibility();}});
        connect(ThemeAppearance::instance(),&ThemeAppearance::changed,this,[this]{m_top->update();m_bottom->update();arrange();});
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{arrange();});
        arrange();
    }
    ~FadeOwner()override{delete m_top;delete m_bottom;}
    void bindInputs(){
        if(m_model!=m_view->model()){
            for(const auto &connection:m_modelConnections)disconnect(connection);m_modelConnections.clear();m_model=m_view->model();
            if(m_model)m_modelConnections={connect(m_model,&QAbstractItemModel::dataChanged,this,[this]{m_top->update();}),connect(m_model,&QAbstractItemModel::rowsInserted,this,[this]{m_top->update();}),connect(m_model,&QAbstractItemModel::rowsRemoved,this,[this]{m_top->update();}),connect(m_model,&QAbstractItemModel::modelReset,this,[this]{m_top->update();}),connect(m_model,&QAbstractItemModel::layoutChanged,this,[this]{m_top->update();})};
            m_top->update();
        }
        if(m_selection!=m_view->selectionModel()){
            disconnect(m_selectionConnection);m_selection=m_view->selectionModel();
            if(m_selection)m_selectionConnection=connect(m_selection,&QItemSelectionModel::selectionChanged,this,[this]{m_top->update();});m_top->update();
        }
    }
    void invalidateHeader(){if(m_top->isVisible()&&m_view->verticalScrollBar()->value()-m_view->verticalScrollBar()->minimum()<m_top->height())m_top->update();}
    void header(QHeaderView *value){
        if(m_header)m_header->removeEventFilter(this);m_header=value;
        if(value){value->installEventFilter(this);value->raise();}arrange();
    }
    void footer(QWidget *value){
        if(m_footer)m_footer->removeEventFilter(this);m_footer=value;
        if(value){
            value->setAttribute(Qt::WA_Hover);
            value->setMouseTracking(true);
            value->installEventFilter(this);
            if(value->parentWidget()==m_view->parentWidget())value->raise();
        }
        arrange();
    }
    void visibility(){
        if(m_updatingViewport)return;
        const QScopedValueRollback<bool> guard(m_updatingViewport,true);
        const auto *bar=m_view->verticalScrollBar();const bool visible=m_view->isVisible();
        auto *vp=m_view->viewport();
        if(m_header&&!m_header->isHidden()){
            const int edge=m_view->contentsRect().top()+m_header->height();
            const int y=edge-qMin(m_header->height(),bar->value()-bar->minimum());
            // Move the top edge only. Moving the entire widget shortened
            // the painted area at the footer by exactly the header height.
            QRect extended=vp->geometry();
            extended.setTop(y);
            extended.setBottom(m_view->contentsRect().bottom() -
                (m_view->horizontalScrollBar()->isVisible()?m_view->horizontalScrollBar()->height():0));
            if(vp->geometry()!=extended)vp->setGeometry(extended);
            // QTableView uses its hidden row header's height to choose the
            // last row to paint. Keep it in the same coordinate space as the
            // extended viewport or the final painted cell ends mid-fade.
            if(auto *table=qobject_cast<QTableView *>(m_view)){
                auto *rows=table->verticalHeader();
                if(rows->height()!=vp->height())rows->resize(rows->width(),vp->height());
            }
            if(m_header->y()!=m_view->contentsRect().top())m_header->move(m_header->x(),m_view->contentsRect().top());
        }
        m_top->setVisible(visible&&m_top->height()>0&&bar->value()>bar->minimum());
        m_bottom->setVisible(visible&&m_bottom->height()>0&&bar->value()<bar->maximum());
    }
    void arrange(){
        if(m_arranging)return;m_arranging=true;
        auto *window=m_footer&&m_view->isVisible()?m_view->window()->windowHandle():nullptr;
        if(window!=m_window){
            if(m_window)m_window->removeEventFilter(this);
            m_window=window;
            if(window)window->installEventFilter(this);
        }
        const QRect area(m_view->viewport()->mapTo(m_view,QPoint()),m_view->viewport()->size());
        const int top=m_header&&!m_header->isHidden()?m_header->height():0;
        const int topY=m_view->contentsRect().top();
        const int bottom=m_footer?m_footer->height():0;
        const auto slot=m_view->property("fileBodySlot").toRect();
        const bool sharedLayout=m_footer&&m_footer->parentWidget()==m_view->parentWidget()&&slot.isValid();
        // Only row painting overdraws the layout slot. Keep the native track
        // and thumb inside it, including when footer controls wrap on resize.
        auto *trackLayout=m_view->verticalScrollBar()->parentWidget()->layout();
        if(trackLayout){
            auto margins=trackLayout->contentsMargins();
            const int inset=sharedLayout?qMax(0,m_view->height()-slot.height()):0;
            if(margins.bottom()!=inset){margins.setBottom(inset);trackLayout->setContentsMargins(margins);}
        }
        const int bottomY=sharedLayout?slot.height():area.bottom()-bottom+1;
        const int endY=sharedLayout?m_view->mapFromGlobal(m_footer->mapToGlobal(QPoint(0,bottom))).y():area.bottom()+1;
        m_top->setGeometry(area.left(),topY,area.width(),top);
        m_bottom->setGeometry(area.left(),bottomY,area.width(),qMax(0,endY-bottomY));
        visibility();fitScrollRange();m_arranging=false;
    }
protected:
    bool eventFilter(QObject *object,QEvent *event)override{
        if(object==m_cover&&event->type()==QEvent::Hide)hover(footerIndex(m_pointer));
        if(object==m_window){
            if(event->type()==QEvent::MouseMove){
                m_pointer=static_cast<QMouseEvent *>(event)->globalPosition().toPoint();
                QWidget *cover=nullptr;
                if(m_footer&&m_footer->rect().contains(m_footer->mapFromGlobal(m_pointer))){
                    auto *host=m_footer->window();auto *hit=host->childAt(host->mapFromGlobal(m_pointer));
                    if(hit&&hit!=m_footer&&!m_footer->isAncestorOf(hit))cover=hit;
                }
                if(cover!=m_cover){
                    if(m_cover)m_cover->removeEventFilter(this);
                    m_cover=cover;if(cover)cover->installEventFilter(this);
                }
                hover(footerIndex(m_pointer));
            }
            return false;
        }
        if(object==m_footer&&m_view->isVisible()){
            switch(event->type()){
            case QEvent::MouseMove:
                hover(footerIndex(static_cast<QMouseEvent *>(event)->globalPosition().toPoint()));break;
            case QEvent::HoverMove:case QEvent::HoverEnter:
                hover(footerIndex(static_cast<QHoverEvent *>(event)->globalPosition().toPoint()));break;
            case QEvent::HoverLeave:case QEvent::Hide:
                hover({});m_pressed=QModelIndex();break;
            case QEvent::MouseButtonPress:case QEvent::MouseButtonRelease:{
                auto *mouse=static_cast<QMouseEvent *>(event);
                if(mouse->button()!=Qt::LeftButton)break;
                const auto global=mouse->globalPosition().toPoint();
                const auto index=footerIndex(global);
                if(event->type()==QEvent::MouseButtonPress){m_pressed=index;return index.isValid();}
                const auto pressed=m_pressed;m_pressed=QModelIndex();
                if(pressed.isValid()&&pressed==index)return SelectionBand::clickProjected(m_view,index,m_view->viewport()->mapFromGlobal(global),mouse->modifiers());
                break;
            }
            default:break;
            }
        }
        // This vertical overdraw is internal to the fade, not a new layout
        // allocation. Feeding it back to QTreeView::updateGeometries would
        // immediately reapply the original header margin during the same call.
        if(object==m_view->viewport()&&event->type()==QEvent::Resize){
            if(m_updatingViewport)return true;
            const auto previous=static_cast<QResizeEvent *>(event)->oldSize();
            arrange();
            // A queued scrollbar layout can restore Qt's unextended geometry.
            // If arrangement restored the previous size, delivering this stale
            // resize would schedule the very same scrollbar layout again.
            return m_view->viewport()->size()==previous;
        }
        if(object==m_view->viewport()&&event->type()==QEvent::Paint)bindInputs();
        if(object==m_view&&event->type()==QEvent::DynamicPropertyChange)m_top->update();
        switch(event->type()){
        case QEvent::Resize:case QEvent::Move:case QEvent::Show:case QEvent::Hide:
        case QEvent::LayoutRequest:arrange();break;
        default:break;
        }
        return false;
    }
};
FadeOwner *owner(QAbstractItemView *view){
    if(!view)return nullptr;
    auto *existing=dynamic_cast<FadeOwner *>(view->findChild<QObject *>("sharedFileFadeOwner",Qt::FindDirectChildrenOnly));
    return existing?existing:new FadeOwner(view);
}
}
void FileViewportFade::installPageEdges(QScrollArea *area){
    if(area&&!area->findChild<QObject *>("sharedPageFadeOwner",Qt::FindDirectChildrenOnly))new PageFadeOwner(area);
}
void FileViewportFade::insertView(QBoxLayout *layout,int position,QAbstractItemView *view,QWidget *footer){
    if(!footer){layout->insertWidget(position,view,1);return;}
    layout->insertItem(position,new ViewSlot(view,footer));layout->setStretch(position,1);
    view->show();footer->raise();
}
void FileViewportFade::watchHeader(QHeaderView *header){
    if(header)if(auto *fade=owner(qobject_cast<QAbstractItemView *>(header->parentWidget())))fade->header(header);
}
void FileViewportFade::invalidateHeader(QAbstractItemView *view){if(view)if(auto *fade=dynamic_cast<FadeOwner *>(view->findChild<QObject *>("sharedFileFadeOwner",Qt::FindDirectChildrenOnly)))fade->invalidateHeader();}
void FileViewportFade::paintHeader(QPainter &painter,const QRect &clip,QHeaderView *header){
    auto *view=qobject_cast<QAbstractItemView *>(header->parentWidget());
    if(view&&view->property("cardListPresentation").toBool())return;
    if(view&&view->verticalScrollBar()->value()>view->verticalScrollBar()->minimum())return;
    painter.save();painter.setClipRect(clip,Qt::IntersectClip);
    Surface::paintBackground(painter,clip,header->viewport());painter.restore();
}
void FileViewportFade::bindFooter(QWidget *footer,QAbstractItemView *view){
    if(auto *fade=owner(view))fade->footer(footer);
}
