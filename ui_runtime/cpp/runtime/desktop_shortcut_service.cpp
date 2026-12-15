#include "desktop_shortcut_service.h"
#include "application_identity.h"
#include "runtime_paths.h"
#include "update/native_io.h"
#include "update/desktop_integration.h"
#include "file_mutation.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QScopeGuard>
#include <QCryptographicHash>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#endif

namespace {
QVariantMap result(bool ok,const QString &status,const QString &path,const QString &error={}){
    QString message;
    if(!ok)message=status=="conflict"?error:FileMutation::describe(FileMutation::Action::Create,path,{},QString::fromUtf16(u"\u521b\u5efa\u684c\u9762\u5feb\u6377\u65b9\u5f0f\u5931\u8d25\u3002"));
    else if(status=="existing")message=QString::fromUtf16(u"\u684c\u9762\u5feb\u6377\u65b9\u5f0f\u5df2\u5b58\u5728");
    else if(status=="updated")message=QString::fromUtf16(u"\u684c\u9762\u5feb\u6377\u65b9\u5f0f\u5df2\u66f4\u65b0");
    else message=QString::fromUtf16(u"\u684c\u9762\u5feb\u6377\u65b9\u5f0f\u5df2\u521b\u5efa");
    return {{"ok",ok},{"status",status},{"path",path},{"error",error},{"message",message}};
}
QVariantMap failed(const QString &path,const QString &detail){return result(false,"failed",path,detail);}
QVariantMap conflict(const QString &path){
    return result(false,"conflict",path,QString::fromUtf16(u"\u5df2\u6709\u540c\u540d\u4f46\u4e0d\u5c5e\u4e8e\u672c\u7a0b\u5e8f\u7684\u5feb\u6377\u65b9\u5f0f\uff0c\u672a\u8986\u76d6"));
}
bool singleLine(const QString &value){
    return !value.contains('\n')&&!value.contains('\r')&&!value.contains(QChar(0));
}
#ifdef Q_OS_LINUX
QString desktopString(QString value){value.replace('\\',"\\\\");return value;}
QString desktopExec(const QString &path){
    QString argument;
    for(const QChar ch:path){
        if(ch=='%'){argument+="%%";continue;}
        if(ch=='\\'||ch=='"'||ch=='$'||ch=='`')argument+='\\';
        argument+=ch;
    }
    // Desktop string escaping is applied before Exec argument unquoting.
    return desktopString('"'+argument+'"');
}
QString linuxCommand(const QString &target){
    auto command=desktopExec(target);
    if(target.contains('%')){
        const auto env=QStandardPaths::findExecutable("env",{"/usr/bin","/bin"});
        if(env.isEmpty())return {};
        command=desktopExec(env)+" -- "+command;
    }
    return command;
}
QVariantMap createLinux(const QString &target,const QString &desktop,bool source=false,bool startup=false,bool folderHandler=false){
    const auto product=QString::fromStdString(ApplicationIdentity::product());
    const QString path=QDir(desktop).filePath(QString::fromStdString(ApplicationIdentity::desktopId(source))+(startup?"-login.desktop":".desktop"));
    QString icon=QDir(QFileInfo(target).absolutePath()).filePath("runtime/branding/application.png");
    if(!QFileInfo(icon).isFile())icon=QDir(RuntimePaths::applicationRoot()).filePath("ui_runtime/resources/branding/application-256.png");
    const QString exec=linuxCommand(target);
    if(exec.isEmpty())return failed(path,"System env executable unavailable");
    const QByteArray expected=(QString("[Desktop Entry]\nType=Application\nName=")+product+"\nExec="+
        exec+(folderHandler?" %U":"")+"\nTryExec="+desktopString(target)+"\nPath="+
        desktopString(QFileInfo(target).absolutePath())+
        "\nIcon="+desktopString(icon)+"\nStartupWMClass="+product+
        "\nTerminal=false\nStartupNotify=true\nCategories=Utility;\n"+(folderHandler?QString("MimeType=inode/directory;\n"):QString())+(source?QString("NoDisplay=true\n"):QString())+
        "X-"+product+"-Shortcut=true\n"+(startup?"Hidden=false\nX-GNOME-Autostart-enabled=true\nX-"+product+"-AutoStart=true\n":QString())).toUtf8();
    const QFileInfo existingInfo(path);
    if(existingInfo.isSymLink()||(existingInfo.exists()&&!existingInfo.isFile()))return conflict(path);
    const bool existed=existingInfo.exists();
    if(existed){
        QFile existing(path);
        if(!existing.open(QIODevice::ReadOnly))return failed(path,existing.errorString());
        if(existing.size()>65536)return conflict(path);
        const auto bytes=existing.readAll();existing.close();
        const auto lines=bytes.split('\n');
        if(!lines.contains("[Desktop Entry]")||!lines.contains("Name="+product.toUtf8()))return conflict(path);
        if(bytes==expected&&existingInfo.isExecutable())return result(true,"existing",path);
    }
    if(!QDir().mkpath(desktop))return failed(path,QString::fromUtf16(u"\u65e0\u6cd5\u521b\u5efa\u684c\u9762\u76ee\u5f55"));
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly)||file.write(expected)!=expected.size())return failed(path,file.errorString());
    if(!file.setPermissions(QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner|
        QFile::ReadGroup|QFile::ExeGroup|QFile::ReadOther|QFile::ExeOther))return failed(path,file.errorString());
    if(!file.commit())return failed(path,file.errorString());
    return result(true,existed?"updated":"created",path);
}
#endif
#ifdef Q_OS_WIN
class ComScope {
public:
    ComScope():status(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)){}
    ~ComScope(){if(SUCCEEDED(status))CoUninitialize();}
    bool available()const{return SUCCEEDED(status)||status==RPC_E_CHANGED_MODE;}
