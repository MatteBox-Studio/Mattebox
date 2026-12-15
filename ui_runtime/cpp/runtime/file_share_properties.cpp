#include "file_share_properties.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QElapsedTimer>
#include <QThread>
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <lm.h>
#include <aclapi.h>
#include <shellapi.h>
#include <QCoreApplication>
#endif

namespace FileShareProperties {
namespace {
QVariantMap failure(const char *stage,qulonglong code=0){return {{"ok",false},{"stage",QString::fromLatin1(stage)},{"code",QVariant::fromValue(code)}};}
#ifdef Q_OS_WIN
QString normalized(const QString &path){return QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded();}
QByteArray descriptorBytes(PSECURITY_DESCRIPTOR descriptor){
    if(!descriptor||!IsValidSecurityDescriptor(descriptor))return {};
    SECURITY_DESCRIPTOR_CONTROL control=0;DWORD revision=0;if(!GetSecurityDescriptorControl(descriptor,&control,&revision))return {};
    if(control&SE_SELF_RELATIVE){const auto size=GetSecurityDescriptorLength(descriptor);return size&&size<=65536?QByteArray(static_cast<const char *>(descriptor),int(size)):QByteArray();}
    DWORD size=0;MakeSelfRelativeSD(descriptor,nullptr,&size);if(!size||size>65536)return {};
    QByteArray result(int(size),Qt::Uninitialized);if(!MakeSelfRelativeSD(descriptor,result.data(),&size))return {};
    result.resize(int(size));return result;
}
QByteArray stamp(const QString &path,const QString &name,const QByteArray &security){
    return QCryptographicHash::hash(normalized(path).toUtf8()+'\0'+name.toCaseFolded().toUtf8()+'\0'+security,QCryptographicHash::Sha256).toHex();
}
QString permission(PSECURITY_DESCRIPTOR descriptor){
    BOOL present=FALSE,defaulted=FALSE;PACL acl=nullptr;
    if(!GetSecurityDescriptorDacl(descriptor,&present,&acl,&defaulted)||!present||!acl)return "custom";
    BYTE everyone[SECURITY_MAX_SID_SIZE]{};DWORD length=sizeof(everyone);if(!CreateWellKnownSid(WinWorldSid,nullptr,everyone,&length))return "custom";
    TRUSTEE_W trustee{};trustee.TrusteeForm=TRUSTEE_IS_SID;trustee.TrusteeType=TRUSTEE_IS_WELL_KNOWN_GROUP;trustee.ptstrName=reinterpret_cast<LPWSTR>(everyone);
    ACCESS_MASK mask=0;if(GetEffectiveRightsFromAclW(acl,&trustee,&mask)!=ERROR_SUCCESS)return "custom";
    GENERIC_MAPPING mapping{FILE_GENERIC_READ,FILE_GENERIC_WRITE,FILE_GENERIC_EXECUTE,FILE_ALL_ACCESS};MapGenericMask(&mask,&mapping);
    if((mask&FILE_ALL_ACCESS)==FILE_ALL_ACCESS)return "full";
    if((mask&FILE_GENERIC_READ)==FILE_GENERIC_READ&&(mask&(FILE_WRITE_DATA|FILE_APPEND_DATA|FILE_WRITE_ATTRIBUTES|DELETE|WRITE_DAC|WRITE_OWNER))==0)return "read";
    return "custom";
}
QVariantMap stoppedServerShares(const QString &path){
    HKEY key=nullptr;const wchar_t *registry=L"SYSTEM\\CurrentControlSet\\Services\\LanmanServer\\Shares";
    LONG status=RegOpenKeyExW(HKEY_LOCAL_MACHINE,registry,0,KEY_QUERY_VALUE,&key);if(status!=ERROR_SUCCESS)return failure("share-registry",status);
    const auto release=qScopeGuard([&]{RegCloseKey(key);});DWORD count=0,maxName=0,maxData=0;
    status=RegQueryInfoKeyW(key,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&count,&maxName,&maxData,nullptr,nullptr);
    if(status!=ERROR_SUCCESS)return failure("share-registry",status);
    if(count>4096||maxName>256||maxData>256*1024)return failure("share-limit");
    QByteArray data(int(maxData+sizeof(wchar_t)*2),Qt::Uninitialized);QStringList matches;
    for(DWORD i=0;i<count;++i){wchar_t name[258]{};DWORD nameLength=257,bytes=maxData,type=0;
        status=RegEnumValueW(key,i,name,&nameLength,nullptr,&type,reinterpret_cast<BYTE *>(data.data()),&bytes);
        if(status!=ERROR_SUCCESS)return failure("share-registry",status);if(type!=REG_MULTI_SZ||bytes%sizeof(wchar_t))continue;
        const auto *values=reinterpret_cast<const wchar_t *>(data.constData());const qsizetype length=bytes/sizeof(wchar_t);
        for(qsizetype at=0;at<length;){qsizetype end=at;while(end<length&&values[end])++end;if(end==at)break;
            const auto entry=QString::fromWCharArray(values+at,end-at);if(entry.startsWith("Path=",Qt::CaseInsensitive)&&normalized(entry.mid(5))==normalized(path))matches.append(QString::fromWCharArray(name,int(nameLength)));at=end+1;}
    }
    if(matches.size()>1)return {{"ok",true},{"shared",true},{"editable",false},{"multiple",true},{"serverStartRequired",true}};
    if(matches.isEmpty())return {{"ok",true},{"shared",false},{"editable",true},{"permission","read"},{"proof",QString::fromLatin1(stamp(path,{},{}))},{"serverStartRequired",true}};
    HKEY securityKey=nullptr;status=RegOpenKeyExW(key,L"Security",0,KEY_QUERY_VALUE,&securityKey);if(status!=ERROR_SUCCESS)return failure("share-security",status);
    const auto releaseSecurity=qScopeGuard([&]{RegCloseKey(securityKey);});const auto name=matches.first();DWORD type=0,bytes=0;
    status=RegQueryValueExW(securityKey,reinterpret_cast<LPCWSTR>(name.utf16()),nullptr,&type,nullptr,&bytes);
    if(status!=ERROR_SUCCESS||type!=REG_BINARY||!bytes||bytes>65536)return failure("share-security",status);
    QByteArray security(int(bytes),Qt::Uninitialized);status=RegQueryValueExW(securityKey,reinterpret_cast<LPCWSTR>(name.utf16()),nullptr,&type,reinterpret_cast<BYTE *>(security.data()),&bytes);
    if(status!=ERROR_SUCCESS||!IsValidSecurityDescriptor(security.data()))return failure("share-security",status);
    return {{"ok",true},{"shared",true},{"editable",true},{"name",name},{"permission",permission(security.data())},
            {"proof",QString::fromLatin1(stamp(path,name,security))},{"serverStartRequired",true}};
}
QVariantMap startServer(){
    SC_HANDLE manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);if(!manager)return failure("share-service",GetLastError());
    const auto closeManager=qScopeGuard([&]{CloseServiceHandle(manager);});
    SC_HANDLE service=OpenServiceW(manager,L"LanmanServer",SERVICE_QUERY_STATUS|SERVICE_QUERY_CONFIG|SERVICE_START|SERVICE_CHANGE_CONFIG);
    if(!service)return failure("share-service",GetLastError());const auto closeService=qScopeGuard([&]{CloseServiceHandle(service);});
    DWORD needed=0;QueryServiceConfigW(service,nullptr,0,&needed);if(!needed||needed>65536)return failure("share-service",GetLastError());
    QByteArray config(int(needed),Qt::Uninitialized);auto *settings=reinterpret_cast<QUERY_SERVICE_CONFIGW *>(config.data());
    if(!QueryServiceConfigW(service,settings,needed,&needed))return failure("share-service",GetLastError());
    SERVICE_STATUS_PROCESS current{};DWORD bytes=0;if(!QueryServiceStatusEx(service,SC_STATUS_PROCESS_INFO,reinterpret_cast<BYTE *>(&current),sizeof(current),&bytes))return failure("share-service",GetLastError());
    if(current.dwCurrentState==SERVICE_RUNNING)return {{"ok",true}};
    const DWORD originalStartType=settings->dwStartType;bool started=false;
    const auto restoreConfig=qScopeGuard([&]{if(!started&&originalStartType!=SERVICE_AUTO_START)ChangeServiceConfigW(service,SERVICE_NO_CHANGE,originalStartType,SERVICE_NO_CHANGE,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr);});
    if(originalStartType!=SERVICE_AUTO_START&&!ChangeServiceConfigW(service,SERVICE_NO_CHANGE,SERVICE_AUTO_START,SERVICE_NO_CHANGE,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr))return failure("share-service",GetLastError());
    if(current.dwCurrentState==SERVICE_STOPPED&&!StartServiceW(service,0,nullptr)&&GetLastError()!=ERROR_SERVICE_ALREADY_RUNNING)return failure("share-service",GetLastError());
    QElapsedTimer deadline;deadline.start();
    while(deadline.elapsed()<20000){if(!QueryServiceStatusEx(service,SC_STATUS_PROCESS_INFO,reinterpret_cast<BYTE *>(&current),sizeof(current),&bytes))return failure("share-service",GetLastError());
        if(current.dwCurrentState==SERVICE_RUNNING){started=true;return {{"ok",true}};}
        if(current.dwCurrentState!=SERVICE_START_PENDING)return failure("share-service",current.dwWin32ExitCode?current.dwWin32ExitCode:ERROR_SERVICE_NOT_ACTIVE);
        QThread::msleep(qBound<DWORD>(100,current.dwWaitHint/10,1000));}
    return failure("share-service",ERROR_SERVICE_REQUEST_TIMEOUT);
}
QVariantMap inspectWindows(const QString &path){
    const auto local=QDir::fromNativeSeparators(path),native=QDir::toNativeSeparators(local);
    if(!QDir::isAbsolutePath(local)||local.startsWith("//")||local.size()>32767||local.contains(QChar::Null))return failure("share-path");
    const DWORD attributes=GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if(attributes==INVALID_FILE_ATTRIBUTES)return failure("share-path",GetLastError());
    if(!(attributes&FILE_ATTRIBUTE_DIRECTORY))return failure("share-not-folder");
    if(attributes&FILE_ATTRIBUTE_REPARSE_POINT)return failure("share-reparse");
    DWORD resume=0;int seen=0;QStringList matches;NET_API_STATUS status=0;
    do{
        LPBYTE bytes=nullptr;DWORD count=0,total=0;status=NetShareEnum(nullptr,2,&bytes,64*1024,&count,&total,&resume);
        const auto release=qScopeGuard([&]{if(bytes)NetApiBufferFree(bytes);});
        if(status==NERR_ServerNotStarted)return stoppedServerShares(local);
        if(status!=NERR_Success&&status!=ERROR_MORE_DATA)return failure("share-enumerate",status);
        const auto rows=reinterpret_cast<SHARE_INFO_2 *>(bytes);
        for(DWORD i=0;i<count;++i){if(++seen>4096)return failure("share-limit");
            if((rows[i].shi2_type&STYPE_SPECIAL)||((rows[i].shi2_type&STYPE_MASK)!=STYPE_DISKTREE)||!rows[i].shi2_path||!rows[i].shi2_netname)continue;
            if(normalized(QString::fromWCharArray(rows[i].shi2_path))==normalized(local))matches.append(QString::fromWCharArray(rows[i].shi2_netname));
        }
    }while(status==ERROR_MORE_DATA);
    if(matches.size()>1)return {{"ok",true},{"shared",true},{"editable",false},{"multiple",true}};
    if(matches.isEmpty())return {{"ok",true},{"shared",false},{"editable",true},{"permission","read"},{"proof",QString::fromLatin1(stamp(local,{},{}))}};
    const auto name=matches.first();LPBYTE data=nullptr;status=NetShareGetInfo(nullptr,const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(name.utf16())),502,&data);
    const auto release=qScopeGuard([&]{if(data)NetApiBufferFree(data);});if(status!=NERR_Success)return failure("share-security",status);
    const auto info=reinterpret_cast<SHARE_INFO_502 *>(data);
    if(!info->shi502_path||normalized(QString::fromWCharArray(info->shi502_path))!=normalized(local))return failure("share-changed");
    const auto security=descriptorBytes(info->shi502_security_descriptor);
    if(security.isEmpty())return failure("share-security");
    return {{"ok",true},{"shared",true},{"editable",true},{"name",name},{"permission",permission(info->shi502_security_descriptor)},
            {"proof",QString::fromLatin1(stamp(local,name,security))}};
}
QVariantMap applyWindows(const QString &path,const QVariantMap &request){
    const auto before=inspectWindows(path);if(!before.value("ok").toBool())return before;
    if(!before.value("editable").toBool()||request.value("proof")!=before.value("proof"))return failure("share-changed");
    const bool enabled=request.value("shared").toBool(),wasShared=before.value("shared").toBool();
    const auto mode=request.value("permission").toString();if(enabled&&mode!="read"&&mode!="full")return failure("share-permission");
    if((!enabled&&!wasShared)||(enabled&&wasShared&&mode==before.value("permission").toString()))return {{"ok",true}};
    if(before.value("serverStartRequired").toBool()){
        if(!request.value("startServer").toBool())return failure("share-service-confirmation");
        const auto started=startServer();if(!started.value("ok").toBool())return started;
        const auto current=inspectWindows(path);if(!current.value("ok").toBool())return current;
        if(current.value("proof")!=before.value("proof"))return failure("share-changed");
    }
    const auto normalizedPath=QDir::cleanPath(QDir::fromNativeSeparators(path));const auto native=QDir::toNativeSeparators(normalizedPath);
    QString name=before.value("name").toString();if(!wasShared){name=QFileInfo(normalizedPath).fileName();
        if(name.isEmpty()||name.size()>80||name.endsWith('.')||name.endsWith(' ')||name.contains(QRegularExpression("[\\\\/\\[\\]:;|=,+*?<>\"]")))return failure("share-name");}
    if(!enabled){if(!wasShared)return {{"ok",true}};const auto status=NetShareDel(nullptr,const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(name.utf16())),0);return status==NERR_Success?QVariantMap{{"ok",true}}:failure("share-delete",status);}
    BYTE everyone[SECURITY_MAX_SID_SIZE]{};DWORD length=sizeof(everyone);if(!CreateWellKnownSid(WinWorldSid,nullptr,everyone,&length))return failure("share-sid",GetLastError());
    LPBYTE existing=nullptr;PACL oldAcl=nullptr;BOOL present=FALSE,defaulted=FALSE;
    const auto releaseExisting=qScopeGuard([&]{if(existing)NetApiBufferFree(existing);});
    if(wasShared){const auto status=NetShareGetInfo(nullptr,const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(name.utf16())),502,&existing);if(status!=NERR_Success)return failure("share-security",status);
        const auto current=reinterpret_cast<SHARE_INFO_502 *>(existing);const auto descriptor=current->shi502_security_descriptor;
        if(!current->shi502_path||normalized(QString::fromWCharArray(current->shi502_path))!=normalized(normalizedPath)||
           QString::fromLatin1(stamp(normalizedPath,name,descriptorBytes(descriptor)))!=request.value("proof").toString())return failure("share-changed");
        if(!GetSecurityDescriptorDacl(descriptor,&present,&oldAcl,&defaulted)||!present||!oldAcl)return failure("share-custom-security");}
    EXPLICIT_ACCESSW access{};access.grfAccessPermissions=mode=="full"?FILE_ALL_ACCESS:(FILE_GENERIC_READ|FILE_GENERIC_EXECUTE);access.grfAccessMode=SET_ACCESS;access.grfInheritance=NO_INHERITANCE;
    access.Trustee.TrusteeForm=TRUSTEE_IS_SID;access.Trustee.TrusteeType=TRUSTEE_IS_WELL_KNOWN_GROUP;access.Trustee.ptstrName=reinterpret_cast<LPWSTR>(everyone);
    PACL acl=nullptr;const auto aclStatus=SetEntriesInAclW(1,&access,oldAcl,&acl);if(aclStatus!=ERROR_SUCCESS)return failure("share-acl",aclStatus);
    const auto releaseAcl=qScopeGuard([&]{LocalFree(acl);});SECURITY_DESCRIPTOR descriptor{};
    if(!InitializeSecurityDescriptor(&descriptor,SECURITY_DESCRIPTOR_REVISION)||!SetSecurityDescriptorDacl(&descriptor,TRUE,acl,FALSE))return failure("share-acl",GetLastError());
    DWORD error=0;NET_API_STATUS status=0;
    if(wasShared){SHARE_INFO_1501 info{};info.shi1501_security_descriptor=&descriptor;status=NetShareSetInfo(nullptr,const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(name.utf16())),1501,reinterpret_cast<LPBYTE>(&info),&error);}
    else {SHARE_INFO_502 info{};info.shi502_netname=const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(name.utf16()));info.shi502_type=STYPE_DISKTREE;
        info.shi502_permissions=0;info.shi502_max_uses=DWORD(-1);info.shi502_path=const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(native.utf16()));info.shi502_security_descriptor=&descriptor;
        status=NetShareAdd(nullptr,502,reinterpret_cast<LPBYTE>(&info),&error);}
    return status==NERR_Success?QVariantMap{{"ok",true}}:failure("share-update",status);
}
#endif
}
QVariantMap inspect(const QString &path){
#ifdef Q_OS_WIN
    return inspectWindows(path);
#else
    Q_UNUSED(path);return failure("share-unsupported");
#endif
}
QVariantMap update(const QString &path,const QVariantMap &request,bool allowElevation){
    const auto proof=request.value("proof").toString(),mode=request.value("permission").toString();
    if(request.value("shared").metaType().id()!=QMetaType::Bool||!QRegularExpression("^[0-9a-f]{64}$").match(proof).hasMatch()||
       (request.value("shared").toBool()&&mode!="read"&&mode!="full"))return failure("share-input");
#ifdef Q_OS_WIN
    auto result=applyWindows(path,request);
    if(result.value("ok").toBool()||result.value("code").toULongLong()!=ERROR_ACCESS_DENIED||!allowElevation)return result;
    const QVariantMap payload{{"path",path},{"request",request},{"parent",qulonglong(GetCurrentProcessId())}};
    const auto encoded=QJsonDocument::fromVariant(payload).toJson(QJsonDocument::Compact).toBase64(QByteArray::Base64UrlEncoding|QByteArray::OmitTrailingEquals);
    if(encoded.size()>30000)return failure("share-elevation-input");
    const auto executable=QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    const auto parameters=QStringLiteral("--file-share-helper ")+QString::fromLatin1(encoded);
    SHELLEXECUTEINFOW launch{};launch.cbSize=sizeof(launch);launch.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
    launch.lpVerb=L"runas";launch.lpFile=reinterpret_cast<LPCWSTR>(executable.utf16());launch.lpParameters=reinterpret_cast<LPCWSTR>(parameters.utf16());launch.nShow=SW_HIDE;
    if(!ShellExecuteExW(&launch)||!launch.hProcess)return failure("share-elevation",GetLastError());
    const auto release=qScopeGuard([&]{CloseHandle(launch.hProcess);});
    const auto wait=WaitForSingleObject(launch.hProcess,110000);if(wait!=WAIT_OBJECT_0)return failure("share-elevation-wait",wait==WAIT_TIMEOUT?ERROR_TIMEOUT:GetLastError());
    DWORD code=1;if(!GetExitCodeProcess(launch.hProcess,&code))return failure("share-elevation-wait",GetLastError());
    return code==0?QVariantMap{{"ok",true}}:failure("share-elevation-result",code);
#else
    Q_UNUSED(path);Q_UNUSED(request);Q_UNUSED(allowElevation);return failure("share-unsupported");
#endif
}
int elevatedMain(int argc,char **argv){
#ifdef Q_OS_WIN
    if(argc!=3)return ERROR_INVALID_PARAMETER;QCoreApplication app(argc,argv);
    const auto encoded=QByteArray(argv[2]);if(encoded.size()>30000)return ERROR_INVALID_PARAMETER;
    QJsonParseError error{};const auto document=QJsonDocument::fromJson(QByteArray::fromBase64(encoded,QByteArray::Base64UrlEncoding),&error);
    if(error.error!=QJsonParseError::NoError||!document.isObject())return ERROR_INVALID_PARAMETER;
    const auto payload=document.object().toVariantMap();const auto path=payload.value("path").toString();const auto request=payload.value("request").toMap();
    const auto pid=payload.value("parent").toUInt();HANDLE parent=OpenProcess(SYNCHRONIZE,FALSE,pid);if(!parent)return ERROR_CANCELLED;
    const auto release=qScopeGuard([&]{CloseHandle(parent);});if(WaitForSingleObject(parent,0)!=WAIT_TIMEOUT)return ERROR_CANCELLED;
    const auto result=update(path,request,false);if(result.value("ok").toBool())return 0;
    const auto code=result.value("code").toUInt();return code?int(code):int(ERROR_GEN_FAILURE);
#else
    Q_UNUSED(argc);Q_UNUSED(argv);return 1;
#endif
}
}
