#include "file_mutation.h"
#include "file_locations.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDebug>
#include <cerrno>
#include <array>
#include <cstring>
#ifdef Q_OS_WIN
#include <windows.h>
#include <sherrors.h>
#include <winternl.h>
#elif defined(Q_OS_LINUX)
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <linux/fs.h>
#endif

namespace {
QString actionName(FileMutation::Action action){
    using A=FileMutation::Action;
    switch(action){
    case A::Rename:return QString::fromUtf16(u"\u91cd\u547d\u540d");
    case A::Copy:return QString::fromUtf16(u"\u590d\u5236");
    case A::Move:return QString::fromUtf16(u"\u79fb\u52a8");
    case A::Remove:return QString::fromUtf16(u"\u5220\u9664");
    case A::Trash:return QString::fromUtf16(u"\u79fb\u5165\u56de\u6536\u7ad9");
    case A::Restore:return QString::fromUtf16(u"\u8fd8\u539f");
    case A::Create:return QString::fromUtf16(u"\u65b0\u5efa");
    case A::Archive:return QString::fromUtf16(u"\u538b\u7f29\u6216\u89e3\u538b");
    }
    return QString::fromUtf16(u"\u64cd\u4f5c");
}
#ifdef Q_OS_WIN

QStringList occupants(const QString &path){
    // Optional, bounded metadata only. No process suspension, remote memory,
    // handle closure or permission changes. Unsupported providers return none.
    const auto normalized=QDir::fromNativeSeparators(path);
    if(normalized.startsWith("//"))return {};
    const auto root=QDir::toNativeSeparators(normalized.left(3));
    if(root.size()!=3||GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16()))==DRIVE_REMOTE)return {};
    using Query=LONG (NTAPI *)(HANDLE,PIO_STATUS_BLOCK,void *,ULONG,int);
    const auto query=reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQueryInformationFile"));
    if(!query)return {};
    const auto name=FileLocations::nativeFilePath(path);
    HANDLE file=CreateFileW(reinterpret_cast<LPCWSTR>(name.utf16()),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE)return {};
    std::array<unsigned char,4096> bytes{};IO_STATUS_BLOCK io{};
    constexpr int fileProcessIdsUsingFileInformation=47;
    const auto status=query(file,&io,bytes.data(),ULONG(bytes.size()),fileProcessIdsUsingFileInformation);CloseHandle(file);
    if(status<0||io.Information<sizeof(ULONG))return {};
    ULONG count=0;std::memcpy(&count,bytes.data(),sizeof(count));
    const size_t offset=(sizeof(ULONG)+sizeof(ULONG_PTR)-1)&~(sizeof(ULONG_PTR)-1);
    if(count>64||offset+size_t(count)*sizeof(ULONG_PTR)>io.Information||io.Information>bytes.size())return {};
    QStringList result;std::array<wchar_t,4096> image{};
    for(ULONG i=0;i<count&&result.size()<8;++i){
        ULONG_PTR id=0;std::memcpy(&id,bytes.data()+offset+i*sizeof(id),sizeof(id));
        if(!id||id>MAXDWORD)continue;
        QString label=QString::fromUtf16(u"\u8fdb\u7a0b");
        HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,DWORD(id));
        if(process){DWORD length=DWORD(image.size());
            if(QueryFullProcessImageNameW(process,0,image.data(),&length))label=QFileInfo(QString::fromWCharArray(image.data(),int(length))).fileName();
            CloseHandle(process);
        }
        result.append(QString::fromUtf16(u"%1\uff08PID %2\uff09").arg(label).arg(qulonglong(id)));
    }
    return result;
}
#endif
}
std::error_code FileMutation::rename(const QString &before,const QString &after){
#ifdef Q_OS_WIN
    const auto source=FileLocations::nativeFilePath(before),target=FileLocations::nativeFilePath(after);
    if(MoveFileExW(reinterpret_cast<LPCWSTR>(source.utf16()),reinterpret_cast<LPCWSTR>(target.utf16()),0))return {};
    const auto status=GetLastError();qWarning().noquote()<<"Native rename rejected:"<<before<<"->"<<after<<"code"<<status;
    return {int(status),std::system_category()};
#else
#ifdef Q_OS_LINUX
#ifdef SYS_renameat2
    const auto source=QFile::encodeName(before),target=QFile::encodeName(after);
    if(::syscall(SYS_renameat2,AT_FDCWD,source.constData(),AT_FDCWD,target.constData(),RENAME_NOREPLACE)==0)return {};
    const int status=errno;
    if(status!=ENOSYS&&status!=EINVAL&&status!=ENOTSUP)return {status,std::generic_category()};
#endif
#endif
    QFile file(before);errno=0;if(file.rename(after))return {};
    const auto fallbackStatus=errno;
    if(fallbackStatus)return {fallbackStatus,std::generic_category()};
    return std::make_error_code(file.error()==QFileDevice::PermissionsError?std::errc::permission_denied:std::errc::io_error);
#endif
}
FileMutation::Failure FileMutation::inspect(Action action,const QString &path,const std::error_code &error){
    Failure result;result.nativeCode=error.value();
    using R=Reason;
    if(error==std::errc::device_or_resource_busy||error==std::errc::text_file_busy)result.reason=R::Busy;
    else if(error==std::errc::permission_denied||error==std::errc::operation_not_permitted)result.reason=R::Denied;
    else if(error==std::errc::no_such_file_or_directory)result.reason=R::Missing;
    else if(error==std::errc::file_exists)result.reason=R::Exists;
    else if(error==std::errc::no_space_on_device)result.reason=R::NoSpace;
    else if(error==std::errc::read_only_file_system)result.reason=R::ReadOnly;
    else if(error==std::errc::invalid_argument||error==std::errc::filename_too_long)result.reason=R::InvalidPath;
#ifdef Q_OS_WIN
    if(error.category()==std::system_category()){
        if(error.value()==ERROR_SHARING_VIOLATION||error.value()==ERROR_LOCK_VIOLATION)result.reason=R::Busy;
        else if(error.value()==int(COPYENGINE_E_REQUIRES_ELEVATION))result.reason=R::Denied;
        else if(error.value()==ERROR_INVALID_NAME||error.value()==ERROR_BAD_PATHNAME)result.reason=R::InvalidPath;
    }
    if((result.reason==R::Unknown||result.reason==R::Denied)&&action!=Action::Create&&!path.isEmpty()){
        const bool destructive=action==Action::Rename||action==Action::Move||action==Action::Remove||action==Action::Trash||action==Action::Restore;
        const auto name=FileLocations::nativeFilePath(path);
        HANDLE probe=CreateFileW(reinterpret_cast<LPCWSTR>(name.utf16()),destructive?DELETE:GENERIC_READ,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(probe==INVALID_HANDLE_VALUE){
            const auto status=GetLastError();
            if(status==ERROR_SHARING_VIOLATION||status==ERROR_LOCK_VIOLATION){result.reason=R::Busy;if(!result.nativeCode)result.nativeCode=int(status);}
        }else CloseHandle(probe);
    }
    if(result.reason==R::Busy)result.occupants=occupants(path);
#else
    Q_UNUSED(action);Q_UNUSED(path);
#endif
    return result;
}
QString FileMutation::describe(Action action,const QString &path,const std::error_code &error,const QString &context,Failure *classified){
    const auto failure=inspect(action,path,error);if(classified)*classified=failure;QString reason;
    switch(failure.reason){
    case Reason::Busy:reason=QString::fromUtf16(u"\u6587\u4ef6\u6216\u6587\u4ef6\u5939\u6b63\u5728\u4f7f\u7528\uff0c\u8bf7\u5173\u95ed\u76f8\u5173\u7a0b\u5e8f\u540e\u91cd\u8bd5");break;
    case Reason::Denied:reason=QString::fromUtf16(u"\u7cfb\u7edf\u62d2\u7edd\u4fee\u6539\uff0c\u8bf7\u68c0\u67e5\u662f\u5426\u6b63\u5728\u4f7f\u7528\u6216\u9700\u8981\u7ba1\u7406\u5458\u6743\u9650");break;
    case Reason::Missing:reason=QString::fromUtf16(u"\u6587\u4ef6\u6216\u8def\u5f84\u5df2\u4e0d\u5b58\u5728");break;
    case Reason::Exists:reason=QString::fromUtf16(u"\u76ee\u6807\u540d\u79f0\u5df2\u5b58\u5728\uff0c\u672a\u8986\u76d6\u539f\u6761\u76ee");break;
    case Reason::InvalidPath:reason=QString::fromUtf16(u"\u540d\u79f0\u6216\u8def\u5f84\u65e0\u6548");break;
    case Reason::NoSpace:reason=QString::fromUtf16(u"\u76ee\u6807\u78c1\u76d8\u7a7a\u95f4\u4e0d\u8db3");break;
    case Reason::ReadOnly:reason=QString::fromUtf16(u"\u76ee\u6807\u6587\u4ef6\u7cfb\u7edf\u4e3a\u53ea\u8bfb");break;
    case Reason::Unknown:reason=QString::fromUtf16(u"\u7cfb\u7edf\u672a\u80fd\u5b8c\u6210\u64cd\u4f5c");break;
    }
    QString result=context.isEmpty()?QString::fromUtf16(u"%1\u672a\u5b8c\u6210\uff1a%2\u3002").arg(actionName(action),reason):context+QString::fromUtf16(u"\u539f\u56e0\uff1a%1\u3002").arg(reason);
    qWarning().noquote()<<"File mutation failure:"<<actionName(action)<<path<<"code"<<failure.nativeCode<<"occupants"<<failure.occupants<<"context"<<context;
    return result;
}