private:
    HRESULT status;
};
bool existingTargets(const QString &path,const QString &target,bool *branded,QString *description=nullptr,bool *legacyOwned=nullptr){
    if(legacyOwned)*legacyOwned=false;
    IShellLinkW *link=nullptr;
    if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))))return false;
    IPersistFile *persist=nullptr;bool matches=false;
    if(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist)))&&
        SUCCEEDED(persist->Load(reinterpret_cast<LPCOLESTR>(path.utf16()),STGM_READ))){
        wchar_t stored[32768]={},arguments[32768]={};
        if(SUCCEEDED(link->GetPath(stored,32768,nullptr,SLGP_RAWPATH))&&
            SUCCEEDED(link->GetArguments(arguments,32768))){
            matches=arguments[0]==0&&QDir::cleanPath(QString::fromWCharArray(stored)).compare(target,Qt::CaseInsensitive)==0;
            if(!matches){
                const auto saved=QDir::cleanPath(QString::fromWCharArray(stored));
                const auto current=QDir::cleanPath(QFileInfo(target).absoluteFilePath());
                const auto root=QFileInfo(current).absolutePath();
                const auto legacy=QDir(root).filePath("runtime/"+QFileInfo(current).fileName());
                // Older packages registered the inner runtime executable.
                // It is ours only when it is the same product executable in
                // this exact installation root and carries no arguments.
                if(legacyOwned)*legacyOwned=arguments[0]==0&&
                    QDir::cleanPath(saved).compare(QDir::cleanPath(legacy),Qt::CaseInsensitive)==0;
                if(legacyOwned&&arguments[0]==0&&!QFileInfo::exists(saved)&&ApplicationIdentity::ownsWindowsShortcut(link))*legacyOwned=true;
                const auto digest=[](const QString &value){return QCryptographicHash::hash(QDir::fromNativeSeparators(value).toCaseFolded().toUtf8(),QCryptographicHash::Sha256).toHex();};
                qWarning("shortcut-target-conflict saved=%s current=%s saved-absolute=%d arguments-present=%d",
                    digest(saved).constData(),digest(target).constData(),QDir::isAbsolutePath(saved),arguments[0]!=0);
            }
            if(description){wchar_t text[32768]={};if(SUCCEEDED(link->GetDescription(text,32768)))*description=QString::fromWCharArray(text);}
            wchar_t icon[32768]={};int index=-1;
            const bool iconRead=SUCCEEDED(link->GetIconLocation(icon,32768,&index));
            if(!matches){
                const auto iconPath=QString::fromWCharArray(icon);
                qWarning("shortcut-conflict-evidence icon-read=%d icon-present=%d icon-absolute=%d icon-index=%d",
                    iconRead,!iconPath.isEmpty(),QDir::isAbsolutePath(iconPath),index);
            }
            *branded=matches&&iconRead&&index==0&&
                QDir::cleanPath(QString::fromWCharArray(icon)).compare(
                    QDir::cleanPath(QString::fromStdWString(ApplicationIdentity::iconPathForLauncher(std::filesystem::path(target.toStdWString())).wstring())),Qt::CaseInsensitive)==0&&
                ApplicationIdentity::matchesWindowsShortcut(link,std::filesystem::path(target.toStdWString()));
        }
    }
    if(persist)persist->Release();link->Release();return matches;
}
QVariantMap createWindows(const QString &target,const QString &desktop,bool startup=false){
    const QString path=QDir(desktop).filePath(QString::fromStdString(ApplicationIdentity::product())+(startup?"-login.lnk":".lnk"));
    ComScope com;
    if(!com.available())return failed(path,QString::fromUtf16(u"Windows \u5feb\u6377\u65b9\u5f0f\u670d\u52a1\u4e0d\u53ef\u7528"));
    const QFileInfo info(path);
    // isSymLink() also includes Windows .lnk shortcuts; do not reject our own native links.
    if(info.isSymbolicLink()||(info.exists()&&!info.isFile()))return conflict(path);
    const bool existed=info.exists()||info.isShortcut();
    if(existed){bool branded=false,legacyOwned=false;if(!existingTargets(path,target,&branded,nullptr,&legacyOwned)&&!legacyOwned)return conflict(path);
        if(branded)return result(true,"existing",path);}
    if(!QDir().mkpath(desktop))return failed(path,QString::fromUtf16(u"\u65e0\u6cd5\u521b\u5efa\u684c\u9762\u76ee\u5f55"));
    IShellLinkW *link=nullptr;
    if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))))
        return failed(path,QString::fromUtf16(u"\u65e0\u6cd5\u521b\u5efa Windows \u5feb\u6377\u65b9\u5f0f\u5bf9\u8c61"));
    const QString working=QFileInfo(target).absolutePath();
    HRESULT configured=link->SetPath(reinterpret_cast<LPCWSTR>(target.utf16()));
    if(SUCCEEDED(configured))configured=link->SetWorkingDirectory(reinterpret_cast<LPCWSTR>(working.utf16()));
    const auto icon=ApplicationIdentity::iconPathForLauncher(std::filesystem::path(target.toStdWString())).wstring();
    if(SUCCEEDED(configured))configured=link->SetIconLocation(icon.c_str(),0);
    const auto description=(QString::fromStdString(ApplicationIdentity::product())+(startup?" login auto-start v1":"")).toStdWString();
    if(SUCCEEDED(configured))configured=link->SetDescription(description.c_str());
    if(SUCCEEDED(configured)&&!ApplicationIdentity::applyWindowsShortcut(link,std::filesystem::path(target.toStdWString())))configured=E_FAIL;
    QString temporaryPath;
    {
        QTemporaryFile temporary(QDir(desktop).filePath("."+QString::fromStdString(ApplicationIdentity::product())+"-XXXXXX.lnk"));
        if(!temporary.open()){link->Release();return failed(path,temporary.errorString());}
        temporaryPath=temporary.fileName();temporary.setAutoRemove(false);
    }
    const auto removeTemporary=qScopeGuard([&]{QFile::remove(temporaryPath);});
    IPersistFile *persist=nullptr;
    HRESULT saved=FAILED(configured)?configured:link->QueryInterface(IID_PPV_ARGS(&persist));
    if(SUCCEEDED(saved))saved=persist->Save(reinterpret_cast<LPCOLESTR>(temporaryPath.utf16()),TRUE);
    if(persist)persist->Release();link->Release();
    if(FAILED(saved))return failed(path,QString::fromUtf16(u"\u65e0\u6cd5\u4fdd\u5b58 Windows \u684c\u9762\u5feb\u6377\u65b9\u5f0f"));
    std::string error;
    if(!NativeUpdate::durableRename(std::filesystem::path(temporaryPath.toStdWString()),std::filesystem::path(path.toStdWString()),&error))
        return failed(path,QString::fromStdString(error));
    return result(true,existed?"updated":"created",path);
}
#endif
}

