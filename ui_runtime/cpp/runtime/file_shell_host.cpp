#include "file_shell_commands.h"
#include "file_shell_registration_catalog.h"
#include "native_shell_menu.h"
#include "file_image_preview.h"
#include "file_png_stream.h"
#include "file_exr_thumbnail.h"
#include "file_native_image.h"
#include "native_bitmap_image.h"
#include "file_types.h"
#include <QImageReader>
#include "file_locations.h"
#include "file_directory_snapshot.h"
#include "ui/models/file_star_results.h"
#include "file_shell_window_adapter.h"
#include "file_shortcut_properties.h"
#include "file_share_properties.h"
#include "file_reveal.h"
#include "thunar_custom_actions.h"
#include "file_manager_integration.h"
#include "ui/models/system_file_icons.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QUrl>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QLibrary>
#include <QMimeDatabase>
#include <QMap>
#include <QSet>
#include <QImage>
#include <algorithm>
#include <QBuffer>
#include <QRegularExpression>
#include <QtEndian>
#include <vector>
#include <mutex>
#include <atomic>
#include <memory>
#include <cstdio>
#include <QThreadPool>
#include "file_creation.h"
#include <QRunnable>
QVariantMap fileShellThumbnail(const QString &path,int side);
QVariantMap fileShellSelectPaths(const QVariantMap &request);
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include "background_view_site.h"
namespace {
struct PropertySheetWatch {HWND sheet=nullptr;bool shown=false;};
thread_local PropertySheetWatch *propertySheetWatch=nullptr;
void CALLBACK propertySheetEvent(HWINEVENTHOOK,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD){
    auto *watch=propertySheetWatch;if(!watch||object!=OBJID_WINDOW||child!=CHILDID_SELF||!window)return;
    if(event==EVENT_OBJECT_SHOW){wchar_t name[32]{};if(GetClassNameW(window,name,32)&&wcscmp(name,L"#32770")==0){watch->sheet=window;watch->shown=true;}}
    PostThreadMessageW(GetCurrentThreadId(),WM_APP+92,0,0);
}
}
#include <shellapi.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <winnetwk.h>
#include <wrl/client.h>
#include <fcntl.h>
#include <io.h>
#endif

