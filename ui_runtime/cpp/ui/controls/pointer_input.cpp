#include "pointer_input.h"
#include <QWheelEvent>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QMouseEvent>
#include <QDropEvent>
#include <QPointer>
#include <QWidget>
#include <QScopedValueRollback>
#include <QWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
thread_local const QEvent *forwardedEvent=nullptr;
class InputPolicy final:public QObject {
public:
    explicit InputPolicy(QObject *owner):QObject(owner){setObjectName("sharedPointerInputPolicy");qApp->installEventFilter(this);}
    bool eventFilter(QObject *,QEvent *event)override{
        if(event->type()==QEvent::MouseMove){
            if(static_cast<QMouseEvent *>(event)->buttons().testFlag(Qt::RightButton)){event->accept();return true;}
        }else if(event->type()==QEvent::DragEnter||event->type()==QEvent::DragMove||event->type()==QEvent::Drop){
            auto *drop=static_cast<QDropEvent *>(event);
            if(drop->buttons().testFlag(Qt::RightButton)){drop->ignore();return true;}
        }
        return false;
    }
};
QPointer<InputPolicy> owner;
class Cancellation final:public QObject {
    QWidget *m_owner;
    std::function<void()> m_cancel;
public:
    Cancellation(QWidget *owner,std::function<void()> cancel):QObject(owner),m_owner(owner),m_cancel(std::move(cancel)){
        owner->installEventFilter(this);
    }
    bool eventFilter(QObject *,QEvent *event)override{
        if(event->type()==QEvent::Hide||event->type()==QEvent::UngrabMouse||event->type()==QEvent::WindowDeactivate||
           (event->type()==QEvent::EnabledChange&&!m_owner->isEnabled()))m_cancel();
        return false;
    }
};
class WheelZoom final:public QObject {
public:
    WheelZoom(QAbstractScrollArea *area,std::function<bool(qreal)> zoom):QObject(area),m_zoom(std::move(zoom)){
        setObjectName("sharedWheelZoom");
        area->setProperty("sharedWheelZoom",true);area->viewport()->setProperty("sharedWheelZoom",true);
        area->installEventFilter(this);area->viewport()->installEventFilter(this);
    }
protected:
    bool eventFilter(QObject *,QEvent *event)override{
        if(event->type()!=QEvent::Wheel)return false;auto *wheel=static_cast<QWheelEvent *>(event);
        if(!wheel->modifiers().testFlag(Qt::ControlModifier))return false;
        const auto steps=PointerInput::wheelSteps(*wheel);if(qFuzzyIsNull(steps)||!m_zoom(steps))return false;
        wheel->accept();return true;
    }
private:
    std::function<bool(qreal)> m_zoom;
};
#ifdef Q_OS_WIN
class ExternalDragWheelRoute final:public QObject {
    QPointer<QWidget> m_surface,m_receiver;
    HHOOK m_hook=nullptr;
    static inline ExternalDragWheelRoute *current=nullptr;
    static LRESULT CALLBACK route(int code,WPARAM removed,LPARAM data){
        const auto hook=current?current->m_hook:nullptr;
        if(code>=0&&removed==PM_REMOVE&&current&&current->m_surface&&current->m_receiver){
            auto *message=reinterpret_cast<MSG *>(data);
            if(message->message==WM_MOUSEWHEEL||message->message==WM_MOUSEHWHEEL){
                const QPointer<QWidget> surface=current->m_surface,receiver=current->m_receiver;
                auto *host=surface->window();POINT point{SHORT(LOWORD(message->lParam)),SHORT(HIWORD(message->lParam))};
                if(host&&host->windowHandle()&&ScreenToClient(reinterpret_cast<HWND>(host->winId()),&point)){
                    const auto ratio=host->windowHandle()->devicePixelRatio();
                    const QPoint global=host->mapToGlobal(QPoint(qRound(point.x/ratio),qRound(point.y/ratio)));
                    if(surface->rect().contains(surface->mapFromGlobal(global))){
                        const auto delta=SHORT(HIWORD(message->wParam));
                        const QPoint angle=message->message==WM_MOUSEHWHEEL?QPoint(-delta,0):QPoint(0,delta);
                        QWheelEvent wheel(QPointF(receiver->mapFromGlobal(global)),QPointF(global),{},angle,
                                          Qt::LeftButton,QApplication::keyboardModifiers(),Qt::NoScrollPhase,false);
                        wheel.ignore();QApplication::sendEvent(receiver,&wheel);
                        if(wheel.isAccepted())message->message=WM_NULL;
                    }
                }
            }
        }
        return CallNextHookEx(hook,code,removed,data);
    }
public:
    ExternalDragWheelRoute(QWidget *surface,QWidget *receiver):QObject(surface),m_surface(surface),m_receiver(receiver){
        setObjectName("sharedExternalDragWheelRoute");
        if(current)delete current;current=this;
        m_hook=SetWindowsHookExW(WH_GETMESSAGE,route,nullptr,GetCurrentThreadId());
    }
    ~ExternalDragWheelRoute()override{if(m_hook)UnhookWindowsHookEx(m_hook);if(current==this)current=nullptr;}
};
#endif
}
void PointerInput::install(){if(!owner)owner=new InputPolicy(qApp);}
qreal PointerInput::verticalWheelSteps(const QWheelEvent &event){
    return event.angleDelta().isNull() ? event.pixelDelta().y()/40. : event.angleDelta().y()/120.;
}
qreal PointerInput::wheelSteps(const QWheelEvent &event){
    const auto angle=event.angleDelta();
    if(!angle.isNull())return (angle.y()?angle.y():angle.x())/120.;
    const auto pixels=event.pixelDelta();
    return (pixels.y()?pixels.y():pixels.x())/40.;
}
void PointerInput::bindWheelZoom(QAbstractScrollArea *area,std::function<bool(qreal)> zoom){
    if(!area||!zoom||area->findChild<QObject *>("sharedWheelZoom",Qt::FindDirectChildrenOnly))return;
    new WheelZoom(area,std::move(zoom));
}
void PointerInput::setExternalDragWheelRoute(QWidget *surface,QWidget *receiver,bool active){
#ifdef Q_OS_WIN
    if(!surface)return;
    auto *existing=surface->findChild<QObject *>("sharedExternalDragWheelRoute",Qt::FindDirectChildrenOnly);
    if(active){delete existing;if(receiver)new ExternalDragWheelRoute(surface,receiver);}
    else delete existing;
#else
    Q_UNUSED(surface)
    Q_UNUSED(receiver)
    Q_UNUSED(active)
#endif
}
void PointerInput::bindCancellation(QWidget *owner,std::function<void()> cancel){new Cancellation(owner,std::move(cancel));}
bool PointerInput::isForwarded(const QEvent *event){return event==forwardedEvent;}
bool PointerInput::forwardEvent(QObject *receiver,QEvent *event){
    if(!receiver)return false;const QScopedValueRollback<const QEvent *> route(forwardedEvent,event);return QApplication::sendEvent(receiver,event);
}
void PointerInput::DragGesture::press(QObject *target,QPoint position){clear();m_target=target;m_origin=position;}
void PointerInput::DragGesture::clear(){++m_generation;m_target.clear();m_active=false;}
bool PointerInput::DragGesture::thresholdReached(QPoint position)const{
    return m_target&&!m_active&&(position-m_origin).manhattanLength()>=QApplication::startDragDistance();
}
bool PointerInput::DragGesture::begin(){if(!m_target)return false;m_active=true;return true;}