QVariantMap createApplicationDesktopShortcut(const QString &executable,const QString &desktopDirectoryOverride){
    const QString target=QDir::cleanPath(QFileInfo(executable).absoluteFilePath());
    const QString desktop=desktopDirectoryOverride.isEmpty()?
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation):desktopDirectoryOverride;
    if(executable.isEmpty()||!QFileInfo(target).isFile()||!singleLine(target))
        return failed({},QString::fromUtf16(u"\u6ca1\u6709\u627e\u5230\u6709\u6548\u7684\u53ef\u542f\u52a8\u4e3b\u7a0b\u5e8f"));
    if(desktop.isEmpty()||!singleLine(desktop))
        return failed({},QString::fromUtf16(u"\u7cfb\u7edf\u6ca1\u6709\u63d0\u4f9b\u6709\u6548\u7684\u684c\u9762\u76ee\u5f55"));
#ifdef Q_OS_WIN
    return createWindows(target,QDir(desktop).absolutePath());
#elif defined(Q_OS_LINUX)
    if(!QFileInfo(target).isExecutable())return failed({},QString::fromUtf16(u"\u4e3b\u7a0b\u5e8f\u6ca1\u6709\u6267\u884c\u6743\u9650"));
    return createLinux(target,QDir(desktop).absolutePath());
