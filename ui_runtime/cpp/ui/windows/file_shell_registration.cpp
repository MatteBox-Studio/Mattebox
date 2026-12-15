#include "file_shell_registration.h"
#include "../controls/file_browser.h"
#include "application_window_policy.h"
#include "../../windowing/frameless_window.h"
#include "../models/local_files.h"
#include "runtime/file_manager_integration.h"
#include "runtime/background_process.h"
#include "runtime/file_shell_commands.h"
#include "generated_application_info.h"
#include <QCoreApplication>
#include <QProcess>
#include <QDir>
#include <QEvent>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <utility>

FileShellRegistration::FileShellRegistration(FileBrowser *browser):QObject(browser),m_browser(browser){
    setObjectName("fileShellRegistration");browser->installEventFilter(this);if(browser->isVisible())synchronize();
}
FileShellRegistration::~FileShellRegistration(){stop();}
QStringList FileShellRegistration::mergeSelection(QStringList current,const QStringList &paths,unsigned flags){
    if(flags&4)current.clear();
    QSet<QString> identities;
    if(flags&1){
        for(const auto &existing:current)identities.insert(LocalFiles::pathIdentity(existing));
        for(const auto &path:paths){const auto identity=LocalFiles::pathIdentity(path);if(!identities.contains(identity)){identities.insert(identity);current.append(path);}}
    }else{
        for(const auto &path:paths)identities.insert(LocalFiles::pathIdentity(path));
        current.removeIf([&](const QString &existing){return identities.contains(LocalFiles::pathIdentity(existing));});
    }
    return current;
}
bool FileShellRegistration::eventFilter(QObject *,QEvent *event){
    if(event->type()==QEvent::Show||event->type()==QEvent::ParentChange)synchronize();
    else if(event->type()==QEvent::Hide&&!event->spontaneous()){disconnect(m_directoryBinding);m_directoryBinding={};stop();}
    return false;
}
void FileShellRegistration::stop(){
    const auto process=m_process;m_process.clear();m_output.clear();m_waiting=false;m_sent.clear();m_window=0;
    auto cookies=std::exchange(m_cookies,{});if(cookies.isEmpty()&&m_cookie>0)cookies.append(m_cookie);m_cookie=0;
    for(auto cookie:cookies)FileShellCommands::revokeWindowRegistration(cookie);
    if(!process)return;disconnect(process,nullptr,this,nullptr);
    if(process->state()==QProcess::NotRunning)process->deleteLater();
    else {
        // Killing is asynchronous. The process already owns a finished ->
        // deleteLater connection; deleting it in the same event turn leaves
        // a live same-product helper behind and triggers QProcess' warning.
        BackgroundProcess::retire(*process,0);
    }
}
void FileShellRegistration::synchronize(){
    m_desired=m_browser->directory();
    if(!m_browser->isVisible()){stop();return;}
    if(!m_directoryBinding)m_directoryBinding=connect(m_browser,&FileBrowser::directoryChanged,this,[this]{synchronize();});
    if(m_desired.isEmpty()){stop();return;}
    const auto window=quintptr(m_browser->window()->winId());if(m_process&&m_window!=window)stop();
    if(!m_process){
        m_window=window;auto *process=new QProcess(qApp);m_process=process;BackgroundProcess::prepare(*process);
        connect(process,&QProcess::finished,process,&QObject::deleteLater);
        connect(process,&QProcess::finished,this,[this,process]{if(m_process==process)stop();});
        connect(process,&QProcess::errorOccurred,this,[this,process](QProcess::ProcessError error){
            if(error==QProcess::FailedToStart){if(m_process==process)stop();qWarning("Native Shell registration helper failed to start");}
        });
        connect(process,&QProcess::readyReadStandardOutput,this,[this]{receive();});
        connect(process,&QProcess::readyReadStandardError,process,[process]{process->readAllStandardError();});
        connect(process,&QProcess::started,this,[this]{submit();});
        QString name=QString::fromLatin1(ApplicationInfo::product);
#ifdef Q_OS_WIN
        name+=".exe";
#endif
        process->start(QDir(QCoreApplication::applicationDirPath()).filePath(name),{"--file-shell-window-host"});
    }else submit();
}
void FileShellRegistration::submit(){
    if(!m_process||m_process->state()!=QProcess::Running||m_waiting||m_sent==m_desired)return;
    m_sent=m_desired;m_waiting=true;++m_generation;
    auto frame=QJsonDocument::fromVariant(QVariantMap{{"window",QString::number(m_window)},{"directory",m_sent},{"generation",QVariant::fromValue(m_generation)}}).toJson(QJsonDocument::Compact);frame+='\n';m_process->write(frame);
}
void FileShellRegistration::receive(){
    if(!m_process)return;m_output+=m_process->readAllStandardOutput();if(m_output.size()>1024*1024){m_process->kill();stop();return;}
    qsizetype end=0;while((end=m_output.indexOf('\n'))>=0){
        const auto bytes=m_output.left(end);m_output.remove(0,end+1);const auto json=QJsonDocument::fromJson(bytes);if(!json.isObject())continue;
        const auto row=json.object().toVariantMap();if(row.value("generation").toULongLong()!=m_generation)continue;
        const auto operation=row.value("operation").toString();
        if(operation=="ready"){
            if(row.value("ok").toBool()){
                m_cookie=row.value("cookie").toInt();m_cookies.clear();
                for(const auto &value:row.value("cookies").toList())if(value.toInt()>0&&m_cookies.size()<2)m_cookies.append(value.toInt());
            }
            else qWarning().noquote()<<"Native Shell registration failed:"<<row.value("error").toString();
            qInfo("shell-window-registration generation=%llu ready=%d",qulonglong(m_generation),row.value("ok").toBool());
            m_waiting=false;submit();continue;
        }
        if(LocalFiles::pathIdentity(row.value("directory").toString())!=LocalFiles::pathIdentity(m_browser->directory()))continue;
        if(operation=="selection"){
            const auto paths=row.value("paths").toStringList();if(paths.size()>4096)continue;const auto flags=row.value("flags").toUInt();
            qInfo("shell-window-selection generation=%llu count=%lld flags=%u",qulonglong(m_generation),qlonglong(paths.size()),flags);
            const auto selected=mergeSelection(m_browser->selectedIds(),paths,flags);
            m_browser->revealSelection(selected,bool(flags&8));
        }else if(operation=="activate"){
            ApplicationWindowPolicy::reveal(m_browser->window());
        }
    }
}
