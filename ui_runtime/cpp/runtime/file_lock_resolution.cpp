#include "file_lock_resolution.h"
#include "file_locations.h"
#include "background_process.h"
#include "generated_application_info.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSet>
#include <QDataStream>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <array>
#include <cstring>

#ifdef Q_OS_WIN
#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <winsvc.h>
#include <winnetwk.h>
#include <io.h>
#include <fcntl.h>
#endif

namespace {
QString failureText(){return QString::fromUtf16(u"\u65e0\u6cd5\u5b8c\u6574\u786e\u8ba4\u5360\u7528\u7a0b\u5e8f\uff0c\u8bf7\u624b\u52a8\u5173\u95ed\u540e\u91cd\u8bd5");}
#ifdef Q_OS_WIN
quint64 ticks(const FILETIME &value){return (quint64(value.dwHighDateTime)<<32)|value.dwLowDateTime;}
QString imagePath(HANDLE process){
    std::array<wchar_t,4096> text{};DWORD size=DWORD(text.size());
    return QueryFullProcessImageNameW(process,0,text.data(),&size)?QDir::fromNativeSeparators(QString::fromWCharArray(text.data(),int(size))):QString();
}
bool creationTime(HANDLE process,quint64 *value){
    FILETIME created{},exited{},kernel{},user{};
    if(!GetProcessTimes(process,&created,&exited,&kernel,&user))return false;
    *value=ticks(created);return true;
}
bool sameUser(HANDLE process){
    HANDLE other=nullptr,current=nullptr;
    if(!OpenProcessToken(process,TOKEN_QUERY,&other)||!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&current)){
        if(other)CloseHandle(other);if(current)CloseHandle(current);return false;
    }
    const auto close=qScopeGuard([&]{CloseHandle(other);CloseHandle(current);});
    auto token=[](HANDLE handle,QByteArray &storage)->bool{
        DWORD bytes=0;GetTokenInformation(handle,TokenUser,nullptr,0,&bytes);
        if(!bytes||bytes>65536)return false;storage.resize(int(bytes));
        return GetTokenInformation(handle,TokenUser,storage.data(),bytes,&bytes);
    };
    QByteArray a,b;if(!token(other,a)||!token(current,b))return false;
    return EqualSid(reinterpret_cast<TOKEN_USER *>(a.data())->User.Sid,reinterpret_cast<TOKEN_USER *>(b.data())->User.Sid);
}
bool serviceProcesses(QSet<DWORD> *result){
    SC_HANDLE manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_ENUMERATE_SERVICE);if(!manager)return false;
    const auto close=qScopeGuard([&]{CloseServiceHandle(manager);});
    DWORD bytes=0,count=0,resume=0;
    if(EnumServicesStatusExW(manager,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_STATE_ALL,nullptr,0,&bytes,&count,&resume,nullptr))return true;
    if(GetLastError()!=ERROR_MORE_DATA||!bytes||bytes>1024*1024)return false;
    QByteArray storage(int(bytes),Qt::Uninitialized);resume=0;
    if(!EnumServicesStatusExW(manager,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_STATE_ALL,
        reinterpret_cast<BYTE *>(storage.data()),bytes,&bytes,&count,&resume,nullptr))return false;
    const auto *entries=reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW *>(storage.constData());
    for(DWORD i=0;i<count;++i)if(entries[i].ServiceStatusProcess.dwProcessId)result->insert(entries[i].ServiceStatusProcess.dwProcessId);
    return true;
}
bool ancestry(QSet<DWORD> *result){
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snapshot==INVALID_HANDLE_VALUE)return false;
    const auto close=qScopeGuard([&]{CloseHandle(snapshot);});DWORD current=GetCurrentProcessId();
    for(int depth=0;current&&depth<64;++depth){
        if(result->contains(current))return false;result->insert(current);
        PROCESSENTRY32W row{};row.dwSize=sizeof(row);bool found=false;
        if(!Process32FirstW(snapshot,&row))return false;
        do{if(row.th32ProcessID==current){current=row.th32ParentProcessID;found=true;break;}}while(Process32NextW(snapshot,&row));
        if(!found){return depth>0;}if(current==0||current==4)return true;
    }
    return current==0;
}
bool selectable(HANDLE process,DWORD pid,const QString &image,const QSet<DWORD> &ancestors,const QSet<DWORD> &services){
    if(!pid||ancestors.contains(pid)||services.contains(pid)||image.isEmpty())return false;
    const auto executable=QFileInfo(image).fileName();
    if(executable.compare(QString::fromLatin1(ApplicationInfo::product)+".exe",Qt::CaseInsensitive)==0)return false;
    // These are common hosts of the active Codex session. A node process
    // cannot be distinguished safely from its other possible workloads.
    static const QStringList protectedHosts{QStringLiteral("chatgpt.exe"),QStringLiteral("codex.exe"),
        QStringLiteral("node.exe"),QStringLiteral("node_repl.exe")};
    if(protectedHosts.contains(executable,Qt::CaseInsensitive))return false;
    std::array<wchar_t,4096> windows{};const UINT length=GetWindowsDirectoryW(windows.data(),UINT(windows.size()));
    if(!length||length>=windows.size())return false;
    const auto root=QDir::fromNativeSeparators(QString::fromWCharArray(windows.data(),int(length)));
    if(image.compare(root,Qt::CaseInsensitive)==0||image.startsWith(root+'/',Qt::CaseInsensitive))return false;
    DWORD ours=0,theirs=0;if(!ProcessIdToSessionId(GetCurrentProcessId(),&ours)||!ProcessIdToSessionId(pid,&theirs)||ours!=theirs)return false;
    using IsCritical=BOOL(WINAPI *)(HANDLE,PBOOL);
    const auto critical=reinterpret_cast<IsCritical>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"IsProcessCritical"));
    BOOL isCritical=TRUE;if(!critical||!critical(process,&isCritical)||isCritical||!sameUser(process))return false;
    return true;
}
bool localPath(HANDLE file){
    std::array<wchar_t,4096> name{};const DWORD length=GetFinalPathNameByHandleW(file,name.data(),DWORD(name.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    if(!length||length>=name.size())return false;
    auto path=QString::fromWCharArray(name.data(),int(length));
    if(path.startsWith(QStringLiteral("\\\\?\\UNC\\"),Qt::CaseInsensitive))return false;
    if(path.startsWith(QStringLiteral("\\\\?\\")))path.remove(0,4);
    if(path.size()<3||path.at(1)!=':'||path.at(2)!='\\')return false;
    const wchar_t root[]{wchar_t(path.at(0).toUpper().unicode()),L':',L'\\',L'\0'};
    const auto type=GetDriveTypeW(root);if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)return false;
    const wchar_t drive[]{root[0],L':',L'\0'};DWORD lengthRemote=0;
    return WNetGetConnectionW(drive,nullptr,&lengthRemote)==ERROR_NOT_CONNECTED;
}
bool sameIdentity(const FileLockResolution::Process &a,const FileLockResolution::Process &b){
    return a.pid==b.pid&&a.creation==b.creation&&a.executable.compare(b.executable,Qt::CaseInsensitive)==0;
}
#endif
}

