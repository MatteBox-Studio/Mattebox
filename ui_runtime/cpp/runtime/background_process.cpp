#include "background_process.h"
#include <QProcess>
#include <QCoreApplication>
#include <QFileInfo>
#include <QFile>
#include <QDir>
#include "generated_application_info.h"
#include <QMutex>
#include <QMutexLocker>
#include <QVariant>
#include <algorithm>
#include <memory>
#include <vector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_UNIX)
#include <signal.h>
#include <unistd.h>
#endif

namespace {
struct ProductHelper { qint64 pid=0;quint64 created=0;bool supervisor=false; };
QMutex &helperMutex(){static QMutex mutex;return mutex;}
QList<ProductHelper> &productHelpers(){static QList<ProductHelper> helpers;return helpers;}
bool sameExecutable(const QString &left,const QString &right){
    const auto a=QFileInfo(left).absoluteFilePath();const auto b=QFileInfo(right).absoluteFilePath();
#ifdef Q_OS_WIN
    return a.compare(b,Qt::CaseInsensitive)==0;
#else
    return a==b;
#endif
}
quint64 processCreation(qint64 pid){
#ifdef Q_OS_WIN
    const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,DWORD(pid));if(!process)return 0;
    FILETIME created{},exited{},kernel{},user{};const bool ok=GetProcessTimes(process,&created,&exited,&kernel,&user);CloseHandle(process);
    return ok?(quint64(created.dwHighDateTime)<<32)|created.dwLowDateTime:0;
#elif defined(Q_OS_LINUX)
    QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));if(!stat.open(QIODevice::ReadOnly))return 0;
    const auto data=stat.readAll();const auto end=data.lastIndexOf(')');if(end<0)return 0;
    const auto fields=data.mid(end+2).split(' ');if(fields.size()<20)return 0;
    bool ok=false;const auto created=fields.at(19).toULongLong(&ok);return ok?created:0;
#else
    Q_UNUSED(pid)
    return 1;
#endif
}
bool liveProductHelper(const ProductHelper &helper){
#ifdef Q_OS_WIN
    const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,DWORD(helper.pid));if(!process)return false;
    DWORD code=0;FILETIME created{},exited{},kernel{},user{};
    const bool live=GetExitCodeProcess(process,&code)&&code==STILL_ACTIVE&&GetProcessTimes(process,&created,&exited,&kernel,&user)&&
        helper.created==((quint64(created.dwHighDateTime)<<32)|created.dwLowDateTime);CloseHandle(process);return live;
#elif defined(Q_OS_LINUX)
    return helper.pid>0&&helper.created!=0&&processCreation(helper.pid)==helper.created;
#else
    return helper.pid>0;
#endif
}
}

void BackgroundProcess::prepare(QProcess &process){
    if(process.property("backgroundProcessPrepared").toBool())return;
    process.setProperty("backgroundProcessPrepared",true);
    QObject::connect(&process,&QProcess::started,&process,[&process]{
        bool productHelper=sameExecutable(process.program(),QCoreApplication::applicationFilePath());
#ifdef Q_OS_LINUX
        if(!productHelper&&process.property("linuxShellSupervisor").toBool())
            productHelper=sameExecutable(process.program(),QDir(QCoreApplication::applicationDirPath()).filePath(
                QString::fromLatin1(ApplicationInfo::product)+QStringLiteral("-session")));
#endif
        if(!productHelper)return;
        const auto pid=process.processId();const auto created=processCreation(pid);if(pid<=0||!created)return;
        process.setProperty("backgroundProductHelperPid",pid);process.setProperty("backgroundProductHelperCreated",created);
        QMutexLocker lock(&helperMutex());auto &helpers=productHelpers();
        helpers.erase(std::remove_if(helpers.begin(),helpers.end(),[](const auto &entry){return !liveProductHelper(entry);}),helpers.end());
        if(std::none_of(helpers.cbegin(),helpers.cend(),[&](const auto &entry){return entry.pid==pid&&entry.created==created;}))helpers.append({pid,created,process.property("linuxShellSupervisor").toBool()});
    });
    QObject::connect(&process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),&process,[&process](int,QProcess::ExitStatus){
        const auto pid=process.property("backgroundProductHelperPid").toLongLong();const auto created=process.property("backgroundProductHelperCreated").toULongLong();
        QMutexLocker lock(&helperMutex());auto &helpers=productHelpers();
        helpers.erase(std::remove_if(helpers.begin(),helpers.end(),[&](const auto &entry){return entry.pid==pid&&entry.created==created;}),helpers.end());
    });