namespace {
bool validPath(const QString &path){return FileShellCommands::validNativePath(path);}
QVariantMap failed(){return {{"ok",false}};}
bool sendCommandFrame(const QVariantMap &row){
    auto frame=QJsonDocument::fromVariant(row).toJson(QJsonDocument::Compact);frame.append('\n');
    if(frame.size()>4*1024*1024)return false;
    return std::fwrite(frame.constData(),1,size_t(frame.size()),stdout)==size_t(frame.size())&&std::fflush(stdout)==0;
}
QVariantMap openDefaultInHelper(const QString &path){
    if(!QFileInfo(path).exists())return failed();
#ifdef Q_OS_WIN
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    const auto release=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
    const auto native=QDir::toNativeSeparators(path);
    const auto directory=QDir::toNativeSeparators(QFileInfo(path).absolutePath());
    SHELLEXECUTEINFOW execute{};execute.cbSize=sizeof(execute);
    execute.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;execute.lpFile=reinterpret_cast<LPCWSTR>(native.utf16());execute.nShow=SW_SHOWNORMAL;
    execute.lpDirectory=reinterpret_cast<LPCWSTR>(directory.utf16());
    const bool success=ShellExecuteExW(&execute)!=FALSE;
    return {{"ok",success},{"nativeStatus",success?0:int(GetLastError())}};
#else
    QLibrary library("libgio-2.0.so.0");
    const auto launch=reinterpret_cast<int (*)(const char *,void *,void **)>(library.resolve("g_app_info_launch_default_for_uri"));
    const auto release=reinterpret_cast<void (*)(void *)>(library.resolve("g_error_free"));
    if(!launch||!release)return failed();void *error=nullptr;
    const auto uri=QUrl::fromLocalFile(path).toEncoded();const bool success=launch(uri.constData(),nullptr,&error)!=0;if(error)release(error);
    return {{"ok",success}};
#endif
}
#ifdef Q_OS_WIN
using Microsoft::WRL::ComPtr;
QVariantMap registeredCommandCatalog();
QString caption(QString value){
    value=value.section('\t',0,0);value.remove(QRegularExpression("\\s*\\(&[A-Za-z]\\)\\s*$"));QString result;
    for(int i=0;i<value.size();++i){if(value[i]=='&'){if(i+1<value.size()&&value[i+1]=='&'){result+='&';++i;}continue;}result+=value[i];}
    return result.trimmed();
}
QVariantMap win32CommandResult(DWORD status){
    QVariantMap result{{"ok",status==ERROR_SUCCESS},{"nativeStatus",QString::number(status)},{"nativeFacility","win32"}};
    if(status!=ERROR_SUCCESS){
        wchar_t message[1024]{};
        if(status==ERROR_EXTENDED_ERROR){DWORD providerStatus=0;wchar_t provider[256]{};
            if(WNetGetLastErrorW(&providerStatus,message,DWORD(std::size(message)),provider,DWORD(std::size(provider)))==NO_ERROR){
                result.insert("providerStatus",QString::number(providerStatus));result.insert("nativeMessage",QString::fromWCharArray(message).trimmed());
            }
        }else if(FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,status,0,message,DWORD(std::size(message)),nullptr))
            result.insert("nativeMessage",QString::fromWCharArray(message).trimmed());
    }
    return result;
}
QString encodedIcon(const QImage &image){
    if(image.isNull()||image.width()>256||image.height()>256)return {};
    QByteArray bytes;QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);if(!image.save(&buffer,"PNG")||bytes.size()>65536)return {};
    return QString::fromLatin1(bytes.toBase64());
}
QString menuBitmap(HBITMAP bitmap){
    if(quintptr(bitmap)<=11||bitmap==HBMMENU_CALLBACK)return {};
    return encodedIcon(NativeBitmapImage::fromHandle(bitmap,256));
}
struct AssociatedCommand {
    QVariantMap row;
    ComPtr<IAssocHandler> handler;
};
QList<AssociatedCommand> associatedCommands(const QStringList &paths,IDataObject *selection,QMap<QString,QString> *menuIcons=nullptr){
    QList<AssociatedCommand> result;
    if(paths.isEmpty()||(!selection&&!menuIcons))return result;
    QMap<QString,bool> extensions;
    for(const auto &path:paths){
        if(!QFileInfo(path).isFile())return {};
        const auto suffix=QFileInfo(path).suffix();
        if(suffix.size()>128)return {};
        const auto extension=suffix.isEmpty()?QString():'.'+suffix.toLower();const bool text=FileTypes::textAssociation(path);
        if(extensions.contains(extension))extensions[extension]=extensions.value(extension)&&text;else extensions.insert(extension,text);
    }
    QSet<QString> common;bool first=true;
    for(auto it=extensions.cbegin();it!=extensions.cend();++it){
        const auto &extension=it.key();
        QSet<QString> present;
        QStringList associations;if(!extension.isEmpty())associations.append(extension);
        // Text-family formats share the system's registered plain-text editors,
        // including script formats for which Explorer recommends no direct verb.
        // Never use the global "all applications" inventory as an applicability list.
        if(extension!=".txt"&&it.value())associations.append(".txt");
        for(const auto &association:associations){
        ComPtr<IEnumAssocHandlers> handlers;
        if(FAILED(SHAssocEnumHandlers(reinterpret_cast<LPCWSTR>(association.utf16()),ASSOC_FILTER_RECOMMENDED,handlers.GetAddressOf())))continue;
        for(int i=0;i<64;++i){
            ComPtr<IAssocHandler> handler;if(handlers->Next(1,handler.GetAddressOf(),nullptr)!=S_OK)break;
            LPWSTR name=nullptr,title=nullptr,iconPath=nullptr;int iconIndex=0;
            auto release=qScopeGuard([&]{CoTaskMemFree(name);CoTaskMemFree(title);CoTaskMemFree(iconPath);});
            const bool menuIcon=menuIcons&&paths.size()==1&&!extension.isEmpty()&&association==extension;
            const bool hasName=selection&&SUCCEEDED(handler->GetName(&name))&&name;
            const bool hasTitle=(hasName||menuIcon)&&SUCCEEDED(handler->GetUIName(&title))&&title;
            QString icon;bool iconRead=false,iconAvailable=false;
            const auto readIcon=[&]{
                if(iconRead)return;iconRead=true;
                if(FAILED(handler->GetIconLocation(&iconPath,&iconIndex))||!iconPath)return;
                HICON largeIcon=nullptr,smallIcon=nullptr;SHDefExtractIconW(iconPath,iconIndex,0,&largeIcon,&smallIcon,MAKELONG(32,16));
                if(smallIcon||largeIcon){iconAvailable=true;icon=encodedIcon(QImage::fromHICON(smallIcon?smallIcon:largeIcon));}
                if(largeIcon)DestroyIcon(largeIcon);if(smallIcon)DestroyIcon(smallIcon);
            };
            // Native menu artwork uses the last nonempty icon by display name,
            // even when GetName fails or a handler duplicates an earlier one.
            if(menuIcon&&hasTitle){readIcon();if(!icon.isEmpty())menuIcons->insert(caption(QString::fromWCharArray(title)).toCaseFolded(),icon);}
            if(!hasName||!hasTitle)continue;
            const auto identity=QString::fromWCharArray(name).toCaseFolded();
            if(identity.isEmpty()||identity.size()>512||present.contains(identity))continue;
            if(paths.size()>1){
                ComPtr<IAssocHandlerInvoker> invoker;
                if(FAILED(handler->CreateInvoker(selection,invoker.GetAddressOf()))||invoker->SupportsSelection()!=S_OK)continue;
            }
            present.insert(identity);
            if(!first)continue;
            const QStringList parents{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};
            const auto verb="assoc:"+identity;const auto label=caption(QString::fromWCharArray(title));
            QVariantMap row{{"title",label},{"parents",parents},{"verb",verb},{"enabled",true},{"openWith",true}};
            row.insert("id",FileShellCommands::commandId(verb,parents,label));
            readIcon();if(iconAvailable)row.insert("icon",icon);
            result.append({row,handler});
        }
        }
        if(first){common=present;first=false;}else common.intersect(present);
    }
    for(auto it=result.begin();it!=result.end();)if(!common.contains(it->row.value("verb").toString().mid(6)))it=result.erase(it);else ++it;
    return result;
}
QVariantMap native(const QVariantMap &request){
    QElapsedTimer rootTime;rootTime.start();
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(initialized))return failed();auto cleanup=qScopeGuard([]{CoUninitialize();});
    const auto paths=request.value("paths").toStringList();const auto directory=request.value("directory").toString();
    QList<bool> folderFlags;for(const auto &value:request.value("folders").toList())folderFlags.append(value.toBool());
    const bool classified=folderFlags.size()==paths.size();
    if(request.value("operation")=="sourceHandlers"){
        if(!paths.isEmpty()&&!classified)return {{"ok",false},{"stage","source-context"}};
        if(paths.size()>1){
            const auto parent=QFileInfo(paths.first()).absolutePath(),suffix=QFileInfo(paths.first()).suffix();
            for(qsizetype i=1;i<paths.size();++i)
                if(folderFlags[i]!=folderFlags.first()||QFileInfo(paths[i]).absolutePath().compare(parent,Qt::CaseInsensitive)!=0||
                   (!folderFlags.first()&&QFileInfo(paths[i]).suffix().compare(suffix,Qt::CaseInsensitive)!=0))return {{"ok",false},{"stage","source-context"}};
        }
        QStringList classes;bool complete=true;
        if(paths.isEmpty())classes={"Directory\\Background"};
        else if(folderFlags.first())classes={"Directory","Folder","AllFilesystemObjects"};
        else{
            const auto suffix=QFileInfo(paths.first()).suffix();const auto extension=suffix.isEmpty()?QString():"."+suffix;
            if(!extension.isEmpty()){
                wchar_t progId[1024]{};DWORD length=1024;
                if(SUCCEEDED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN,ASSOCSTR_PROGID,reinterpret_cast<LPCWSTR>(extension.utf16()),nullptr,progId,&length))&&length>0&&length<=1024&&progId[length-1]==L'\0')classes.append(QString::fromWCharArray(progId,int(length-1)));else complete=false;
                classes.append(extension);classes.append("SystemFileAssociations\\"+extension);
            }
            classes.append("*");classes.append("AllFilesystemObjects");
        }
        QVariantList handlers;QSet<QString> seen;
        for(const auto &type:classes){
            const auto key=type+"\\shellex\\ContextMenuHandlers";HKEY root=nullptr;
            const auto status=RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(key.utf16()),0,KEY_ENUMERATE_SUB_KEYS,&root);
            if(status==ERROR_FILE_NOT_FOUND||status==ERROR_PATH_NOT_FOUND)continue;
            if(status!=ERROR_SUCCESS){complete=false;continue;}
            for(DWORD index=0;index<1024;++index){
                wchar_t name[512]{};DWORD count=512;const auto enumerated=RegEnumKeyExW(root,index,name,&count,nullptr,nullptr,nullptr,nullptr);
                if(enumerated==ERROR_NO_MORE_ITEMS)break;
                if(enumerated!=ERROR_SUCCESS){complete=false;break;}
                if(index==1023)complete=false;
                const auto entry=QString::fromWCharArray(name,int(count));const auto child=key+"\\"+entry;
                CLSID clsid{};QString owner=entry;
                if(FAILED(CLSIDFromString(reinterpret_cast<LPCOLESTR>(entry.utf16()),&clsid))){
                    HKEY sub=nullptr;if(RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(child.utf16()),0,KEY_QUERY_VALUE,&sub)!=ERROR_SUCCESS){complete=false;continue;}
                    wchar_t value[128]{};DWORD bytes=sizeof(value),kind=0;const auto read=RegQueryValueExW(sub,nullptr,nullptr,&kind,reinterpret_cast<BYTE *>(value),&bytes);RegCloseKey(sub);
                    if(read!=ERROR_SUCCESS||(kind!=REG_SZ&&kind!=REG_EXPAND_SZ)||bytes<sizeof(wchar_t)||bytes>sizeof(value)||bytes%sizeof(wchar_t)||value[bytes/sizeof(wchar_t)-1]!=L'\0'){complete=false;continue;}
                    owner=QString::fromWCharArray(value,int(bytes/sizeof(wchar_t)-1));if(owner.contains(QChar(0))||FAILED(CLSIDFromString(reinterpret_cast<LPCOLESTR>(owner.utf16()),&clsid))){complete=false;continue;}
                }
                const auto identity=(type+QLatin1Char('|')+entry+QLatin1Char('|')+owner).toCaseFolded();if(seen.contains(identity))continue;seen.insert(identity);
                if(handlers.size()>=256){complete=false;break;}
                handlers.append(QVariantMap{{"sourceType",type},{"sourceEntry",entry},{"sourceClsid",owner},{"sourceId",QStringLiteral("COM:")+identity}});
            }
            RegCloseKey(root);
        }
        // Packaged IExplorerCommand providers are not inventoried here.
        return {{"ok",true},{"handlerScanComplete",false},{"traditionalHandlersComplete",complete},{"handlers",handlers}};
    }
    if(request.value("operation")=="invokeStaticSource"){
        // Only a single already-classified item can use a registry verb directly.
        // Never perform a network stat or guess an arbitrary class association here.
        if(paths.size()!=1||!classified)return {{"ok",false},{"stage","source-context"}};
        const auto type=request.value("sourceType").toString();
        const auto verb=request.value("sourceVerb").toString();
        const auto expected=request.value("sourceId").toString();
        const bool folder=folderFlags.first();
        bool allowed=(!folder&&type=="*")||type.compare("AllFilesystemObjects",Qt::CaseInsensitive)==0||
            (folder&&(type.compare("Directory",Qt::CaseInsensitive)==0||type.compare("Folder",Qt::CaseInsensitive)==0));
        if(!allowed&&!folder){
            const auto suffix=QFileInfo(paths.first()).suffix();const auto extension=suffix.isEmpty()?QString():"."+suffix;
            if(!extension.isEmpty()){
                allowed=type.compare(extension,Qt::CaseInsensitive)==0||type.compare("SystemFileAssociations\\"+extension,Qt::CaseInsensitive)==0;
                wchar_t progId[1024]{};DWORD length=1024;
                if(!allowed&&SUCCEEDED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN,ASSOCSTR_PROGID,reinterpret_cast<LPCWSTR>(extension.utf16()),nullptr,progId,&length)))
                    allowed=type.compare(QString::fromWCharArray(progId),Qt::CaseInsensitive)==0;
            }
        }
        if(!allowed||verb.isEmpty()||verb.contains('\\')||verb.contains('/')||verb.contains(QChar(0)))
            return {{"ok",false},{"stage","source-class"}};
        const auto key=type+"\\shell\\"+verb;
        const auto source=ShellRegistrationCatalog::source(key,{});
        if(source.value("sourceId").toString()!=expected)return {{"ok",false},{"stage","source-identity"}};
        HKEY commandKey=nullptr;
        if(RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(key.utf16()),0,KEY_QUERY_VALUE,&commandKey)!=ERROR_SUCCESS)
            return {{"ok",false},{"stage","source-removed"}};
        auto closeCommand=qScopeGuard([&]{RegCloseKey(commandKey);});
        for(const auto *flag:{L"AppliesTo",L"CommandStateHandler",L"SubCommands",L"ExtendedSubCommandsKey",L"LegacyDisable",L"ProgrammaticAccessOnly",L"Extended",L"ExplorerCommandHandler"})
            if(RegQueryValueExW(commandKey,flag,nullptr,nullptr,nullptr,nullptr)==ERROR_SUCCESS)
                return {{"ok",false},{"stage","source-dynamic"}};
        const auto commandPath=key+"\\command";HKEY cmd=nullptr;
        if(RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(commandPath.utf16()),0,KEY_QUERY_VALUE,&cmd)!=ERROR_SUCCESS)
            return {{"ok",false},{"stage","source-command"}};
        const bool delegate=RegQueryValueExW(cmd,L"DelegateExecute",nullptr,nullptr,nullptr,nullptr)==ERROR_SUCCESS;
        RegCloseKey(cmd);if(delegate)return {{"ok",false},{"stage","source-dynamic"}};
        wchar_t command[4096]{};DWORD commandBytes=sizeof(command);
        if(RegGetValueW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(commandPath.utf16()),nullptr,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,command,&commandBytes)!=ERROR_SUCCESS)
            return {{"ok",false},{"stage","source-command"}};
        const auto digest=QString::fromLatin1(QCryptographicHash::hash(QString::fromWCharArray(command).toUtf8(),QCryptographicHash::Sha256).toHex());
        if(request.value("commandDigest").toString()!=digest)return {{"ok",false},{"stage","source-changed"}};
        HKEY classKey=nullptr;if(RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(type.utf16()),0,KEY_READ,&classKey)!=ERROR_SUCCESS)
            return {{"ok",false},{"stage","source-class"}};
        auto closeClass=qScopeGuard([&]{RegCloseKey(classKey);});
        const auto file=QDir::toNativeSeparators(paths.first()), dir=QDir::toNativeSeparators(directory);
        SHELLEXECUTEINFOW info{};info.cbSize=sizeof(info);info.fMask=SEE_MASK_CLASSKEY|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
        info.hwnd=reinterpret_cast<HWND>(quintptr(request.value("owner").toString().toULongLong()));
        info.lpVerb=reinterpret_cast<LPCWSTR>(verb.utf16());info.lpFile=reinterpret_cast<LPCWSTR>(file.utf16());
        info.lpDirectory=reinterpret_cast<LPCWSTR>(dir.utf16());info.hkeyClass=classKey;info.nShow=SW_SHOWNORMAL;
        const bool ok=ShellExecuteExW(&info)!=FALSE;return win32CommandResult(ok?ERROR_SUCCESS:GetLastError());
    }
    const QFileInfo single(paths.value(0));
    const bool canChooseApplication=paths.size()==1&&(classified?!folderFlags.first():single.isFile());
    const QString chooserVerb="@choose-application";
    const QString chooserTitle=QString::fromUtf16(u"\u9009\u62e9\u5176\u4ed6\u5e94\u7528");
    const QStringList chooserParents{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};
    const auto chooserId=FileShellCommands::commandId(chooserVerb,chooserParents,chooserTitle);
    const QVariantMap chooser{{"id",chooserId},{"title",chooserTitle},{"parents",chooserParents},
        {"verb",chooserVerb},{"enabled",true},{"openWith",true}};
    if(canChooseApplication&&request.value("operation")=="invoke"&&request.value("id")==chooserId){
        const auto path=QDir::toNativeSeparators(paths.first());
        OPENASINFO open{};
        open.pcszFile=reinterpret_cast<LPCWSTR>(path.utf16());
        open.oaifInFlags=OAIF_EXEC;
        const auto status=SHOpenWithDialog(reinterpret_cast<HWND>(quintptr(request.value("owner").toString().toULongLong())),&open);
        return {{"ok",SUCCEEDED(status)||status==HRESULT_FROM_WIN32(ERROR_CANCELLED)},{"nativeStatus",QString::number(quint32(status),16)}};
    }
    const auto known=FileShellCommands::knownContextRows(paths,folderFlags);
    QVariantMap disconnectRow,folderExplorer;for(const auto &value:known){const auto row=value.toMap();
        if(row.value("verb")=="disconnect")disconnectRow=row;else if(row.value("verb")=="@explore-directory")folderExplorer=row;}
    const bool mappedRoot=!disconnectRow.isEmpty();
    if(mappedRoot){
        const auto id=disconnectRow.value("id");
        if(request.value("operation")=="invoke"&&request.value("id")==id){
            const auto drive=paths.first().left(2);
            const auto status=WNetCancelConnection2W(reinterpret_cast<LPCWSTR>(drive.utf16()),CONNECT_UPDATE_PROFILE,FALSE);
            return win32CommandResult(status);
        }
    }
    if(!folderExplorer.isEmpty()&&request.value("operation")=="invoke"&&request.value("id")==folderExplorer.value("id")){
        wchar_t windows[MAX_PATH]{};const auto count=GetWindowsDirectoryW(windows,MAX_PATH);if(!count||count>=MAX_PATH)return {{"ok",false}};
        const auto program=QDir::toNativeSeparators(QDir(QString::fromWCharArray(windows)).filePath("explorer.exe"));
        const auto parameters="/e,\""+QDir::toNativeSeparators(paths.first())+'"';
        SHELLEXECUTEINFOW open{};open.cbSize=sizeof(open);open.fMask=SEE_MASK_FLAG_NO_UI;
        open.hwnd=reinterpret_cast<HWND>(quintptr(request.value("owner").toString().toULongLong()));open.lpFile=reinterpret_cast<LPCWSTR>(program.utf16());open.lpParameters=reinterpret_cast<LPCWSTR>(parameters.utf16());open.nShow=SW_SHOWNORMAL;
        const bool success=ShellExecuteExW(&open)!=FALSE;return win32CommandResult(success?ERROR_SUCCESS:GetLastError());
    }
    const auto failed=[&]()->QVariantMap{
        if(!request.value("requestedGroup").toStringList().isEmpty())return {{"ok",false}};
        if(request.value("operation")=="listSource"||request.value("operation")=="invokeSource")return {{"ok",false}};
        if(mappedRoot&&request.value("operation")!="invoke")return {{"ok",true},{"rows",QVariantList{disconnectRow}}};
        if(canChooseApplication&&request.value("operation")!="invoke")return {{"ok",true},{"rows",QVariantList{chooser}}};
        return {{"ok",false}};
    };
    std::vector<PIDLIST_ABSOLUTE> ids;auto release=qScopeGuard([&]{for(auto id:ids)CoTaskMemFree(id);});
    ComPtr<IShellFolder> folder;ComPtr<IContextMenu> context;
    const auto parse=[&](const QString &path){PIDLIST_ABSOLUTE id=nullptr;const auto name=QDir::toNativeSeparators(path);if(FAILED(SHParseDisplayName(reinterpret_cast<LPCWSTR>(name.utf16()),nullptr,&id,0,nullptr)))return false;ids.push_back(id);return true;};
    if(paths.isEmpty()){
        if(directory.isEmpty()){PIDLIST_ABSOLUTE id=nullptr;if(FAILED(SHGetKnownFolderIDList(FOLDERID_ComputerFolder,0,nullptr,&id)))return failed();ids.push_back(id);}
        else if(!parse(directory))return failed();
    }else{
        for(const auto &path:paths)if(!parse(path))return failed();
    }
    ComPtr<IDataObject> selection;
    const auto bindSelection=[&]{
        if(paths.isEmpty())return;
        std::vector<PCIDLIST_ABSOLUTE> absolute;for(auto id:ids)absolute.push_back(id);
        ComPtr<IShellItemArray> items;
        if(SUCCEEDED(SHCreateShellItemArrayFromIDLists(UINT(absolute.size()),absolute.data(),items.GetAddressOf())))
            items->BindToHandler(nullptr,BHID_DataObject,IID_PPV_ARGS(selection.GetAddressOf()));
    };
    if(request.value("operation")=="invoke"||request.value("operation")=="associations"||request.value("operation")=="listSource"||request.value("operation")=="invokeSource")bindSelection();
    if(request.value("operation")=="invoke"&&request.value("systemProperties").toBool()
       &&request.value("id").toString()==FileShellCommands::commandId("properties",{},{})){
        if(paths.isEmpty())return failed();
        PropertySheetWatch watch;propertySheetWatch=&watch;MSG message{};PeekMessageW(&message,nullptr,WM_USER,WM_USER,PM_NOREMOVE);
        const auto hook=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_SHOW,nullptr,propertySheetEvent,GetCurrentProcessId(),0,WINEVENT_OUTOFCONTEXT);
        const auto unhook=qScopeGuard([&]{propertySheetWatch=nullptr;if(hook)UnhookWinEvent(hook);});
        if(!hook)return failed();
        HRESULT status=E_FAIL;
        if(paths.size()==1){
            const auto path=QDir::toNativeSeparators(paths.first());SHELLEXECUTEINFOW operation{};operation.cbSize=sizeof(operation);
            operation.fMask=SEE_MASK_INVOKEIDLIST|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
            operation.hwnd=reinterpret_cast<HWND>(quintptr(request.value("owner").toString().toULongLong()));
            operation.lpVerb=L"properties";operation.lpFile=reinterpret_cast<LPCWSTR>(path.utf16());operation.nShow=SW_SHOWNORMAL;
            status=ShellExecuteExW(&operation)?S_OK:HRESULT_FROM_WIN32(GetLastError());
        }else if(selection)status=SHMultiFileProperties(selection.Get(),0);
        if(FAILED(status))return win32CommandResult(HRESULT_FACILITY(status)==FACILITY_WIN32?HRESULT_CODE(status):DWORD(status));
        // The Shell may return after creating a modeless sheet on this helper's
        // thread. Keep its native message loop alive until that sheet closes.
        HWND sheet=nullptr;
        EnumWindows([](HWND window,LPARAM parameter)->BOOL{
            DWORD process=0;GetWindowThreadProcessId(window,&process);wchar_t name[32]{};
            if(process==GetCurrentProcessId()&&IsWindowVisible(window)&&GetClassNameW(window,name,32)&&wcscmp(name,L"#32770")==0){*reinterpret_cast<HWND *>(parameter)=window;return FALSE;}return TRUE;
        },reinterpret_cast<LPARAM>(&sheet));
        if(sheet){watch.sheet=sheet;watch.shown=true;}
        // SHOW can arrive from a Shell-owned thread after the call returns.
        // Bound only the initial admission; once shown, wait for native close.
        QElapsedTimer admission;admission.start();
        while(!watch.shown&&admission.elapsed()<5000){
            const auto remaining=DWORD(qMax<qint64>(1,5000-admission.elapsed()));
            if(MsgWaitForMultipleObjectsEx(0,nullptr,remaining,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_TIMEOUT)break;
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
        }
        if(!watch.shown)return failed();
        while(watch.sheet&&IsWindow(watch.sheet)&&GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
        return {{"ok",true}};
    }
    if(request.value("operation")=="associations"){
        QVariantList rows;for(const auto &association:associatedCommands(paths,selection.Get()))rows.append(association.row);
        if(canChooseApplication)rows.append(chooser);if(!folderExplorer.isEmpty())rows.append(folderExplorer);
        return {{"ok",true},{"rows",rows}};
    }
    QMap<QString,QString> appIcons;
    auto associations=request.value("operation")=="invoke"?associatedCommands(paths,selection.Get(),&appIcons):QList<AssociatedCommand>{};
    if(request.value("operation")=="invoke")for(const auto &association:associations)if(association.row.value("id")==request.value("id")){
        if(paths.size()>1){ComPtr<IAssocHandlerInvoker> invoker;
            auto status=association.handler->CreateInvoker(selection.Get(),invoker.GetAddressOf());
            if(SUCCEEDED(status))status=invoker->SupportsSelection()==S_OK?invoker->Invoke():E_INVALIDARG;
            return {{"ok",SUCCEEDED(status)},{"nativeStatus",QString::number(quint32(status),16)}};
        }
        const auto status=association.handler->Invoke(selection.Get());
        return {{"ok",SUCCEEDED(status)},{"nativeStatus",QString::number(quint32(status),16)}};
    }
    if(request.value("operation")=="listSource"||request.value("operation")=="invokeSource"){
        // The caller must pass a validated, registered source owner; this operation
        // is intended to run in its own isolated helper for one Shell extension.
        const auto owner=request.value("sourceClsid").toString();
        const auto sourceKey=request.value("sourceType").toString();
        const bool background=paths.isEmpty();
        if((!background&&(!classified||!selection))||ids.empty())return {{"ok",false},{"stage","source-selection"}};
        if(paths.size()>1){
            const auto parent=QFileInfo(paths.first()).absolutePath();
            const auto suffix=QFileInfo(paths.first()).suffix();
            for(qsizetype i=1;i<paths.size();++i)
                if(folderFlags[i]!=folderFlags.first()||QFileInfo(paths[i]).absolutePath().compare(parent,Qt::CaseInsensitive)!=0||
                   (!folderFlags.first()&&QFileInfo(paths[i]).suffix().compare(suffix,Qt::CaseInsensitive)!=0))return failed();
        }
        bool applicable=false;
        if(background)applicable=sourceKey.compare("Directory\\Background",Qt::CaseInsensitive)==0;
        else if(folderFlags.first())applicable=sourceKey.compare("Directory",Qt::CaseInsensitive)==0||sourceKey.compare("Folder",Qt::CaseInsensitive)==0||sourceKey.compare("AllFilesystemObjects",Qt::CaseInsensitive)==0;
        else{
            const auto suffix=QFileInfo(paths.first()).suffix();const auto extension=suffix.isEmpty()?QString():"."+suffix;
            applicable=sourceKey=="*"||sourceKey.compare("AllFilesystemObjects",Qt::CaseInsensitive)==0||
                (!extension.isEmpty()&&(sourceKey.compare(extension,Qt::CaseInsensitive)==0||sourceKey.compare("SystemFileAssociations\\"+extension,Qt::CaseInsensitive)==0));
            if(!applicable&&!extension.isEmpty()){
                wchar_t progId[1024]{};DWORD length=1024;
                if(SUCCEEDED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN,ASSOCSTR_PROGID,reinterpret_cast<LPCWSTR>(extension.utf16()),nullptr,progId,&length)))
                    applicable=sourceKey.compare(QString::fromWCharArray(progId),Qt::CaseInsensitive)==0;
            }
        }
        if(!applicable)return {{"ok",false},{"stage","source-applicable"}};
        CLSID clsid{};if(FAILED(CLSIDFromString(reinterpret_cast<LPCOLESTR>(owner.utf16()),&clsid)))return failed();
        // Never instantiate an unregistered arbitrary CLSID from an external request.
        // Only an exact CLSID entry under this class's handler list is accepted.
        const auto entry=request.value("sourceEntry").toString();
        if(entry.isEmpty()||entry.contains('\\')||entry.contains('/')||entry.contains(QChar(0)))return failed();
        const auto handlerKey=sourceKey+"\\shellex\\ContextMenuHandlers\\"+entry;
        HKEY registered=nullptr;if(RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(handlerKey.utf16()),0,KEY_QUERY_VALUE,&registered)!=ERROR_SUCCESS)return {{"ok",false},{"stage","source-registration"}};
        wchar_t registeredValue[128]{};DWORD bytes=sizeof(registeredValue),type=0;
        const auto status=RegQueryValueExW(registered,nullptr,nullptr,&type,reinterpret_cast<BYTE *>(registeredValue),&bytes);RegCloseKey(registered);
        CLSID entryClsid{};const bool entryIsClsid=SUCCEEDED(CLSIDFromString(reinterpret_cast<LPCOLESTR>(entry.utf16()),&entryClsid));
        const bool validValue=status==ERROR_SUCCESS&&(type==REG_SZ||type==REG_EXPAND_SZ)&&bytes>=sizeof(wchar_t)&&bytes<=sizeof(registeredValue)&&bytes%sizeof(wchar_t)==0&&registeredValue[bytes/sizeof(wchar_t)-1]==L'\0';
        const auto registeredClsid=entryIsClsid?entry:(validValue?QString::fromWCharArray(registeredValue,int(bytes/sizeof(wchar_t)-1)):QString());
        if(registeredClsid.contains(QChar(0)))return failed();
        if(registeredClsid.compare(owner,Qt::CaseInsensitive)!=0)return {{"ok",false},{"stage","source-clsid"}};
        const auto blockedKey=L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Blocked";
        for(const auto hive:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE}){DWORD bytes=0;
            const auto blocked=RegGetValueW(hive,blockedKey,reinterpret_cast<LPCWSTR>(owner.utf16()),RRF_RT_ANY,nullptr,nullptr,&bytes);
            if(blocked==ERROR_SUCCESS)return {{"ok",false},{"stage","source-blocked"}};
            if(blocked!=ERROR_FILE_NOT_FOUND&&blocked!=ERROR_PATH_NOT_FOUND)return {{"ok",false},{"stage","source-policy"}};
        }
        ComPtr<IShellExtInit> init;const auto createStatus=CoCreateInstance(clsid,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(init.GetAddressOf()));if(FAILED(createStatus))return {{"ok",false},{"stage","source-create"},{"status",QString::number(quint32(createStatus),16)}};
        auto parent=ILClone(ids.front());if(!parent)return failed();auto releaseParent=qScopeGuard([&]{CoTaskMemFree(parent);});
        if(!background&&!ILRemoveLastID(parent))return failed();HKEY classKey=nullptr;
        if(RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(sourceKey.utf16()),0,KEY_READ,&classKey)!=ERROR_SUCCESS)return failed();
        const auto closeClass=qScopeGuard([&]{RegCloseKey(classKey);});
        if(FAILED(init->Initialize(parent,selection.Get(),classKey))||FAILED(init.As(&context)))return {{"ok",false},{"stage","source-initialize"}};
        if(background){
            ComPtr<IShellItem> folderItem;
            if(FAILED(SHCreateItemFromIDList(ids.front(),IID_PPV_ARGS(folderItem.GetAddressOf()))))return {{"ok",false},{"stage","source-site-folder"}};
            auto site=Microsoft::WRL::Make<BackgroundViewSite>(folderItem.Get());if(!site)return {{"ok",false},{"stage","source-site-allocation"}};
            ComPtr<IObjectWithSite> withSite;if(SUCCEEDED(context.As(&withSite))&&FAILED(withSite->SetSite(static_cast<IServiceProvider *>(site.Get()))))return {{"ok",false},{"stage","source-site"}};
        }
    }else if(paths.isEmpty()){
        if(FAILED(SHBindToObject(nullptr,ids.front(),nullptr,IID_PPV_ARGS(folder.GetAddressOf())))||FAILED(folder->CreateViewObject(nullptr,IID_PPV_ARGS(context.GetAddressOf()))))return failed();
    }else {
        bool common=true;const auto parent=QFileInfo(paths.first()).absolutePath();for(const auto &path:paths)common&=QFileInfo(path).absolutePath().compare(parent,Qt::CaseInsensitive)==0;
        std::vector<PCUITEMID_CHILD> children;
        if(common){PCUITEMID_CHILD first=nullptr;if(FAILED(SHBindToParent(ids.front(),IID_PPV_ARGS(folder.GetAddressOf()),&first)))return failed();for(auto id:ids)children.push_back(ILFindLastID(id));}
        else {if(FAILED(SHGetDesktopFolder(folder.GetAddressOf())))return failed();for(auto id:ids)children.push_back(reinterpret_cast<PCUITEMID_CHILD>(id));}
        if(FAILED(folder->GetUIObjectOf(nullptr,UINT(children.size()),children.data(),IID_IContextMenu,nullptr,reinterpret_cast<void **>(context.GetAddressOf()))))return failed();
    }
    HMENU menu=CreatePopupMenu();if(!menu)return failed();auto destroy=qScopeGuard([&]{DestroyMenu(menu);});
    const auto resolveMs=rootTime.elapsed();
    constexpr UINT first=1,last=0x7fff;if(FAILED(context->QueryContextMenu(menu,0,first,last,CMF_NORMAL|CMF_EXPLORE|CMF_EXTENDEDVERBS)))return failed();
    ComPtr<IContextMenu2> second;ComPtr<IContextMenu3> third;context.As(&second);context.As(&third);
    const auto menuItemBitmap=[&](HMENU owner,const MENUITEMINFOW &item){
        const auto ordinary=NativeShellMenu::artwork(item,menuBitmap);if(!ordinary.isEmpty())return ordinary;
        return encodedIcon(NativeShellMenu::callbackArtwork(third.Get(),second.Get(),owner,item));
    };
    const auto queriedMs=rootTime.elapsed();
    if(folderExplorer.isEmpty()&&paths.size()==1&&(classified?folderFlags.first():single.isDir())){
        const QString verb="@explore-directory",title=FileShellCommands::systemFileManagerLabel();
        const QStringList parents{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};
        folderExplorer={{"id",FileShellCommands::commandId(verb,parents,title)},{"title",title},{"parents",parents},{"verb",verb},{"enabled",true},{"openWith",true}};
        wchar_t windows[MAX_PATH]{};const auto count=GetWindowsDirectoryW(windows,MAX_PATH);
        if(count&&count<MAX_PATH){
            const auto explorer=QDir::toNativeSeparators(QDir(QString::fromWCharArray(windows)).filePath("explorer.exe"));SHFILEINFOW info{};
            if(SHGetFileInfoW(reinterpret_cast<LPCWSTR>(explorer.utf16()),0,&info,sizeof(info),SHGFI_ICON|SHGFI_SMALLICON)&&info.hIcon){folderExplorer.insert("icon",encodedIcon(QImage::fromHICON(info.hIcon)));DestroyIcon(info.hIcon);}
        }
    }
    QVariantList early;
    if(request.value("streamAssociations").toBool()||request.value("operation")=="listSource"){
        const auto artwork=request.value("rootArtwork").toStringList();
        const QSet<QString> visibleArtwork(artwork.cbegin(),artwork.cend());
        for(int i=0;i<GetMenuItemCount(menu)&&early.size()<2048;++i){
            wchar_t text[512]{};MENUITEMINFOW item{};item.cbSize=sizeof(item);item.fMask=MIIM_STRING|MIIM_ID|MIIM_SUBMENU|MIIM_STATE|MIIM_FTYPE|MIIM_BITMAP|MIIM_CHECKMARKS|MIIM_DATA;item.dwTypeData=text;item.cch=511;
            if(!GetMenuItemInfoW(menu,UINT(i),TRUE,&item)||item.fType&MFT_SEPARATOR)continue;
            const auto title=caption(QString::fromWCharArray(text));if(title.isEmpty())continue;
            QVariantMap row{{"title",title},{"parents",QStringList{}},{"enabled",!(item.fState&(MFS_DISABLED|MFS_GRAYED))},{"contextAdmitted",true}};
            if(item.hSubMenu){const QStringList group{title};row.insert("id",FileShellCommands::commandId("@group",group,{}));row.insert("groupPath",group);row.insert("pending",true);}
            else {
                if(item.wID<first||item.wID>last)continue;
                wchar_t verb[512]{};QString name;if(SUCCEEDED(context->GetCommandString(item.wID-first,GCS_VERBW,nullptr,reinterpret_cast<char *>(verb),512)))name=QString::fromWCharArray(verb);
                row.insert("verb",name);row.insert("id",FileShellCommands::commandId(name,{},title));
                if(name.compare("disconnect",Qt::CaseInsensitive)==0||name.compare("addnetworkplace",Qt::CaseInsensitive)==0)row.insert("default",true);
            }
            if(!FileShellCommands::builtIn(row)){
                const bool requested=!request.contains("rootArtwork")||row.value("default").toBool()||visibleArtwork.contains(row.value("id").toString());
                if(requested)row.insert("icon",menuItemBitmap(menu,item));
                row.insert("artworkProbe",requested?(item.hbmpItem==HBMMENU_CALLBACK||(item.fType&MFT_OWNERDRAW)?"callback":item.hbmpItem?"bitmap":"none"):"not-requested");
                early.append(row);
            }
        }
        if(request.value("operation")=="listSource")return {{"ok",true},{"rows",early}};
        if(mappedRoot){
            early.removeIf([](const QVariant &value){return value.toMap().value("verb").toString().compare("disconnect",Qt::CaseInsensitive)==0;});
            auto row=disconnectRow;row.insert("contextAdmitted",true);early.append(row);
        }
        if(canChooseApplication)early.append(chooser);
        if(!folderExplorer.isEmpty())early.append(folderExplorer);
        if(canChooseApplication||(paths.size()==1&&single.isDir())){
            const QString title=QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f");const QStringList group{title};const auto id=FileShellCommands::commandId("@group",group,{});
            early.removeIf([&](const QVariant &value){return value.toMap().value("id").toString()==id;});
            early.append(QVariantMap{{"id",id},{"title",title},{"groupPath",group},{"parents",QStringList{}},{"pending",true},{"enabled",true},{"contextAdmitted",true},{"openWith",true}});
        }
        if(!sendCommandFrame({{"phase","root"},{"ok",true},{"rows",early},{"resolveMs",resolveMs},
            {"queryMs",queriedMs-resolveMs},{"projectMs",rootTime.elapsed()-queriedMs}}))return failed();
    }
    const auto requestedGroup=request.value("requestedGroup").toStringList();
    if(request.value("operation")!="invoke"&&request.value("operation")!="invokeSource"&&requestedGroup.isEmpty()){
        bindSelection();
        const bool completeWalk=!(request.value("streamAssociations").toBool()&&request.value("rootOnly").toBool());
        associations=associatedCommands(paths,selection.Get(),completeWalk?&appIcons:nullptr);
    }
    if(request.value("streamAssociations").toBool()){
        QVariantList apps;for(const auto &association:associations)apps.append(association.row);if(canChooseApplication)apps.append(chooser);
        if(!folderExplorer.isEmpty())apps.append(folderExplorer);
        if(!sendCommandFrame({{"phase","associations"},{"ok",true},{"rows",apps}}))return failed();
        if(request.value("rootOnly").toBool()){
            for(auto &value:early){auto row=value.toMap();const auto group=row.value("groupPath").toStringList();if(group.isEmpty())continue;
                const bool populated=std::any_of(apps.cbegin(),apps.cend(),[&](const QVariant &candidate){return candidate.toMap().value("parents").toStringList().mid(0,group.size())==group;});
                if(populated||row.value("openWith").toBool()){row.insert("pending",false);value=row;}
            }
            QSet<QString> emitted;for(const auto &value:early)emitted.insert(value.toMap().value("id").toString());
            for(const auto &value:apps){const auto id=value.toMap().value("id").toString();if(!emitted.contains(id)){early.append(value);emitted.insert(id);}}
            return {{"ok",true},{"rows",early}};
        }
    }
    struct Command {QVariantMap row;UINT nativeId;};QList<Command> commands;bool bounded=true;
    const auto walk=[&](auto &&self,HMENU current,QStringList parents,QStringList parentIcons,int depth)->void{
        if(depth>8){bounded=false;return;}
        for(int i=0;i<GetMenuItemCount(current)&&bounded;++i){
            wchar_t label[512]{};MENUITEMINFOW item{};item.cbSize=sizeof(item);item.fMask=MIIM_STRING|MIIM_ID|MIIM_SUBMENU|MIIM_STATE|MIIM_FTYPE|MIIM_BITMAP|MIIM_CHECKMARKS|MIIM_DATA;item.dwTypeData=label;item.cch=511;
            if(!GetMenuItemInfoW(current,UINT(i),TRUE,&item)||item.fType&MFT_SEPARATOR)continue;
            const auto title=caption(QString::fromWCharArray(label));
            if(item.hSubMenu){
                NativeShellMenu::initialize(third.Get(),second.Get(),item.hSubMenu,i);
                auto path=parents,icons=parentIcons;if(!title.isEmpty()){path.append(title);icons.append(menuItemBitmap(current,item));}self(self,item.hSubMenu,path,icons,depth+1);continue;
            }
            if(title.isEmpty()||item.wID<first||item.wID>last)continue;
            wchar_t name[512]{};QString verb;if(SUCCEEDED(context->GetCommandString(item.wID-first,GCS_VERBW,nullptr,reinterpret_cast<char *>(name),512)))verb=QString::fromWCharArray(name);
            QVariantMap row{{"title",title},{"parents",parents},{"verb",verb},{"enabled",!(item.fState&(MFS_DISABLED|MFS_GRAYED))}};
            auto icon=menuItemBitmap(current,item);
            if(!parents.isEmpty()&&appIcons.contains(title.toCaseFolded()))icon=appIcons.value(title.toCaseFolded());
            row.insert("icon",icon);row.insert("parentIcons",parentIcons);
            if(verb.compare("addnetworkplace",Qt::CaseInsensitive)==0)row.insert("default",true);
            if(verb.compare("disconnect",Qt::CaseInsensitive)==0){
                row.insert("default",true);row.insert("title",QString::fromUtf16(u"\u65ad\u5f00\u8fde\u63a5"));
            }
            row.insert("id",FileShellCommands::commandId(verb,parents,title));commands.append({row,item.wID});if(commands.size()>2048)bounded=false;
        }
    };
    const auto walkRequested=[&](auto &&self,HMENU current,QStringList parents,QStringList parentIcons,int depth)->void{
        if(depth>8){bounded=false;return;}
        for(int i=0;i<GetMenuItemCount(current)&&bounded;++i){
            wchar_t label[512]{};MENUITEMINFOW item{};item.cbSize=sizeof(item);item.fMask=MIIM_STRING|MIIM_ID|MIIM_SUBMENU|MIIM_STATE|MIIM_FTYPE|MIIM_BITMAP|MIIM_CHECKMARKS|MIIM_DATA;item.dwTypeData=label;item.cch=511;
            if(!GetMenuItemInfoW(current,UINT(i),TRUE,&item)||item.fType&MFT_SEPARATOR)continue;
            const auto title=caption(QString::fromWCharArray(label));
            if(item.hSubMenu){
                auto path=parents,icons=parentIcons;if(!title.isEmpty()){path.append(title);icons.append(menuItemBitmap(current,item));}
                const bool requestedPrefix=path.size()<=requestedGroup.size()&&requestedGroup.mid(0,path.size())==path;
                if(!requestedPrefix||path.size()>requestedGroup.size()){
                    if(parents.mid(0,requestedGroup.size())==requestedGroup&&path.size()==parents.size()+1){
                        QVariantMap row{{"id",FileShellCommands::commandId("@group",path,{})},{"title",title},{"parents",parents},{"groupPath",path},{"pending",true},{"enabled",true},{"contextAdmitted",true},{"icon",menuItemBitmap(current,item)},{"parentIcons",parentIcons}};
                        commands.append({row,0});
                    }
                    continue;
                }
                // Each ancestor may itself populate the next requested level
                // lazily; initialize it before enumerating its children.
                NativeShellMenu::initialize(third.Get(),second.Get(),item.hSubMenu,i);
                self(self,item.hSubMenu,path,icons,depth+1);continue;
            }
            if(parents.mid(0,requestedGroup.size())!=requestedGroup||title.isEmpty()||item.wID<first||item.wID>last)continue;
            wchar_t name[512]{};QString verb;if(SUCCEEDED(context->GetCommandString(item.wID-first,GCS_VERBW,nullptr,reinterpret_cast<char *>(name),512)))verb=QString::fromWCharArray(name);
            QVariantMap row{{"title",title},{"parents",parents},{"verb",verb},{"enabled",!(item.fState&(MFS_DISABLED|MFS_GRAYED))},{"icon",menuItemBitmap(current,item)},{"parentIcons",parentIcons}};
            row.insert("id",FileShellCommands::commandId(verb,parents,title));commands.append({row,item.wID});if(commands.size()>2048)bounded=false;
        }
    };
    qint64 groupWalkMs=-1;
    if(requestedGroup.isEmpty())walk(walk,menu,{},{},0);else {const auto begin=rootTime.elapsed();walkRequested(walkRequested,menu,{},{},0);groupWalkMs=rootTime.elapsed()-begin;}
    if(!bounded)return failed();
    for(const auto &association:associations){
        // Association handlers own this submenu; avoid duplicated shell rows.
        const auto parents=association.row.value("parents").toStringList();
        for(auto it=commands.begin();it!=commands.end();)if(it->row.value("parents").toStringList()==parents)it=commands.erase(it);else ++it;
        break;
    }
    for(const auto &association:associations)commands.append({association.row,0});
    if(requestedGroup.isEmpty()&&canChooseApplication&&request.value("operation")!="invokeSource")commands.append({chooser,0});
    // Explorer does not offer the file-only Open With handler for directories.
    // Expose its native folder verb through the same contextual command model.
    if(requestedGroup.isEmpty()&&!folderExplorer.isEmpty()&&request.value("operation")!="invokeSource")commands.append({folderExplorer,0});
    const auto target=paths.size()==1?paths.first():paths.isEmpty()?directory:QString();
    auto remote=QDir::fromNativeSeparators(target);const auto parts=remote.mid(2).split('/',Qt::SkipEmptyParts);
    if(requestedGroup.isEmpty()&&mappedRoot&&request.value("operation")!="invokeSource"){
        commands.erase(std::remove_if(commands.begin(),commands.end(),[](const Command &command){
            return command.row.value("verb").toString().compare("disconnect",Qt::CaseInsensitive)==0;
        }),commands.end());
        commands.append({disconnectRow,0});
    }
    if(requestedGroup.isEmpty()&&request.value("operation")!="invokeSource"&&remote.startsWith("//")&&parts.size()>=2&&QFileInfo(target).isDir()){
        remote="//"+parts[0]+'/'+parts[1];
        const auto title=QString::fromUtf16(u"\u6620\u5c04\u7f51\u7edc\u9a71\u52a8\u5668");const QString verb="@map-network-drive";
        QVariantMap row{{"title",title},{"parents",QStringList{}},{"verb",verb},{"enabled",true},{"default",true}};
        row.insert("id",FileShellCommands::commandId(verb,{},title));commands.append({row,0});
    }else remote.clear();
    if(request.value("operation")=="invoke"||request.value("operation")=="invokeSource"){
        const auto id=request.value("id").toString();const Command *match=nullptr;
        for(const auto &command:commands)if(command.row.value("id")==id){if(match)return failed();match=&command;}
        if(!match||!match->row.value("enabled").toBool()||FileShellCommands::builtIn(match->row))return failed();
        if(request.value("operation")=="invokeSource"&&(request.value("expectedTitle").toString().isEmpty()||match->row.value("title").toString()!=request.value("expectedTitle").toString()))return failed();
        if(match->row.value("verb")=="@explore-directory"){
            return {{"ok",FileManagerIntegration::launchSystemExplorer(QDir::toNativeSeparators(paths.first()))}};
        }
        if(match->row.value("verb")=="@map-network-drive"){
            auto name=QDir::toNativeSeparators(remote);NETRESOURCEW resource{};resource.dwType=RESOURCETYPE_DISK;resource.lpRemoteName=reinterpret_cast<LPWSTR>(name.data());
            CONNECTDLGSTRUCTW dialog{};dialog.cbStructure=sizeof(dialog);dialog.hwndOwner=reinterpret_cast<HWND>(quintptr(request.value("owner").toString().toULongLong()));
            dialog.lpConnRes=&resource;dialog.dwFlags=CONNDLG_RO_PATH;
            const auto status=WNetConnectionDialog1W(&dialog);return status==DWORD(-1)?QVariantMap{{"ok",true},{"cancelled",true}}:win32CommandResult(status);
        }
        CMINVOKECOMMANDINFOEX invoke{};invoke.cbSize=sizeof(invoke);invoke.fMask=CMIC_MASK_UNICODE|CMIC_MASK_NOASYNC;
        invoke.hwnd=reinterpret_cast<HWND>(quintptr(request.value("owner").toString().toULongLong()));invoke.lpVerb=MAKEINTRESOURCEA(match->nativeId-first);invoke.lpVerbW=MAKEINTRESOURCEW(match->nativeId-first);invoke.nShow=SW_SHOWNORMAL;
        const auto cwd=QDir::toNativeSeparators(directory);invoke.lpDirectoryW=reinterpret_cast<LPCWSTR>(cwd.utf16());
        const auto status=context->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&invoke));
        auto receipt=FAILED(status)?win32CommandResult(HRESULT_FACILITY(status)==FACILITY_WIN32?HRESULT_CODE(status):DWORD(status)):QVariantMap{{"ok",true}};
        receipt.insert("nativeStatus",QString::number(quint32(status),16));receipt.insert("nativeFacility","hresult");return receipt;
    }
    QVariantList rows;for(const auto &command:commands)rows.append(command.row);
    return {{"ok",true},{"rows",rows},{"resolveMs",resolveMs},{"queryMs",queriedMs-resolveMs},{"walkMs",groupWalkMs}};
}
#else
QVariantMap native(const QVariantMap &request){
    QLibrary library("libgio-2.0.so.0");library.setLoadHints(QLibrary::PreventUnloadHint);
    const auto all=reinterpret_cast<void *(*)(const char *)>(library.resolve("g_app_info_get_all_for_type"));
    const auto appId=reinterpret_cast<const char *(*)(void *)>(library.resolve("g_app_info_get_id"));
    const auto appName=reinterpret_cast<const char *(*)(void *)>(library.resolve("g_app_info_get_display_name"));
    const auto appIcon=reinterpret_cast<void *(*)(void *)>(library.resolve("g_app_info_get_icon"));
    const auto themedType=reinterpret_cast<quintptr (*)()>(library.resolve("g_themed_icon_get_type"));
    const auto isType=reinterpret_cast<int (*)(void *,quintptr)>(library.resolve("g_type_check_instance_is_a"));
    const auto iconNames=reinterpret_cast<const char *const *(*)(void *)>(library.resolve("g_themed_icon_get_names"));
    const auto unref=reinterpret_cast<void (*)(void *)>(library.resolve("g_object_unref"));
    const auto freeList=reinterpret_cast<void (*)(void *)>(library.resolve("g_list_free"));
    const auto newFile=reinterpret_cast<void *(*)(const char *)>(library.resolve("g_file_new_for_path"));
    const auto append=reinterpret_cast<void *(*)(void *,void *)>(library.resolve("g_list_append"));
    const auto launch=reinterpret_cast<int (*)(void *,void *,void *,void **)>(library.resolve("g_app_info_launch"));
    const auto freeError=reinterpret_cast<void (*)(void *)>(library.resolve("g_error_free"));
    if(!all||!appId||!appName||!unref||!freeList||!newFile||!append||!launch||!freeError)return failed();
    auto paths=request.value("paths").toStringList();if(paths.isEmpty())paths={request.value("directory").toString().isEmpty()?QString("/"):request.value("directory").toString()};
    QMimeDatabase mime;QSet<QByteArray> types;for(const auto &path:paths){
        if(QFileInfo(path).isDir()){types.insert("inode/directory");continue;}
        const auto type=mime.mimeTypeForFile(path,QMimeDatabase::MatchExtension);
        types.insert(type.isDefault()&&FileTypes::textAssociation(path)?QByteArray("text/plain"):type.name().toUtf8());
    }
    struct Node {void *data;Node *next,*previous;};QMap<QString,void *> candidates;QList<Node *> lists;
    auto cleanup=qScopeGuard([&]{for(auto *list:lists){for(auto *node=list;node;node=node->next)unref(node->data);freeList(list);}});
    bool initial=true;for(const auto &type:types){auto *list=static_cast<Node *>(all(type.constData()));lists.append(list);QSet<QString> present;
        for(auto *node=list;node;node=node->next){const auto *id=appId(node->data);if(!id)continue;const auto key=QString::fromUtf8(id);present.insert(key);if(initial)candidates.insert(key,node->data);}
        if(!initial)for(auto it=candidates.begin();it!=candidates.end();)if(!present.contains(it.key()))it=candidates.erase(it);else ++it;
        initial=false;
    }
    QVariantList rows;for(auto it=candidates.cbegin();it!=candidates.cend();++it){
        const auto title=QString::fromUtf8(appName(it.value()));const auto verb="gio:"+it.key();const auto id=FileShellCommands::commandId(verb,{},title);
        if(request.value("operation")=="invoke"&&request.value("id")==id){
            void *files=nullptr;for(const auto &path:paths)files=append(files,newFile(path.toUtf8().constData()));
            auto releaseFiles=qScopeGuard([&]{for(auto *node=static_cast<Node *>(files);node;node=node->next)unref(node->data);freeList(files);});
            void *error=nullptr;const bool ok=launch(it.value(),files,nullptr,&error)!=0;if(error)freeError(error);return {{"ok",ok}};
        }
        QVariantMap row{{"title",title},{"parents",QStringList{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")}},{"verb",verb},{"id",id},{"enabled",true},{"openWith",true}};
        if(appIcon&&themedType&&isType&&iconNames)if(auto *icon=appIcon(it.value());icon&&isType(icon,themedType())){
            QStringList names;if(const auto *values=iconNames(icon))for(int i=0;i<16&&values[i];++i)names.append(QString::fromUtf8(values[i]));row.insert("themeIcons",names);
        }
        rows.append(row);
    }
    const auto selected=request.value("paths").toStringList();
    const auto customPaths=selected.isEmpty()?QStringList{request.value("directory").toString()}:selected;
    for(const auto &action:ThunarCustomActions::read()){
        if(!ThunarCustomActions::applies(action,customPaths))continue;
        const auto verb=ThunarCustomActions::identity(action);const auto id=FileShellCommands::commandId(verb,{},action.name);
        if(request.value("operation")=="invoke"&&request.value("id")==id)
            return {{"ok",ThunarCustomActions::launch(action,customPaths,request.value("directory").toString())}};
        rows.append(QVariantMap{{"title",action.name},{"verb",verb},{"id",id},{"enabled",true},{"commonChoice",true},{"themeIcons",QStringList{action.icon}}});
    }
    return request.value("operation")=="invoke"?failed():QVariantMap{{"ok",true},{"rows",rows}};
}
#endif
#ifdef Q_OS_WIN
QString registeredText(const QString &key,const wchar_t *name=nullptr){
    wchar_t value[4096]{};DWORD bytes=sizeof(value);
    if(RegGetValueW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(key.utf16()),name,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,value,&bytes)!=ERROR_SUCCESS)return {};
    return QString::fromWCharArray(value);
}
QString registeredCommandIcon(const QString &key){
    auto value=registeredText(key,L"Icon");if(value.isEmpty())value=registeredText(key,L"DefaultIcon");if(value.isEmpty())return {};
    wchar_t expanded[32768]{};const auto count=ExpandEnvironmentStringsW(reinterpret_cast<LPCWSTR>(value.utf16()),expanded,32768);if(!count||count>32768)return {};
    const int index=PathParseIconLocationW(expanded);const auto file=QString::fromWCharArray(expanded);const auto normalized=QDir::fromNativeSeparators(file);
    const QFileInfo info(normalized);if(!QDir::isAbsolutePath(normalized)||normalized.startsWith("//")||info.isSymLink()||info.isJunction()||!info.isFile())return {};
    HICON icon=nullptr;SHDefExtractIconW(reinterpret_cast<LPCWSTR>(file.utf16()),index,0,&icon,nullptr,MAKELONG(32,0));if(!icon)return {};
    const auto encoded=encodedIcon(QImage::fromHICON(icon));DestroyIcon(icon);return encoded;
}
template<class Visit> void registeredChildren(const QString &path,Visit visit){
    HKEY key=nullptr;
    if(RegOpenKeyExW(HKEY_CLASSES_ROOT,path.isEmpty()?L"":reinterpret_cast<LPCWSTR>(path.utf16()),0,KEY_READ,&key)!=ERROR_SUCCESS)return;
    const auto close=qScopeGuard([&]{RegCloseKey(key);});
    for(DWORD index=0;index<16384;++index){wchar_t name[256]{};DWORD count=256;
        const auto status=RegEnumKeyExW(key,index,name,&count,nullptr,nullptr,nullptr,nullptr);
        if(status==ERROR_NO_MORE_ITEMS)break;
        if(status==ERROR_SUCCESS&&!visit(QString::fromWCharArray(name,int(count))))break;
    }
}
QVariantMap registeredCommandCatalog(){
    QVariantList rows;QSet<QString> classes;QHash<QString,int> ids;qsizetype bytes=0;
    const QSet<QString> generalVerbs{"edit","print","run","runas","runasuser"};
    const QRegularExpression scriptSwitch("(?:^|\\s)\"?-(file|command)\"?(?=\\s)",QRegularExpression::CaseInsensitiveOption);
    const auto collect=[&](const QString &type){
        if(type.isEmpty()||type.size()>256||classes.size()>=8192)return;
        // Registry paths are case insensitive. Associations can spell the
        // same ProgID differently from the registered default value.
        const auto identity=type.toCaseFolded();
        if(classes.contains(identity))return;
        classes.insert(identity);
        const bool generalRoot=type=="*"||type=="AllFilesystemObjects"||type=="Directory"||type=="Folder";
        const bool scriptEngine=!registeredText(type+"\\ScriptEngine").isEmpty();
        registeredChildren(type+"\\shell",[&](const QString &verb){
            const auto key=type+"\\shell\\"+verb;
            // Programmatic/disabled entries are not user menu choices.
            if(!registeredText(key,L"SubCommands").isEmpty())return true;
            HKEY handle=nullptr;if(RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(key.utf16()),0,KEY_QUERY_VALUE,&handle)!=ERROR_SUCCESS)return true;
            const auto close=qScopeGuard([&]{RegCloseKey(handle);});
            QStringList conditions;
            for(const auto *flag:{L"AppliesTo",L"CommandStateHandler",L"SubCommands",L"ExtendedSubCommandsKey",L"LegacyDisable",L"ProgrammaticAccessOnly",L"Extended",L"ExplorerCommandHandler"})
                if(RegQueryValueExW(handle,flag,nullptr,nullptr,nullptr,nullptr)==ERROR_SUCCESS)conditions.append(QString::fromWCharArray(flag));
            if(conditions.contains("LegacyDisable")||conditions.contains("ProgrammaticAccessOnly"))return true;
            const auto command=registeredText(key+"\\command");const auto delegate=registeredText(key+"\\command",L"DelegateExecute");
            if(!delegate.isEmpty())conditions.append("DelegateExecute");
            if(command.isEmpty()&&delegate.isEmpty()&&registeredText(key,L"ExplorerCommandHandler").isEmpty())return true;
            auto title=registeredText(key,L"MUIVerb");if(title.isEmpty())title=registeredText(key);
            if(title.startsWith('@')){wchar_t localized[4096]{};if(SUCCEEDED(SHLoadIndirectString(reinterpret_cast<LPCWSTR>(title.utf16()),localized,4096,nullptr)))title=QString::fromWCharArray(localized);else return true;}
            if(title.isEmpty()){
                // The Shell supplies standard labels when their registry value
                // is empty. Keep those canonical commands in the cold catalogue.
                const auto name=verb.toLower();
                if(name=="edit")title=QString::fromUtf16(u"\u7f16\u8f91");
                else if(name=="print")title=QString::fromUtf16(u"\u6253\u5370");
                else if(name=="runas")title=QString::fromUtf16(u"\u4ee5\u7ba1\u7406\u5458\u8eab\u4efd\u8fd0\u884c");
                else if(name=="runasuser")title=QString::fromUtf16(u"\u4ee5\u5176\u4ed6\u7528\u6237\u8eab\u4efd\u8fd0\u884c");
                else return true;
            }title=caption(title);
             QVariantMap row{{"title",title},{"parents",QStringList{}},{"verb",verb},{"enabled",true},{"registeredType",type}};
            const auto icon=registeredCommandIcon(key);if(!icon.isEmpty())row.insert("icon",icon);
            const auto invocation=scriptSwitch.match(command);
            const bool scriptInvocation=command.contains("%1")&&invocation.hasMatch()&&(invocation.captured(1).compare("file",Qt::CaseInsensitive)==0||command.contains('&'));
            row.insert("commonChoice",generalRoot||generalVerbs.contains(verb.toLower())||(scriptEngine&&verb.compare("Open2",Qt::CaseInsensitive)==0)||scriptInvocation);
            const auto id=FileShellCommands::commandId(verb,{},title);row.insert("id",id);
            if(FileShellCommands::builtIn(row))return true;
            auto source=ShellRegistrationCatalog::source(key,conditions,id,row.value("parents").toStringList());
            source.insert("sourceType",type);source.insert("sourceVerb",verb);
            source.insert("commandDigest",QString::fromLatin1(QCryptographicHash::hash(command.toUtf8(),QCryptographicHash::Sha256).toHex()));
            row.insert("sources",QVariantList{source});
            if(ids.contains(id)){const auto index=ids.value(id);auto previous=rows[index].toMap();
                const auto oldCost=QJsonDocument::fromVariant(previous).toJson(QJsonDocument::Compact).size();
                previous.insert("sources",ShellRegistrationCatalog::mergeSources(previous.value("sources").toList(),row.value("sources").toList()));
                const auto newCost=QJsonDocument::fromVariant(previous).toJson(QJsonDocument::Compact).size();
                if(bytes+newCost-oldCost<=768*1024){rows[index]=previous;bytes+=newCost-oldCost;}return true;}
            const auto cost=QJsonDocument::fromVariant(row).toJson(QJsonDocument::Compact).size();
            if(bytes+cost<=768*1024){ids.insert(id,rows.size());rows.append(row);bytes+=cost;}
            return rows.size()<2048;
        });
    };
    collect("*");collect("AllFilesystemObjects");collect("Directory");collect("Folder");
    registeredChildren("SystemFileAssociations",[&](const QString &type){collect("SystemFileAssociations\\"+type);return rows.size()<2048;});
    registeredChildren({},[&](const QString &extension){
        if(extension.startsWith('.')){
            collect(extension);collect(registeredText(extension));collect("SystemFileAssociations\\"+extension);
            wchar_t current[256]{};DWORD count=256;
            if(SUCCEEDED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN,ASSOCSTR_PROGID,reinterpret_cast<LPCWSTR>(extension.utf16()),nullptr,current,&count)))collect(QString::fromWCharArray(current));
        }
        return rows.size()<2048;
    });
    return {{"ok",true},{"rows",rows}};
}
#endif
QVariantMap inventory(const QVariantMap &request){
    const bool catalogOnly=request.value("operation")=="catalog";
    auto result=catalogOnly?QVariantMap{{"ok",true}}:native(request);bool okay=result.value("ok").toBool();QVariantList catalog;QHash<QString,int> positions;
#ifndef Q_OS_WIN
    if(!catalogOnly&&request.value("streamAssociations").toBool()&&!sendCommandFrame({{"phase","associations"},{"ok",okay},{"rows",result.value("rows")}}))return failed();
#endif
    const auto collect=[&](const QVariantMap &reply,bool common=false){
        if(!reply.value("ok").toBool())return;okay=true;
        for(const auto &value:reply.value("rows").toList()){
            auto row=value.toMap();const auto id=row.value("id").toString();
            if(catalog.size()>=2048||FileShellCommands::builtIn(row)||row.value("default").toBool()||id.isEmpty())continue;
            row.insert("commonChoice",common||row.value("commonChoice").toBool()||row.value("openWith").toBool());
            if(positions.contains(id)){auto prior=catalog[positions[id]].toMap();
                if(row.value("commonChoice").toBool())prior.insert("commonChoice",true);
                for(const auto *key:{"icon","themeIcons","parentIcons"}){const auto name=QString::fromLatin1(key);if(!prior.contains(name)||prior.value(name).isNull()||prior.value(name).toString().isEmpty())if(row.contains(name))prior.insert(name,row.value(name));}
                const auto sources=ShellRegistrationCatalog::mergeSources(prior.value("sources").toList(),row.value("sources").toList());
                if(!sources.isEmpty())prior.insert("sources",sources);catalog[positions[id]]=prior;continue;}
            positions.insert(id,catalog.size());catalog.append(row);
        }
    };collect(result);
    // System menus are contextual. Local native prototypes expose generic file,
    // folder and background extensions without enumerating user directories.
    if(request.value("includeCatalog",true).toBool()){
#ifdef Q_OS_WIN
      collect(registeredCommandCatalog());
#endif
      if(request.value("streamCatalog").toBool()&&!sendCommandFrame({{"phase","catalog"},{"ok",true},{"rows",catalog}}))return failed();
      QTemporaryDir examples;if(examples.isValid()){
        const auto folder=examples.filePath("folder"),path=examples.filePath("item.txt");QDir().mkpath(folder);QFile file(path);
        const bool created=file.open(QIODevice::WriteOnly);file.close();
        collect(native({{"operation","list"},{"directory",examples.path()},{"paths",QStringList{}}}),true);
        collect(native({{"operation","list"},{"directory",examples.path()},{"paths",QStringList{folder}}}),true);
        if(created)collect(native({{"operation","list"},{"directory",examples.path()},{"paths",QStringList{path}}}),true);
      }
    }
    result.insert("ok",okay);result.insert("catalog",catalog);return result;
}
}
int runFileShellHost(int argc,char **argv){
    QCoreApplication app(argc,argv);QFile input;if(!input.open(stdin,QIODevice::ReadOnly))return 1;
    const auto writeImage=[](const QImage &image,const QByteArray &header){
        if(header.size()!=20||std::fwrite(header.constData(),1,size_t(header.size()),stdout)!=size_t(header.size()))return false;
        const auto rowBytes=size_t(image.width())*4;
        for(int row=0;row<image.height();++row)
            if(std::fwrite(image.constScanLine(row),1,rowBytes,stdout)!=rowBytes)return false;
        return true;
    };
    if(app.arguments().contains("--file-image-preview-host")){
#ifdef Q_OS_WIN
        if(_setmode(_fileno(stdout),_O_BINARY)==-1)return 1;
#endif
        QThreadPool pool;pool.setMaxThreadCount(1);pool.setStackSize(256*1024);
        QThreadPool backingPool;backingPool.setMaxThreadCount(1);backingPool.setStackSize(256*1024);
        std::mutex outputMutex;std::shared_ptr<std::atomic_bool> currentCancel;
        while(!input.atEnd()){
            const auto bytes=input.readLine(1024*1024+2);if(bytes.isEmpty()&&input.atEnd())break;
            if(bytes.size()>1024*1024||!bytes.endsWith('\n'))return 1;
            QJsonParseError error;const auto document=QJsonDocument::fromJson(bytes.trimmed(),&error);
            if(error.error!=QJsonParseError::NoError||!document.isObject())return 1;
            const auto request=document.object().toVariantMap();const auto directory=request.value("directory").toString();
            const auto values=request.value("region").toList();
            if(request.value("operation")!="imagePreview"||!validPath(directory)||values.size()!=4)return 1;
            bool valid[4]{};int coordinates[4]{};
            for(int i=0;i<4;++i)coordinates[i]=values[i].toInt(&valid[i]);
            if(!valid[0]||!valid[1]||!valid[2]||!valid[3]||coordinates[0]<0||coordinates[1]<0||coordinates[2]<1||coordinates[3]<1||
               coordinates[0]>1048576||coordinates[1]>1048576||coordinates[2]>1048576||coordinates[3]>1048576)return 1;
            const auto id=request.value("id").toUInt();if(!id)return 1;
            const auto side=request.value("side").toInt();const QRect region(coordinates[0],coordinates[1],coordinates[2],coordinates[3]);
            if(currentCancel)currentCancel->store(true);auto cancel=std::make_shared<std::atomic_bool>(false);currentCancel=cancel;
            const bool pngSource=QFileInfo(directory).suffix().compare("png",Qt::CaseInsensitive)==0;
            FilePngStream::selectRegionBackingSource(pngSource?directory:QString());
            if(pngSource){
                auto *task=QRunnable::create([directory]{
                    const auto size=FileImagePreview::sourceSize(directory);
                    if(size.isValid())FilePngStream::prepareRegionBacking(directory,size);
                });
                FilePngStream::tryStartBacking(backingPool,task);
            }
            pool.start(QRunnable::create([directory,id,side,region,cancel,&outputMutex,&writeImage]{
                QImage raster;QSize source;try{raster=FileImagePreview::decodeInHelper(directory,side,&source,region,cancel.get());}catch(...){raster={};}
                const auto header=FileImagePreview::replyHeader(raster,source);
                const auto bytes=header.isEmpty()?0:20+qint64(raster.width())*raster.height()*4;
                QByteArray frame(8,Qt::Uninitialized);qToBigEndian(id,reinterpret_cast<uchar *>(frame.data()));
                qToBigEndian(quint32(bytes),reinterpret_cast<uchar *>(frame.data()+4));
                std::lock_guard lock(outputMutex);
                if(std::fwrite(frame.constData(),1,size_t(frame.size()),stdout)!=size_t(frame.size())||
                   (bytes&&!writeImage(raster,header))||
                   std::fflush(stdout)!=0)cancel->store(true);
            }));
        }
        if(currentCancel)currentCancel->store(true);FilePngStream::selectRegionBackingSource({});pool.waitForDone();backingPool.waitForDone();return 0;
    }
    if(app.arguments().contains("--file-shell-artwork-host")){
#ifdef Q_OS_WIN
        if(_setmode(_fileno(stdout),_O_BINARY)==-1||_setmode(_fileno(stdin),_O_BINARY)==-1)return 1;
#endif
        QFile output;if(!output.open(stdout,QIODevice::WriteOnly))return 1;
        while(!input.atEnd()){
            const auto bytes=input.readLine(4*1024*1024+2);if(bytes.isEmpty()&&input.atEnd())break;
            if(bytes.size()>4*1024*1024||!bytes.endsWith('\n'))return 1;
            QJsonParseError error;const auto document=QJsonDocument::fromJson(bytes.trimmed(),&error);QVariantMap result=failed();
            if(error.error==QJsonParseError::NoError&&document.isObject()){
                const auto request=document.object().toVariantMap();
                if(request.value("operation")=="artworkBatch")result=SystemFileIcons::artworkBatchInHelper(request.value("items").toList());
                else if(request.value("operation")=="directorySearch"&&validPath(request.value("directory").toString()))
                    result=FileStarResults::scanInHelper(request,request.value("stream").toBool()?std::function<bool(QVariantMap)>(sendCommandFrame):std::function<bool(QVariantMap)>());
                else if(request.value("operation")=="directorySnapshot"&&request.value("paths").toStringList().isEmpty()){
                    const auto directory=request.value("directory").toString();
                    if(directory.isEmpty()||validPath(directory))result=FileDirectorySnapshot::read(directory,request.value("presentationMetadata",true).toBool());
                }
            }
            auto response=QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact);response.append('\n');
            if(response.size()>4*1024*1024||output.write(response)!=response.size()||!output.flush())return 1;
        }
        return 0;
    }
    // A complete request must not depend on every inherited copy of the
    // parent's pipe writer being closed. Legacy one-shot clients still end
    // their compact JSON with EOF; framed clients terminate it with newline.
    auto bytes=input.readLine(1024*1024+2);
    if(bytes.endsWith('\n'))bytes.chop(1);
    QJsonParseError error;const auto document=QJsonDocument::fromJson(bytes,&error);QVariantMap result=failed();bool commandStream=false;
    if(bytes.size()<=1024*1024&&error.error==QJsonParseError::NoError&&document.isObject()){
        const auto request=document.object().toVariantMap();const auto operation=request.value("operation").toString();const auto paths=request.value("paths").toStringList();const auto directory=request.value("directory").toString();
        commandStream=(operation=="list"&&request.value("streamAssociations").toBool())||(operation=="catalog"&&request.value("streamCatalog").toBool());
        if(operation=="imagePreview"){
            if(!paths.isEmpty()||!validPath(directory))return 1;
            QRect region;
            if(request.contains("region")){
                const auto values=request.value("region").toList();if(values.size()!=4)return 1;
                bool valid[4]{};int coordinates[4]{};
                for(int i=0;i<4;++i)coordinates[i]=values[i].toInt(&valid[i]);
                if(!valid[0]||!valid[1]||!valid[2]||!valid[3]||coordinates[0]<0||coordinates[1]<0||coordinates[2]<1||coordinates[3]<1||
                   coordinates[0]>1048576||coordinates[1]>1048576||coordinates[2]>1048576||coordinates[3]>1048576)return 1;
                region=QRect(coordinates[0],coordinates[1],coordinates[2],coordinates[3]);
            }
            QImage raster;QSize source;try{raster=FileImagePreview::decodeInHelper(directory,request.value("side").toInt(),&source,region);}catch(...){return 1;}
            const auto header=FileImagePreview::replyHeader(raster,source);if(header.isEmpty())return 1;
#ifdef Q_OS_WIN
            if(_setmode(_fileno(stdout),_O_BINARY)==-1)return 1;
#endif
            return writeImage(raster,header)&&std::fflush(stdout)==0?0:1;
        }
        const auto imageHeaderSize=[](const QString &path){return FileTypes::nativeImageReader(path)?FileNativeImage::size(path):QImageReader(path).size();};
        if(operation=="selectPaths"){
            result=fileShellSelectPaths(request);
            return sendCommandFrame(result)?0:1;
        }else if(operation=="imageMetadataBatch"){
            const auto items=request.value("items").toStringList();bool admitted=paths.isEmpty()&&directory.isEmpty()&&!items.isEmpty()&&items.size()<=64;
            qsizetype characters=0;for(const auto &path:items){admitted&=validPath(path);characters+=path.size();}admitted&=characters<=128*1024;
            QVariantList rows;if(admitted)for(const auto &path:items){const auto size=imageHeaderSize(path);rows.append(QVariantMap{{"ok",size.isValid()},{"width",size.width()},{"height",size.height()}});}
            result={{"ok",admitted},{"rows",rows}};
        }else if(operation=="imageMetadata"&&paths.isEmpty()&&validPath(directory)){
            const auto size=imageHeaderSize(directory);
            result={{"ok",size.isValid()},{"width",size.width()},{"height",size.height()}};
        }else if(operation=="thumbnailBatch"){
            const auto items=request.value("items").toList();
            const int parallel=request.value("parallel",1).toInt();
            bool admitted=directory.isEmpty()&&paths.isEmpty()&&!items.isEmpty()&&items.size()<=FileShellCommands::ThumbnailBatchLimit&&
                parallel>=1&&parallel<=FileShellCommands::ThumbnailParallelLimit&&parallel<=items.size();
            for(const auto &item:items){const auto row=item.toMap();admitted&=validPath(row.value("path").toString())&&row.value("side").toInt()>0&&row.value("side").toInt()<=256;
                if(parallel>1)admitted&=FileTypes::nativeImageReader(row.value("path").toString());}
#ifdef Q_OS_WIN
            if(_setmode(_fileno(stdout),_O_BINARY)==-1)return 1;
#endif
            std::mutex outputMutex;
            const auto send=[&](const QVariantMap &row){
                auto frame=QJsonDocument::fromVariant(row).toJson(QJsonDocument::Compact);frame.append('\n');
                if(frame.size()>768*1024)return false;
                const std::lock_guard<std::mutex> lock(outputMutex);
                return std::fwrite(frame.constData(),1,size_t(frame.size()),stdout)==size_t(frame.size())&&std::fflush(stdout)==0;
            };
            if(!admitted){send({{"done",true},{"ok",false}});return 1;}
            std::atomic_bool good{true};std::atomic<int> active{0},peak{0};
            const auto render=[&](int index,const QVariantMap &item){
                if(!good.load())return;
                const int count=++active;int previous=peak.load();
                while(previous<count&&!peak.compare_exchange_weak(previous,count)){}
                QVariantMap row;
                try{row=fileShellThumbnail(item.value("path").toString(),item.value("side").toInt());}catch(...){row=failed();}
                --active;row.insert("index",index);if(!send(row))good=false;
            };
            if(parallel==1){
                for(int index=0;index<items.size();++index)render(index,items[index].toMap());
            }else {
                QThreadPool pool;pool.setMaxThreadCount(parallel);
                for(int index=0;index<items.size();++index){const auto item=items[index].toMap();
                    pool.start(QRunnable::create([&,index,item]{render(index,item);}));
                }
                pool.waitForDone();
            }
            return good.load()&&send({{"done",true},{"ok",true},{"parallel",parallel},{"peakDecoders",peak.load()}})?0:1;
        }
        if(operation=="imageMetadata"||operation=="imageMetadataBatch"){
            QFile output;if(!output.open(stdout,QIODevice::WriteOnly))return 1;
            output.write(QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact));output.flush();return result.value("ok").toBool()?0:1;
        }
        bool valid=(operation=="list"||operation=="invoke"||operation=="invokeStaticSource"||operation=="sourceHandlers"||operation=="listSource"||operation=="invokeSource"||operation=="associations"||(operation=="catalog"&&paths.isEmpty()&&directory.isEmpty()))&&paths.size()<=10000&&(directory.isEmpty()||validPath(directory));for(const auto &path:paths)valid&=validPath(path);
        if(operation=="thumbnail"&&paths.isEmpty()&&validPath(directory)&&request.value("side").toInt()>0&&request.value("side").toInt()<=256){
            result=fileShellThumbnail(directory,request.value("side").toInt());
        }else if(operation=="artwork"&&paths.isEmpty()&&directory.size()<=32768&&!directory.contains(QChar::Null)&&
                 request.value("kind").toString().size()<=32780&&request.value("side").toInt()>0&&request.value("side").toInt()<=256){
            result=SystemFileIcons::artworkInHelper(directory,request.value("kind").toString(),request.value("side").toInt());
        }else if(operation=="artworkBatch"&&paths.isEmpty()&&directory.isEmpty()){
            result=SystemFileIcons::artworkBatchInHelper(request.value("items").toList());
        }else if(operation=="creationTypes"&&paths.isEmpty()&&validPath(directory)){
            QVariantList rows;
            for(const auto &type:FileCreation::discover(directory))
                rows.append(QVariantMap{{"id",type.id},{"label",type.label},{"suffix",type.suffix},
                    {"source",type.source},{"data",QString::fromLatin1(type.data.toBase64())},{"folder",type.folder}});
            result={{"ok",true},{"types",rows}};
        }else if(operation=="artworkCatalog"&&paths.isEmpty()&&directory.isEmpty()){
            result=SystemFileIcons::folderCatalogInHelper();
        }else if(operation=="browserLocation"&&paths.isEmpty()&&directory.size()<=32768&&!directory.contains(QChar::Null)){
            result=FileLocations::browserLocationInHelper(directory);
        }else if(operation=="openSystemNamespace"&&paths.isEmpty()&&directory.size()<=32768&&!directory.contains(QChar::Null)){
            result=FileLocations::openSystemNamespaceInHelper(directory);
        }else if(operation=="directorySnapshot"&&paths.isEmpty()&&(directory.isEmpty()||validPath(directory))){
            result=FileDirectorySnapshot::read(directory,request.value("presentationMetadata",true).toBool());
        }else if(operation=="volumeSnapshot"&&paths.isEmpty()&&validPath(directory)){
            result=FileDirectorySnapshot::volume(directory);
        }else if(operation=="revealSelection"&&paths.isEmpty()&&validPath(directory)){
            result={{"ok",FileReveal::selectInHelper(directory)}};
        }else if(operation=="openDefault"&&paths.isEmpty()&&validPath(directory)){
            result=openDefaultInHelper(directory);
        }else if(operation=="openSystemDirectory"&&paths.isEmpty()&&(directory.isEmpty()||validPath(directory))){
#ifdef Q_OS_WIN
            if(directory.isEmpty()||QFileInfo(directory).isDir())
                result={{"ok",FileManagerIntegration::launchSystemExplorer(directory.isEmpty()?QStringLiteral("shell:MyComputerFolder"):QDir::toNativeSeparators(directory))}};
#else
            const auto target=directory.isEmpty()?QDir::rootPath():directory;
            if(QFileInfo(target).isDir())result=openDefaultInHelper(target);
#endif
        }else if(operation=="revokeWindowRegistration"&&paths.isEmpty()&&directory.isEmpty()&&request.value("cookie").toLongLong()>0){
#ifdef Q_OS_WIN
            const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
            const auto release=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
            result={{"ok",SUCCEEDED(initialized)&&FileShellWindowAdapter::revokeCookie(request.value("cookie").toInt())}};
#endif
        }else if(operation=="inspectEntry"&&paths.isEmpty()&&validPath(directory)){
            result=FileDirectorySnapshot::inspect(directory);
        }else if(operation=="shortcutInspect"&&paths.isEmpty()&&validPath(directory)){
            result=FileShortcutProperties::inspect(directory);
        }else if(operation=="shortcutUpdate"&&paths.isEmpty()&&validPath(directory)){
            result=FileShortcutProperties::update(directory,request.value("change").toMap());
        }else if(operation=="shareInspect"&&paths.isEmpty()&&validPath(directory)){
            result=FileShareProperties::inspect(directory);
        }else if(operation=="shareUpdate"&&paths.isEmpty()&&validPath(directory)){
            result=FileShareProperties::update(directory,request.value("change").toMap());
        }else if(operation=="resolveNetwork"&&paths.isEmpty()&&!FileLocations::networkAddress(directory).isEmpty()){
            try{result=FileLocations::resolveNetworkLocation(directory);}catch(...){result=failed();}
        }else if(valid){try{result=(operation=="invoke"||operation=="invokeStaticSource"||operation=="sourceHandlers"||operation=="listSource"||operation=="invokeSource"||operation=="associations")?native(request):inventory(request);}catch(...){result=failed();}}
    }
    if(commandStream){
        result.insert("done",true);return sendCommandFrame(result)&&result.value("ok").toBool()?0:1;
    }
    QFile output;if(!output.open(stdout,QIODevice::WriteOnly))return 1;const auto response=QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact);output.write(response);output.flush();return result.value("ok").toBool()?0:1;
}