FileLockResolution::Inspection FileLockResolution::inspect(const QString &path){
    Inspection result;
#ifdef Q_OS_WIN
    if(path.isEmpty()||!QDir::isAbsolutePath(path)){result.error=failureText();return result;}
    const auto name=FileLocations::nativeFilePath(path);
    HANDLE file=CreateFileW(reinterpret_cast<LPCWSTR>(name.utf16()),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE){result.error=failureText();return result;}
    const auto close=qScopeGuard([&]{CloseHandle(file);});FILE_ID_INFO id{};
    if(!localPath(file)||!GetFileInformationByHandleEx(file,FileIdInfo,&id,sizeof(id))){result.error=failureText();return result;}
    result.volume=id.VolumeSerialNumber;result.fileId=QByteArray(reinterpret_cast<const char *>(id.FileId.Identifier),sizeof(id.FileId.Identifier));
    result.stableIdentity=QByteArray("w128",4)+QByteArray(reinterpret_cast<const char *>(&id),sizeof(id));
    using Query=LONG (NTAPI *)(HANDLE,PIO_STATUS_BLOCK,void *,ULONG,int);
    const auto query=reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQueryInformationFile"));
    std::array<unsigned char,4096> bytes{};IO_STATUS_BLOCK io{};
    if(!query||query(file,&io,bytes.data(),ULONG(bytes.size()),47)<0||io.Information<sizeof(ULONG)||io.Information>bytes.size()){
        result.error=failureText();return result;
    }
    ULONG count=0;std::memcpy(&count,bytes.data(),sizeof(count));
    const size_t offset=(sizeof(ULONG)+sizeof(ULONG_PTR)-1)&~(sizeof(ULONG_PTR)-1);
    if(count>64||offset+size_t(count)*sizeof(ULONG_PTR)>io.Information){result.error=failureText();return result;}
    QSet<DWORD> ancestors,services;if(!ancestry(&ancestors)||!serviceProcesses(&services)){result.error=failureText();return result;}
    QSet<DWORD> seen;
    for(ULONG i=0;i<count;++i){
        ULONG_PTR idValue=0;std::memcpy(&idValue,bytes.data()+offset+i*sizeof(idValue),sizeof(idValue));
        if(!idValue||idValue>MAXDWORD){result.error=failureText();return result;}
        const DWORD pid=DWORD(idValue);if(seen.contains(pid))continue;seen.insert(pid);
        HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid);
        if(!process){result.error=failureText();return result;}
        const auto done=qScopeGuard([&]{CloseHandle(process);});quint64 created=0;const auto image=imagePath(process);
        if(image.isEmpty()||!creationTime(process,&created)||WaitForSingleObject(process,0)!=WAIT_TIMEOUT){result.error=failureText();return result;}
        result.processes.append({pid,created,image,QFileInfo(image).fileName(),selectable(process,pid,image,ancestors,services)});
    }
    result.complete=true;
