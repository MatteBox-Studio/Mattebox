#include "file_manager_integration.h"
#include "file_locations.h"
#include "runtime_paths.h"
#include "desktop_shortcut_service.h"
#include "application_identity.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QScopeGuard>
#include <QUrl>
#include <QProcess>
#include "file_manager_takeover.h"
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#endif

namespace {
bool fail(QString *error,const QString &message){if(error)*error=message;return false;}
QVariantMap missing(){return {{"exists",false}};}
QVariantMap value(const QByteArray &data,quint32 type=0){return {{"exists",true},{"type",type},{"data",data}};}
bool sourceLauncher(const QString &launcher){return QFileInfo(launcher).absoluteFilePath()==QFileInfo(QCoreApplication::applicationFilePath()).absoluteFilePath();}
}
bool FileManagerIntegration::sameDirectory(const QString &left,const QString &right){
#ifdef Q_OS_WIN
    constexpr auto sensitivity=Qt::CaseInsensitive;
#else
    constexpr auto sensitivity=Qt::CaseSensitive;
#endif
    return QDir::cleanPath(QDir::fromNativeSeparators(left)).compare(QDir::cleanPath(QDir::fromNativeSeparators(right)),sensitivity)==0;
}
FileManagerIntegration::BrowseIntent FileManagerIntegration::browseIntent(const QStringList &arguments){
    BrowseIntent result;const int browse=arguments.indexOf("--browse"),select=arguments.indexOf("--select");
    int start=-1;
    if(select>=0){result.requested=true;start=select+1;}
    else if(browse>=0){result.requested=true;start=browse+1;}
    else if(arguments.size()>=2&&!arguments.at(1).startsWith('-')){result.requested=true;start=1;}
    if(!result.requested)return result;
    QStringList paths;
    for(int i=start;i>=0&&i<arguments.size()&&paths.size()<256;++i){
        QString path=arguments.at(i);
        if(path.startsWith('-'))break;
        const auto location=FileLocations::browserLocation(path);
        if(!location.valid)return {};
        if(location.nativePending&&select>=0)return {};
        if(location.directory.isEmpty())return select<0?result:BrowseIntent{};
        paths.append(location.directory);
        if(select<0)break;
    }
    if(!paths.isEmpty()){
        result.directory=select>=0?QFileInfo(paths.first()).absolutePath():paths.first();
        if(select>=0)for(const auto &path:paths)if(sameDirectory(QFileInfo(path).absolutePath(),result.directory))result.selection.append(path);
    }
    return result;
}
#ifdef Q_OS_WIN
FileManagerIntegration::FolderRoute FileManagerIntegration::routeFolderArgument(QString &target){
    // The registered command appends one slash inside its quoted placeholder
    // so a drive root's trailing backslash cannot consume the closing quote.
    if(target.endsWith('/'))target.chop(1);
    if(target.isEmpty()||target.size()>32768||target.contains(QChar::Null)||target.contains('"'))return FolderRoute::Invalid;
    if(target.startsWith("::{"))target.prepend("shell:");
    if(target.startsWith("shell:",Qt::CaseInsensitive)){
        if(target.compare("shell:MyComputerFolder",Qt::CaseInsensitive)==0||
           target.compare("shell:::{20D04FE0-3AEA-1069-A2D8-08002B30309D}",Qt::CaseInsensitive)==0){
            target.clear();return FolderRoute::Browser;
        }
        return FolderRoute::Explorer;
    }
    if(target.startsWith("search-ms:",Qt::CaseInsensitive))return FolderRoute::Explorer;
    auto path=target;path.replace('\\','/');
    if(!FileManagerTakeover::admitLocation(path,true,true,false)){
        const bool drive=path.size()>=3&&path[0].isLetter()&&path[0].unicode()<128&&path[1]==':'&&path[2]=='/';
        return drive||path.startsWith("//")?FolderRoute::Explorer:FolderRoute::Invalid;
    }
    target=path;return FolderRoute::Browser;
}
bool FileManagerIntegration::launchSystemExplorer(const QString &target){
    wchar_t windows[MAX_PATH]{};const auto length=GetWindowsDirectoryW(windows,MAX_PATH);
    if(!length||length>=MAX_PATH)return false;
    return QProcess::startDetached(QDir(QString::fromWCharArray(windows)).filePath("explorer.exe"),{target});
}
#endif
QVariantMap FileManagerIntegration::registration(const QString &launcher){
    QVariantMap desired;
#ifdef Q_OS_WIN
    const auto wideValue=[](const QString &text){const auto terminated=text+QChar::Null;return value(QByteArray(reinterpret_cast<const char *>(terminated.utf16()),terminated.size()*2),REG_SZ);};
    const QString executable='"'+QDir::toNativeSeparators(launcher)+'"';
    const QString folderCommand=executable+" --shell-folder \"%1/\"";
    for(const auto *type:{"Directory","Drive"})
        desired.insert(QString::fromLatin1(type)+"\\shell|",wideValue("open"));
    desired.insert("CLSID\\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\\shell|",wideValue("open"));
    for(const auto *verb:{"open","explore"}){
        const QString path=QStringLiteral("Folder\\shell\\%1\\command").arg(QString::fromLatin1(verb));
        desired.insert(path+'|',wideValue(folderCommand));
        desired.insert(path+"|DelegateExecute",wideValue({}));
    }
    for(const auto &path:QStringList{"Directory\\shell\\open\\command","Directory\\shell\\explore\\command","Directory\\shell\\opennewwindow\\command",
            "Drive\\shell\\open\\command","Drive\\shell\\explore\\command","Drive\\shell\\opennewwindow\\command",
            "CLSID\\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\\shell\\open\\command",
            "CLSID\\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\\shell\\explore\\command",
            "CLSID\\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}\\shell\\opennewwindow\\command"}){
        // A slash after the folder prevents a trailing Windows backslash from
        // escaping the closing quote; the folder entry removes the sentinel.
        desired.insert(path+'|',wideValue(path.startsWith("CLSID")?executable+" --browse":folderCommand));
        desired.insert(path+"|DelegateExecute",wideValue({}));
    }
#elif defined(Q_OS_LINUX)
    desired.insert("inode/directory",value((QString::fromStdString(ApplicationIdentity::desktopId(sourceLauncher(launcher)))+".desktop").toUtf8()));
#else
    Q_UNUSED(launcher);
#endif
    return desired;
}
FileManagerIntegration::Backend FileManagerIntegration::nativeBackend(const QString &isolatedRegistryRoot){
#ifdef Q_OS_WIN
    const auto root=isolatedRegistryRoot.isEmpty()?QString("Software\\Classes"):isolatedRegistryRoot;
    const auto location=[root](const QString &id){return root+'\\'+id.section('|',0,0);};
    return {
        [location](const QString &id,QVariantMap &out){
            HKEY key=nullptr;const auto path=location(id);LONG status=RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(path.utf16()),0,KEY_QUERY_VALUE,&key);
            if(status==ERROR_FILE_NOT_FOUND){out=missing();return true;}if(status!=ERROR_SUCCESS)return false;
            const auto close=qScopeGuard([&]{RegCloseKey(key);});const auto name=id.section('|',1);DWORD size=0,type=0;
            status=RegQueryValueExW(key,reinterpret_cast<LPCWSTR>(name.utf16()),nullptr,&type,nullptr,&size);
            if(status==ERROR_FILE_NOT_FOUND){out=missing();return true;}if(status!=ERROR_SUCCESS||size>65536)return false;
            QByteArray bytes(qsizetype(size),Qt::Uninitialized);
            status=RegQueryValueExW(key,reinterpret_cast<LPCWSTR>(name.utf16()),nullptr,&type,reinterpret_cast<BYTE *>(bytes.data()),&size);
            if(status!=ERROR_SUCCESS)return false;bytes.resize(size);out=value(bytes,type);return true;
        },
        [location,root](const QString &id,const QVariantMap &entry){
            HKEY key=nullptr;const auto path=location(id);const bool exists=entry.value("exists").toBool();
            LONG status=exists?RegCreateKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(path.utf16()),0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr):
                RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(path.utf16()),0,KEY_SET_VALUE,&key);
            if(!exists&&status==ERROR_FILE_NOT_FOUND)return true;if(status!=ERROR_SUCCESS)return false;
            const auto close=qScopeGuard([&]{if(key)RegCloseKey(key);});const auto name=id.section('|',1);const auto bytes=entry.value("data").toByteArray();
            status=exists?RegSetValueExW(key,reinterpret_cast<LPCWSTR>(name.utf16()),0,entry.value("type").toUInt(),reinterpret_cast<const BYTE *>(bytes.constData()),DWORD(bytes.size())):
                RegDeleteValueW(key,reinterpret_cast<LPCWSTR>(name.utf16()));
            if(status!=ERROR_SUCCESS&&(exists||status!=ERROR_FILE_NOT_FOUND))return false;
            if(exists)return status==ERROR_SUCCESS;
            // Empty per-user command keys can shadow the machine's stock verb.
            // RegDeleteKey never removes a nonempty subkey tree. Check values
            // explicitly as it may otherwise delete a key containing values.
            RegCloseKey(key);key=nullptr;
            auto candidate=path;
            while(candidate.startsWith(root+'\\',Qt::CaseInsensitive)&&candidate.count('\\')>root.count('\\')+1){
                HKEY empty=nullptr;const auto opened=RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(candidate.utf16()),0,KEY_QUERY_VALUE|KEY_ENUMERATE_SUB_KEYS,&empty);
                if(opened!=ERROR_SUCCESS)break;
                DWORD children=0,values=0;const auto inspected=RegQueryInfoKeyW(empty,nullptr,nullptr,nullptr,&children,nullptr,nullptr,&values,nullptr,nullptr,nullptr,nullptr);RegCloseKey(empty);
                if(inspected!=ERROR_SUCCESS||children||values)break;
                if(RegDeleteKeyW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(candidate.utf16()))!=ERROR_SUCCESS)break;
                candidate=candidate.left(candidate.lastIndexOf('\\'));
            }
            return true;
        }
    };