#else
    return result(false,"unsupported",{},QString::fromUtf16(u"\u5f53\u524d\u5e73\u53f0\u6682\u4e0d\u652f\u6301\u521b\u5efa\u684c\u9762\u5feb\u6377\u65b9\u5f0f"));
#endif
}
QVariantMap registerApplicationDesktopIdentity(const QString &executable,const QString &applicationsDirectoryOverride,bool source){
#ifdef Q_OS_WIN
    // Development windows must not replace the installed application's identity.
    if(source&&applicationsDirectoryOverride.isEmpty())return result(true,"existing",{});
    const auto directory=applicationsDirectoryOverride.isEmpty()?
        QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation):applicationsDirectoryOverride;
    if(directory.isEmpty())return failed({},"Application registry directory unavailable");
    return createApplicationDesktopShortcut(executable,directory);
#elif defined(Q_OS_LINUX)
    if(!source&&applicationsDirectoryOverride.isEmpty()){
        const auto root=std::filesystem::u8path(QFileInfo(executable).absolutePath().toUtf8().constData());
        const auto repaired=repairExistingLinuxDesktopEntries(root);
        for(const auto &detail:repaired.diagnostics)qWarning("Existing desktop icon repair deferred: %s",detail.c_str());
    }
    const auto directory=applicationsDirectoryOverride.isEmpty()?
        QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation):applicationsDirectoryOverride;
    if(directory.isEmpty())return failed({},"Application registry directory unavailable");
    const auto target=QDir::cleanPath(QFileInfo(executable).absoluteFilePath());
    if(!QFileInfo(target).isExecutable()||!singleLine(target)||!singleLine(directory))return failed({},"Invalid source desktop identity");
    return createLinux(target,QDir(directory).absolutePath(),source,false,true);
