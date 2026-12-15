#include "file_locations.h"
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>
#include <QLibrary>
#include <QScopeGuard>
#include <QCoreApplication>
#ifdef Q_OS_WIN
#include "file_manager_integration.h"
#include <qt_windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <wrl/client.h>
#else
#include <dirent.h>
#include <cerrno>
#endif

bool FileLocations::usesNetworkPathLane(const QString &path){
    const auto normalized=QDir::fromNativeSeparators(path);
    bool remote=normalized.startsWith("//")||normalized.startsWith("smb:",Qt::CaseInsensitive)||normalized.startsWith("shell:",Qt::CaseInsensitive)||normalized.startsWith("::{");
#ifdef Q_OS_WIN
    if(!remote&&normalized.size()>=2&&normalized[1]==':')remote=isMappedNetworkDrive(normalized.front());
#endif
    return remote;
}

#ifdef Q_OS_WIN
bool FileLocations::networkDosDevice(QStringView target){
    return target.contains(u"\\Mup\\",Qt::CaseInsensitive)
        ||target.contains(u"\\LanmanRedirector\\",Qt::CaseInsensitive)
        ||target.startsWith(u"\\Device\\hgfs\\",Qt::CaseInsensitive)
        ||target.startsWith(u"\\Device\\VBoxMiniRdr\\",Qt::CaseInsensitive)
        ||target.startsWith(u"\\Device\\WebDavRedirector\\",Qt::CaseInsensitive);
}
bool FileLocations::isMappedNetworkDrive(QChar driveLetter){
    const auto letter=driveLetter.toUpper().unicode();
    if(letter<'A'||letter>'Z')return false;
    const wchar_t drive[]{wchar_t(letter),L':',L'\0'};
    wchar_t target[512];
    if(QueryDosDeviceW(drive,target,DWORD(std::size(target))))return networkDosDevice(QStringView(target));
    if(GetLastError()==ERROR_INSUFFICIENT_BUFFER){
        QVector<wchar_t> extended(32768);
        if(QueryDosDeviceW(drive,extended.data(),DWORD(extended.size())))return networkDosDevice(QStringView(extended.constData()));
    }
    // Remembered network mappings may have no DOS device while disconnected.
    const wchar_t key[]{L'N',L'e',L't',L'w',L'o',L'r',L'k',L'\\',wchar_t(letter),L'\0'};
    HKEY handle=nullptr;if(RegOpenKeyExW(HKEY_CURRENT_USER,key,0,KEY_QUERY_VALUE,&handle)!=ERROR_SUCCESS)return false;
    DWORD type=0,bytes=0;const auto status=RegQueryValueExW(handle,L"RemotePath",nullptr,&type,nullptr,&bytes);RegCloseKey(handle);
    return status==ERROR_SUCCESS&&(type==REG_SZ||type==REG_EXPAND_SZ)&&bytes>sizeof(wchar_t);
}
#endif

