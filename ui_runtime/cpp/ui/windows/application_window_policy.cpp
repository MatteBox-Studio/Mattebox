#include "application_window_policy.h"
#include "template_window.h"
#include "child_window_host.h"
#include "../controls/app_dialog.h"
#include "../controls/app_menu.h"
#include "../controls/app_toast.h"
#include "../theme/application_branding.h"
#include "../../runtime/application_behavior.h"
#include "../../windowing/title_bar.h"
#include <QSystemTrayIcon>
#include <QCloseEvent>
#include <QWindowStateChangeEvent>
#include <QAction>
#include <QCursor>
#include "../theme/theme.h"

namespace {
QString text(const char16_t *value){return QString::fromUtf16(value);}
// One bounded application-presentation transaction, with no page/cache owner.
class SavedStateShow final:public QObject {
    QPointer<TemplateWindow> m_window;bool m_finished=false;
public:
    explicit SavedStateShow(TemplateWindow *window):QObject(window),m_window(window){
        window->installEventFilter(this);
    }
    bool pending()const{return !m_finished;}
    void finish(){
        if(m_finished)return;m_finished=true;
        if(m_window)m_window->removeEventFilter(this);
        deleteLater();
    }
    void start(){
        m_window->prepareSavedPresentationGeometry();
        const QPointer<SavedStateShow> guard(this);
        m_window->whenPresentationPrepared([guard]{
            if(!guard||!guard->pending()||!guard->m_window)return;
            auto *window=guard->m_window.data();guard->finish();
            window->FramelessWindow::showSavedState();
            window->requestPresentationFrame();
        });
    }
protected:
    bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Hide)finish();return false;}
};
void cancelSavedStateShow(TemplateWindow *window){
    for(auto *object:window->children())if(auto *request=dynamic_cast<SavedStateShow *>(object);request&&request->pending())request->finish();
}
}
void ApplicationWindowPolicy::showSavedState(TemplateWindow *window){
    if(!window)return;
    for(auto *object:window->children())if(auto *request=dynamic_cast<SavedStateShow *>(object)){
        if(request->pending())return;delete request;
    }
    (new SavedStateShow(window))->start();
}
ApplicationWindowPolicy::ApplicationWindowPolicy(TemplateWindow *window,ApplicationBehavior *behavior,std::function<bool(QSystemTrayIcon *)> publishTray)
    :QObject(window),m_window(window),m_behavior(behavior?behavior:ApplicationBehavior::instance()),m_publishTray(std::move(publishTray)){
    setObjectName("applicationWindowPolicy");window->setProperty("applicationCloseManaged",true);window->installEventFilter(this);
    connect(window,&FramelessWindow::windowCloseAccepted,this,[this]{
        if(m_exitCommitted)emit exitRequested();
    });
    if(!m_publishTray)m_publishTray=[](QSystemTrayIcon *tray){if(!QSystemTrayIcon::isSystemTrayAvailable())return false;tray->show();return tray->isVisible();};
    const auto synchronize=[this]{
        if(m_behavior->closeAction()==ApplicationBehavior::CloseAction::Tray)this->publishTray();
        else if(m_tray){m_tray->hide();m_trayPublished=false;}
    };
    connect(m_behavior,&ApplicationBehavior::closeActionChanged,this,synchronize);synchronize();
}
ApplicationWindowPolicy::~ApplicationWindowPolicy(){
    delete m_prompt.data();
    if(m_tray)delete m_tray->contextMenu();
    if(m_window)m_window->setProperty("applicationCloseManaged",false);
}
void ApplicationWindowPolicy::reveal(QWidget *window){
    if(!window)return;
    if(auto *policy=window->findChild<ApplicationWindowPolicy *>(QString(),Qt::FindDirectChildrenOnly)){
        policy->restore();
        return;
    }
    if(auto *frame=qobject_cast<FramelessWindow *>(window)){
        frame->restoreFromMinimized();
        if(!frame->isVisible())frame->showSavedState();
    }else window->show();
    window->raise();
    window->activateWindow();
}
void ApplicationWindowPolicy::restore(){
    if(!m_window||m_restoring)return;
    cancelSavedStateShow(m_window);
    m_restoring=true;
    const bool trace=Theme::frameDiagnosticsEnabled();QElapsedTimer clock;if(trace)clock.start();
    const auto generation=++m_restoreGeneration;const QPointer<ApplicationWindowPolicy> guard(this);
    m_window->whenPresentationPrepared([guard,generation,trace,clock]{
        if(!guard||generation!=guard->m_restoreGeneration)return;
        if(!guard->m_window||guard->m_exitCommitted){guard->m_restoring=false;return;}
        const qint64 prepared=trace?clock.nsecsElapsed():0;
        const bool restoringMinimized=guard->m_window->isMinimized();
        guard->m_mappingRestore=true;
        guard->m_window->restoreFromMinimized();
        if(!guard->m_window->isVisible())guard->m_window->showPreparedFromTray();
        guard->m_mappingRestore=false;
        guard->m_window->titleBar()->resetTransientState();
        if(restoringMinimized&&guard->m_window->nativeSystemBorder()&&guard->m_window->updatesEnabled())
            guard->m_window->repaint();
        guard->m_window->raise();guard->m_window->activateWindow();guard->m_restoring=false;
        guard->m_window->requestPresentationFrame();
        if(trace)qInfo().nospace()<<"restore-stages prepare_ms="<<prepared/1.e6
            <<" map_activate_ms="<<(clock.nsecsElapsed()-prepared)/1.e6<<" total_ms="<<clock.nsecsElapsed()/1.e6;
    });
}
void ApplicationWindowPolicy::suspendPresentation(){
    // Native state notifications can be nested or superseded in one dispatch.
    // Retire after the native transition returns, never inside its widget walk.
    ++m_restoreGeneration;m_restoring=false;
    m_window->setUpdatesEnabled(true);
    m_suspensionGeneration=m_restoreGeneration;
    if(m_suspensionQueued)return;
    m_suspensionQueued=true;
    QMetaObject::invokeMethod(this,[this]{
        m_suspensionQueued=false;
        if(!m_window||m_suspensionGeneration!=m_restoreGeneration||!m_window->isMinimized())return;
        m_window->setPresentationActive(false);
    },Qt::QueuedConnection);
}
void ApplicationWindowPolicy::requestExit(){
    if(!m_window||m_exitCommitted)return;
    m_forceExit=true;m_window->close();m_forceExit=false;
}
void ApplicationWindowPolicy::prompt(){
    if(m_prompt&&m_prompt->isVisible()){m_prompt->raise();m_prompt->setFocus();return;}
    m_prompt=AppDialog::choice(m_window,text(u"\u5173\u95ed\u7a97\u53e3"),text(u"\u8bf7\u9009\u62e9\u5173\u95ed\u7a97\u53e3\u540e\u7684\u64cd\u4f5c\u3002"),
        text(u"\u9000\u51fa\u7a0b\u5e8f"),[this]{if(m_behavior->setCloseAction(ApplicationBehavior::CloseAction::Exit))requestExit();},
        text(u"\u6700\u5c0f\u5316\u5230\u6258\u76d8"),[this]{if(m_behavior->setCloseAction(ApplicationBehavior::CloseAction::Tray))minimize();},true);
}
void ApplicationWindowPolicy::minimize(){
    if(!m_window||!ChildWindowHost::forOwner(m_window)->closeChildren())return;
    if(publishTray()){
        m_window->rememberPlacement();
        m_window->hideToTray();
        if(m_window&&!m_window->isVisible())m_window->setPresentationActive(false);
        return;
    }
    m_window->showMinimized();
    AppToast::show(m_window,text(u"\u6258\u76d8\u4e0d\u53ef\u7528\uff0c\u5df2\u6700\u5c0f\u5316\u5230\u4efb\u52a1\u680f"),AppToast::Level::Warning);
}
bool ApplicationWindowPolicy::publishTray(){
    if(!m_window||m_exitCommitted)return false;
    if(m_trayPublished)return true;
    if(!m_tray){
        m_tray=new QSystemTrayIcon(ApplicationBranding::icon(),this);m_tray->setToolTip(m_window->windowTitle());
        auto *menu=new AppMenu(m_window);menu->setObjectName("applicationTrayMenu");m_tray->setContextMenu(menu);
        menu->setScreenAnchor([]{return QCursor::pos();});
        auto *show=menu->addAction(text(u"\u663e\u793a\u4e3b\u7a97\u53e3"),this,&ApplicationWindowPolicy::restore);show->setObjectName("trayRestore");
        auto *quit=menu->addAction(text(u"\u9000\u51fa\u7a0b\u5e8f"),this,&ApplicationWindowPolicy::requestExit);quit->setObjectName("trayExit");
        connect(m_tray,&QSystemTrayIcon::activated,this,[this](QSystemTrayIcon::ActivationReason reason){if(reason==QSystemTrayIcon::Trigger||reason==QSystemTrayIcon::DoubleClick)restore();});
    }
    m_trayPublished=m_publishTray(m_tray);return m_trayPublished;
}
bool ApplicationWindowPolicy::eventFilter(QObject *object,QEvent *event){
    if(object!=m_window)return QObject::eventFilter(object,event);
    if(event->type()==QEvent::WindowStateChange){
        if(m_mappingRestore)return QObject::eventFilter(object,event);
        if(m_window->isMinimized())suspendPresentation();
        else if(!m_restoring&&(static_cast<QWindowStateChangeEvent *>(event)->oldState()&Qt::WindowMinimized))restore();
    }else if(event->type()==QEvent::Show){
        if(m_exitPending){m_exitPending=false;++m_exitGeneration;const QPointer<ApplicationWindowPolicy> owner=this;if(m_cancelExitBarrier)m_cancelExitBarrier();if(!owner||!m_window)return true;}
        if(!m_window->isMinimized()&&!m_restoring)restore();
    }else if(event->type()==QEvent::Close){
        auto *close=static_cast<QCloseEvent *>(event);
        if(m_forceExit||m_behavior->closeAction()==ApplicationBehavior::CloseAction::Exit){
            if(!ChildWindowHost::forOwner(m_window)->closeChildren()){
                close->ignore();
                if(m_exitPrepared){
                    m_exitPrepared=false;++m_exitGeneration;const QPointer<ApplicationWindowPolicy> owner=this;
                    if(m_cancelExitBarrier)m_cancelExitBarrier();
                    if(owner&&m_window)m_window->show();
                }
                return true;
            }
            if(m_exitPending){close->ignore();return true;}
            if(!m_exitPrepared&&m_exitBarrier){
                m_exitPending=true;const auto generation=++m_exitGeneration;close->ignore();
                // The exit barrier keeps the process alive after the body is
                // unmapped. Retire the independently composed shadow before
                // that visibility transition; hideEvent is already too late
                // because DWM can present the body and shadow in two frames.
                if(!m_window->nativeSystemBorder()){
                    m_window->prepareSuspension();
                    m_window->hide();
                }
                const QPointer<ApplicationWindowPolicy> owner=this;
                m_exitBarrier([owner,generation]{if(owner)QMetaObject::invokeMethod(owner,[owner,generation]{if(!owner||!owner->m_exitPending||owner->m_exitGeneration!=generation)return;owner->m_exitPending=false;owner->m_exitPrepared=true;owner->requestExit();},Qt::QueuedConnection);});
                return true;
            }
            m_exitCommitted=true;
            return false;
        }
        close->ignore();
        if(m_behavior->closeAction()==ApplicationBehavior::CloseAction::Tray)minimize();else prompt();
        return true;
    }
    return QObject::eventFilter(object,event);
}
