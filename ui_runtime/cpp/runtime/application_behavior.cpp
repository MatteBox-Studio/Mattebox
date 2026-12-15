#include "application_behavior.h"
#include "desktop_shortcut_service.h"
#include "runtime_paths.h"
#include <QCoreApplication>
#include <QThread>
#include <memory>

namespace {constexpr auto closeKey="application/closeAction";}
ApplicationBehavior::ApplicationBehavior(QObject *parent,const QString &launcher,const QString &startupDirectory)
    :QObject(parent),m_launcher(launcher.isEmpty()?RuntimePaths::launchTarget(QCoreApplication::applicationFilePath()):launcher),m_startupDirectory(startupDirectory){
    auto settings=RuntimePaths::settings();
    const auto value=settings.value(closeKey,"ask").toString();
    m_close=value=="exit"?CloseAction::Exit:value=="tray"?CloseAction::Tray:CloseAction::Ask;
    m_autoState.insert("enabled",settings.value("application/autoStart",false));
}
ApplicationBehavior::~ApplicationBehavior(){if(m_worker)m_worker->wait();}
ApplicationBehavior *ApplicationBehavior::instance(){
    static QPointer<ApplicationBehavior> owner;
    if(!owner)owner=new ApplicationBehavior(QCoreApplication::instance());return owner;
}
bool ApplicationBehavior::setCloseAction(CloseAction action){
    if(action!=CloseAction::Ask&&action!=CloseAction::Exit&&action!=CloseAction::Tray)return false;
    auto settings=RuntimePaths::settings();
    if(action==m_close&&settings.contains(closeKey))return true;
    const auto previous=settings.value(closeKey);
    settings.setValue(closeKey,action==CloseAction::Exit?"exit":action==CloseAction::Tray?"tray":"ask");settings.sync();
    if(settings.status()!=QSettings::NoError){
        if(previous.isValid())settings.setValue(closeKey,previous);else settings.remove(closeKey);
        emit operationFinished(false,QString::fromUtf16(u"\u4fdd\u5b58\u5173\u95ed\u7a97\u53e3\u8bbe\u7f6e\u5931\u8d25"));return false;
    }
    m_close=action;emit closeActionChanged();return true;
}
void ApplicationBehavior::refreshAutoStart(){updateAutoStart(false,false);}
void ApplicationBehavior::setAutoStartEnabled(bool enabled){updateAutoStart(true,enabled);}
void ApplicationBehavior::updateAutoStart(bool apply,bool enabled){
    if(m_worker)return;
    const auto result=std::make_shared<QVariantMap>();const auto launcher=m_launcher,directory=m_startupDirectory;
    auto *worker=QThread::create([result,launcher,directory,apply,enabled]{
        const auto before=applicationAutoStartStatus(launcher,directory);
        *result=apply?setApplicationAutoStart(launcher,enabled,directory):before;
        if(apply&&result->value("ok").toBool()){
            auto settings=RuntimePaths::settings();const auto previous=settings.value("application/autoStart");
            settings.setValue("application/autoStart",result->value("enabled"));settings.sync();
            if(settings.status()!=QSettings::NoError){
                *result=setApplicationAutoStart(launcher,before.value("enabled").toBool(),directory);
                if(previous.isValid())settings.setValue("application/autoStart",previous);else settings.remove("application/autoStart");
                result->insert("ok",false);result->insert("error",QString::fromUtf16(u"\u65e0\u6cd5\u4fdd\u5b58\u81ea\u542f\u52a8\u8bbe\u7f6e\uff0c\u5df2\u5c1d\u8bd5\u6062\u590d\u539f\u72b6\u6001"));
            }
        }
    });
    m_worker=worker;worker->setParent(this);
    connect(worker,&QThread::finished,this,[this,worker,result,apply]{
        m_autoState=*result;m_worker.clear();worker->deleteLater();emit autoStartChanged();
        if(apply)emit operationFinished(result->value("ok").toBool(),result->value("ok").toBool()?
            QString::fromUtf16(u"\u81ea\u542f\u52a8\u8bbe\u7f6e\u5df2\u66f4\u65b0"):result->value("error").toString());
    },Qt::QueuedConnection);
    emit autoStartChanged();worker->start();
}
