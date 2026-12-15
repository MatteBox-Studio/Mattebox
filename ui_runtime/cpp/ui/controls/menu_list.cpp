#include "menu_list.h"
#include "item_view_accessibility.h"
#include "file_drag_source.h"
#include "scroll_style.h"
#include "../theme/theme.h"
#include "../theme/icons.h"
#include <QScrollBar>
#include <QKeyEvent>
#include <QApplication>
#include <QPainter>
#include <QStyleOption>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QPointer>
#include <QStyledItemDelegate>
#include <QScreen>
#include <QLayout>
#include "../theme/pixel_paint.h"
#include "app_menu.h"
#include "action_button.h"
#include <QHBoxLayout>
#include "popup_surface.h"

namespace {
class MenuCommandDelegate final:public QStyledItemDelegate {
    MenuList *m_view;
    static QList<QPointer<QAction>> commands(const QModelIndex &index){return index.data(MenuList::TrailingActionsRole).value<MenuRowActions>().commands;}
    static int commandsWidth(const QModelIndex &index){
        int width=0;for(const auto &action:commands(index))if(action){
            const auto confirmation=action->property("confirmationText").toString();
            width+=qMax(Theme::dp(28),confirmation.isEmpty()?0:ActionButton::paddedTextWidth(confirmation,Theme::font(Theme::bodyFontPixels())))+Theme::dp(Theme::iconTextSpacing);
        }return width;
    }
public:
    explicit MenuCommandDelegate(MenuList *view):QStyledItemDelegate(view),m_view(view){}
    QWidget *createEditor(QWidget *parent,const QStyleOptionViewItem &,const QModelIndex &index)const override{
        const auto actions=commands(index);if(actions.isEmpty())return nullptr;
        auto *row=new QWidget(parent);row->setObjectName("menuCommandRowEditor");row->setAutoFillBackground(false);
        auto *layout=new QHBoxLayout(row);layout->setContentsMargins(0,0,Theme::dp(Theme::controlSpacing/2),0);layout->setSpacing(Theme::dp(Theme::iconTextSpacing));layout->addStretch();
        for(const auto &action:actions)if(action){
            auto *button=new ActionButton(action,action->property("glyph").toString(),0,row,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
            button->setObjectName(action->objectName());button->setIconOnly(true);button->setOnInteractiveRow(true);
            const auto confirmation=action->property("confirmationText").toString();if(!confirmation.isEmpty())button->setConfirmationText(confirmation);
            layout->addWidget(button);
        }
        return row;
    }
    void setEditorData(QWidget *,const QModelIndex &)const override{}
    QSize sizeHint(const QStyleOptionViewItem &,const QModelIndex &index)const override{
        if(index.data(MenuList::SeparatorRole).toBool())return {0,Theme::dp(13)};
        return {qMin(Theme::dp(520),QFontMetrics(Theme::font(Theme::bodyFontPixels())).horizontalAdvance(index.data().toString())+commandsWidth(index)+2*AppMenu::contentInset()+Theme::menuCheckSlot()+Theme::menuCheckTextPadding()/2+Theme::dp(m_view->property("menuIconColumn").toBool()?40:20)),Theme::menuRowHeight()};
    }
    void paint(QPainter *p,const QStyleOptionViewItem &option,const QModelIndex &index)const override{
        if(index.data(MenuList::SeparatorRole).toBool()){
            PixelPaint::separator(*p,QPointF(option.rect.left()+Theme::dp(12),option.rect.center().y()),QPointF(option.rect.right()-Theme::dp(12),option.rect.center().y()),Theme::divider);return;
        }
        p->save();p->setClipRect(option.rect);const bool hover=m_view->pointerOver(index),checked=index.data(Qt::CheckStateRole).toInt()==Qt::Checked;
        PixelPaint::menuRow(*p,Theme::menuRowBounds(option.rect),m_view->selectionPainted(index)&&!index.data(MenuList::SubmenuRole).toBool(),hover,PixelPaint::RowSpacing::Menu);
        const int inset=Theme::dp(Theme::controlSpacing/2);auto text=option.rect.adjusted(inset+Theme::menuCheckSlot()+Theme::menuCheckTextPadding()/2,0,-inset,0);
        text.setRight(text.right()-commandsWidth(index));
        const auto icon=qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        const int side=m_view->property("menuIconColumn").toBool()?Theme::dp(20):0;
        const auto scale=index.data(MenuList::DecorationScaleRole);const int artwork=side?qRound(Theme::actionIconSize()*(scale.isValid()?qBound(25,scale.toInt(),150):100)/100.):0;
        if(!icon.isNull())icon.paint(p,QRect(text.left()+(side-artwork)/2,text.center().y()-artwork/2,artwork,artwork));
        if(side)text.setLeft(text.left()+side+Theme::menuCheckTextPadding());
        if(index.data(MenuList::SubmenuRole).toBool()){
            const int side=Theme::dp(16);Icons::paint(*p,QRect(text.right()-side,text.center().y()-side/2,side,side),"chevron-right");text.setRight(text.right()-side-Theme::dp(Theme::controlSpacing));
        }
        p->setFont(Theme::font(Theme::bodyFontPixels()));p->setPen(Theme::text);
        const auto title=p->fontMetrics().elidedText(index.data().toString(),Qt::ElideMiddle,text.width());
        if((hover||checked)&&index.data(Qt::CheckStateRole).isValid())PixelPaint::menuCheck(*p,QRect(option.rect.left()+inset,option.rect.top(),Theme::menuCheckSlot(),option.rect.height()),text,p->font(),QString(),option.state&QStyle::State_Enabled,checked);
        p->drawText(text,Qt::AlignVCenter,title);p->restore();
        if(!m_view->isPersistentEditorOpen(index)){
            int right=option.rect.right()-inset;const auto actions=commands(index);
            for(auto it=actions.crbegin();it!=actions.crend();++it)if(*it){
                const auto action=it->data();const int side=Theme::dp(28),art=Theme::actionIconSize();
                const QRect box(right-side+1,option.rect.center().y()-side/2,side,side);
                const auto color=action->isEnabled()?Theme::text:Theme::disabledTextColor();
                if(!action->icon().isNull())action->icon().paint(p,box.adjusted((side-art)/2,(side-art)/2,-(side-art)/2,-(side-art)/2));
                else Icons::paint(*p,QRectF(box).adjusted((side-art)/2.,(side-art)/2.,-(side-art)/2.,-(side-art)/2.),action->property("glyph").toString(),color);
                right-=side+Theme::dp(Theme::iconTextSpacing);
            }
        }
    }
};
// A viewport carrier for the native menu-scroller primitive, not a new palette.
class MenuScrollEdge final:public QWidget {
    QScrollBar *m_bar;bool m_down;
public:
    MenuScrollEdge(QWidget *parent,QScrollBar *bar,bool down):QWidget(parent),m_bar(bar),m_down(down){
        setObjectName(down?"menuScrollBottom":"menuScrollTop");setFocusPolicy(Qt::NoFocus);setAttribute(Qt::WA_NoSystemBackground);hide();
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
protected:
    void paintEvent(QPaintEvent *)override{
        QPainter painter(this);QStyleOption option;option.initFrom(this);option.rect=rect();
        if(m_down)option.state|=QStyle::State_DownArrow;
        ScrollStyle::paintMenuScroller(painter,option.rect,m_down);
    }
    void mousePressEvent(QMouseEvent *event)override{
        if(event->button()==Qt::LeftButton){m_bar->triggerAction(m_down?QAbstractSlider::SliderSingleStepAdd:QAbstractSlider::SliderSingleStepSub);event->accept();}
        else QWidget::mousePressEvent(event);
    }
};
}

MenuList::MenuList(QWidget *parent):QListView(parent){
    qApp->installEventFilter(this);
    setObjectName("menuList");setUniformItemSizes(true);setMouseTracking(true);
    setSelectionMode(SingleSelection);setEditTriggers(NoEditTriggers);setFrameShape(QFrame::NoFrame);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);setVerticalScrollMode(ScrollPerPixel);
    setAutoFillBackground(false);viewport()->setAutoFillBackground(false);
    m_topEdge=new MenuScrollEdge(viewport(),verticalScrollBar(),false);m_bottomEdge=new MenuScrollEdge(viewport(),verticalScrollBar(),true);
    connect(this,&MenuList::pointerEntered,this,[this](const QModelIndex &index){activate(index);});
    connect(this,&QAbstractItemView::entered,this,[this]{reconcilePointer(PopupSurface::pointerPosition());});
    connect(verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{m_renameGesture.clear();if(!m_heldEditor)releaseEditor();updateScrollEdges();reconcilePointer(PopupSurface::pointerPosition());});
    connect(verticalScrollBar(),&QScrollBar::rangeChanged,this,[this]{updateScrollEdges();});
}
void MenuList::setModel(QAbstractItemModel *model){
    QListView::setModel(model);ItemViewAccessibility::bind(this);
}
void MenuList::setCommandModel(QAbstractItemModel *model,bool uniformRows){
    setUniformItemSizes(uniformRows);
    setSelectionPaintPolicy(SelectionPaintPolicy::TransientPointer);
    setModel(model);auto *previous=itemDelegate();setItemDelegate(new MenuCommandDelegate(this));
    if(previous&&previous->parent()==this)previous->deleteLater();
    const auto icons=[this,model]{
        bool present=false;for(int row=0;row<model->rowCount()&&!present;++row)present=!qvariant_cast<QIcon>(model->index(row,0).data(Qt::DecorationRole)).isNull();
        setProperty("menuIconColumn",present);updateGeometry();viewport()->update();
    };
    connect(model,&QAbstractItemModel::modelReset,this,icons);connect(model,&QAbstractItemModel::rowsInserted,this,icons);
    connect(model,&QAbstractItemModel::dataChanged,this,[icons](const QModelIndex &,const QModelIndex &,const QList<int> &roles){if(roles.isEmpty()||roles.contains(Qt::DecorationRole))icons();});icons();
}
void MenuList::setSelectionPaintPolicy(SelectionPaintPolicy policy){
    if(m_selectionPaintPolicy==policy)return;m_selectionPaintPolicy=policy;viewport()->update();
}
void MenuList::withPreservedScroll(const std::function<void()> &mutation){
    const QPersistentModelIndex anchor(indexAt(QPoint(0,0)));
    const int offset=anchor.isValid()?visualRect(anchor).top():0,position=verticalScrollBar()->value();
    {
        const QScopedValueRollback<bool> transition(m_reconcilingPointer,true);
        mutation();doItemsLayout();
        if(anchor.isValid()){scrollTo(anchor,QAbstractItemView::PositionAtTop);verticalScrollBar()->setValue(verticalScrollBar()->value()-offset);}
        else verticalScrollBar()->setValue(position);
    }
    reconcilePointer(PopupSurface::pointerPosition());
}
bool MenuList::selectionPainted(const QModelIndex &index)const{
    if(!index.isValid())return false;
    if(m_contextPopup)return m_contextTarget==index;
    if(m_heldEditor&&m_editor==index)return true;
    if(!selectionModel()||!selectionModel()->isSelected(index))return false;
    if(m_selectionPaintPolicy==SelectionPaintPolicy::Retained)return true;
    const auto *editor=indexWidget(index);const auto *focus=QApplication::focusWidget();
    return (m_keyboardSelection&&(hasFocus()||(m_keyboardAnchor&&m_keyboardAnchor->hasFocus())||(editor&&focus&&(editor==focus||editor->isAncestorOf(focus)))))||
        (m_pressedButton==Qt::LeftButton&&state()!=DraggingState&&PopupSurface::acceptsPointer(this,PopupSurface::pointerPosition())&&
         visualRect(index).contains(viewport()->mapFromGlobal(PopupSurface::pointerPosition())));
}
void MenuList::clearContextTarget(){
    ++m_contextGeneration;m_contextPopup=nullptr;m_contextTarget=QPersistentModelIndex();viewport()->update();
}
void MenuList::setContextTarget(const QModelIndex &index,QWidget *popup){
    clearContextTarget();if(!popup||!index.isValid()||index.model()!=model())return;
    m_contextPopup=popup;m_contextTarget=index;m_keyboardSelection=false;m_pressedButton=Qt::NoButton;
    m_hover=QPersistentModelIndex();emit pointerRowChanged({});
    if(!m_heldEditor)releaseEditor();
    selectionModel()->setCurrentIndex(index,QItemSelectionModel::ClearAndSelect);
    const auto generation=m_contextGeneration;
    connect(popup,&QObject::destroyed,this,[this,generation]{if(generation==m_contextGeneration)clearContextTarget();});viewport()->update();
}
void MenuList::startDrag(Qt::DropActions actions){
    const auto buttons=QApplication::mouseButtons();if(!buttons.testFlag(Qt::LeftButton)||buttons.testFlag(Qt::MiddleButton))return;
    const QPointer<MenuList> guard(this);FileDragSource::runNativeDrag(this,[this,actions]{QListView::startDrag(actions);});
    if(guard){m_pressedButton=Qt::NoButton;m_keyboardSelection=false;viewport()->update();}
}
void MenuList::scrollTo(const QModelIndex &index,ScrollHint hint){
    QListView::scrollTo(index,hint);
    if(hint!=EnsureVisible||!index.isValid())return;
    updateScrollEdges();const auto row=visualRect(index);auto *bar=verticalScrollBar();
    const int top=m_topEdge->isVisible()?m_topEdge->height():0;
    const int bottom=viewport()->height()-(m_bottomEdge->isVisible()?m_bottomEdge->height():0);
    if(row.top()<top)bar->setValue(bar->value()+row.top()-top);
    else if(row.bottom()>=bottom)bar->setValue(bar->value()+row.bottom()+1-bottom);
}
void MenuList::updateScrollEdges(){
    if(!m_topEdge||!m_bottomEdge)return;
    const int height=style()->pixelMetric(QStyle::PM_MenuScrollerHeight,nullptr,this);const auto bounds=viewport()->rect();
    m_topEdge->setGeometry(0,0,bounds.width(),qMin(height,bounds.height()));
    m_bottomEdge->setGeometry(0,qMax(0,bounds.height()-height),bounds.width(),qMin(height,bounds.height()));
    const auto *bar=verticalScrollBar();m_topEdge->setVisible(isVisible()&&bar->value()>bar->minimum());
    m_bottomEdge->setVisible(isVisible()&&bar->value()<bar->maximum());m_topEdge->raise();m_bottomEdge->raise();
}
void MenuList::resizeEvent(QResizeEvent *event){QListView::resizeEvent(event);updateScrollEdges();}
void MenuList::showEvent(QShowEvent *event){QListView::showEvent(event);updateScrollEdges();}
void MenuList::releaseEditor(){
    m_inlineField.clear();m_inlineSubmit={};
    const auto previous=m_editor;m_editor=QPersistentModelIndex();m_heldEditor=false;
    const QScopedValueRollback<bool> retiring(m_retiringEditor,true);
    if(previous.isValid())closePersistentEditor(previous);
}
void MenuList::holdEditor(const QModelIndex &index){
    cancelPendingRename();
    if(m_editor!=index)releaseEditor();activate(index);
    if(m_editor==index&&index.isValid())m_heldEditor=true;
}
void MenuList::finishInlineEditor(const QModelIndex &index){
    if(m_editor==index){m_inlineField.clear();m_inlineSubmit={};}
    const QPersistentModelIndex stable=index;const QPointer<QWidget> editor=indexWidget(index);
    // Retire only after the input event returns; never destroy/recreate the
    // emitting line edit or accessory button inside its own signal delivery.
    QMetaObject::invokeMethod(this,[this,stable,editor]{
        if(!m_heldEditor||m_editor!=stable||indexWidget(stable)!=editor)return;
        releaseEditor();if(isVisible()&&stable.isValid())activate(stable);
    },Qt::QueuedConnection);
}
void MenuList::setInlineSubmission(QWidget *field,std::function<void()> submit){
    m_renameGesture.clear();cancelPendingRename();
    m_inlineField=field;m_inlineSubmit=std::move(submit);
    if(auto *row=indexWidget(m_editor);row&&field&&row->isAncestorOf(field))row->setFocusProxy(field);
}
bool MenuList::eventFilter(QObject *object,QEvent *event){
    if(event->type()==QEvent::Hide&&object==m_contextPopup)clearContextTarget();
    if(event->type()==QEvent::Hide&&object==window()){clearContextTarget();m_hover=QPersistentModelIndex();m_renameGesture.clear();cancelPendingRename();m_scrollConsumedPress=false;m_inlineConsumedPress=false;m_keyboardSelection=false;m_pressedButton=Qt::NoButton;}
    if(event->type()==QEvent::MouseButtonRelease&&m_scrollConsumedPress&&static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton){m_scrollConsumedPress=false;return true;}
    if(event->type()==QEvent::MouseButtonRelease&&m_inlineConsumedPress&&static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton){
        m_inlineConsumedPress=false;return true;
    }
    if(m_inlineField&&m_inlineSubmit&&event->type()==QEvent::Hide&&object==window()){
        const auto submit=m_inlineSubmit;submit();return false;
    }
    if(m_inlineField&&m_inlineSubmit&&event->type()==QEvent::MouseButtonPress&&m_inlineField->isVisible()){
        // QWidget::isAncestorOf stops at a native popup boundary. An editor's
        // context menu is a separate window but remains owned by that editor.
        if(auto *popup=QApplication::activePopupWidget();popup&&popup!=window())
            for(auto *owner=popup;owner;owner=owner->parentWidget())if(owner==m_inlineField)return false;
        for(auto *target=qobject_cast<QWidget *>(object);target;target=target->parentWidget())if(target==m_inlineField)return false;
        auto *mouse=static_cast<QMouseEvent *>(event);
        if(!m_inlineField->rect().contains(m_inlineField->mapFromGlobal(mouse->globalPosition().toPoint()))){
            const auto submit=m_inlineSubmit;const bool consume=mouse->button()==Qt::LeftButton;
            m_inlineConsumedPress=consume;submit();return consume;
        }
    }
    if(event->type()==QEvent::MouseButtonPress){
        auto *mouse=static_cast<QMouseEvent *>(event);auto *widget=qobject_cast<QWidget *>(object);
        const auto point=viewport()->mapFromGlobal(mouse->globalPosition().toPoint());
        if(widget&&(widget==viewport()||viewport()->isAncestorOf(widget))){m_keyboardSelection=false;viewport()->update();}
        if(widget&&(widget==viewport()||viewport()->isAncestorOf(widget))&&mouse->button()==Qt::LeftButton&&overScrollArrow(point)){
            m_scrollConsumedPress=true;verticalScrollBar()->triggerAction(m_topEdge->geometry().contains(point)?QAbstractSlider::SliderSingleStepSub:QAbstractSlider::SliderSingleStepAdd);return true;
        }
    }
    return QListView::eventFilter(object,event);
}
void MenuList::hideEvent(QHideEvent *event){
    releaseEditor();
    QListView::hideEvent(event);
}
void MenuList::activate(const QModelIndex &index){
    if(m_retiringEditor)return;
    if(m_contextPopup)return;
    if(m_nativeRename.isValid()&&m_nativeRename==index)return;
    if(m_heldEditor&&m_editor.isValid()&&m_editor!=index)return;
    if(m_editor==index)return;
    const auto hovered=m_hover;releaseEditor();m_hover=hovered;
    if(index.isValid()&&visualRect(index).intersects(viewport()->rect())){m_editor=index;openPersistentEditor(index);updateScrollEdges();}
}
void MenuList::reconcilePointer(const QPoint &globalPosition){
    if(m_reconcilingPointer)return;
    const QScopedValueRollback<bool> transaction(m_reconcilingPointer,true);
    const QPoint local=viewport()->mapFromGlobal(globalPosition);
    const bool available=PopupSurface::acceptsPointer(this,globalPosition);
    const bool edge=overScrollArrow(local);
    const auto hovered=available&&isVisible()&&!edge&&viewport()->rect().contains(local)?indexAt(local):QModelIndex();
    if(m_hover!=hovered){m_hover=hovered;viewport()->update();if(hovered.isValid())emit pointerEntered(hovered);emit pointerRowChanged(hovered);}
    if(!available){if(!m_heldEditor&&!m_keyboardSelection&&m_selectionPaintPolicy==SelectionPaintPolicy::TransientPointer)releaseEditor();return;}
    if(m_heldEditor)return;
    if(!edge&&isVisible()&&viewport()->rect().contains(local)&&visualRect(m_editor).contains(local))return;
    // Selection owns its editor independently of pointer hover, preserving
    // focused commands across scale/layout changes with one bounded editor.
    if(m_editor.isValid()&&selectionModel()->isSelected(m_editor)&&
       (m_selectionPaintPolicy==SelectionPaintPolicy::Retained||m_keyboardSelection||m_heldEditor))return;
    releaseEditor();
    if(!viewport()->rect().contains(local)&&viewport()->underMouse()){
        viewport()->setAttribute(Qt::WA_UnderMouse,false);
        QEvent leave(QEvent::Leave);QApplication::sendEvent(viewport(),&leave);
    }
    viewport()->update();
}
void MenuList::retainKeyboardSelection(){m_keyboardSelection=true;viewport()->update();}
void MenuList::reconcileKeyboardSelection(const QKeyEvent &event){
    switch(event.key()){
    case Qt::Key_Up:case Qt::Key_Down:case Qt::Key_Left:case Qt::Key_Right:
    case Qt::Key_Home:case Qt::Key_End:case Qt::Key_PageUp:case Qt::Key_PageDown:
    case Qt::Key_Tab:case Qt::Key_Backtab:case Qt::Key_Space:case Qt::Key_Return:case Qt::Key_Enter:retainKeyboardSelection();return;
    default:break;
    }
    if(event.modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))return;
    for(const auto character:event.text())if(character.isPrint()){retainKeyboardSelection();return;}
}
void MenuList::keyPressEvent(QKeyEvent *event){m_renameGesture.clear();cancelPendingRename();reconcileKeyboardSelection(*event);QListView::keyPressEvent(event);}
bool MenuList::overScrollArrow(QPoint point)const{
    for(auto *edge:{m_topEdge,m_bottomEdge})if(edge->isVisible()){
        const auto area=edge->geometry();const int width=qMin(area.width(),Theme::dp(24));
        if(QRect(area.center().x()-width/2,area.top(),width,area.height()).contains(point))return true;
    }
    return false;
}
void MenuList::setRenameHandler(std::function<bool(const QModelIndex &)> admits,std::function<void(const QModelIndex &)> rename){
    m_admitsRename=std::move(admits);m_rename=std::move(rename);
    connect(selectionModel(),&QItemSelectionModel::selectionChanged,this,[this]{m_renameGesture.clear();});
}
void MenuList::cancelPendingRename(){
    if(!m_nativeRename.isValid())return;
    const auto index=m_nativeRename;m_nativeRename=QPersistentModelIndex();QListView::edit(index,CurrentChanged,nullptr);
}
bool MenuList::edit(const QModelIndex &index,EditTrigger trigger,QEvent *event){
    if(trigger==AllEditTriggers&&m_nativeRename==index&&m_rename){
        m_nativeRename=QPersistentModelIndex();const auto rename=m_rename;rename(index);return true;
    }
    return QListView::edit(index,trigger,event);
}
void MenuList::mousePressEvent(QMouseEvent *event){
    if(event->button()==Qt::MiddleButton){setState(NoState);m_pressedButton=Qt::NoButton;m_middlePress=indexAt(event->position().toPoint());event->accept();return;}
    m_keyboardSelection=false;viewport()->update();
    m_pressedButton=event->button();
    cancelPendingRename();m_renamePress=QPersistentModelIndex();m_renameReady=false;
    if(m_rename&&!m_inlineField&&event->button()==Qt::LeftButton&&event->modifiers()==Qt::NoModifier){
        const auto index=indexAt(event->position().toPoint());
        if(index.isValid()&&m_admitsRename(index)){m_renamePress=index;m_renamePoint=event->position().toPoint();m_renameReady=m_renameGesture.ready(this,index);}
    }
    QListView::mousePressEvent(event);
}
void MenuList::mouseReleaseEvent(QMouseEvent *event){
    if(event->button()==Qt::MiddleButton){const auto index=m_middlePress;m_middlePress=QPersistentModelIndex();if(index.isValid()&&index==indexAt(event->position().toPoint()))emit middleClicked(index);event->accept();return;}
    const bool matched=event->button()==m_pressedButton;m_pressedButton=Qt::NoButton;
    viewport()->update();
    if(!matched||event->button()!=Qt::LeftButton){setState(NoState);event->accept();return;}
    const auto index=m_renamePress;const bool ready=m_renameReady;
    const bool eligible=index.isValid()&&indexAt(event->position().toPoint())==index&&(event->position().toPoint()-m_renamePoint).manhattanLength()<QApplication::startDragDistance();
    m_renamePress=QPersistentModelIndex();QListView::mouseReleaseEvent(event);
    // Double-click can create the inline field before the original viewport's
    // release is dispatched. Keep that release from returning focus to the list.
    if(m_inlineField)m_inlineField->setFocus(Qt::OtherFocusReason);
    if(!isVisible()||m_inlineField||!eligible||!ItemRenameGesture::singleSelectedRow(this,index))return;
    m_renameGesture.clear();
    if(ready){
        releaseEditor();m_nativeRename=index;const auto triggers=editTriggers();setEditTriggers(triggers|SelectedClicked);
        if(!QListView::edit(index,SelectedClicked,nullptr))m_nativeRename=QPersistentModelIndex();setEditTriggers(triggers);
    }else m_renameGesture.remember(index);
}
void MenuList::mouseMoveEvent(QMouseEvent *event){
    if(m_keyboardSelection){m_keyboardSelection=false;viewport()->update();}
    reconcilePointer(event->globalPosition().toPoint());
    if(event->buttons().testFlag(Qt::MiddleButton)){event->accept();return;}
    if(m_renamePress.isValid()&&(event->position().toPoint()-m_renamePoint).manhattanLength()>=QApplication::startDragDistance()){m_renamePress=QPersistentModelIndex();m_renameGesture.clear();}
    QListView::mouseMoveEvent(event);
}
void MenuList::mouseDoubleClickEvent(QMouseEvent *event){
    if(event->button()==Qt::MiddleButton){mousePressEvent(event);return;}
    m_keyboardSelection=false;viewport()->update();
    m_pressedButton=event->button();
    m_renamePress=QPersistentModelIndex();m_renameGesture.clear();cancelPendingRename();
    if(m_rename)QListView::mouseDoubleClickEvent(event);else QListView::mousePressEvent(event);
}
void MenuList::setPending(bool pending){if(m_pending!=pending){m_pending=pending;updateGeometry();}}
QSize MenuList::sizeHint()const{
    auto size=QListView::sizeHint();const int count=model()?model()->rowCount():0;
    size.setWidth(qMax(0,sizeHintForColumn(0)));
    const int height=count?sizeHintForRow(0):Theme::menuRowHeight();
    int rows=qMin(m_rowLimit,qMax(m_pending?1:0,count)),limit=QWIDGETSIZE_MAX;
    if(height>0&&screen()){
        int available=screen()->availableGeometry().height()-2*(AppMenu::shadowInset()+AppMenu::contentInset());
        for(const QWidget *node=this;node->parentWidget()&&!qobject_cast<QMenu *>(node->parentWidget());node=node->parentWidget()){
            const auto *parent=node->parentWidget();available-=parent->contentsMargins().top()+parent->contentsMargins().bottom();
            for(auto *sibling:parent->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly))
                if(sibling!=node&&!sibling->isHidden())available-=qMax(0,sibling->sizeHint().height());
            if(auto *layout=parent->layout())available-=qMax(0,layout->count()-1)*qMax(0,layout->spacing());
        }
        limit=qMax(0,available);
        if(uniformItemSizes())rows=qMin(rows,qMax(1,available/height));
    }
    int total=qMax(0,height)*rows;
    if(!uniformItemSizes()){total=0;for(int row=0;row<rows;++row){const int next=qMax(0,sizeHintForRow(row));if(total+next>limit)break;total+=next;}}
    size.setHeight(total);return size;
}
