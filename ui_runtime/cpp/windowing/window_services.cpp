#include "window_services.h"
#include <QWidget>
#include <QPointer>
#include <QCoreApplication>
#include <QEvent>
#include <QWindow>
void initializeAssets();

WindowServices *WindowServices::instance() {
    static QPointer<WindowServices> service;
    if (!service)
        service = new WindowServices(QCoreApplication::instance());
    return service;
}
WindowServices::WindowServices(QObject *parent) : QObject(parent), hierarchy(this), shadows(this) {
    initializeAssets();
    QCoreApplication::instance()->installEventFilter(this);
}
void WindowServices::requestDirtySubmission(QWidget *window){
    if(!window)return;
    auto state=m_dirtySubmissions.find(window);
    if(state==m_dirtySubmissions.end()){
        m_dirtySubmissions.insert(window,{});
        connect(window,&QObject::destroyed,this,[this,window]{m_dirtySubmissions.remove(window);});
        state=m_dirtySubmissions.find(window);
    }
    if(state->queued||state->dispatching)return;
    state->queued=true;
    const QPointer<WindowServices> service(this);const QPointer<QWidget> target(window);
    QMetaObject::invokeMethod(window,[service,target]{
        if(!service||!target)return;
        auto state=service->m_dirtySubmissions.find(target.data());
        if(state==service->m_dirtySubmissions.end())return;
        state->queued=false;
        if(!target->isVisible()||target->isMinimized()||!target->updatesEnabled()||
           !target->windowHandle()||!target->windowHandle()->isExposed())return;
        state->dispatching=true;
        // Let Qt synchronize its existing dirty regions. An already clean
        // window performs no painting; do not replace this with full repaint().
        QEvent update(QEvent::UpdateRequest);QCoreApplication::sendEvent(target.data(),&update);
        // Dispatch may retire a window or register another one, invalidating
        // both pointers and QHash iterators. Reacquire state after it returns.
        if(service&&target){
            auto current=service->m_dirtySubmissions.find(target.data());
            if(current!=service->m_dirtySubmissions.end())current->dispatching=false;
        }
    },Qt::QueuedConnection);
}
bool WindowServices::eventFilter(QObject *object,QEvent *event){
    const auto type=event->type();
    // State changes from every Qt widget share one dirty-submission path,
    // including async model updates and input that does not change layout.
    // Test the event family before inspecting widget/window lifetimes.
    if(type==QEvent::LayoutRequest||type==QEvent::UpdateRequest||event->isInputEvent()||
       type==QEvent::InputMethod||type==QEvent::Shortcut||type==QEvent::Drop){
        auto *widget=qobject_cast<QWidget *>(object);
        if(!widget)if(auto *native=qobject_cast<QWindow *>(object))widget=QWidget::find(native->winId());
        if(widget)requestDirtySubmission(widget->window());
    }
#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE
    if(type==QEvent::Expose)
        if(auto *target=qobject_cast<QWindow *>(object))shadows.syncNativeShadow(target);
#endif
    return QObject::eventFilter(object,event);
}