#else
    Q_UNUSED(path);result.error=failureText();
#endif
    return result;
}

FileLockResolution::Termination FileLockResolution::terminateSelected(const QString &path,const Inspection &original,const QVector<Process> &approved,bool requireRead){
    Termination outcome;
#ifdef Q_OS_WIN
    if(!original.complete||original.fileId.isEmpty()||approved.isEmpty()||approved.size()>64||approved.size()!=original.processes.size()){outcome.error=failureText();return outcome;}
    const auto latest=inspect(path);
    if(!latest.complete||latest.volume!=original.volume||latest.fileId!=original.fileId||latest.processes.size()!=approved.size()||
       probeAccess(path,latest,requireRead)!=Availability::Busy){outcome.error=failureText();return outcome;}
    QSet<DWORD> ancestors,services;if(!ancestry(&ancestors)||!serviceProcesses(&services)){outcome.error=failureText();return outcome;}
    QVector<HANDLE> handles;QSet<DWORD> seen;
    const auto close=qScopeGuard([&]{for(auto handle:handles)CloseHandle(handle);});
    for(const auto &entry:approved){
        bool allowed=false,present=false;
        for(const auto &candidate:original.processes)if(candidate.selectable&&sameIdentity(entry,candidate)){allowed=true;break;}
        for(const auto &candidate:latest.processes)if(candidate.selectable&&sameIdentity(entry,candidate)){present=true;break;}
        if(!allowed||!present||seen.contains(entry.pid)){outcome.error=failureText();return outcome;}
        seen.insert(entry.pid);
        HANDLE process=OpenProcess(PROCESS_TERMINATE|PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,entry.pid);
        if(!process){outcome.error=failureText();return outcome;}
        handles.append(process);quint64 created=0;const auto image=imagePath(process);
        if(!creationTime(process,&created)||created!=entry.creation||image.compare(entry.executable,Qt::CaseInsensitive)!=0||
           WaitForSingleObject(process,0)!=WAIT_TIMEOUT||!selectable(process,entry.pid,image,ancestors,services)){
            outcome.error=failureText();return outcome;
        }
    }
    for(auto process:handles){if(!TerminateProcess(process,1)){outcome.error=failureText();return outcome;}++outcome.terminated;}
    if(WaitForMultipleObjects(DWORD(handles.size()),handles.constData(),TRUE,5000)!=WAIT_OBJECT_0)outcome.error=failureText();
#else
    Q_UNUSED(path);Q_UNUSED(original);Q_UNUSED(approved);Q_UNUSED(requireRead);outcome.error=failureText();
#endif
    return outcome;
}

