#include "file_manager_takeover.h"
#include "background_process.h"
#include "file_locations.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTimer>
#include <algorithm>
#include <optional>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
QPointer<FileManagerTakeover> active;
constexpr qsizetype frameLimit=1024*1024;
#ifdef Q_OS_WIN
constexpr auto visibilityProperty=L"CRoundedFrame.Takeover.VisibilityLease";
constexpr auto hideProperty=L"CRoundedFrame.Takeover.HideRequested";
quintptr nextVisibilityToken=0;
struct ShowTarget {
    HWND window;
    quintptr token;
    unsigned visibleShows=0,hidePosted=0;
    DWORD firstShowTick=0,lastShowTick=0;
    std::optional<DWORD> guiAdmissionTick,guiPaintTick,firstHideTick;
};
thread_local QHash<HWINEVENTHOOK,ShowTarget> showTargets;
HWINEVENTHOOK showHook(const QVariantMap &lease){
    return reinterpret_cast<HWINEVENTHOOK>(quintptr(lease.value("showHook").toULongLong()));
}
QString showOffset(const ShowTarget &target,DWORD eventTick,std::optional<DWORD> reference){
    if(!target.visibleShows||!reference)return QStringLiteral("n/a");
    // The event and GetTickCount share the Win32 tick clock. Both marks are
    // within a short lease, so signed subtraction also handles tick wrap.
    return QString::number(qint32(quint32(eventTick-*reference)));
}
void CALLBACK leasedWindowVisibility(HWINEVENTHOOK hook,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD eventTick){
    if(object!=OBJID_WINDOW||child!=CHILDID_SELF)return;
    auto target=showTargets.find(hook);
    if(target==showTargets.end()||target->window!=window||
       quintptr(GetPropW(window,visibilityProperty))!=target->token||
       quintptr(GetPropW(window,hideProperty))!=target->token)return;
    if(event==EVENT_OBJECT_HIDE){
        if(!target->firstHideTick)target->firstHideTick=eventTick;
        return;
    }
    if(event!=EVENT_OBJECT_SHOW||!IsWindowVisible(window))return;
    if(!target->visibleShows)target->firstShowTick=eventTick;
    target->lastShowTick=eventTick;
    ++target->visibleShows;
    if(ShowWindowAsync(window,SW_HIDE))++target->hidePosted;
}
#endif
}
FileManagerTakeover::KeyDecision FileManagerTakeover::keyDecision(unsigned key,bool down,bool windows,bool shift,bool control,bool alt,bool &taken){
    if(key!='E')return KeyDecision::Pass;
    if(!down)return std::exchange(taken,false)?KeyDecision::Swallow:KeyDecision::Pass;
    if(taken)return KeyDecision::Swallow;
    if(!windows||shift||control||alt)return KeyDecision::Pass;
    taken=true;return KeyDecision::Open;
}
bool FileManagerTakeover::sourceConcealed(quintptr native,quintptr token){
#ifdef Q_OS_WIN
    const auto window=reinterpret_cast<HWND>(native);
    return token&&IsWindow(window)&&!IsWindowVisible(window)&&quintptr(GetPropW(window,visibilityProperty))==token;
#else
    Q_UNUSED(native);Q_UNUSED(token);return false;
#endif
}
bool FileManagerTakeover::hidePreparedSource(quintptr native,quintptr token){
#ifdef Q_OS_WIN
    const auto window=reinterpret_cast<HWND>(native);
    if(!token||quintptr(GetPropW(window,visibilityProperty))!=token)return false;
    if(!SetPropW(window,hideProperty,reinterpret_cast<HANDLE>(token)))return false;
    if(quintptr(GetPropW(window,visibilityProperty))==token&&ShowWindowAsync(window,SW_HIDE))return true;
    if(quintptr(GetPropW(window,hideProperty))==token)RemovePropW(window,hideProperty);
#else
    Q_UNUSED(native);Q_UNUSED(token);
#endif
    return false;
}
bool FileManagerTakeover::admitLocation(const QString &path,bool filesystem,bool folder,bool stream){
    if(!filesystem||!folder||stream||path.isEmpty()||path.size()>32768||path.contains(QChar::Null))return false;
    auto normalized=path;normalized.replace('\\','/');
    if(normalized.startsWith("//?/")||normalized.startsWith("//./"))return false;
    const bool drive=normalized.size()>=3&&normalized[0].isLetter()&&normalized[0].unicode()<128&&normalized[1]==':'&&normalized[2]=='/';
    const auto parts=normalized.mid(2).split('/');
    const bool unc=normalized.startsWith("//")&&parts.size()>=2&&!parts[0].isEmpty()&&!parts[1].isEmpty();
    if(!drive&&!unc)return false;
    for(const auto &component:normalized.split('/')){
        if(component.endsWith(".zip",Qt::CaseInsensitive)||component.endsWith(".cab",Qt::CaseInsensitive))return false;
    }
    return true;
}
QStringList FileManagerTakeover::selectionFor(const QString &directory,const QStringList &paths,bool *valid){
    QStringList result;bool okay=paths.size()<=256;qsizetype bytes=0;
    for(const auto &path:paths){
        bytes+=path.size()*2;
        if(path.isEmpty()||!QDir::isAbsolutePath(path)||path.size()>32768||path.contains(QChar::Null)||bytes>256*1024||
           !FileManagerIntegration::sameDirectory(QFileInfo(path).absolutePath(),directory)){okay=false;break;}
        if(std::none_of(result.cbegin(),result.cend(),[&](const QString &existing){return FileManagerIntegration::sameDirectory(existing,path);}))result.append(path);
    }
    if(valid)*valid=okay;return okay?result:QStringList{};
}
FileManagerTakeover::FileManagerTakeover(QObject *parent,Open open)
    :FileManagerTakeover(parent,std::move(open),QCoreApplication::applicationFilePath(),"--file-manager-takeover-host",&FileManagerIntegration::enabled){}