#elif defined(Q_OS_LINUX)
    Q_UNUSED(isolatedRegistryRoot);
    return {
        [](const QString &type,QVariantMap &out){
            QLibrary gio("libgio-2.0.so.0");gio.setLoadHints(QLibrary::PreventUnloadHint);
            const auto get=reinterpret_cast<void *(*)(const char *,int)>(gio.resolve("g_app_info_get_default_for_type"));
            const auto id=reinterpret_cast<const char *(*)(void *)>(gio.resolve("g_app_info_get_id"));
            const auto unref=reinterpret_cast<void (*)(void *)>(gio.resolve("g_object_unref"));if(!get||!id||!unref)return false;
            void *app=get(type.toUtf8().constData(),0);if(!app){out=missing();return true;}
            const auto name=QByteArray(id(app));unref(app);if(name.isEmpty())return false;out=value(name);return true;
        },
        [](const QString &type,const QVariantMap &entry){
            QLibrary gio("libgio-2.0.so.0");gio.setLoadHints(QLibrary::PreventUnloadHint);
            const auto load=reinterpret_cast<void *(*)(const char *)>(gio.resolve("g_desktop_app_info_new"));
            const auto set=reinterpret_cast<int (*)(void *,const char *,void **)>(gio.resolve("g_app_info_set_as_default_for_type"));
            const auto unref=reinterpret_cast<void (*)(void *)>(gio.resolve("g_object_unref"));
            const auto freeError=reinterpret_cast<void (*)(void *)>(gio.resolve("g_error_free"));
            if(!load||!set||!unref||!freeError||!entry.value("exists").toBool())return false;
            void *app=load(entry.value("data").toByteArray().constData());if(!app){qWarning("native-folder-default stage=load desktop=%s",entry.value("data").toByteArray().constData());return false;}
            const auto release=qScopeGuard([&]{unref(app);});void *error=nullptr;const bool ok=set(app,type.toUtf8().constData(),&error);
            if(error){struct GioError {unsigned domain;int code;const char *message;};const auto *detail=static_cast<const GioError *>(error);qWarning("native-folder-default stage=set code=%d message=%s",detail->code,detail->message?detail->message:"");freeError(error);}return ok;
        }
    };