FileLockResolution::Availability FileLockResolution::probeAccess(const QString &path,const Inspection &original,bool requireRead){
#ifdef Q_OS_WIN
    if(!original.complete||original.fileId.isEmpty()||!QDir::isAbsolutePath(path))return Availability::Unavailable;
    const auto name=FileLocations::nativeFilePath(path);
    HANDLE file=CreateFileW(reinterpret_cast<LPCWSTR>(name.utf16()),requireRead?GENERIC_READ:DELETE,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE){const auto error=GetLastError();return error==ERROR_SHARING_VIOLATION||error==ERROR_LOCK_VIOLATION?Availability::Busy:Availability::Unavailable;}
    const auto close=qScopeGuard([&]{CloseHandle(file);});FILE_ID_INFO id{};
    if(!localPath(file)||!GetFileInformationByHandleEx(file,FileIdInfo,&id,sizeof(id)))return Availability::Unavailable;
    const QByteArray fileId(reinterpret_cast<const char *>(id.FileId.Identifier),sizeof(id.FileId.Identifier));
    return id.VolumeSerialNumber==original.volume&&fileId==original.fileId?Availability::Ready:Availability::Changed;
#else
    Q_UNUSED(path);Q_UNUSED(original);Q_UNUSED(requireRead);return Availability::Unavailable;
#endif
}