#ifdef Q_OS_WIN
    const auto previous=process.createProcessArgumentsModifier();
    process.setCreateProcessArgumentsModifier([previous](QProcess::CreateProcessArguments *arguments){
        if(previous)previous(arguments);
        arguments->flags|=CREATE_NO_WINDOW;
        if(arguments->startupInfo){
            arguments->startupInfo->dwFlags|=STARTF_USESHOWWINDOW|STARTF_FORCEOFFFEEDBACK;
            arguments->startupInfo->wShowWindow=SW_HIDE;
        }
    });
#endif
}
void BackgroundProcess::retire(QProcess &process,int waitMs){
    if(process.state()==QProcess::NotRunning){
#ifdef Q_OS_WIN
        // A finished helper can leave other processes inside its Job. Retire
        // the Job even when QProcess has already observed the leader exit.
        if(process.property("shellExtensionsPrepared").toBool()||
           process.property("shellInvocationPrepared").toBool()||
           process.property("nativeDialogPrepared").toBool())
            process.setCreateProcessArgumentsModifier({});
#endif
        return;
    }
#ifdef Q_OS_UNIX
    // Only helpers explicitly started in their own session own this group.
    // The unreaped QProcess pins the pid, so it cannot be reused here.
    const bool supervisor=process.property("linuxShellSupervisor").toBool();
    if(supervisor&&process.state()==QProcess::Starting&&waitMs>0)
        process.waitForStarted(qMin(waitMs,1000));
    if(supervisor&&process.state()==QProcess::Starting){
        if(!process.property("linuxShellCancelPending").toBool()){
            process.setProperty("linuxShellCancelPending",true);
            QObject::connect(&process,&QProcess::started,&process,[&process]{
                process.setProperty("linuxShellCancelPending",false);
                const auto startedPid=process.processId();if(startedPid>0)::kill(pid_t(startedPid),SIGTERM);
            },Qt::SingleShotConnection);
        }
        return;
    }
    const auto pid=process.processId();
    if(supervisor&&pid>0)
        ::kill(pid_t(pid),SIGTERM);
    else if(process.property("isolatedHelperSession").toBool()&&pid>0)
        ::kill(-pid_t(pid),SIGKILL);
    if(!supervisor || pid<=0)process.kill();
#else
    process.kill();
#endif
#ifdef Q_OS_WIN
    // Close the kill-on-close job immediately, not after waiting for a Shell
    // extension that may itself be stuck during process termination.
    process.setCreateProcessArgumentsModifier({});
#endif
    if(waitMs>0&&process.waitForFinished(waitMs))return;
    process.waitForFinished(waitMs>0?qMin(waitMs,1000):0);
}

