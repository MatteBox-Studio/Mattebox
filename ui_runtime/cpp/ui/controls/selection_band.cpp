#include "selection_band.h"
#include "file_viewport_fade.h"
#include "popup_surface.h"
#include "file_tiles.h"
#include "file_drag_source.h"
#include "../delegates/file_delegate.h"
#include "../models/file_model.h"
#include <QListView>
#include <QTreeView>
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QAbstractItemView>
#include <QAbstractButton>
#include <QApplication>
#include <QKeyEvent>
#include <QTimerEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QRegion>
#include <QScopeGuard>
#include <QWindow>
#include <QtMath>
#include <array>

namespace {
constexpr qreal bandRadius=4;
class BandSurface final : public QWidget {
public:
    explicit BandSurface(QWidget *parent):QWidget(parent) {
        setObjectName("sharedSelectionBand");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(parent->rect());
    }
    void setArea(const QRect &area){
        if(area==m_area)return;
        QRegion changed=QRegion(m_area)^QRegion(area);
        const int edge=qMax(1,qCeil(2/devicePixelRatioF()));
        const int corner=qCeil(bandRadius)+edge;
        const auto edges=[&](const QRect &rect){
            return std::array<QRect,4>{QRect(rect.left(),rect.top(),edge,rect.height()),
                QRect(rect.right()+1-edge,rect.top(),edge,rect.height()),
                QRect(rect.left(),rect.top(),rect.width(),edge),
                QRect(rect.left(),rect.bottom()+1-edge,rect.width(),edge)};
        };
        const auto previous=edges(m_area),next=edges(area);
        const bool moved[]={m_area.left()!=area.left(),m_area.right()!=area.right(),m_area.top()!=area.top(),m_area.bottom()!=area.bottom()};
        for(int side=0;side<4;++side)if(moved[side])changed|=QRegion(previous[side])|QRegion(next[side]);
        // Moving a rounded corner changes coverage inside the overlapping fill.
        for(int index=0;index<4;++index){
            const auto block=[&](const QRect &rect){return QRect(index&1?rect.right()+1-corner:rect.left(),
                index&2?rect.bottom()+1-corner:rect.top(),corner,corner);};
            const auto before=block(m_area),after=block(area);
            if(before!=after)changed|=QRegion(before)|QRegion(after);
        }
        m_area=area;update(changed);
    }
    QRect area()const{return m_area;}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        QColor fill=Theme::accent;fill.setAlphaF(Theme::dark?.22:.10);
        PixelPaint::roundedSurface(p,QRectF(m_area),bandRadius,fill,Theme::accent);
    }
private:
    QRect m_area;
};
}
bool SelectionBand::clickProjected(QAbstractItemView *view,const QModelIndex &index,QPoint point,Qt::KeyboardModifiers modifiers){
    if(!view||!index.isValid()||view->indexAt(point)!=index)return false;
    SelectionBand *owner=nullptr;
    for(auto *child:view->children())if(auto *band=dynamic_cast<SelectionBand *>(child)){owner=band;break;}
    if(!owner||!owner->m_nativeClick)return false;
    owner->clear();owner->clearRename();
    QPointer<SelectionBand> alive(owner);QPointer<QAbstractItemView> target(view);
    const bool autoScroll=view->hasAutoScroll();const auto triggers=view->editTriggers();
    view->setAutoScroll(false);view->setEditTriggers(QAbstractItemView::NoEditTriggers);owner->m_forwardingClick=true;
    auto *viewport=view->viewport();const QPointF global=viewport->mapToGlobal(point);
    QMouseEvent press(QEvent::MouseButtonPress,QPointF(point),global,Qt::LeftButton,Qt::LeftButton,modifiers);
    QMouseEvent release(QEvent::MouseButtonRelease,QPointF(point),global,Qt::LeftButton,Qt::NoButton,modifiers);
    const auto click=owner->m_nativeClick;click(&press);
    if(target&&alive)click(&release);
    if(alive)alive->m_forwardingClick=false;
    if(target){target->setAutoScroll(autoScroll);target->setEditTriggers(triggers);}
    return true;
}
SelectionBand::SelectionBand(QAbstractItemView *view,NativeEdit nativeEdit,NativeClick nativeClick,bool fileGestures):QObject(view),m_view(view),m_viewport(view->viewport()),m_nativeEdit(std::move(nativeEdit)),m_nativeClick(std::move(nativeClick)),m_fileGestures(fileGestures) {
    // Selection alone is not a slow-click gesture (bands, keyboard and checkbox selection included).
    if(m_fileGestures)view->setEditTriggers(QAbstractItemView::EditKeyPressed);
    updatePointerHover({-1,-1});
    connect(view->selectionModel(),&QItemSelectionModel::selectionChanged,this,[this]{clearRename();});
    // IconMode otherwise paints a second, independently owned native rubber band.
    if(auto *tiles=qobject_cast<QListView *>(view))tiles->setSelectionRectVisible(false);
    view->viewport()->installEventFilter(this);view->installEventFilter(this);
    for(auto *bar:{view->horizontalScrollBar(),view->verticalScrollBar()})
        connect(bar,&QScrollBar::valueChanged,this,[this]{clearRename();updatePointerHover(m_pointerPosition);if(m_band)redraw();});
    const auto synchronize=[this]{updatePointerHover(m_pointerPosition);};
    connect(view->model(),&QAbstractItemModel::layoutChanged,this,synchronize);
    connect(view->model(),&QAbstractItemModel::rowsRemoved,this,synchronize);
    connect(view->model(),&QAbstractItemModel::rowsInserted,this,synchronize);
    if(auto *tree=qobject_cast<QTreeView *>(view)){
        connect(tree,&QTreeView::expanded,this,synchronize);connect(tree,&QTreeView::collapsed,this,synchronize);
    }
}
void SelectionBand::trackPointer(QAbstractItemView *view,QPoint position){
    if(auto *owner=view->findChild<SelectionBand *>(QString(),Qt::FindDirectChildrenOnly))owner->updatePointerHover(position);
}
SelectionBand::~SelectionBand(){if(m_pointerWindow)m_pointerWindow->removeEventFilter(this);clear();}
void SelectionBand::retireForNativeDrag(QAbstractItemView *view){
    if(auto *owner=view->findChild<SelectionBand *>(QString(),Qt::FindDirectChildrenOnly)){
        owner->clearRename();
        owner->clear();
    }
}
Qt::CursorShape SelectionBand::pointerShape(const QModelIndex &index,QPoint point) const{
    if(FileDelegate::selectionIndicatorRect(m_view,index).contains(point))return Qt::PointingHandCursor;
    if(auto *tree=qobject_cast<QTreeView *>(m_view);tree&&FileDelegate::disclosureRect(tree,index).contains(point))return Qt::PointingHandCursor;
    if(m_fileGestures&&m_view->dragEnabled()&&index.flags().testFlag(Qt::ItemIsDragEnabled)&&FileDelegate::contentHit(m_view,point))return Qt::OpenHandCursor;
    return Qt::ArrowCursor;
}
void SelectionBand::commandPressed(QAbstractItemView *view,QAbstractButton *button,QMouseEvent *event){
    if(event->button()!=Qt::LeftButton)return;
    auto *owner=view->findChild<SelectionBand *>(QString(),Qt::FindDirectChildrenOnly);
    if(!owner)return;
    owner->clearRename();owner->clear();
    owner->m_commandButton=button;owner->m_commandSession=true;owner->m_pressed=true;owner->m_fromEmpty=true;
    owner->m_anchor=view->viewport()->mapFromGlobal(event->globalPosition().toPoint());
    owner->m_current=owner->m_anchor;owner->m_modifiers=event->modifiers();
    owner->m_initial=view->selectionModel()->selection();
    owner->m_scrollOrigin={view->horizontalScrollBar()->value(),view->verticalScrollBar()->value()};
    qApp->installEventFilter(owner);
}
void SelectionBand::updatePointerHover(QPoint point){
    if(!PopupSurface::acceptsPointer(m_viewport,m_viewport->mapToGlobal(point)))point={-1,-1};
    m_pointerPosition=point;
    const QPersistentModelIndex next(m_view->viewport()->rect().contains(point)?m_view->indexAt(point).siblingAtColumn(0):QModelIndex());
    const auto previous=m_view->property("filePointerIndex");
    if(previous.isValid()&&previous.value<QPersistentModelIndex>()==next)return;
    m_view->setProperty("filePointerIndex",QVariant::fromValue(next));
    m_view->viewport()->update();
    emit pointerHoverChanged(next);
}
void SelectionBand::clearRename(){
    if(m_pendingRename){m_pendingRename=false;m_nativeEdit(m_view->currentIndex(),QAbstractItemView::CurrentChanged);}
    m_renameGesture.clear();m_renameReady=false;
}
void SelectionBand::showDropTarget(QAbstractItemView *view, const QRect &area) {
    auto *layer = view->viewport()->findChild<QWidget *>("sharedDropTarget",Qt::FindDirectChildrenOnly);
    if (!layer) { layer = new BandSurface(view->viewport()); layer->setObjectName("sharedDropTarget"); }
    layer->setGeometry(view->viewport()->rect()); static_cast<BandSurface *>(layer)->setArea(area); layer->show(); layer->raise();
}
void SelectionBand::clearDropTarget(QAbstractItemView *view) { delete view->viewport()->findChild<QWidget *>("sharedDropTarget",Qt::FindDirectChildrenOnly); }
QRect SelectionBand::dropTargetRect(QAbstractItemView *view){
    auto *layer=view->viewport()->findChild<QWidget *>("sharedDropTarget",Qt::FindDirectChildrenOnly);
    return layer?static_cast<BandSurface *>(layer)->area():QRect();
}
void SelectionBand::clear(){
    const QPointer<SelectionBand> alive(this);
    ++m_pressGeneration;
    const bool release=m_commandGrab;m_commandGrab=false;
    m_commandButton.clear();m_commandSession=false;m_transferringGrab=false;m_pressed=false;m_fromEmpty=false;m_toggle=QModelIndex();m_disclosure=QModelIndex();m_pressIndex=QModelIndex();
    delete m_band.data();m_initial.clear();m_swept.clear();m_scrollTimer.stop();if(qApp)qApp->removeEventFilter(this);
    if(m_viewport){
        if(release&&QWidget::mouseGrabber()==m_viewport){m_releasingGrab=true;m_viewport->releaseMouse();if(!alive)return;m_releasingGrab=false;}
        m_viewport->unsetCursor();
    }
}
void SelectionBand::redraw(){
    const QPoint scroll(m_view->horizontalScrollBar()->value(),m_view->verticalScrollBar()->value());
    // Viewport scrolling can move child widgets; this layer stays viewport-fixed.
    if(m_band->geometry()!=m_view->viewport()->rect())m_band->setGeometry(m_view->viewport()->rect());
    const auto rectangle=QRectF(m_anchor+m_scrollOrigin-scroll,m_current).normalized().toAlignedRect().adjusted(0,0,1,1);
    static_cast<BandSurface *>(m_band.data())->setArea(rectangle);
    m_band->raise();m_band->show();
    if(m_fromEmpty){
        QItemSelection selection;
        const auto area=rectangle.intersected(m_view->viewport()->rect());
        // Only visit visible rows. Qt owns model identity and selection signals.
        if(!area.isEmpty()){
            if (auto *tiles = qobject_cast<FileTiles *>(m_view)) {
                for(const auto &index:tiles->visibleIndexes(m_view->viewport()->rect()))
                    m_swept.insert(QPersistentModelIndex(index.siblingAtColumn(0)),FileDelegate::itemContentRect(m_view,index).translated(scroll));
            } else {
                int y=0;
                while(y<m_view->viewport()->height()){
                    const auto index=m_view->indexAt(QPoint(m_view->viewport()->width()/2,y));
                    if(!index.isValid()) { ++y; continue; }
                    const QRect row=m_view->visualRect(index);
                    if(row.bottom()<y)break;
                    m_swept.insert(QPersistentModelIndex(index.siblingAtColumn(0)),QRect(0,row.top()+scroll.y(),m_view->viewport()->width(),row.height()));
                    y=row.bottom()+1;
                }
            }
        }
        const auto documentArea=rectangle.translated(scroll);
        for(auto it=m_swept.begin();it!=m_swept.end();) {
            if(!it.key().isValid()){it=m_swept.erase(it);continue;}
            const QModelIndex index=it.key();
            if(it.value().intersects(documentArea))selection.select(index,index.siblingAtColumn(m_view->model()->columnCount(index.parent())-1));
            ++it;
        }
        if(m_modifiers.testFlag(Qt::ControlModifier)){
            QItemSelection combined=m_initial;combined.merge(selection,QItemSelectionModel::Toggle);
            selection=combined;
        }else if(m_modifiers.testFlag(Qt::ShiftModifier))selection.merge(m_initial,QItemSelectionModel::Select);
        m_view->selectionModel()->select(selection,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    }
}
void SelectionBand::setFileManagerInteraction(QAbstractItemView *view,bool enabled){
    if(!view)return;
    if(auto *owner=view->findChild<SelectionBand *>(QString(),Qt::FindDirectChildrenOnly)){
        owner->clearRename();owner->clear();owner->m_fileGestures=enabled;
    }
    if(enabled)view->setEditTriggers(QAbstractItemView::EditKeyPressed);
    view->setDragDropMode(enabled?QAbstractItemView::DragDrop:QAbstractItemView::NoDragDrop);
    view->setAcceptDrops(enabled);view->viewport()->setAcceptDrops(enabled);
    view->viewport()->unsetCursor();
}
bool SelectionBand::eventFilter(QObject *object,QEvent *event){
    if(m_forwardingClick)return false;
    // Do not feed a second Qt item drag from moves dispatched inside the
    // platform drag loop. Drop events still belong to FileDrop.
    if(event->type()==QEvent::MouseMove&&FileDragSource::isNativeDragSource(m_view))return true;
    if(object==m_view||object==m_viewport){
        if(event->type()==QEvent::Show){
            auto *window=m_view->window()->windowHandle();
            if(m_pointerWindow!=window){if(m_pointerWindow)m_pointerWindow->removeEventFilter(this);m_pointerWindow=window;if(window)window->installEventFilter(this);}
        }else if(event->type()==QEvent::Hide){
            if(m_pointerWindow)m_pointerWindow->removeEventFilter(this);m_pointerWindow.clear();m_nativePointer=false;
        }
    }
    if(object==m_pointerWindow){
        if(event->type()==QEvent::MouseMove){m_nativePointer=true;updatePointerHover(m_viewport->mapFromGlobal(static_cast<QMouseEvent *>(event)->globalPosition().toPoint()));}
        else if(event->type()==QEvent::Leave&&!m_pressed){m_nativePointer=false;updatePointerHover({-1,-1});}
    }
    if((object==m_view||object==m_view->viewport())&&event->type()==QEvent::KeyPress){
        const auto *key=static_cast<QKeyEvent *>(event);
        if(m_fileGestures&&key->key()==Qt::Key_F2&&key->modifiers()==Qt::NoModifier){
            clearRename();clear();const auto index=m_view->currentIndex();
            const int column=m_view->property("fileNameColumn").isValid()?m_view->property("fileNameColumn").toInt():0;
            const auto name=index.siblingAtColumn(column);
            if(ItemRenameGesture::singleSelectedRow(m_view,index)&&name.flags().testFlag(Qt::ItemIsEditable))m_view->edit(name);
            return true;
        }
    }
    if(m_pressed&&object!=m_view&&object!=m_view->viewport()) {
        const bool nativeWindow=qobject_cast<QWindow *>(object);
        if(!qobject_cast<QWidget *>(object)&&!nativeWindow)return false;
        if(event->type()==QEvent::MouseMove&&m_fromEmpty){auto *mouse=static_cast<QMouseEvent *>(event);return movePointer(m_view->viewport()->mapFromGlobal(mouse->globalPosition().toPoint()),mouse->buttons());}
        if(event->type()==QEvent::MouseButtonRelease){
            if(nativeWindow&&!m_band)return false;
            const bool consumed=bool(m_band);const auto point=m_view->viewport()->mapFromGlobal(static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
            clearRename();clear();updatePointerHover(point);if(consumed){emit gestureFinished();return !nativeWindow;}
        }
        else if(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent *>(event)->key()==Qt::Key_Escape){clearRename();clear();return true;}
        return false;
    }
    if(object==m_view->viewport()){
        if(event->type()==QEvent::MouseMove||event->type()==QEvent::MouseButtonRelease)
            updatePointerHover(static_cast<QMouseEvent *>(event)->position().toPoint());
        else if(event->type()==QEvent::Paint)updatePointerHover(m_pointerPosition);
        else if(event->type()==QEvent::Leave){
            bool enteringChild=m_nativePointer&&m_viewport->rect().contains(m_pointerPosition);
            for(auto *child:m_view->viewport()->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly))if(child->underMouse()){enteringChild=true;break;}
            if(!enteringChild)updatePointerHover({-1,-1});
        }
        if(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick){
            auto *mouse=static_cast<QMouseEvent *>(event);clear();
            m_pressType=event->type();
            if(mouse->button()!=Qt::LeftButton||mouse->modifiers()!=Qt::NoModifier||m_pressType==QEvent::MouseButtonDblClick)clearRename();
            if(mouse->button()==Qt::LeftButton){
                m_pressed=true;m_anchor=mouse->position().toPoint();m_current=m_anchor;
                const auto index=m_view->indexAt(m_anchor);
                m_pressIndex=index;
                m_renameReady=m_fileGestures&&m_pressType==QEvent::MouseButtonPress&&m_renameGesture.ready(m_view,index);
                if(!m_renameGesture.matches(index))clearRename();
                if(auto *tree=qobject_cast<QTreeView *>(m_view);tree&&FileDelegate::disclosureRect(tree,index).contains(m_anchor)){
                    clearRename();m_disclosure=index.siblingAtColumn(0);qApp->installEventFilter(this);
                    m_view->setFocus(Qt::MouseFocusReason);m_view->viewport()->setCursor(Qt::PointingHandCursor);return true;
                }
                if(FileDelegate::selectionIndicatorRect(m_view,index).contains(m_anchor)){
                    clearRename();m_toggle=index;qApp->installEventFilter(this);m_view->setFocus(Qt::MouseFocusReason);return true;
                }
                 m_fromEmpty=pointerShape(index,m_anchor)!=Qt::OpenHandCursor;m_modifiers=mouse->modifiers();
                 updatePointerHover(m_anchor);
                m_view->viewport()->setCursor(m_fromEmpty?Qt::ArrowCursor:Qt::ClosedHandCursor);
                m_initial=m_view->selectionModel()->selection();
                m_scrollOrigin={m_view->horizontalScrollBar()->value(),m_view->verticalScrollBar()->value()};
                if(m_fromEmpty){
                    qApp->installEventFilter(this);
                    m_view->setFocus(Qt::MouseFocusReason);
                    if(!m_pressIndex.isValid()&&!(m_modifiers&(Qt::ControlModifier|Qt::ShiftModifier)))m_view->clearSelection();
                    return true;
                }
            }
        }else if(event->type()==QEvent::MouseMove){
            auto *mouse=static_cast<QMouseEvent *>(event);
            const auto point=mouse->position().toPoint();const auto index=m_view->indexAt(point);
            if(m_pressed&&(point-m_anchor).manhattanLength()>=QApplication::startDragDistance())clearRename();
            const bool command=m_toggle.isValid()||m_disclosure.isValid();
            const auto cursor=m_pressed&&!command?(m_fromEmpty?Qt::ArrowCursor:Qt::ClosedHandCursor):
                 pointerShape(index,point);
            m_view->viewport()->setCursor(cursor);
            if(m_toggle.isValid()||m_disclosure.isValid())return true;
            if(movePointer(mouse->position().toPoint(),mouse->buttons()))return true;
        }else if(event->type()==QEvent::MouseButtonRelease){
            const QPointer<SelectionBand> owner(this);
            const auto commit=qScopeGuard([owner]{if(owner)emit owner->gestureFinished();});
            if(m_disclosure.isValid()){
                const QModelIndex index=m_disclosure;auto *tree=qobject_cast<QTreeView *>(m_view);
                const auto *mouse=static_cast<QMouseEvent *>(event);
                const bool inside=mouse->button()==Qt::LeftButton&&FileDelegate::disclosureRect(tree,index).contains(mouse->position().toPoint());
                clear();if(inside)tree->setExpanded(index,!tree->isExpanded(index));return true;
            }
            if(m_toggle.isValid()){
                const QModelIndex index=m_toggle;
                const bool inside=FileDelegate::selectionIndicatorRect(m_view,index).contains(static_cast<QMouseEvent *>(event)->position().toPoint());clear();
                if(inside){m_view->selectionModel()->select(index,QItemSelectionModel::Toggle|QItemSelectionModel::Rows);m_view->selectionModel()->setCurrentIndex(index,QItemSelectionModel::NoUpdate);}
                return true;
            }
            const bool consumed=m_fromEmpty&&m_pressed;
            auto *mouse=static_cast<QMouseEvent *>(event);
            const bool click=m_pressed&&!m_band&&mouse->button()==Qt::LeftButton&&(mouse->position().toPoint()-m_anchor).manhattanLength()<QApplication::startDragDistance()&&m_pressIndex.isValid()&&m_view->indexAt(mouse->position().toPoint()).siblingAtColumn(0)==QModelIndex(m_pressIndex).siblingAtColumn(0);
            const auto anchor=m_anchor;const auto modifiers=mouse->modifiers();const auto type=m_pressType;
            const QPersistentModelIndex index=m_pressIndex;const bool rename=m_renameReady;clear();
            if(click){
                // Resolve the gesture first, then let Qt own click/range/toggle semantics.
                QPointer<SelectionBand> alive(this);QPointer<QWidget> viewport=m_view->viewport();
                QMouseEvent press(type,QPointF(anchor),QPointF(viewport->mapToGlobal(anchor)),Qt::LeftButton,Qt::LeftButton,modifiers);
                QMouseEvent release(QEvent::MouseButtonRelease,mouse->position(),mouse->globalPosition(),mouse->button(),mouse->buttons(),mouse->modifiers());
                m_forwardingClick=true;if(consumed)QApplication::sendEvent(viewport,&press);
                if(!alive||!viewport)return true;
                QApplication::sendEvent(viewport,&release);
                if(!alive)return true;
                m_forwardingClick=false;
                const int column=m_view->property("fileNameColumn").isValid()?m_view->property("fileNameColumn").toInt():0;
                const auto name=QModelIndex(index).siblingAtColumn(column);
                const bool eligible=m_fileGestures&&type==QEvent::MouseButtonPress&&modifiers==Qt::NoModifier&&index.isValid()&&
                    ItemRenameGesture::singleSelectedRow(m_view,index)&&name.flags().testFlag(Qt::ItemIsEditable);
                clearRename();
                if(eligible){
                    if(rename){
                        // Qt's SelectedClicked arbitration is cancelled by a subsequent double click.
                        m_view->setCurrentIndex(name);
                        const auto triggers=m_view->editTriggers();
                        m_view->setEditTriggers(triggers|QAbstractItemView::SelectedClicked);
                        m_pendingRename=m_nativeEdit(name,QAbstractItemView::SelectedClicked);
                        m_view->setEditTriggers(triggers);
                    }
                    else m_renameGesture.remember(index);
                }
                return true;
            }
            clearRename();
            if(consumed)return true;
        }else if(event->type()==QEvent::Leave&&!m_pressed){
            m_view->viewport()->unsetCursor();
        }else if(event->type()==QEvent::Resize&&m_band){
            m_band->setGeometry(m_view->viewport()->rect());redraw();
        }
    }
    if(event->type()==QEvent::KeyPress){clearRename();clear();}
    else if(event->type()==QEvent::Hide||event->type()==QEvent::WindowDeactivate||
            (event->type()==QEvent::UngrabMouse&&!m_releasingGrab&&!m_transferringGrab&&!(m_commandGrab&&QWidget::mouseGrabber()==m_view->viewport()))){clearRename();clear();updatePointerHover({-1,-1});}
    return QObject::eventFilter(object,event);
}
bool SelectionBand::movePointer(QPoint point,Qt::MouseButtons buttons){
    if(!m_pressed)return false;
    if(!buttons.testFlag(Qt::LeftButton)){clear();return false;}
    if(m_toggle.isValid()||m_disclosure.isValid())return true;
    if(!m_fromEmpty)return false;
    const QPointer<SelectionBand> alive(this);const auto generation=m_pressGeneration;m_current=point;
    if(!m_band&&(m_current-m_anchor).manhattanLength()>=QApplication::startDragDistance()){
        if(m_commandSession){
            if(m_commandButton)m_commandButton->setDown(false);m_commandGrab=true;m_view->viewport()->setCursor(Qt::ArrowCursor);
            m_transferringGrab=true;m_view->viewport()->grabMouse();
            if(!alive||generation!=m_pressGeneration||!m_pressed)return true;m_transferringGrab=false;
        }
        if(!alive||generation!=m_pressGeneration||!m_pressed)return true;
        if(!m_band){
            const QPointer<QWidget> candidate=new BandSurface(m_view->viewport());
            if(!alive)return true;
            if(generation!=m_pressGeneration||!m_pressed){if(candidate)candidate->deleteLater();return true;}
            m_band=candidate;
        }
    }
    updatePointerHover(point);if(!alive||generation!=m_pressGeneration||!m_band)return true;
    redraw();if(!alive||generation!=m_pressGeneration)return true;
    const int edge=Theme::dp(16);const auto body=FileViewportFade::bodyViewportRect(m_view);
    if(point.y()<body.top()+edge||point.y()>body.bottom()-edge||point.x()<body.left()+edge||point.x()>body.right()-edge){if(!m_scrollTimer.isActive())m_scrollTimer.start(30,this);}else m_scrollTimer.stop();
    return true;
}
void SelectionBand::timerEvent(QTimerEvent *event){
    if(event->timerId()!=m_scrollTimer.timerId())return;
    if(!m_pressed||!m_band){m_scrollTimer.stop();return;}
    // This clock exists only for an active edge-scroll gesture, never for cleanup.
    bool moved=false;const int edge=Theme::dp(16);
    for(auto *bar:{m_view->horizontalScrollBar(),m_view->verticalScrollBar()}){
      const bool horizontal=bar->orientation()==Qt::Horizontal;
      const auto body=FileViewportFade::bodyViewportRect(m_view);const int point=horizontal?m_current.x():m_current.y(),start=horizontal?body.left():body.top(),end=horizontal?body.right():body.bottom();
      const int direction=point<start+edge?-1:point>end-edge?1:0;const int before=bar->value();
      bar->setValue(before+direction*Theme::dp(12));moved|=bar->value()!=before;
    }
    if(!moved)m_scrollTimer.stop();
}