namespace {
QString addressText(QString address){
    address=address.trimmed();
    if(address.size()>1&&((address.front()=='"'&&address.back()=='"')||(address.front()=='\''&&address.back()=='\'')))address=address.mid(1,address.size()-2);
    return address;
}
}
namespace FileLocations {
QString rebasePath(const QString &path,const QString &before,const QString &after){
    if(path.isEmpty()||before.isEmpty())return path;
    const auto value=QDir::cleanPath(QDir::fromNativeSeparators(path));
    const auto source=QDir::cleanPath(QDir::fromNativeSeparators(before));
#ifdef Q_OS_WIN
    constexpr auto sensitivity=Qt::CaseInsensitive;
#else
    constexpr auto sensitivity=Qt::CaseSensitive;
#endif
    if(value.compare(source,sensitivity)!=0&&!value.startsWith(source+'/',sensitivity))return path;
    return QDir::cleanPath(QDir::fromNativeSeparators(after))+value.mid(source.size());
}
QString readFailureMessage(const QString &path,const QVariantMap &receipt){
    const auto normalized=QDir::fromNativeSeparators(path);
    const bool remote=receipt.value("network").toBool()||!networkAddress(normalized).isEmpty()||normalized.startsWith("//");
    const int status=receipt.value("nativeStatus").toInt();
#ifdef Q_OS_WIN
    const bool denied=status==ERROR_ACCESS_DENIED||status==ERROR_NETWORK_ACCESS_DENIED||status==ERROR_PRIVILEGE_NOT_HELD;
    const bool missing=status==ERROR_FILE_NOT_FOUND||status==ERROR_PATH_NOT_FOUND||status==ERROR_DIRECTORY;
    const bool networkFailure=status==ERROR_BAD_NETPATH||status==ERROR_BAD_NET_NAME||status==ERROR_NETWORK_UNREACHABLE||status==ERROR_NETNAME_DELETED||status==ERROR_NO_NETWORK||status==ERROR_CONNECTION_UNAVAIL||(remote&&status==ERROR_SEM_TIMEOUT);
#else
    const bool denied=status==EACCES||status==EPERM;
    const bool missing=status==ENOENT||status==ENOTDIR;
    const bool networkFailure=status==ENETDOWN||status==ENETUNREACH||status==EHOSTUNREACH||(remote&&status==ETIMEDOUT)||status==ECONNREFUSED||status==ECONNRESET||status==ENOTCONN;
#endif
    if(denied)return QString::fromUtf16(u"\u8bbf\u95ee\u88ab\u62d2\u7edd\uff0c\u8bf7\u68c0\u67e5\u6743\u9650");
    if(missing)return QString::fromUtf16(u"\u8def\u5f84\u4e0d\u5b58\u5728\u6216\u5df2\u4e0d\u53ef\u7528");
    if(networkFailure)return QString::fromUtf16(u"\u65e0\u6cd5\u8bbf\u95ee\u7f51\u7edc\u4f4d\u7f6e\uff0c\u8bf7\u68c0\u67e5\u7f51\u7edc\u8fde\u63a5\u6216\u5171\u4eab\u8def\u5f84");
    if(remote)return QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u7f51\u7edc\u4f4d\u7f6e");
    return QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u6b64\u4f4d\u7f6e");
}
BrowserLocation browserLocation(QString address){
    address=addressText(address);
    const auto computerTitle=QString::fromUtf16(u"\u6b64\u7535\u8111");
    if(address.isEmpty())return {true,{},computerTitle};
    if(address.size()>32768||address.contains(QChar::Null))return {};
    if(address=="//"||address==QString::fromLatin1("\\\\"))return {};
#ifdef Q_OS_WIN
    if(address.startsWith("::{")||address.startsWith("shell:",Qt::CaseInsensitive)){
        while(address.endsWith('/')||address.endsWith('\\'))address.chop(1);
        if(address.compare("::{20D04FE0-3AEA-1069-A2D8-08002B30309D}",Qt::CaseInsensitive)==0||
           address.compare("shell:MyComputerFolder",Qt::CaseInsensitive)==0)return {true,{},computerTitle};
        // Admission is lexical. Binding a Shell namespace can wait on arbitrary
        // providers and belongs exclusively to the disposable helper.
        return {true,address,{},true};
    }
#endif
    const auto network=networkAddress(address);
    if(!network.isEmpty()){
        const auto path=localAddress(address,{});
        return {true,path,QDir::toNativeSeparators(path)};
    }
    if(address.startsWith("file:",Qt::CaseInsensitive)){
        const QUrl url(address);if(!url.isLocalFile())return {};address=url.toLocalFile();
    }
    address=QDir::fromNativeSeparators(address);
    if(!QDir::isAbsolutePath(address))return {};
    address=QDir::cleanPath(localAddress(QDir::cleanPath(address),{}));
    return {true,address,QDir::toNativeSeparators(address)};
}
QVariantMap browserLocationInHelper(const QString &address){
    if(!QCoreApplication::instance()||!QCoreApplication::arguments().contains("--file-shell-host"))return {{"ok",false}};
    auto location=browserLocation(address);
#ifdef Q_OS_WIN
    if(location.valid&&location.nativePending){
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        const auto releaseCom=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
        PIDLIST_ABSOLUTE item=nullptr,computer=nullptr;
        const auto releaseItem=qScopeGuard([&]{CoTaskMemFree(item);CoTaskMemFree(computer);});
        auto status=SHParseDisplayName(reinterpret_cast<LPCWSTR>(location.directory.utf16()),nullptr,&item,0,nullptr);
        if(FAILED(status))return {{"ok",false},{"nativeStatus",qlonglong(status)}};
        if(SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_ComputerFolder,0,nullptr,&computer))&&ILIsEqual(item,computer))location=browserLocation({});
        else {
            Microsoft::WRL::ComPtr<IShellItem> shellItem;SFGAOF attributes=0;
            status=SHCreateItemFromIDList(item,IID_PPV_ARGS(&shellItem));
            if(SUCCEEDED(status))status=shellItem->GetAttributes(SFGAO_FILESYSTEM|SFGAO_FOLDER,&attributes);
            if(FAILED(status))return {{"ok",false},{"nativeStatus",qlonglong(status)}};
            if((attributes&(SFGAO_FILESYSTEM|SFGAO_FOLDER))!=(SFGAO_FILESYSTEM|SFGAO_FOLDER))
                return {{"ok",false},{"systemNamespace",true},{"address",location.directory}};
            PWSTR name=nullptr;const auto releaseName=qScopeGuard([&]{CoTaskMemFree(name);});
            status=SHGetNameFromIDList(item,SIGDN_FILESYSPATH,&name);
            if(FAILED(status)||!name)return {{"ok",false},{"nativeStatus",qlonglong(status)}};
            location=browserLocation(QString::fromWCharArray(name));
        }
    }