#else
    Q_UNUSED(isolatedRegistryRoot);return {};
#endif
}
bool FileManagerIntegration::apply(bool enable,const QVariantMap &desired,const Backend &backend,QVariantMap &journal,
        const std::function<bool(const QVariantMap &)> &save,QString *error){
    if(desired.isEmpty()||desired.size()>64||!backend.read||!backend.write)return fail(error,"Default folder handling is unavailable");
    const auto installed=journal.value("installed").toMap(),before=journal.value("before").toMap(),previous=journal.value("previousInstalled").toMap();
    if(!journal.isEmpty()&&(installed.isEmpty()||installed.size()>64||installed.keys()!=before.keys()))return fail(error,"Invalid folder-handler restoration record");
    for(auto it=previous.cbegin();it!=previous.cend();++it)if(!installed.contains(it.key()))return fail(error,"Invalid registration transition");
    if(!enable||!previous.isEmpty()){
        bool foreign=false;
        for(auto it=installed.cbegin();it!=installed.cend();++it){
            QVariantMap current;if(!backend.read(it.key(),current))return fail(error,"Cannot read the current folder handler");
            const auto original=before.value(it.key()).toMap();
            const bool ours=current==it.value().toMap()||(previous.contains(it.key())&&current==previous.value(it.key()).toMap());
            if(ours&&current!=original&&!backend.write(it.key(),original))return fail(error,"Cannot restore the previous folder handler");
            if(!ours&&current!=original)foreign=true;
        }
        if(!journal.isEmpty()&&!save({}))return fail(error,"Cannot retire the folder-handler restoration record");journal.clear();
        if(!enable)return true;
        if(foreign)return fail(error,"Another application replaced the interrupted registration");
        return apply(true,desired,backend,journal,save,error);
    }
    QVariantMap snapshot;
    for(auto it=installed.cbegin();it!=installed.cend();++it){
        QVariantMap current;if(!backend.read(it.key(),current)||current!=it.value().toMap())return fail(error,"Default folder registration has changed");snapshot.insert(it.key(),current);
    }
    if(!journal.isEmpty()&&installed==desired)return true;
    auto originals=before;QVariantMap target;QStringList order;
    for(auto it=installed.cbegin();it!=installed.cend();++it)if(!desired.contains(it.key())){target.insert(it.key(),before.value(it.key()));order.append(it.key());}
    for(auto it=desired.cbegin();it!=desired.cend();++it){
        if(!snapshot.contains(it.key())){QVariantMap current;if(!backend.read(it.key(),current))return fail(error,"Cannot read the previous folder handler");snapshot.insert(it.key(),current);originals.insert(it.key(),current);}
        target.insert(it.key(),it.value());order.append(it.key());
    }
    const auto oldJournal=journal;QVariantMap pending{{"before",originals},{"installed",target}};
    if(!installed.isEmpty())pending.insert("previousInstalled",installed);
    if(!save(pending))return fail(error,"Cannot save the previous folder handler");journal=pending;QStringList written;
    const auto rollback=[&]{
        bool restored=true;
        for(auto it=written.crbegin();it!=written.crend();++it){QVariantMap current;
            if(!backend.read(*it,current)||current!=target.value(*it).toMap()||!backend.write(*it,snapshot.value(*it).toMap()))restored=false;
        }
        if(restored&&save(oldJournal))journal=oldJournal;
    };
    for(const auto &key:order){
        QVariantMap current;const bool read=backend.read(key,current);const bool same=read&&current==snapshot.value(key).toMap();
        if(!read||!same||!backend.write(key,target.value(key).toMap())){qWarning("native-folder-default stage=%s key=%s",!read?"read":!same?"compare":"write",qPrintable(key));rollback();return fail(error,"Cannot apply the default folder handler");}
        written.append(key);
    }
    QVariantMap finalBefore;for(auto it=desired.cbegin();it!=desired.cend();++it)finalBefore.insert(it.key(),originals.value(it.key()));
    const QVariantMap final{{"before",finalBefore},{"installed",desired}};
    if(final!=pending&&!save(final)){rollback();return fail(error,"Cannot commit the narrowed folder handler");}journal=final;return true;
}
bool FileManagerIntegration::reconcile(const QVariantMap &desired,const Backend &backend,QVariantMap &journal,const std::function<bool(const QVariantMap &)> &save,QString *error){
    if(journal.isEmpty())return true;
    const auto installed=journal.value("installed").toMap();
    if(journal.value("previousInstalled").toMap().isEmpty()){
        bool owned=true;for(auto it=installed.cbegin();it!=installed.cend();++it){QVariantMap current;if(!backend.read(it.key(),current))return fail(error,"Cannot inspect the folder handler");owned&=current==it.value().toMap();}
        if(!owned)return apply(false,desired,backend,journal,save,error);
    }
    if(apply(true,desired,backend,journal,save,error))return true;
    // A failed scope migration must not leave the old virtual-folder takeover.
    QString cleanup;const bool restored=apply(false,desired,backend,journal,save,&cleanup);
    if(!restored&&error)*error+="; "+cleanup;return false;
}
bool FileManagerIntegration::reconcile(const QString &launcher,QString *error){
#ifndef Q_OS_WIN
    Q_UNUSED(launcher);Q_UNUSED(error);return true;
#else
    auto settings=RuntimePaths::settings();auto journal=settings.value("integration/fileManager").toMap();const auto original=journal;if(journal.isEmpty())return true;
    const bool okay=reconcile(registration(launcher),nativeBackend(),journal,[&settings](const QVariantMap &record){
        if(record.isEmpty())settings.remove("integration/fileManager");else settings.setValue("integration/fileManager",record);settings.sync();return settings.status()==QSettings::NoError;
    },error);
    if(original!=journal){
#ifdef Q_OS_WIN
        SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);
#endif
        emit notifier()->enabledChanged(enabled());
    }
    return okay;