FileManagerTakeover::FileManagerTakeover(QObject *parent,Open open,QString program,QString hostArgument,std::function<bool()> ownsRegistration)
    :QObject(parent),m_open(std::move(open)),m_program(std::move(program)),m_hostArgument(std::move(hostArgument)),m_ownsRegistration(std::move(ownsRegistration)){
    connect(FileManagerIntegration::notifier(),&FileManagerIntegration::Notifier::enabledChanged,this,&FileManagerTakeover::synchronize);
    connect(qApp,&QCoreApplication::aboutToQuit,this,&FileManagerTakeover::stop);
}
FileManagerTakeover::~FileManagerTakeover(){stop();}
void FileManagerTakeover::synchronize(bool enabled){
#ifdef Q_OS_WIN
    if(!enabled){stop();m_restartWindow.invalidate();m_restarts=0;return;}if(m_process)return;
    if(active&&active!=this)return;active=this;++m_generation;
    auto *process=new QProcess(qApp);m_process=process;BackgroundProcess::prepare(*process);
    connect(process,&QProcess::finished,process,&QObject::deleteLater);
    connect(process,&QProcess::finished,this,[this,process](int code,QProcess::ExitStatus status){
        if(m_process!=process)return;qWarning("file-manager-takeover stage=host-exit code=%d status=%d",code,int(status));recoverHost();
    });
    connect(process,&QProcess::errorOccurred,this,[this,process](QProcess::ProcessError error){if(m_process==process&&error==QProcess::FailedToStart){qWarning("file-manager-takeover stage=host-start result=failed");recoverHost();}});
    connect(process,&QProcess::readyReadStandardOutput,this,&FileManagerTakeover::receive);
    connect(process,&QProcess::readyReadStandardError,process,[process]{process->readAllStandardError();});
    process->setReadChannel(QProcess::StandardOutput);
    process->start(m_program,{m_hostArgument});
#else
    Q_UNUSED(enabled);
#endif
}
void FileManagerTakeover::recoverHost(){
    stop();
    if(!m_restartWindow.isValid()||m_restartWindow.elapsed()>=60000){m_restartWindow.start();m_restarts=0;}
    if(m_restarts>=3){qWarning("file-manager-takeover stage=host-recovery result=retry-limit");return;}
    const auto generation=m_generation;
    const int attempt=++m_restarts;
    QTimer::singleShot(250*attempt,this,[this,generation,attempt]{
        if(generation!=m_generation||m_process||!m_ownsRegistration())return;
        qInfo("file-manager-takeover stage=host-recovery attempt=%d",attempt);
        synchronize(true);
    });
}
void FileManagerTakeover::stop(){
    const auto leases=m_visibility.keys();for(const auto &id:leases)retireVisibility(id);
    ++m_generation;m_ready=false;if(active==this)active.clear();
    const auto requests=std::exchange(m_requests,{});for(const auto &request:requests)if(request)delete request.data();
    const auto bypasses=std::exchange(m_bypasses,{});for(const auto &done:bypasses)if(done)done(false);
    auto process=m_process;m_process.clear();m_output.clear();
    qInfo("file-manager-takeover stage=stop result=cancelled");if(!process)return;
    disconnect(process,nullptr,this,nullptr);process->closeWriteChannel();
    // Parent-owned leases restore hidden Explorer windows before host retirement.
    BackgroundProcess::retire(*process,0);if(process->state()==QProcess::NotRunning)process->deleteLater();
}
void FileManagerTakeover::retireVisibility(const QString &id,bool closed){
#ifdef Q_OS_WIN
    if(closed){const auto lease=m_visibility.value(id);const auto window=reinterpret_cast<HWND>(quintptr(lease.value("window").toULongLong()));
        if(IsWindow(window)&&quintptr(GetPropW(window,visibilityProperty))==quintptr(lease.value("token").toULongLong())){
            m_visibility[id].insert("closing",true);
            qInfo("file-manager-takeover id=%s stage=visibility-retire result=awaiting-native-destroy",qPrintable(id));return;
        }
    }
#endif
    const auto lease=m_visibility.take(id);if(lease.isEmpty())return;
    if(!closed){auto request=m_requests.take(id);if(request)delete request.data();}
#ifdef Q_OS_WIN
    const auto window=reinterpret_cast<HWND>(quintptr(lease.value("window").toULongLong()));DWORD pid=0;
    const auto thread=GetWindowThreadProcessId(window,&pid);
    const auto token=quintptr(lease.value("token").toULongLong());
    const auto hook=showHook(lease);
    if(hook){
        const auto target=showTargets.take(hook);
        UnhookWinEvent(hook);
        qInfo("file-manager-takeover id=%s stage=show-watch-summary visible-shows=%u hide-posted=%u hide-failed=%u first-show-minus-admit-ms=%s last-show-minus-admit-ms=%s first-show-minus-paint-ms=%s last-show-minus-paint-ms=%s",
              qPrintable(id),target.visibleShows,target.hidePosted,target.visibleShows-target.hidePosted,
              qPrintable(showOffset(target,target.firstShowTick,target.guiAdmissionTick)),
              qPrintable(showOffset(target,target.lastShowTick,target.guiAdmissionTick)),
              qPrintable(showOffset(target,target.firstShowTick,target.guiPaintTick)),
              qPrintable(showOffset(target,target.lastShowTick,target.guiPaintTick)));
        const auto hideOffset=target.firstHideTick&&target.guiAdmissionTick
            ?QString::number(qint32(quint32(*target.firstHideTick-*target.guiAdmissionTick))):QStringLiteral("n/a");
        qInfo("file-manager-takeover id=%s stage=native-hide-event seen=%d first-hide-minus-admit-ms=%s",
              qPrintable(id),int(target.firstHideTick.has_value()),qPrintable(hideOffset));
    }
    const char *outcome=IsWindow(window)?"lease-no-longer-owned":"window-gone";
    if(IsWindow(window)&&pid==lease.value("pid").toUInt()&&thread==lease.value("thread").toUInt()&&
        quintptr(GetPropW(window,visibilityProperty))==token){
        RemovePropW(window,visibilityProperty);
        const bool hideRequested=quintptr(GetPropW(window,hideProperty))==token;
        if(hideRequested)RemovePropW(window,hideProperty);
        outcome="unused-lease";
        if(!closed&&hideRequested)outcome=ShowWindowAsync(window,SW_SHOWNA)?"restore-posted":"restore-failed";
    }
    qInfo("file-manager-takeover id=%s stage=visibility-retire result=%s",qPrintable(id),outcome);
#else
    Q_UNUSED(closed);
#endif
}
void FileManagerTakeover::send(const QVariantMap &row){
    if(!m_process||m_process->state()!=QProcess::Running)return;
    const auto frame=QJsonDocument::fromVariant(row).toJson(QJsonDocument::Compact)+'\n';
    if(frame.size()>frameLimit||m_process->bytesToWrite()>frameLimit){stop();return;}
    m_process->write(frame);
}
void FileManagerTakeover::receive(){
    if(!m_process)return;acceptFrame(m_process->readAllStandardOutput());
}
void FileManagerTakeover::acceptFrame(const QByteArray &frame){
    m_output+=frame;
    if(m_output.size()>frameLimit){qWarning("file-manager-takeover stage=ipc result=oversize");stop();return;}
    while(m_output.contains('\n')){
        const auto end=m_output.indexOf('\n');const auto bytes=m_output.left(end);m_output.remove(0,end+1);
        const auto document=QJsonDocument::fromJson(bytes);if(!document.isObject()){stop();return;}
        const auto row=document.object().toVariantMap();const auto operation=row.value("operation").toString(),id=row.value("id").toString();
        if(operation=="ready"){m_ready=row.value("ok").toBool();qInfo("file-manager-takeover stage=ready result=%d",m_ready);if(!m_ready){recoverHost();return;}continue;}
        if(operation=="diagnostic"){
            qInfo("file-manager-takeover id=%s stage=%s result=%s source=%s selection=%d elapsed-ms=%lld native=%lld",
                qPrintable(id.left(64)),qPrintable(row.value("stage").toString().left(48)),qPrintable(row.value("result").toString().left(64)),
                qPrintable(row.value("source").toString().left(32)),row.value("selection").toInt(),row.value("elapsed").toLongLong(),row.value("native").toLongLong());continue;
        }
        if(operation=="bypass-ready"){auto done=m_bypasses.take(id);const QPointer<FileManagerTakeover> guard=this;if(done)done(row.value("ok").toBool());if(!guard)return;continue;}
        if(operation=="prepare-visibility"||operation=="conceal"){
            const bool prepare=operation=="prepare-visibility";
            bool okay=false;
#ifdef Q_OS_WIN
            const auto window=reinterpret_cast<HWND>(quintptr(row.value("window").toString().toULongLong()));DWORD pid=0;
            const auto thread=GetWindowThreadProcessId(window,&pid);wchar_t name[64]{};
            okay=!id.isEmpty()&&id.size()<=64&&m_visibility.size()<8&&!m_visibility.contains(id)&&IsWindow(window)&&
                pid==row.value("pid").toUInt()&&thread==row.value("thread").toUInt()&&GetClassNameW(window,name,64)&&wcscmp(name,L"CabinetWClass")==0;
            if(okay&&GetPropW(window,visibilityProperty))okay=false;
            const auto token=++nextVisibilityToken;
            if(okay)okay=SetPropW(window,visibilityProperty,reinterpret_cast<HANDLE>(token))!=FALSE;
            if(okay){m_visibility.insert(id,{{"window",QString::number(quintptr(window))},{"pid",quint32(pid)},{"thread",quint32(thread)},{"token",QString::number(token)}});okay=prepare||hidePreparedSource(quintptr(window),token);
                if(!okay)retireVisibility(id);
                else {
                    const auto hook=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_HIDE,nullptr,leasedWindowVisibility,pid,thread,WINEVENT_OUTOFCONTEXT);
                    if(hook){showTargets.insert(hook,{window,token});m_visibility[id].insert("showHook",qulonglong(quintptr(hook)));}
                    else qWarning("file-manager-takeover id=%s stage=show-watch result=unavailable",qPrintable(id));
                    const auto generation=m_generation;QTimer::singleShot(6000,this,[this,id,generation]{if(generation==m_generation&&m_visibility.contains(id)){retireVisibility(id);send({{"operation","answer"},{"id",id},{"ok",false}});}});
                }
            }
#endif
            qInfo("file-manager-takeover id=%s stage=%s result=%d",qPrintable(id),prepare?"prepare-visibility":"conceal",okay);
            send({{"operation",prepare?"visibility-prepared":"concealed"},{"id",id},{"ok",okay},{"token",m_visibility.value(id).value("token")}});continue;
        }
        if(operation=="visibility-release"){retireVisibility(id,row.value("closed").toBool());continue;}
        if(operation=="retire"){
            // Successful Quit is asynchronous. Request retirement is not a
            // cancellation of its native-destruction lease: restoring here
            // exposes Explorer again beside the already-presented CRF window.
            if(!m_visibility.value(id).value("closing").toBool())retireVisibility(id);
            auto request=m_requests.take(id);if(request)delete request.data();continue;
        }
        if(operation!="open"||id.isEmpty()||id.size()>64||m_requests.contains(id)||m_requests.size()>=8)continue;
        FileManagerIntegration::BrowseIntent intent;intent.requested=true;intent.directory=row.value("directory").toString();
        const auto object=document.object();bool typed=object.value("directory").isString()&&object.value("selection").isArray();
        QStringList paths;for(const auto &entry:object.value("selection").toArray()){if(!entry.isString()){typed=false;break;}paths.append(entry.toString());}
        bool valid=false;intent.selection=selectionFor(intent.directory,paths,&valid);valid=valid&&typed;
        const bool hotkey=row.value("source")=="win-e"&&intent.directory.isEmpty()&&intent.selection.isEmpty();
        if(!valid||(!hotkey&&!admitLocation(intent.directory,true,true,false))||!m_open){send({{"operation","answer"},{"id",id},{"ok",false}});continue;}
        // The HWND can become visible again between the STA's check and the
        // GUI event turn. Preserve Explorer instead of opening a second window.
        if(m_process&&!hotkey){
            const auto lease=m_visibility.value(id);
            if(!sourceConcealed(quintptr(lease.value("window").toULongLong()),quintptr(lease.value("token").toULongLong()))){
                qInfo("file-manager-takeover id=%s stage=gui-admission result=source-not-concealed",qPrintable(id));
                send({{"operation","answer"},{"id",id},{"ok",false}});continue;
            }
        }
        auto *request=new QObject(this);m_requests.insert(id,request);const auto generation=m_generation;const QPointer<FileManagerTakeover> guard=this;
        QTimer::singleShot(2200,request,[guard,id,generation,request=QPointer<QObject>(request)]{
            if(!guard||!request||generation!=guard->m_generation||guard->m_requests.value(id)!=request)return;
            guard->m_requests.remove(id);request->deleteLater();guard->retireVisibility(id);
            qWarning("file-manager-takeover id=%s stage=gui-presented result=timeout",qPrintable(id));
            guard->send({{"operation","answer"},{"id",id},{"ok",false}});
        });
#ifdef Q_OS_WIN
        if(auto target=showTargets.find(showHook(m_visibility.value(id)));target!=showTargets.end())target->guiAdmissionTick=GetTickCount();
#endif
        qInfo("file-manager-takeover id=%s stage=gui-admit source=%s selection=%lld",qPrintable(id),hotkey?"win-e":"explorer",qlonglong(intent.selection.size()));
        const auto open=m_open;open(intent,request,[guard,id,generation,request=QPointer<QObject>(request)](bool okay){
            if(!guard||!request||generation!=guard->m_generation||guard->m_requests.value(id)!=request)return;
            guard->m_requests.remove(id);request->deleteLater();
#ifdef Q_OS_WIN
            if(okay){
                auto target=showTargets.find(showHook(guard->m_visibility.value(id)));
                if(target!=showTargets.end())target->guiPaintTick=GetTickCount();
            }
#endif
            qInfo("file-manager-takeover id=%s stage=gui-presented result=%d",qPrintable(id),okay);
            guard->send({{"operation","answer"},{"id",id},{"ok",okay}});
        });
        if(!guard)return;
    }
}
void FileManagerTakeover::bypass(const QString &directory,QObject *lifetime,Completion complete){
    if(!lifetime){if(complete)complete(false);return;}
    if(!active||!active->m_process){if(complete)complete(true);return;}
    auto *owner=active.data();if(!owner->m_ready||owner->m_bypasses.size()>=32){if(complete)complete(false);return;}
    const auto id=QString("b%1").arg(++owner->m_next);const QPointer<QObject> target=lifetime;
    owner->m_bypasses.insert(id,[target,complete=std::move(complete)](bool okay){if(target&&complete)complete(okay);});
    const QPointer<FileManagerTakeover> guard=owner;
    // A lost acknowledgment must fail the explicit launch, not hang it forever.
    QTimer::singleShot(1500,owner,[guard,id]{if(!guard)return;auto done=guard->m_bypasses.take(id);if(done)done(false);});
    owner->send({{"operation","bypass"},{"id",id},{"directory",directory}});
}