#endif
    return {{"ok",location.valid&&!location.nativePending},{"path",location.directory},{"title",location.title}};
}
QVariantMap openSystemNamespaceInHelper(const QString &address){
#ifdef Q_OS_WIN
    if(!QCoreApplication::instance()||!QCoreApplication::arguments().contains("--file-shell-host"))return {{"ok",false}};
    const auto admission=browserLocationInHelper(address);if(!admission.value("systemNamespace").toBool())return {{"ok",false}};
    const auto target=admission.value("address").toString();
    return {{"ok",FileManagerIntegration::launchSystemExplorer(target.startsWith("::{")?"shell:"+target:target)}};
#else
    Q_UNUSED(address);return {{"ok",false}};
#endif
}
bool terminalCommand(const QString &address){
    const auto command=address.trimmed().toLower();
    return QStringList{"cmd","cmd.exe","powershell","powershell.exe","pwsh","pwsh.exe","terminal","x-terminal-emulator"}.contains(command);
}
Terminal terminal(const QString &address,const QString &directory){
    Terminal result;if(!terminalCommand(address))return result;
    const auto command=address.trimmed().toLower();result.environment=QProcessEnvironment::systemEnvironment();
    result.directory=directory.isEmpty()?QDir::homePath():directory;
#ifdef Q_OS_WIN
    const auto system=QDir(qEnvironmentVariable("SystemRoot")).filePath("System32");
    if(command.startsWith("powershell"))result.program=QDir(system).filePath("WindowsPowerShell/v1.0/powershell.exe");
    else if(command.startsWith("pwsh"))result.program=QStandardPaths::findExecutable("pwsh.exe");
    else result.program=QDir(system).filePath("cmd.exe");
    if(result.program.endsWith("cmd.exe",Qt::CaseInsensitive)){
        result.arguments={"/D","/V:OFF"};
        if(QDir::fromNativeSeparators(result.directory).startsWith("//")){
            result.environment.insert("FRAME_BROWSER_DIRECTORY",QDir::toNativeSeparators(result.directory));
            result.arguments.append({"/K","pushd \"%FRAME_BROWSER_DIRECTORY%\""});result.directory=QDir::homePath();
        }
    }else result.arguments={"-NoExit"};
#else
    if(command.startsWith("pwsh")||command.startsWith("powershell"))result.program=QStandardPaths::findExecutable("pwsh");
    else for(const auto &name:QStringList{"xdg-terminal-exec","x-terminal-emulator","xfce4-terminal","konsole","gnome-terminal","xterm"}){
        result.program=QStandardPaths::findExecutable(name);if(!result.program.isEmpty())break;
    }
#endif
    if(result.program.isEmpty()||!QFileInfo(result.program).isExecutable())result.program.clear();return result;
}
void prepareTerminalProcess(QProcess &process){
    if(process.property("interactiveTerminalPrepared").toBool())return;
    process.setProperty("interactiveTerminalPrepared",true);
#ifdef Q_OS_WIN
    const auto previous=process.createProcessArgumentsModifier();
    process.setCreateProcessArgumentsModifier([previous](QProcess::CreateProcessArguments *arguments){
        if(previous)previous(arguments);
        arguments->flags=(arguments->flags&~DWORD(CREATE_NO_WINDOW|DETACHED_PROCESS))|CREATE_NEW_CONSOLE;
        if(arguments->startupInfo){
            arguments->startupInfo->dwFlags&=~DWORD(STARTF_USESTDHANDLES|STARTF_FORCEOFFFEEDBACK);
            arguments->startupInfo->dwFlags|=STARTF_USESHOWWINDOW;
            arguments->startupInfo->wShowWindow=SW_SHOWNORMAL;
        }
    });
#endif
}
bool openTerminal(const QString &address,const QString &directory){
    const auto plan=terminal(address,directory);if(plan.program.isEmpty())return false;
    QProcess process;process.setProgram(plan.program);process.setArguments(plan.arguments);process.setWorkingDirectory(plan.directory);process.setProcessEnvironment(plan.environment);
    prepareTerminalProcess(process);
    return process.startDetached();
}
QString localAddress(QString address,const QString &directory){
    address=addressText(address);
    if(address=="//"||address==QString::fromLatin1("\\\\"))return {};
    const auto network=networkAddress(address);
    if(!network.isEmpty()){
        const QUrl uri(network);return "//"+uri.host()+uri.path(QUrl::FullyDecoded);
    }
    if(address.startsWith("file:",Qt::CaseInsensitive)){const QUrl url(address);if(!url.isLocalFile())return {};address=url.toLocalFile();}
    if(address.contains(QChar::Null)||address.contains("://"))return {};
    address=QDir::fromNativeSeparators(address);
#ifdef Q_OS_WIN
    // File URLs and copied local links may retain the URI's slash before a
    // Windows drive designator. Never apply this to UNC or POSIX-shaped paths.
    if(address.size()>=3&&address[0]=='/'&&address[1].isLetter()&&address[1].unicode()<128&&address[2]==':'&&
       (address.size()==3||address[3]=='/'))address.remove(0,1);
    if(address.size()==2&&address[0].isLetter()&&address[0].unicode()<128&&address[1]==':')address+='/';
    // Windows accepts either drive-letter case, but visible navigation state
    // must have one spelling before it is published to title tabs and bars.
    if(address.size()>=2&&address[0].isLetter()&&address[0].unicode()<128&&address[1]==':')address[0]=address[0].toUpper();
#endif
    if(!address.isEmpty()&&!QDir::isAbsolutePath(address))address=QDir(directory).absoluteFilePath(address);
    return address;
}
QString networkAddress(QString address){
    address=addressText(address);
    if(address.size()>32768||address.contains(QChar::Null))return {};
    if(address.startsWith("file:",Qt::CaseInsensitive)){
        const QUrl file(address);if(!file.isLocalFile())return {};address=file.toLocalFile();
    }
    address.replace('\\','/');QUrl uri;
    if(address.startsWith("//")){uri=QUrl::fromLocalFile(address);uri.setScheme("smb");}
    else {if(!address.startsWith("smb:",Qt::CaseInsensitive))return {};uri=QUrl(address);}
    if(!uri.isValid()||uri.scheme().compare("smb",Qt::CaseInsensitive)||uri.host().isEmpty()||!uri.userInfo().isEmpty()||uri.hasQuery()||uri.hasFragment())return {};
    const auto path=QDir::cleanPath('/'+uri.path().split('/',Qt::SkipEmptyParts).join('/'));
    uri.setPath(path=="/"?QString():path);
    return uri.toString(QUrl::FullyEncoded);
}
QString networkServer(const QString &address){
    const auto normalized=networkAddress(address);if(normalized.isEmpty())return {};
    const QUrl uri(normalized);
    return (uri.path().isEmpty()||uri.path()=="/")&&!uri.hasQuery()&&!uri.hasFragment()?uri.host():QString();
}
QVariantMap directoryReadiness(const QString &path){
    QVariantMap result{{"ok",false},{"path",path},{"stage","directory-readiness"}};
#ifdef Q_OS_WIN
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    const auto release=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
    using Microsoft::WRL::ComPtr;ComPtr<IShellItem> folder;ComPtr<IEnumShellItems> entries;
    const auto native=QDir::toNativeSeparators(path);
    HRESULT status=SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(native.utf16()),nullptr,IID_PPV_ARGS(&folder));
    if(SUCCEEDED(status)&&!folder)status=E_UNEXPECTED;
    if(SUCCEEDED(status))status=folder->BindToHandler(nullptr,BHID_EnumItems,IID_PPV_ARGS(&entries));
    ULONG fetched=0;ComPtr<IShellItem> first;
    if(SUCCEEDED(status)&&!entries)status=E_UNEXPECTED;
    if(SUCCEEDED(status))status=entries->Next(1,&first,&fetched);
    // Binding/Next establish the provider session without opening an Explorer
    // window. S_FALSE is a valid empty enumeration; failures are never empty.
    if(SUCCEEDED(status)){
        SFGAOF attributes=SFGAO_FOLDER;status=folder->GetAttributes(SFGAO_FOLDER,&attributes);
        if(SUCCEEDED(status)&&!(attributes&SFGAO_FOLDER))status=HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    }
    result.insert("nativeStatus",QString("0x%1").arg(quint32(status),8,16,QChar('0')));
    result.insert("ok",SUCCEEDED(status));if(SUCCEEDED(status))result.insert("empty",fetched==0);