#endif
}
bool FileManagerIntegration::enabled(){
    auto settings=RuntimePaths::settings();const auto installed=settings.value("integration/fileManager").toMap().value("installed").toMap();
    const auto backend=nativeBackend();if(installed.isEmpty()||!backend.read)return false;
    for(auto it=installed.begin();it!=installed.end();++it){QVariantMap current;if(!backend.read(it.key(),current)||current!=it.value().toMap())return false;}return true;
}
FileManagerIntegration::Notifier *FileManagerIntegration::notifier(){static auto *owner=new Notifier(qApp);return owner;}
bool FileManagerIntegration::setEnabled(bool enable,const QString &launcher,QString *error){
    if(enable&&(launcher.isEmpty()||!QFileInfo(launcher).isFile()))return fail(error,"Application launcher is unavailable");
#ifdef Q_OS_LINUX
    if(enable){
        const auto registered=registerApplicationDesktopIdentity(launcher,{},sourceLauncher(launcher));
        if(!registered.value("ok").toBool())return fail(error,registered.value("error").toString());
        QVariantMap previous;const auto backend=nativeBackend();
        if(!backend.read||!backend.read("inode/directory",previous)||!previous.value("exists").toBool())return fail(error,"No existing directory handler is available for reversible registration");
    }
#endif
    auto settings=RuntimePaths::settings();auto journal=settings.value("integration/fileManager").toMap();
    const bool ok=apply(enable,registration(launcher),nativeBackend(),journal,[&settings](const QVariantMap &record){
        if(record.isEmpty())settings.remove("integration/fileManager");else settings.setValue("integration/fileManager",record);
        settings.sync();return settings.status()==QSettings::NoError;
    },error);
#ifdef Q_OS_WIN
    if(ok)SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);
#endif
    if(ok)emit notifier()->enabledChanged(enable);
    return ok;
}