namespace {
QDataStream &writeProcess(QDataStream &out,const FileLockResolution::Process &p){return out<<p.pid<<p.creation<<p.executable<<p.name<<p.selectable;}
QDataStream &readProcess(QDataStream &in,FileLockResolution::Process &p){return in>>p.pid>>p.creation>>p.executable>>p.name>>p.selectable;}
void writeInspection(QDataStream &out,const FileLockResolution::Inspection &v){
    out<<v.volume<<v.fileId<<v.stableIdentity<<v.error<<v.complete<<quint32(v.processes.size());
    for(const auto &p:v.processes)writeProcess(out,p);
}
bool readInspection(QDataStream &in,FileLockResolution::Inspection &v){
    quint32 count=0;in>>v.volume>>v.fileId>>v.stableIdentity>>v.error>>v.complete>>count;if(count>64)return false;
    for(quint32 i=0;i<count;++i){FileLockResolution::Process p;readProcess(in,p);v.processes.append(p);}
    return in.status()==QDataStream::Ok;
}
FileLockResolution::HostResult hosted(const QByteArray &request,const std::shared_ptr<std::atomic_bool> &cancelled){
    FileLockResolution::HostResult result;if(cancelled&&cancelled->load())return result;
    QProcess child;BackgroundProcess::prepare(child);child.setProgram(QCoreApplication::applicationFilePath());child.setArguments({QStringLiteral("--file-lock-resolution-host")});
    child.start();if(!child.waitForStarted(3000))return result;
    child.write(request);child.closeWriteChannel();QElapsedTimer elapsed;elapsed.start();QByteArray reply;
    while(child.state()!=QProcess::NotRunning&&elapsed.elapsed()<12000&&!(cancelled&&cancelled->load())){
        child.waitForFinished(50);reply+=child.readAllStandardOutput();if(reply.size()>1024*1024)break;
    }
    if(child.state()!=QProcess::NotRunning){child.kill();child.waitForFinished(3000);return result;}
    reply+=child.readAllStandardOutput();if(child.exitStatus()!=QProcess::NormalExit||child.exitCode()!=0||reply.size()>1024*1024)return result;
    QDataStream in(reply);in.setVersion(QDataStream::Qt_6_2);quint32 status=0;
    in>>result.ok; if(!readInspection(in,result.inspection))return {};
    in>>result.termination.terminated>>result.termination.error>>status;
    if(in.status()!=QDataStream::Ok||status>quint32(FileLockResolution::Availability::Unavailable))return {};
    result.availability=FileLockResolution::Availability(status);return result;
}
}
FileLockResolution::HostResult FileLockResolution::inspectHosted(const QString &path,const std::shared_ptr<std::atomic_bool> &cancelled,bool requireRead){
    QByteArray request;QDataStream out(&request,QIODevice::WriteOnly);out.setVersion(QDataStream::Qt_6_2);out<<quint8(1)<<path<<requireRead;
    return hosted(request,cancelled);
}
FileLockResolution::HostResult FileLockResolution::terminateHosted(const QString &path,const Inspection &original,const QVector<Process> &approved,bool read,const std::shared_ptr<std::atomic_bool> &cancelled){
    QByteArray request;QDataStream out(&request,QIODevice::WriteOnly);out.setVersion(QDataStream::Qt_6_2);out<<quint8(2)<<path;
    writeInspection(out,original);out<<quint32(approved.size());for(const auto &p:approved)writeProcess(out,p);out<<read;
    return hosted(request,cancelled);
}
int FileLockResolution::runHost(int argc,char **argv){
    QCoreApplication app(argc,argv);QFile input,output;
#ifdef Q_OS_WIN
    if(_setmode(_fileno(stdin),_O_BINARY)==-1||_setmode(_fileno(stdout),_O_BINARY)==-1)return 2;
#endif
    if(!input.open(stdin,QIODevice::ReadOnly)||!output.open(stdout,QIODevice::WriteOnly))return 2;
    const auto bytes=input.readAll();if(bytes.size()>1024*1024)return 2;
    QDataStream in(bytes);in.setVersion(QDataStream::Qt_6_2);quint8 command=0;QString path;in>>command>>path;
    HostResult result;if(command==1&&in.status()==QDataStream::Ok){
        bool read=false;in>>read;if(in.status()!=QDataStream::Ok)return 2;
        result.inspection=inspect(path);if(result.inspection.complete)result.availability=probeAccess(path,result.inspection,read);result.ok=true;
    }
    else if(command==2){
        Inspection original;quint32 count=0;if(!readInspection(in,original))return 2;in>>count;if(!count||count>64)return 2;
        QVector<Process> approved;for(quint32 i=0;i<count;++i){Process p;readProcess(in,p);approved.append(p);}bool read=false;in>>read;
        if(in.status()!=QDataStream::Ok)return 2;result.termination=terminateSelected(path,original,approved,read);
        if(result.termination.ok())result.availability=probeAccess(path,original,read);result.ok=true;
    }else return 2;
    QByteArray reply;QDataStream out(&reply,QIODevice::WriteOnly);out.setVersion(QDataStream::Qt_6_2);out<<result.ok;
    writeInspection(out,result.inspection);out<<result.termination.terminated<<result.termination.error<<quint32(result.availability);
    return output.write(reply)==reply.size()&&output.flush()?0:2;
}