#else
    DIR *directory=opendir(QFile::encodeName(path).constData());
    if(!directory){result.insert("nativeStatus",errno);return result;}
    const auto close=qScopeGuard([&]{closedir(directory);});bool found=false;errno=0;
    while(const auto *entry=readdir(directory)){
        const QByteArray name(entry->d_name);if(name!="."&&name!=".."){found=true;break;}
    }
    const int error=errno;result.insert("nativeStatus",error);result.insert("ok",error==0);if(!error)result.insert("empty",!found);
#endif
    return result;
}
QVariantMap resolveNetworkLocation(const QString &address){
    const auto normalized=networkAddress(address);if(normalized.isEmpty())return {{"ok",false}};
#ifdef Q_OS_WIN
    return directoryReadiness(localAddress(address,{}));
#else
    QLibrary gio("libgio-2.0.so.0");gio.setLoadHints(QLibrary::PreventUnloadHint);
    const auto fileForUri=reinterpret_cast<void *(*)(const char *)>(gio.resolve("g_file_new_for_uri"));
    const auto pathOf=reinterpret_cast<char *(*)(void *)>(gio.resolve("g_file_get_path"));
    const auto unref=reinterpret_cast<void (*)(void *)>(gio.resolve("g_object_unref"));
    const auto freeValue=reinterpret_cast<void (*)(void *)>(gio.resolve("g_free"));
    const auto mount=reinterpret_cast<void (*)(void *,int,void *,void *,void (*)(void *,void *,void *),void *)>(gio.resolve("g_file_mount_enclosing_volume"));
    const auto finish=reinterpret_cast<int (*)(void *,void *,void **)>(gio.resolve("g_file_mount_enclosing_volume_finish"));
    const auto operationNew=reinterpret_cast<void *(*)()>(gio.resolve("g_mount_operation_new"));
    const auto loopNew=reinterpret_cast<void *(*)(void *,int)>(gio.resolve("g_main_loop_new"));
    const auto loopRun=reinterpret_cast<void (*)(void *)>(gio.resolve("g_main_loop_run"));
    const auto loopQuit=reinterpret_cast<void (*)(void *)>(gio.resolve("g_main_loop_quit"));
    const auto loopUnref=reinterpret_cast<void (*)(void *)>(gio.resolve("g_main_loop_unref"));
    const auto errorFree=reinterpret_cast<void (*)(void *)>(gio.resolve("g_error_free"));
    const auto queryInfo=reinterpret_cast<void *(*)(void *,const char *,int,void *,void **)>(gio.resolve("g_file_query_info"));
    const auto fileType=reinterpret_cast<int (*)(void *)>(gio.resolve("g_file_info_get_file_type"));
    if(!fileForUri||!pathOf||!unref||!freeValue||!mount||!finish||!operationNew||!loopNew||!loopRun||!loopQuit||!loopUnref||!errorFree)return {{"ok",false}};
    auto *file=fileForUri(normalized.toUtf8().constData());if(!file)return {{"ok",false}};auto release=qScopeGuard([&]{unref(file);});
    const auto nativePath=[&]{char *value=pathOf(file);const auto path=QString::fromUtf8(value?value:"");if(value)freeValue(value);return path;};
    auto path=nativePath();if(!path.isEmpty()&&QFileInfo(path).isDir())return directoryReadiness(path);
    const auto serverReceipt=[&]()->QVariantMap{
        if(networkServer(address).isEmpty()||!queryInfo||!fileType)return {};
        void *error=nullptr;auto *info=queryInfo(file,"standard::type",0,nullptr,&error);
        if(error)errorFree(error);if(!info)return {};
        const auto releaseInfo=qScopeGuard([&]{unref(info);});
        if(fileType(info)!=2)return {};
        return {{"ok",true},{"path",localAddress(address,{})},{"kind","server"}};
    };
    const auto currentServer=serverReceipt();if(currentServer.value("ok").toBool())return currentServer;
    void *operation=nullptr;QLibrary gtk("libgtk-3.so.0");gtk.setLoadHints(QLibrary::PreventUnloadHint);
    const auto initialize=reinterpret_cast<int (*)(int *,char ***)>(gtk.resolve("gtk_init_check"));
    const auto gtkOperation=reinterpret_cast<void *(*)(void *)>(gtk.resolve("gtk_mount_operation_new"));
    if(initialize&&gtkOperation&&initialize(nullptr,nullptr))operation=gtkOperation(nullptr);
    if(!operation)operation=operationNew();if(!operation)return {{"ok",false}};auto releaseOperation=qScopeGuard([&]{unref(operation);});
    auto *loop=loopNew(nullptr,0);if(!loop)return {{"ok",false}};auto releaseLoop=qScopeGuard([&]{loopUnref(loop);});
    struct Completion {void *loop;int (*finish)(void *,void *,void **);void (*quit)(void *);void (*freeError)(void *);};
    Completion state{loop,finish,loopQuit,errorFree};
    mount(file,0,operation,nullptr,[](void *source,void *result,void *data){auto *state=static_cast<Completion *>(data);void *error=nullptr;state->finish(source,result,&error);if(error)state->freeError(error);state->quit(state->loop);},&state);
    loopRun(loop);path=nativePath();
    if(!path.isEmpty())return directoryReadiness(path);
    const auto server=serverReceipt();return server.isEmpty()?QVariantMap{{"ok",false},{"stage","network-provider"}}:server;
#endif
}
}