namespace {
bool prepareExtended(QProcess &process,bool interactive,bool releaseLaunchedApplications=false){
    BackgroundProcess::prepare(process);
    const char *property=interactive?"nativeDialogPrepared":releaseLaunchedApplications?"shellInvocationPrepared":"shellExtensionsPrepared";
    if(process.property(property).toBool())return true;
#ifdef Q_OS_WIN
    struct Startup {
        STARTUPINFOEXW info{};
        std::vector<unsigned char> attributes;
        DWORD64 policy=PROCESS_CREATION_MITIGATION_POLICY_HIGH_ENTROPY_ASLR_ALWAYS_OFF;
        HANDLE job=nullptr;
        bool initialized=false;
        ~Startup(){if(initialized)DeleteProcThreadAttributeList(info.lpAttributeList);if(job)CloseHandle(job);}
    };
    auto startup=std::make_shared<Startup>();SIZE_T bytes=0;const DWORD attributeCount=interactive?1:2;
    InitializeProcThreadAttributeList(nullptr,attributeCount,0,&bytes);if(!bytes)return false;
    startup->attributes.resize(bytes);startup->info.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(startup->attributes.data());
    if(!InitializeProcThreadAttributeList(startup->info.lpAttributeList,attributeCount,0,&bytes))return false;
    startup->initialized=true;
    startup->job=CreateJobObjectW(nullptr,nullptr);if(!startup->job)return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(releaseLaunchedApplications)limits.BasicLimitInformation.LimitFlags|=JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
    if(!SetInformationJobObject(startup->job,JobObjectExtendedLimitInformation,&limits,sizeof(limits))||
       !UpdateProcThreadAttribute(startup->info.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_JOB_LIST,&startup->job,sizeof(startup->job),nullptr,nullptr))return false;
    if(!interactive&&!UpdateProcThreadAttribute(startup->info.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY,&startup->policy,sizeof(startup->policy),nullptr,nullptr))return false;
    const auto previous=process.createProcessArgumentsModifier();
    process.setCreateProcessArgumentsModifier([previous,startup,interactive](QProcess::CreateProcessArguments *arguments){
        if(previous)previous(arguments);
        // Keep ordinary ASLR/DEP. Only the isolated legacy-extension child uses
        // Explorer's non-high-entropy address range; never change the UI image.
        startup->info.StartupInfo=*arguments->startupInfo;startup->info.StartupInfo.cb=sizeof(STARTUPINFOEXW);
        if(interactive)startup->info.StartupInfo.wShowWindow=SW_SHOWNORMAL;
        arguments->startupInfo=&startup->info.StartupInfo;arguments->flags|=EXTENDED_STARTUPINFO_PRESENT;
    });
#elif defined(Q_OS_UNIX)
    // Commands that launch applications or show native dialogs must not take
    // their newly launched applications down when their helper is retired.
    if(!interactive&&!releaseLaunchedApplications){
        const auto previous=process.childProcessModifier();
        process.setChildProcessModifier([previous]{if(previous)previous();::setsid();});
        process.setProperty("isolatedHelperSession",true);
    }
#endif
    process.setProperty(property,true);return true;
}
}
bool BackgroundProcess::prepareShellExtensions(QProcess &process,bool releaseLaunchedApplications){return prepareExtended(process,false,releaseLaunchedApplications);}
bool BackgroundProcess::prepareNativeDialog(QProcess &process){return prepareExtended(process,true);}
QList<BackgroundProcess::HelperIdentity> BackgroundProcess::productHelperIdentities(){
    QMutexLocker lock(&helperMutex());auto &helpers=productHelpers();
    helpers.erase(std::remove_if(helpers.begin(),helpers.end(),[](const auto &entry){return !liveProductHelper(entry);}),helpers.end());
    QList<HelperIdentity> result;result.reserve(helpers.size());
    for(const auto &helper:helpers){
        result.append({helper.pid,helper.created});
#ifdef Q_OS_LINUX
        if(!helper.supervisor)continue;
        QFile children(QStringLiteral("/proc/%1/task/%1/children").arg(helper.pid));if(!children.open(QIODevice::ReadOnly))continue;
        const auto pids=children.readAll().split(' ');
        for(const auto &entry:pids){
            bool ok=false;const auto pid=entry.trimmed().toLongLong(&ok);if(!ok||pid<=0)continue;
            const auto created=processCreation(pid);if(!created)continue;
            QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));if(!stat.open(QIODevice::ReadOnly))continue;
            const auto data=stat.readAll();const auto end=data.lastIndexOf(')');if(end<0)continue;
            const auto fields=data.mid(end+2).split(' ');if(fields.size()<20||fields.at(1).toLongLong()!=helper.pid||fields.at(19).toULongLong()!=created)continue;
            const auto actual=QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).symLinkTarget();
            const auto product=QFileInfo(QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product))).canonicalFilePath();
            if(actual!=QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath()&&actual!=product)continue;
            if(!liveProductHelper(helper)||processCreation(pid)!=created)continue;
            result.append({pid,created});
        }
#endif
    }
    return result;
}
bool BackgroundProcess::productHelperIdentityLive(const HelperIdentity &identity){return identity.pid>0&&identity.created&&processCreation(identity.pid)==identity.created;}
QList<qint64> BackgroundProcess::productHelperProcessIds(){QList<qint64> result;for(const auto &identity:productHelperIdentities())result.append(identity.pid);return result;}