#else
    Q_UNUSED(executable);Q_UNUSED(applicationsDirectoryOverride);Q_UNUSED(source);return result(true,"existing",{});
#endif
}
namespace {
QString startupDirectory(const QString &overrideValue){
    if(!overrideValue.isEmpty())return overrideValue;
    return RuntimePaths::loginAutoStartDirectory();
}
}
QVariantMap applicationAutoStartStatus(const QString &executable,const QString &directoryOverride){
    const QString directory=startupDirectory(directoryOverride);
    const QString target=QDir::cleanPath(QFileInfo(executable).absoluteFilePath());
    if(executable.isEmpty()||directory.isEmpty()||!singleLine(target)||!singleLine(directory))return {{"ok",false},{"enabled",false},{"error","Invalid login startup location"}};
    const QString product=QString::fromStdString(ApplicationIdentity::product());
#ifdef Q_OS_WIN
    const QString path=QDir(directory).filePath(product+"-login.lnk");
#else
    const QString path=QDir(directory).filePath(QString::fromStdString(ApplicationIdentity::desktopId(false))+"-login.desktop");
#endif
    QVariantMap state{{"ok",true},{"enabled",false},{"registered",false},{"path",path}};
    const QFileInfo info(path);
    if(!info.exists()&&!info.isSymLink())return state;
    bool owned=false,enabled=true;
#ifdef Q_OS_WIN
    ComScope com;bool branded=false;QString description;
    owned=com.available()&&!info.isSymbolicLink()&&existingTargets(path,target,&branded,&description)&&branded&&description==product+" login auto-start v1";
#elif defined(Q_OS_LINUX)
    QFile file(path);
    if(!info.isSymLink()&&info.isFile()&&file.open(QIODevice::ReadOnly)&&file.size()<=65536){
        const auto lines=file.readAll().split('\n');
        owned=lines.contains("Name="+product.toUtf8())&&lines.contains("X-"+product.toUtf8()+"-AutoStart=true")&&
            lines.contains("Exec="+linuxCommand(target).toUtf8())&&lines.contains("TryExec="+desktopString(target).toUtf8());
        enabled=!lines.contains("Hidden=true")&&!lines.contains("X-GNOME-Autostart-enabled=false");
    }
#endif
    state["ok"]=owned;state["registered"]=owned;state["enabled"]=owned&&enabled;
    if(!owned)state["error"]=QString::fromUtf16(u"\u540c\u540d\u81ea\u542f\u52a8\u9879\u4e0d\u5c5e\u4e8e\u5f53\u524d\u8f6f\u4ef6\uff0c\u672a\u4f5c\u4fee\u6539");
    return state;
}
QVariantMap setApplicationAutoStart(const QString &executable,bool enabled,const QString &directoryOverride){
    auto state=applicationAutoStartStatus(executable,directoryOverride);
    if(!state.value("ok").toBool())return state;
    const auto path=state.value("path").toString();
    if(!enabled){
        if(state.value("registered").toBool()&&!QFile::remove(path)){state["ok"]=false;state["error"]="Cannot remove login startup item";return state;}
    }else{
        const QString target=QDir::cleanPath(QFileInfo(executable).absoluteFilePath());
        if(!QFileInfo(target).isFile()){state["ok"]=false;state["error"]="Application launcher unavailable";return state;}
#ifdef Q_OS_WIN
        const auto written=createWindows(target,QFileInfo(path).absolutePath(),true);
#elif defined(Q_OS_LINUX)
        if(!QFileInfo(target).isExecutable()){state["ok"]=false;state["error"]="Application launcher is not executable";return state;}
        const auto written=createLinux(target,QFileInfo(path).absolutePath(),false,true);
#else
        const QVariantMap written{{"ok",false},{"error","Unsupported login startup platform"}};
#endif
        if(!written.value("ok").toBool()){state["ok"]=false;state["error"]=written.value("error");return state;}
    }
    return applicationAutoStartStatus(executable,directoryOverride);
}
