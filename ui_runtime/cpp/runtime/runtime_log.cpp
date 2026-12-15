#include "runtime_log.h"
#include "imported/crash_diagnostics.h"
#include "imported/runtime_log_files.h"
#include "runtime_health_monitor.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMutex>
#include <QMutexLocker>
#include <QWaitCondition>
#include <QWidget>
#include <deque>
#include <utility>
#include <QRegularExpression>
#include <QThreadPool>
#include <QPointer>
#include <cstdio>
#include <QCoreApplication>
#include <QEvent>
#include <QObject>
#include <exception>
#include <cstdint>
#include <cstdlib>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <tlhelp32.h>
#else
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#endif

namespace {
QMutex mutex;
QString logPath,logDirectory;
#ifndef Q_OS_WIN
QByteArray nativeLogPath;
#endif
QtMessageHandler previous=nullptr;
bool active=false;
qint64 maintenanceDay=0;
qint64 runtimeLogDay=0;
QWaitCondition drained;
std::deque<QByteArray> records;
qsizetype pendingBytes=0;
quint64 droppedRecords=0;
bool writing=false;
constexpr qsizetype queueLimit=256*1024;
QThreadPool *logWorkers(){
    static QPointer<QThreadPool> pool;
    if(!pool){
        pool=new QThreadPool(qApp);pool->setMaxThreadCount(1);
        pool->setExpiryTimeout(1000);pool->setStackSize(256*1024);
        pool->setObjectName("runtimeLogWorker");
    }
    return pool;
}
bool safeLogDirectory(const QString &directory){
    for(auto path=QDir(directory).absolutePath();;){
        const QFileInfo info(path);if(info.isSymLink()||info.isJunction())return false;
        const auto parent=info.dir().absolutePath();if(parent==path)return true;path=parent;
    }
}
void appendRecord(const QByteArray &line){
    // Open with native append access: QFile's cached offset is process-local.
    // Keep Qt filesystem diagnostics out of the message-handler mutex.
#ifdef Q_OS_WIN
    const auto open=[](const QString &path){return CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),FILE_APPEND_DATA|FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);};
    auto file=open(logPath);if(file==INVALID_HANDLE_VALUE)return;
    DWORD written=0;WriteFile(file,line.constData(),DWORD(line.size()),&written,nullptr);
    CloseHandle(file);
#else
    auto file=::open(nativeLogPath.constData(),O_WRONLY|O_APPEND|O_CREAT|O_CLOEXEC,0600);if(file<0)return;
    const auto written=::write(file,line.constData(),size_t(line.size()));(void)written;
    ::close(file);
