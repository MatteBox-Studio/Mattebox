#include "file_drag_source.h"
#include "file_drag_dwell.h"
#include "selection_band.h"
#include <QMimeData>
#include <QPointer>
#include <QEventLoop>
#include <QDrag>
#include <QWidget>
#include <QCursor>
#include <QLabel>
#include <QScopedValueRollback>
#include <QAbstractItemView>
#include <QApplication>
#include <QMouseEvent>
#include <QAbstractNativeEventFilter>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include "popup_surface.h"
#include <memory>
#include <algorithm>

namespace {
#ifdef Q_OS_WIN
class InactiveDragActivation final:public QObject,public QAbstractNativeEventFilter {
public:
    explicit InactiveDragActivation(QObject *parent):QObject(parent){qApp->installNativeEventFilter(this);qApp->installEventFilter(this);}
    struct NativeSession {HWND window=nullptr;HWND foreground=nullptr;};
    void watch(QAbstractItemView *view){
        m_views.erase(std::remove_if(m_views.begin(),m_views.end(),[](const auto &item){return item.isNull();}),m_views.end());
        if(m_views.contains(view))return;m_views.append(view);
        connect(view,&QObject::destroyed,this,[this]{
            m_views.erase(std::remove_if(m_views.begin(),m_views.end(),[](const auto &item){return item.isNull();}),m_views.end());
            if(m_views.isEmpty())m_views.squeeze();if(!m_view)clear();
        });
    }
    bool nativeEventFilter(const QByteArray &,void *message,qintptr *result)override{
        auto *msg=static_cast<MSG *>(message);if(!msg)return false;
        if(m_native.window&&msg->hwnd==m_native.window&&msg->message==WM_WINDOWPOSCHANGING&&msg->lParam){
            auto *position=reinterpret_cast<WINDOWPOS *>(msg->lParam);
            position->flags|=SWP_NOACTIVATE|SWP_NOZORDER;position->hwndInsertAfter=nullptr;
        }
        if(msg->message!=WM_MOUSEACTIVATE||HIWORD(msg->lParam)!=WM_LBUTTONDOWN||LOWORD(msg->lParam)!=HTCLIENT)return false;
        // A new native press owns activation from this point onward.  Retire a
        // previous row gesture before deciding whether this press starts
        // another inactive drag; otherwise its CBT veto can leak to every
        // ordinary control in the window when Qt routed the old release away
        // from the source viewport.
        if(m_native.window)clear();
        const auto foreground=GetForegroundWindow();const auto point=QCursor::pos();
        for(const auto &candidate:m_views){auto *view=candidate.data();if(!view||!view->isVisible()||!view->window()->internalWinId())continue;
            const auto handle=reinterpret_cast<HWND>(view->window()->internalWinId());if(handle!=msg->hwnd||handle==foreground)continue;
            auto *window=view->window();auto *hit=window->childAt(window->mapFromGlobal(point));if(!hit)continue;
            auto *viewport=view->viewport();const auto local=viewport->mapFromGlobal(point);
            const bool draggable=(hit==viewport||viewport->isAncestorOf(hit))&&viewport->rect().contains(local)&&view->indexAt(local).isValid();
            if(!draggable)continue;
            clear();m_view=view;m_window=window;m_foreground=foreground;m_press=point;m_dragging=false;
            m_native.window=handle;m_native.foreground=foreground;
            installActivationGuard();*result=MA_NOACTIVATE;return true;
        }
        return false;
    }
    NativeSession beginNativeDrag(QWidget *window){
        if(!m_window||window!=m_window||!window->internalWinId()||m_native.window!=reinterpret_cast<HWND>(window->internalWinId()))return {};
        m_dragging=true;
        return m_native;
    }
    void endNativeDrag(const NativeSession &session){
        // The activation veto must be gone before native style/capture/foreground
        // restoration can synchronously dispatch another activation sequence.
        retireActivationGuard();retireNative(session);clear(false);
    }
protected:
    bool eventFilter(QObject *object,QEvent *event)override{
        auto *widget=qobject_cast<QWidget *>(object);if(!m_window||!widget||widget->window()!=m_window)return false;
        if(event->type()==QEvent::MouseMove){const auto *mouse=static_cast<QMouseEvent *>(event);
            if(mouse->buttons().testFlag(Qt::LeftButton)&&(mouse->globalPosition().toPoint()-m_press).manhattanLength()>=QApplication::startDragDistance())m_dragging=true;
        }else if(event->type()==QEvent::MouseButtonRelease){const auto *mouse=static_cast<QMouseEvent *>(event);
            if(mouse->button()==Qt::LeftButton){const auto window=m_window;const bool dragged=m_dragging;clear();
                // A completed click owns normal activation even if selection,
                // capture or another transient changed the foreground handle
                // after WM_MOUSEACTIVATE. Only a real threshold-crossing drag
                // retains the window that was foreground at press time.
                if(window&&!dragged&&window->internalWinId())SetForegroundWindow(reinterpret_cast<HWND>(window->internalWinId()));}
        }else if(event->type()==QEvent::Hide&&object==m_window)clear();
        return false;
    }
private:
    static LRESULT CALLBACK activationHook(int code,WPARAM parameter,LPARAM value){
        auto *owner=s_activationOwner;
        if(code==HCBT_ACTIVATE&&owner&&owner->ownsNativeWindow(reinterpret_cast<HWND>(parameter)))return 1;
        return CallNextHookEx(owner?owner->m_activationHook:nullptr,code,parameter,value);
    }
    bool ownsNativeWindow(HWND handle)const{
        if(!m_native.window||!handle)return false;
        for(auto current=handle;current;current=GetWindow(current,GW_OWNER))if(current==m_native.window)return true;
        return false;
    }
    void installActivationGuard(){
        if(m_activationHook)return;
        s_activationOwner=this;m_activationHook=SetWindowsHookExW(WH_CBT,activationHook,nullptr,GetCurrentThreadId());
        if(!m_activationHook&&s_activationOwner==this)s_activationOwner=nullptr;
    }
    void retireActivationGuard(){
        if(m_activationHook){UnhookWindowsHookEx(m_activationHook);m_activationHook=nullptr;}
        if(s_activationOwner==this)s_activationOwner=nullptr;
    }
    static void retireNative(const NativeSession &session){
        if(!session.window||!IsWindow(session.window))return;
        const auto capture=GetCapture();if(capture&&(capture==session.window||IsChild(session.window,capture)))ReleaseCapture();
        if(GetForegroundWindow()==session.window&&session.foreground&&IsWindow(session.foreground))SetForegroundWindow(session.foreground);
    }
    void clear(bool retire=true){retireActivationGuard();if(retire)retireNative(m_native);m_native={};m_view.clear();m_window.clear();m_foreground=nullptr;m_dragging=false;}
    QList<QPointer<QAbstractItemView>> m_views;
    QPointer<QAbstractItemView> m_view;QPointer<QWidget> m_window;HWND m_foreground=nullptr;QPoint m_press;bool m_dragging=false;NativeSession m_native;HHOOK m_activationHook=nullptr;
    inline static thread_local InactiveDragActivation *s_activationOwner=nullptr;
};
QPointer<InactiveDragActivation> inactiveDragActivation;
#endif
struct ActiveDrag {
    QPointer<QObject> source;
    bool retireSource=false;
};
thread_local ActiveDrag *activeDrag=nullptr;
class PayloadLease {
public:
    virtual ~PayloadLease()=default;
    virtual std::shared_ptr<void> lease()const=0;
};
class Files final:public QMimeData,public PayloadLease {
public:
    std::shared_ptr<void> owner;
    std::shared_ptr<void> lease()const override{return owner;}
};
class FilePromise final:public QMimeData,public PayloadLease {
public:
    QPointer<QObject> owner;
    QStringList types;
    FileDragSource::Prepare prepare;
    mutable std::unique_ptr<QMimeData> payload;
    mutable bool attempted=false;
    QStringList formats()const override{return types;}
    std::shared_ptr<void> lease()const override{return FileDragSource::lease(payload.get());}
protected:
    QVariant retrieveData(const QString &format,QMetaType requested)const override{
        if(!types.contains(format))return {};
        if(!payload&&!attempted&&owner){
            attempted=true;
            struct Pending {bool done=false;std::unique_ptr<QMimeData> payload;QPointer<QEventLoop> loop;};
            auto pending=std::make_shared<Pending>();QEventLoop loop;pending->loop=&loop;
            const auto retired=QObject::connect(owner,&QObject::destroyed,&loop,&QEventLoop::quit);
            prepare([pending](QMimeData *data){pending->payload.reset(data);pending->done=true;if(pending->loop)pending->loop->quit();});
            // The native GetData contract is synchronous. Only its delayed
            // rendering transaction waits; extraction remains a worker job.
            // Lifetime retirement releases the wait without accessing the view.
            if(!pending->done&&owner)loop.exec();
            QObject::disconnect(retired);pending->loop.clear();payload=std::move(pending->payload);
        }
        if(!payload)return {};
        if(format=="text/uri-list"&&requested.id()==QMetaType::QVariantList){
            QVariantList values;for(const auto &url:payload->urls())values.append(url);return values;
        }
        if(format=="text/uri-list"&&requested.id()==QMetaType::QUrl)return payload->urls().value(0);
        return payload->data(format);
    }
};
}
void FileDragSource::watchInactiveDrag(QAbstractItemView *view){
#ifdef Q_OS_WIN
    if(!inactiveDragActivation)inactiveDragActivation=new InactiveDragActivation(qApp);if(view)inactiveDragActivation->watch(view);
#else
    Q_UNUSED(view);
#endif
}
FileDragDwell::FileDragDwell(QObject *context,std::function<void()> activate){
    m_deadline.setSingleShot(true);
    m_deadline.setTimerType(Qt::PreciseTimer);
    m_deadline.setInterval(500);
    QObject::connect(&m_deadline,&QTimer::timeout,context,std::move(activate));
}
QMimeData *FileDragSource::promise(QObject *lifetime,QStringList formats,Prepare prepare){
    auto *data=new FilePromise;data->owner=lifetime;data->types=std::move(formats);data->prepare=std::move(prepare);return data;
}
QMimeData *FileDragSource::files(const QList<QUrl> &urls,std::shared_ptr<void> lease){
    auto *data=new Files;data->owner=std::move(lease);data->setUrls(urls);return data;
}
std::shared_ptr<void> FileDragSource::lease(const QMimeData *data){
    const auto *payload=dynamic_cast<const PayloadLease *>(data);return payload?payload->lease():std::shared_ptr<void>();
}
QDrag *FileDragSource::createNativeDrag(QObject *owner,QMimeData *data,const QPixmap &preview,const QPoint &hotSpot){
    auto *drag=new QDrag(owner);drag->setMimeData(data);drag->setPixmap(preview);drag->setHotSpot(hotSpot);return drag;
}
QWidget *FileDragSource::createPointerPreview(QWidget *owner,const QPixmap &preview,const QPoint &globalPosition){
    if(!owner||preview.isNull())return nullptr;
    auto *label=new QLabel(owner,Qt::ToolTip);label->setObjectName("sharedFileDragPreview");
    PopupSurface::prepare(label,PopupSurface::Input::Passive);label->setFocusPolicy(Qt::NoFocus);
    label->setPixmap(preview);label->setFixedSize(preview.deviceIndependentSize().toSize());
    if(!preview.mask().isNull())PopupSurface::clipRegionWithoutCompositor(label,QRegion(preview.mask()));
    label->move(globalPosition);label->show();return label;
}
Qt::DropAction FileDragSource::executeNativeDrag(QDrag *drag,Qt::DropActions actions,Qt::DropAction preferred){
    if(!drag)return Qt::IgnoreAction;const QPointer<QDrag> lifetime=drag;
    Qt::DropAction result=Qt::IgnoreAction;
    runNativeDrag(drag->source(),[&]{result=drag->exec(actions,preferred);});
    if(lifetime)lifetime->deleteLater();return result;
}
void FileDragSource::runNativeDrag(QObject *source,const std::function<void()> &execute){
    auto *widget=qobject_cast<QWidget *>(source);const QPointer<QWidget> window=widget?widget->window():nullptr;
#ifdef Q_OS_WIN
    const auto inactiveSession=inactiveDragActivation&&window?inactiveDragActivation->beginNativeDrag(window):InactiveDragActivation::NativeSession{};
#endif
    ActiveDrag session{source};
    {
      const QScopedValueRollback<ActiveDrag *> route(activeDrag,&session);
      if(auto *view=qobject_cast<QAbstractItemView *>(source))SelectionBand::retireForNativeDrag(view);
      execute();
    }
#ifdef Q_OS_WIN
    if(inactiveDragActivation)inactiveDragActivation->endNativeDrag(inactiveSession);
#endif
    if(session.retireSource&&session.source)session.source->deleteLater();
    // The platform owned the pointer during the nested native drag loop.
    // Re-admit its final position once, through the shared hover owner.
    if(window
#ifdef Q_OS_WIN
       &&!inactiveSession.window
#endif
    )PopupSurface::reconcileContentHover(window,QCursor::pos());
}
bool FileDragSource::isNativeDragSource(const QWidget *view){
    return activeDrag&&activeDrag->source==view;
}
bool FileDragSource::retireViewAfterDrag(QWidget *view){
    if(!activeDrag||activeDrag->source!=view)return false;
    activeDrag->retireSource=true;
    view->hide();
    return true;
}
