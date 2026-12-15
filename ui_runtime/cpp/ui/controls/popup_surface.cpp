#include "popup_surface.h"
#include "app_tool_tip.h"
#include "scroll_style.h"
#include "pointer_input.h"
#include "../../windowing/window_shadow_paint.h"
#include "../../windowing/linux_helpers.h"
#include <QScrollBar>
#include <QWindow>
#include <QInputMethod>
#include <QTransform>
#include <QScopedValueRollback>
#include <QApplication>
#include <QEnterEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QPointer>
#include <QVariant>
#include <QWidget>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QVariantAnimation>
#include <QCursor>
#include <QMenu>
#include "../theme/theme.h"
namespace {
class InputOutlineMotion final:public QObject {
    QPointer<QWidget> m_target;
    QVariantAnimation m_motion;
public:
    explicit InputOutlineMotion(QWidget *target):QObject(target),m_target(target){
        setObjectName("sharedInputOutlineMotion");m_motion.setDuration(140);
        connect(&m_motion,&QVariantAnimation::valueChanged,this,[this](const QVariant &v){if(m_target){m_target->setProperty("sharedInputOutlineProgress",v);m_target->update();}});
        connect(&m_motion,&QVariantAnimation::finished,this,[this]{setObjectName(QString());deleteLater();});
    }
    void retarget(bool active){
        if(!m_target)return;const qreal from=m_target->property("sharedInputOutlineProgress").toReal();
        m_motion.stop();m_motion.setStartValue(from);m_motion.setEndValue(active?1.:0.);m_motion.start();
    }
};
void updateInputOutline(QWidget *widget,bool active){
    if(!widget||!widget->property("sharedInputOutlineTracked").toBool())return;
    active=active&&widget->isEnabled()&&widget->isVisible();
    if(widget->property("sharedInputOutlineTarget").toBool()==active)return;
    widget->setProperty("sharedInputOutlineTarget",active);
    auto *motion=dynamic_cast<InputOutlineMotion *>(widget->findChild<QObject *>("sharedInputOutlineMotion",Qt::FindDirectChildrenOnly));
    if(!motion)motion=new InputOutlineMotion(widget);motion->retarget(active);
}
class HoverLifetime final : public QObject {
public:
    QPointF position;
    bool valid=false;
    QPointer<QWidget> awaitingNativePointerMotion;
    QPoint nativePointerReleasePosition;
    QList<QPointer<QWidget>> occluders;
    explicit HoverLifetime(QObject *parent):QObject(parent){qApp->installEventFilter(this);}
    void observe(QEvent *event){
        // Native-control handoff may translate local/global coordinates to a
        // thumb anchor. Such delegated events must not replace physical input.
        if(PointerInput::isForwarded(event))return;
        if(auto *mouse=dynamic_cast<QMouseEvent *>(event)){position=mouse->globalPosition();valid=true;}
        else if(auto *enter=dynamic_cast<QEnterEvent *>(event)){
            // Popup/widget topology can deliver an enter after a newer mouse
            // record. A real cursor relocation agrees with the platform cursor;
            // a delayed topology notification must not rewind the shared owner.
            if(!valid||enter->globalPosition().toPoint()==QCursor::pos()){position=enter->globalPosition();valid=true;}
        }
    }
    bool eventFilter(QObject *object,QEvent *event) override{
        switch(event->type()){
        case QEvent::Show:case QEvent::Hide:{
            auto *widget=qobject_cast<QWidget *>(object);
            if(!widget||!widget->property("sharedPointerOccluder").toBool())return false;
            const bool showing=event->type()==QEvent::Show;
            occluders.removeIf([widget](const auto &entry){return !entry||entry==widget;});
            if(showing)occluders.append(widget);
            if(auto *parent=widget->parentWidget()){
                const QPointer<QWidget> root=parent->window();
                if(showing){
                    PopupSurface::reconcileContentHover(root,PopupSurface::pointerPosition());
                }else{
                    // Hide can be sent while the parent is deleting children.
                    // Retire hit blocking now and walk only a surviving tree.
                    QMetaObject::invokeMethod(this,[root]{
                        if(root&&root->isVisible())
                            PopupSurface::reconcileContentHover(root,PopupSurface::pointerPosition());
                    },Qt::QueuedConnection);
                }
            }
            return false;
        }
        case QEvent::Enter:case QEvent::Leave:case QEvent::MouseMove:
        case QEvent::MouseButtonPress:case QEvent::MouseButtonRelease:case QEvent::MouseButtonDblClick:
        case QEvent::Move:case QEvent::Resize:case QEvent::EnabledChange:break;
        default:return false;
        }
        observe(event);
        auto *widget=qobject_cast<QWidget *>(object);
        if(awaitingNativePointerMotion&&widget&&event->type()==QEvent::Enter&&
           widget->window()==awaitingNativePointerMotion){
            const QPoint global=static_cast<QEnterEvent *>(event)->globalPosition().toPoint();
            if(global==QCursor::pos()&&global!=nativePointerReleasePosition&&
               widget->rect().contains(widget->mapFromGlobal(global))){
                auto *root=awaitingNativePointerMotion.data();
                awaitingNativePointerMotion.clear();
                PopupSurface::reconcileContentHover(root,global);
            }
        }
        if(awaitingNativePointerMotion&&!PointerInput::isForwarded(event)&&
           (event->type()==QEvent::MouseMove||event->type()==QEvent::MouseButtonPress)){
            auto *root=awaitingNativePointerMotion.data();
            auto *nativeWindow=qobject_cast<QWindow *>(object);
            auto *mouse=static_cast<QMouseEvent *>(event);
            const bool freshInput=event->type()==QEvent::MouseButtonPress||mouse->buttons()==Qt::NoButton;
            const QPoint local=root->mapFromGlobal(mouse->globalPosition().toPoint());
            const bool insideClient=root->rect().contains(local)&&root->childAt(local);
            if(freshInput&&insideClient&&((widget&&widget->window()==root)||(nativeWindow&&nativeWindow==root->windowHandle()))){
                const QPoint global=mouse->globalPosition().toPoint();
                awaitingNativePointerMotion.clear();
                PopupSurface::reconcileContentHover(root,global);
            }
        }
        if(!widget||!widget->property("sharedHoverTracked").toBool())return false;
        if(event->type()==QEvent::Leave)widget->setAttribute(Qt::WA_UnderMouse,false);
        else if(valid){
            const bool inside=widget->isVisible()&&PopupSurface::acceptsPointer(widget,position.toPoint())&&widget->rect().contains(widget->mapFromGlobal(position.toPoint()));
            if(event->type()!=QEvent::Move&&event->type()!=QEvent::Resize)
                widget->setAttribute(Qt::WA_UnderMouse,inside);
            else if(!inside)widget->setAttribute(Qt::WA_UnderMouse,false);
        }
        updateInputOutline(widget,PopupSurface::pointerOver(widget));
        return false;
    }
};
QPointer<HoverLifetime> hoverOwner;
QPointer<QWidget> nativePointerOwner;
class PopupInputFocus final:public QObject {
    QPointer<QWidget> m_field,m_anchor,m_previous,m_host;
    bool m_refreshing=false;
    Qt::MouseButton m_compositionPress=Qt::NoButton;
    void releaseProxy(){
        if(m_anchor&&(!m_anchor->focusProxy()||m_anchor->focusProxy()==m_field))m_anchor->setFocusProxy(m_previous);
        m_anchor.clear();m_previous.clear();
    }
    void synchronizeHost(){
        QWidget *current=nullptr;
        for(auto *host:QApplication::topLevelWidgets())if(host->windowHandle()==QGuiApplication::focusWindow()){current=host;break;}
        if(current==m_host&&m_anchor&&m_anchor->focusProxy()==m_field)return;
        releaseProxy();m_host=current;
        if(m_host&&m_field){
            auto *anchor=m_host->focusWidget()?m_host->focusWidget():m_host.data();
            if(anchor!=m_field){m_anchor=anchor;m_previous=anchor->focusProxy();anchor->setFocusProxy(m_field);}
        }
        refresh();
    }
public:
    explicit PopupInputFocus(QWidget *field):QObject(field),m_field(field){
        synchronizeHost();qApp->installEventFilter(this);
        connect(qApp,&QGuiApplication::focusWindowChanged,this,[this]{synchronizeHost();});
        connect(QGuiApplication::inputMethod(),&QInputMethod::cursorRectangleChanged,this,[this]{refresh();});refresh();
    }
    ~PopupInputFocus()override{
        disconnect(QGuiApplication::inputMethod(),nullptr,this,nullptr);
        releaseProxy();
        m_field.clear();
        QGuiApplication::inputMethod()->update(Qt::ImQueryAll);
    }
    QWidget *field()const{return m_field;}
    void refresh(){
        if(m_refreshing||!m_field||!m_host)return;const QScopedValueRollback<bool> guard(m_refreshing,true);
        const auto offset=m_field->mapToGlobal(QPoint())-m_host->mapToGlobal(QPoint());
        auto *method=QGuiApplication::inputMethod();const auto transform=QTransform::fromTranslate(offset.x(),offset.y());
        if(method->inputItemTransform()!=transform)method->setInputItemTransform(transform);
        method->update(Qt::ImQueryAll);
    }
protected:
    bool eventFilter(QObject *object,QEvent *event)override{
        if(object==m_field&&event->type()==QEvent::Hide){delete this;return false;}
        if(!m_field)return false;
        if(event->type()==QEvent::MouseButtonRelease&&m_compositionPress!=Qt::NoButton){
            if(static_cast<QMouseEvent *>(event)->button()==m_compositionPress){m_compositionPress=Qt::NoButton;event->accept();return true;}
        }
        if(event->type()==QEvent::MouseButtonPress)m_compositionPress=Qt::NoButton;
        if(event->type()==QEvent::MouseButtonPress&&m_field->property("sharedInputComposing").toBool()){
            auto *widget=qobject_cast<QWidget *>(object);auto *window=qobject_cast<QWindow *>(object);
            const bool grabbed=(widget&&(widget->window()==m_field->window()||widget->window()==m_host))||
                (window&&(window==m_field->window()->windowHandle()||(m_host&&window==m_host->windowHandle())));
            auto *mouse=static_cast<QMouseEvent *>(event);
            if(grabbed&&!m_field->rect().contains(m_field->mapFromGlobal(mouse->globalPosition().toPoint()))){
                // Native candidate UI owns this gesture. A popup-grab copy
                // must not be interpreted as an ordinary outside-submit.
                m_compositionPress=mouse->button();event->accept();return true;
            }
        }
        if((object==m_field||object==m_host||object==m_field->window())&&
           (event->type()==QEvent::Move||event->type()==QEvent::Resize))refresh();
        return false;
    }
};
QPointer<PopupInputFocus> inputFocus;
}
void PopupSurface::trackHover(QWidget *widget){
    if(!hoverOwner)hoverOwner=new HoverLifetime(qApp);
    widget->setProperty("sharedHoverTracked",true);
}
bool PopupSurface::pointerOver(const QWidget *widget){
    return pointerOver(widget,pointerPosition());
}
QPoint PopupSurface::pointerPosition(){return hoverOwner&&hoverOwner->valid?hoverOwner->position.toPoint():QCursor::pos();}
QPoint PopupSurface::pointerPositionForEvent(QEvent *event){if(hoverOwner)hoverOwner->observe(event);return pointerPosition();}
QPoint PopupSurface::pointerPositionForWindowBoundary(QEvent *event){
    if(hoverOwner&&event&&event->spontaneous()){hoverOwner->position=QCursor::pos();hoverOwner->valid=true;}
    return pointerPosition();
}
bool PopupSurface::pointerOver(const QWidget *widget,const QPoint &globalPosition){
    return widget&&widget->isVisible()&&acceptsPointer(widget,globalPosition)&&widget->underMouse()&&widget->rect().contains(widget->mapFromGlobal(globalPosition));
}
bool PopupSurface::acceptsPointer(const QWidget *widget,const QPoint &globalPosition){
    if(!widget)return false;
    if(nativePointerOwner&&widget->window()==nativePointerOwner)return false;
    if(hoverOwner&&hoverOwner->awaitingNativePointerMotion&&
       widget->window()==hoverOwner->awaitingNativePointerMotion)return false;
    // Native window mouse records also reach observers behind ordinary sibling
    // overlays. Use Qt's current stacking, clipping and transparency ownership;
    // a new embedded component must not need a separate occluder registration.
    const auto *window=widget->window();
    if(widget->rect().contains(widget->mapFromGlobal(globalPosition))){
        const auto *hit=window->childAt(window->mapFromGlobal(globalPosition));
        if(hit&&hit!=widget&&!widget->isAncestorOf(hit))return false;
    }
    if(hoverOwner)for(auto it=hoverOwner->occluders.crbegin();it!=hoverOwner->occluders.crend();++it){
        const auto *surface=it->data();
        if(!surface||!surface->isVisible()||!surface->rect().contains(surface->mapFromGlobal(globalPosition)))continue;
        if(surface==widget||surface->isAncestorOf(widget))break;
        const auto *parent=surface->parentWidget();
        if(surface->window()==widget->window()||(parent&&parent->window()==widget->window()))return false;
    }
    auto *popup=QApplication::activePopupWidget();if(!popup||popup==widget->window())return true;
    const auto root=[](const QWidget *window){
        while(const auto *menu=qobject_cast<const QMenu *>(window)){
            const auto *parent=qobject_cast<const QMenu *>(menu->parentWidget());if(!parent)break;
            bool cascade=false;for(auto *action:parent->actions())if(action->menu()==menu){cascade=true;break;}
            if(!cascade)break;window=parent;
        }return window;
    };
    if(root(popup)!=root(widget->window()))return false;
    return !popup->rect().contains(popup->mapFromGlobal(globalPosition));
}
void PopupSurface::trackPointerOcclusion(QWidget *widget){
    if(!widget)return;
    if(!hoverOwner)hoverOwner=new HoverLifetime(qApp);
    widget->setProperty("sharedPointerOccluder",true);
}
void PopupSurface::setNativePointerOwner(QWidget *window,bool active){
    if(!window)return;
    if(active){
        AppToolTip::hide();
        if(hoverOwner&&hoverOwner->awaitingNativePointerMotion==window)
            hoverOwner->awaitingNativePointerMotion.clear();
        nativePointerOwner=window;
        reconcileContentHover(window,QCursor::pos());
    }else{
        if(nativePointerOwner!=window)return;
        // The native sizing loop can return before Qt's last mouse receiver
        // is updated. Clear the old hover now and re-admit the real target on
        // the first subsequent client move or press, without polling.
        reconcileContentHover(window,QCursor::pos());
        nativePointerOwner.clear();
        if(hoverOwner){hoverOwner->nativePointerReleasePosition=QCursor::pos();hoverOwner->awaitingNativePointerMotion=window;}
    }
}
void PopupSurface::reconcileAnchorHover(QWidget *anchor){
    const auto global=pointerPosition();
    if(anchor)anchor->setAttribute(Qt::WA_UnderMouse,anchor->isVisible()&&acceptsPointer(anchor,global)&&anchor->rect().contains(anchor->mapFromGlobal(global)));
}
void PopupSurface::reconcileContentHover(QWidget *root,const QPoint &globalPosition){
    if(!root)return;
    if(hoverOwner){hoverOwner->position=globalPosition;hoverOwner->valid=true;}
    const auto local=root->mapFromGlobal(globalPosition);
    auto *target=acceptsPointer(root,globalPosition)&&root->rect().contains(local)?root->childAt(local):nullptr;
    if(auto *bar=qobject_cast<QScrollBar *>(target))if(auto *control=ScrollStyle::overlapInputTarget(bar,globalPosition))target=control;
    for(auto *widget:root->findChildren<QWidget *>()){
        if(widget->window()!=root->window()||!widget->property("sharedHoverTracked").toBool())continue;
        const bool over=target&&widget->isVisible()&&(widget==target||widget->isAncestorOf(target));
        if(widget->underMouse()!=over){widget->setAttribute(Qt::WA_UnderMouse,over);widget->update();}updateInputOutline(widget,over);
    }
}
void PopupSurface::focusEditor(QWidget *field){
    if(inputFocus&&inputFocus->field()==field){inputFocus->refresh();return;}
    delete inputFocus.data();
    // Popups keep the native focus on their owner. Bridge its existing Qt
    // focus proxy instead of activating a Popup and dismissing its own grab.
    if(field->window()->windowType()==Qt::Popup)inputFocus=new PopupInputFocus(field);
}
void PopupSurface::setEditorComposition(QWidget *field,bool composing){
    field->setProperty("sharedInputComposing",composing);
}
bool PopupSurface::consumeCompositionKey(QWidget *field,QEvent *event){
    if(event->type()!=QEvent::KeyPress||!field||!field->property("sharedInputComposing").toBool())return false;
    const auto key=static_cast<QKeyEvent *>(event)->key();
    if(key!=Qt::Key_Return&&key!=Qt::Key_Enter&&key!=Qt::Key_Escape)return false;
    event->accept();return true;
}
void PopupSurface::prepare(QWidget *widget,Input input){
    widget->setWindowFlag(Qt::FramelessWindowHint,true);
    widget->setWindowFlag(Qt::NoDropShadowWindowHint,true);
    widget->setAttribute(Qt::WA_TranslucentBackground);
    widget->setAutoFillBackground(false);
    if(input==Input::Passive){
        widget->setWindowFlag(Qt::WindowDoesNotAcceptFocus,true);
        widget->setWindowFlag(Qt::WindowTransparentForInput,true);
        widget->setAttribute(Qt::WA_TransparentForMouseEvents);
        widget->setAttribute(Qt::WA_ShowWithoutActivating);
    }else trackPointerOcclusion(widget);
}
void PopupSurface::paintShadow(QPainter &p,const QRectF &body,qreal radius,qreal strength){
    // 没合成器时半透明阴影只会渲成一圈黑，干脆不画（窗口已被裁成
    // 轮廓形状，阴影本来也露不出来）。
    if(!compositorAvailable())return;
    WindowShadowPaint::paintGradient(p,body,radius,Theme::tipShadowSpread(),strength*.24);
}
bool PopupSurface::compositorAvailable(){
    // 不靠 FRAMELESS_NATIVE_HAS_X11_SHAPE 宏：本文件所在的
    // frame_theme 目标没这个宏，靠宏会永远误判“有合成器”。
    return x11CompositorRunning();
}
void PopupSurface::clipRegionWithoutCompositor(QWidget *widget,const QRegion &region){
    if(!widget)return;
    if(compositorAvailable()){
        if(!widget->mask().isEmpty())widget->clearMask();
        return;
    }
    if(widget->mask()!=region)widget->setMask(region);
}
void PopupSurface::clipOutlineWithoutCompositor(QWidget *widget,const QPainterPath &outline){
    clipRegionWithoutCompositor(widget,QRegion(outline.toFillPolygon().toPolygon()));
}
void PopupSurface::trackInputOutline(QWidget *widget){trackHover(widget);widget->setProperty("sharedInputOutlineTracked",true);}
qreal PopupSurface::inputOutlineProgress(const QWidget *widget){return widget?widget->property("sharedInputOutlineProgress").toReal():0.;}

bool PopupSurface::hasVisibleGeometry(const QWidget *widget){
    if(!widget||!widget->isVisible()||widget->window()->isMinimized())return false;
    QRect visible(widget->mapToGlobal(QPoint()),widget->size());
    for(auto *parent=widget->parentWidget();parent;parent=parent->parentWidget()){
        visible=visible.intersected(QRect(parent->mapToGlobal(QPoint()),parent->size()));
        if(visible.isEmpty())return false;
        if(parent->isWindow())break;
    }
    return !visible.isEmpty();
}