#endif
}
// One demand-created pool task owns append/rotation/maintenance. Never hold
// the admission mutex across filesystem calls: a stalled disk must not stall UI.
void drainRecords(){
    for(;;){
        QByteArray line;quint64 dropped=0;
        {
            QMutexLocker lock(&mutex);
            if(records.empty()){writing=false;drained.wakeAll();return;}
            line=std::move(records.front());records.pop_front();pendingBytes-=line.size();
            dropped=std::exchange(droppedRecords,0);
        }
        const auto localDay=QDate::currentDate().toJulianDay();
        if(runtimeLogDay!=localDay){
            const auto directory=std::filesystem::u8path(logDirectory.toUtf8().constData());
            // Preserve the existing no-follow cleanup rule for user-selected
            // paths while retaining daily naming for an unsafe linked root.
            const auto path=safeLogDirectory(logDirectory)?NativeDiagnosticFiles::dailyPath(directory,"runtime")
                :directory/("runtime-"+NativeDiagnosticFiles::localDateStamp()+".log");
#ifdef Q_OS_WIN
            logPath=QString::fromStdWString(path.native());
#else
            nativeLogPath=QByteArray::fromStdString(path.native());logPath=QFile::decodeName(nativeLogPath);
#endif
            // Derive the committed day from the selected path: midnight may
            // have passed between the initial day check and the shared helper.
            runtimeLogDay=QDate::fromString(QFileInfo(logPath).completeBaseName().mid(8),Qt::ISODate).toJulianDay();
        }
        if(dropped)appendRecord("runtime-log-overload dropped="+QByteArray::number(dropped)+"\n");
        appendRecord(line);
        const auto day=QDateTime::currentDateTimeUtc().date().toJulianDay();
        if(maintenanceDay!=day){maintenanceDay=day;RuntimeLog::pruneExpired(QFileInfo(logPath).absolutePath());}
    }
}
class SessionEvents final:public QObject {
public:
    bool eventFilter(QObject *object,QEvent *event)override{
        const bool activation=event->type()==QEvent::WindowActivate||event->type()==QEvent::WindowDeactivate;
        const bool nativeWindow=object->isWindowType()||(object->isWidgetType()&&static_cast<QWidget *>(object)->isWindow());
        if((activation&&nativeWindow)||event->type()==QEvent::ApplicationStateChange||event->type()==QEvent::Quit)
            qInfo("runtime-event type=%d receiver=%s",int(event->type()),object->metaObject()->className());
        return false;
    }
};
SessionEvents *sessionEvents=nullptr;
UiHealthMonitor *healthMonitor=nullptr;
void receive(QtMsgType type,const QMessageLogContext &context,const QString &message){
    const auto line=(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)+" pid="+QString::number(QCoreApplication::applicationPid())+" "+
                     qFormatLogMessage(type,context,message).left(16384)+"\n").toUtf8();
    QtMessageHandler forward;
    {
        QMutexLocker lock(&mutex);forward=previous;
        if(active){
            if(type==QtFatalMsg){
                while(!records.empty()&&pendingBytes+line.size()>queueLimit){pendingBytes-=records.front().size();records.pop_front();++droppedRecords;}
            }
            if(pendingBytes+line.size()<=queueLimit){records.push_back(line);pendingBytes+=line.size();}
            else ++droppedRecords;
            if(!writing&&!records.empty()){writing=true;logWorkers()->start(drainRecords);}
            // A fatal exit must preserve its final record. Ordinary logging,
            // including warnings, never waits for filesystem completion.
            if(type==QtFatalMsg)while(writing)drained.wait(&mutex);
        }
    }
    if(forward)forward(type,context,message);
    else std::fwrite(line.constData(),1,size_t(line.size()),stderr);
}
}
int RuntimeLog::pruneExpired(const QString &directory,const QDateTime &now){
    if(!now.isValid())return 0;
    // Never traverse a linked/junction parent or recursively sweep user files.
    if(!safeLogDirectory(directory))return 0;
    const auto cutoff=now.addSecs(-3*24*60*60);
    const QRegularExpression dump("\\ACRoundedFrame-crash-([0-9]{8}_[0-9]{6})_[0-9]+\\.dmp\\z");
    int removed=0;
    for(const auto &info:QDir(directory).entryInfoList(QDir::Files|QDir::NoSymLinks|QDir::Hidden)){
        if(info.isJunction()||info.lastModified().toUTC()>=cutoff)continue;
        const auto crash=dump.match(info.fileName());if(!crash.hasMatch())continue;
        const auto stamp=QDateTime::fromString(crash.captured(1),"yyyyMMdd_HHmmss");
        if(!stamp.isValid()||stamp.toUTC()>=cutoff)continue;
        if(QFile::remove(info.absoluteFilePath()))++removed;
    }
    return removed;
}
bool RuntimeLog::initialize(const QString &directory){
    QMutexLocker lock(&mutex);
    if(active)return true;
    if(!QDir().mkpath(directory))return false;
    logDirectory=directory;
    logPath=QDir(directory).filePath("runtime-"+QString::fromStdString(NativeDiagnosticFiles::localDateStamp())+".log");
    QFile logFile(logPath);
    if(!logFile.open(QIODevice::WriteOnly|QIODevice::Append))return false;
    if(!logFile.setPermissions(QFile::ReadOwner|QFile::WriteOwner)){logFile.close();return false;}
    logFile.close();
#ifndef Q_OS_WIN
    nativeLogPath=QFile::encodeName(logPath);
#endif
    maintenanceDay=0;runtimeLogDay=0;active=true;previous=qInstallMessageHandler(receive);lock.unlock();
    const auto nativeDirectory=std::filesystem::u8path(directory.toUtf8().constData());
    NativeDiagnostics::install(nativeDirectory,"ui");NativeDiagnostics::startExitObserver(nativeDirectory);
    healthMonitor=new UiHealthMonitor(qApp);
    sessionEvents=new SessionEvents;qApp->installEventFilter(sessionEvents);
    qInfo("runtime-session-start version=%s",qPrintable(QCoreApplication::applicationVersion()));
#ifdef Q_OS_WIN
    const auto snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId());
    if(snapshot!=INVALID_HANDLE_VALUE){MODULEENTRY32W module{};module.dwSize=sizeof(module);
        if(Module32FirstW(snapshot,&module))do{qInfo("runtime-module name=%s base=%p bytes=%lu",qPrintable(QString::fromWCharArray(module.szModule)),module.modBaseAddr,module.modBaseSize);}while(Module32NextW(snapshot,&module));CloseHandle(snapshot);}
#endif
    return true;
}
bool RuntimeLog::ownsPath(const QString &path){
    QMutexLocker lock(&mutex);if(logDirectory.isEmpty()||path.isEmpty())return false;
    const auto root=QDir::cleanPath(QDir::fromNativeSeparators(logDirectory));const auto value=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    return value.compare(root,Qt::CaseInsensitive)==0||value.startsWith(root+'/',Qt::CaseInsensitive);
#else
    return value==root||value.startsWith(root+'/');
#endif
}
void RuntimeLog::shutdown(){
    if(!active)return;
    delete healthMonitor;healthMonitor=nullptr;
    qInfo("runtime-session-end clean=true");
    if(sessionEvents){qApp->removeEventFilter(sessionEvents);delete sessionEvents;sessionEvents=nullptr;}
    QMutexLocker lock(&mutex);
    if(!active)return;
    qInstallMessageHandler(previous);active=false;
    // Shutdown is the durability boundary; no UI event handler calls this drain.
    while(writing)drained.wait(&mutex);
}
