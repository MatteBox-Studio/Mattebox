#include "runtime_paths.h"
#include "runtime_paths_internal.h"
#include "generated_application_info.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QRegularExpression>
#include <atomic>
#include <memory>
#include <mutex>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#endif

QString RuntimePaths::systemDataDirectory(){
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
}
QString RuntimePaths::loginAutoStartDirectory(){
#ifdef Q_OS_WIN
    PWSTR path=nullptr;const auto status=SHGetKnownFolderPath(FOLDERID_Startup,KF_FLAG_DONT_VERIFY,nullptr,&path);
    const QString result=SUCCEEDED(status)?QString::fromWCharArray(path):QString();CoTaskMemFree(path);return result;
#elif defined(Q_OS_LINUX)
    const auto config=QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return config.isEmpty()?QString():QDir(config).filePath("autostart");
#else
    return {};
#endif
}
QString RuntimePaths::userTemplatesDirectory(){
#ifdef Q_OS_WIN
    PWSTR path=nullptr;const auto status=SHGetKnownFolderPath(FOLDERID_Templates,KF_FLAG_DONT_VERIFY,nullptr,&path);
    const QString result=SUCCEEDED(status)?QString::fromWCharArray(path):QString();CoTaskMemFree(path);return result;
#else
    QString result=QDir::home().filePath("Templates");
    QFile file(QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)).filePath("user-dirs.dirs"));
    if(file.open(QIODevice::ReadOnly)){
        const auto match=QRegularExpression("(?m)^XDG_TEMPLATES_DIR=\"([^\"\\r\\n]*)\"[ \\t]*$").match(QString::fromUtf8(file.read(65536)));
        if(match.hasMatch())result=match.captured(1).replace("$HOME",QDir::homePath());
    }
    return !QDir::isAbsolutePath(result)||QDir::cleanPath(result)==QDir::homePath()?QString():result;
#endif
}

namespace {
std::shared_ptr<const QString> activeRoot;
QString activeRootValue(){const auto value=std::atomic_load(&activeRoot);return value?*value:QString();}
std::shared_mutex rootChangeMutex;
std::atomic_uint64_t rootGeneration{1};
bool fail(QString *error,const QString &message){if(error)*error=message;return false;}
QByteArray digest(const QString &path){
    QFile file(path);if(!file.open(QIODevice::ReadOnly))return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if(!hash.addData(&file))return {};
    return hash.result();
}
bool mergeWindowSettings(const QString &source,QSettings &target,QString *error){
    const QFileInfo original(source);if(!original.exists())return true;
    if(!original.isFile()||original.isSymLink())return fail(error,"Unsafe legacy window settings");
    const auto before=digest(source);if(before.isEmpty())return fail(error,"Cannot read legacy window settings");
    QSettings legacy(source,QSettings::IniFormat);legacy.setFallbacksEnabled(false);
    const auto keys=legacy.allKeys();if(legacy.status()!=QSettings::NoError)return fail(error,"Invalid legacy window settings");
    for(const auto &key:keys)if(!target.contains(key))target.setValue(key,legacy.value(key));
    target.sync();if(target.status()!=QSettings::NoError)return fail(error,"Cannot merge window settings");
    if(before!=digest(source))return fail(error,"Legacy window settings changed during migration");
    if(!QFile::remove(source))return fail(error,"Cannot retire legacy window settings");
    return true;
}
bool moveOwnedFile(const QString &source,QString target,QString *error){
    const QFileInfo original(source);
    if(!original.exists())return true;
    if(!original.isFile()||original.isSymLink())return fail(error,"Unsafe legacy file: "+source);
    if(!QDir().mkpath(QFileInfo(target).absolutePath()))return fail(error,"Cannot create migration directory");
    if(QFileInfo::exists(target)){
        const QByteArray from=digest(source),to=digest(target);
        if(!from.isEmpty()&&from==to){
            if(QFile::remove(source))return true;
            return fail(error,"Legacy file is still in use: "+source);
        }
        const QFileInfo wanted(target);
        for(int sequence=2;sequence<=10000;++sequence){
            target=wanted.dir().filePath(wanted.completeBaseName()+"-legacy-"+QString::number(sequence)+"."+wanted.suffix());
            if(!QFileInfo::exists(target))break;
            if(sequence==10000)return fail(error,"Too many conflicting legacy files");
        }
    }
    if(QFile::rename(source,target))return true;
    if(!QFile::copy(source,target))return fail(error,"Cannot migrate legacy file: "+source);
    const auto copied=digest(target);
    if(copied.isEmpty()||copied!=digest(source)){
        QFile::remove(target);return fail(error,"Legacy file changed during migration: "+source);
    }
    if(!QFile::remove(source))return fail(error,"Legacy file is still in use: "+source);
    return true;
}
}

QString RuntimePaths::resolveApplicationRoot(const QString &executableDirectory,const QString &sourceRoot){
    const QDir executable(executableDirectory);
    if(executable.dirName()=="runtime"){
        const QString launcher=QDir(executable.absoluteFilePath("..")).filePath(
#ifdef Q_OS_WIN
            QString::fromLatin1(ApplicationInfo::product)+".exe"
#else
            QString::fromLatin1(ApplicationInfo::product)
#endif
        );
        if(QFileInfo(launcher).isFile())return QDir::cleanPath(executable.absoluteFilePath(".."));
    }
    const auto project=[](const QString &path){const QDir root(path);QFile config(root.filePath("dev/config/application.json"));
        if(!QFileInfo(root.filePath("CMakeLists.txt")).isFile()||!QFileInfo(root.filePath("ui_runtime/cpp/CMakeLists.txt")).isFile()||
           !config.open(QIODevice::ReadOnly)||config.size()>65536)return false;
        return QJsonDocument::fromJson(config.readAll()).object().value("product").toString()==QString::fromLatin1(ApplicationInfo::product);};
    if(!sourceRoot.isEmpty()&&project(sourceRoot))return QDir(sourceRoot).absolutePath();
    auto current=QDir::cleanPath(executable.absolutePath());
    while(true){const QDir candidate(current);const auto relative=candidate.relativeFilePath(executable.absolutePath());
        if((relative=="."||relative=="build"||relative.startsWith("build/"))&&project(current))return current;
        if(candidate.isRoot())break;
        const auto parent=QDir::cleanPath(candidate.absoluteFilePath(".."));if(parent.size()>=current.size())break;current=parent;
    }
    return executable.absolutePath();
}
std::shared_mutex &RuntimePathsInternal::rootMutex(){return rootChangeMutex;}
std::uint64_t RuntimePathsInternal::rootEpoch(){return rootGeneration.load();}
namespace {
bool externalSourceBuild(const QString &executable){
#ifdef Q_OS_LINUX
    const auto base=QDir(QDir::homePath()).filePath(".cache/"+QString::fromLatin1(ApplicationInfo::product).toLower());
    const auto actual=QDir::cleanPath(QDir(executable).absolutePath());
    return actual==QDir::cleanPath(QDir(base).filePath("build"))||actual==QDir::cleanPath(QDir(base).filePath("asan-build"));
#else
    Q_UNUSED(executable);return false;
#endif
}
QString sourceRootHint(const QString &executable){
#ifdef Q_OS_LINUX
    if(externalSourceBuild(executable)){
        QFile mapping(QDir(executable).filePath(".frame-source-root"));
        if(!mapping.open(QIODevice::ReadOnly)||mapping.size()>8192)return {};
        const auto relative=QString::fromUtf8(mapping.readAll()).trimmed();
        if(relative.isEmpty()||QDir::isAbsolutePath(relative)||relative.contains(QChar::Null))return {};
        const auto recorded=QDir(executable).absoluteFilePath(relative);const auto requested=qEnvironmentVariable("FRAME_SOURCE_ROOT_HINT");
        if(!requested.isEmpty()&&QDir::cleanPath(QDir(requested).absolutePath())!=QDir::cleanPath(recorded))return {};
        return recorded;
    }
#else
    Q_UNUSED(executable);
#endif
    return {};
}
}
QString RuntimePaths::applicationRoot(){
    const auto root=activeRootValue();const auto executable=QCoreApplication::applicationDirPath();
    return root.isEmpty()?resolveApplicationRoot(executable,sourceRootHint(executable)):root;
}
QString RuntimePaths::launchTarget(const QString &executable){
    const QFileInfo current(executable);
    const QDir directory=current.absoluteDir();
    if(directory.dirName()=="runtime"){
        const QString launcher=QDir(directory.absoluteFilePath("..")).filePath(current.fileName());
        if(QFileInfo(launcher).isFile())return QDir::cleanPath(launcher);
    }
    return current.absoluteFilePath();
}
QString RuntimePaths::userConfigDirectory(){return QDir(applicationRoot()).filePath("config");}
QVariantList RuntimePaths::bookmarkLocations(){
    const auto text=[](const char16_t *value){return QString::fromUtf16(value);};
    QVariantList rows;
    const auto group=[&](const QString &id,const QString &name){rows.append(QVariantMap{{"id",id},{"kind","group"},{"name",name},{"parent",""},{"expanded",false},{"system",true}});};
    const auto location=[&](const QString &id,const QString &name,const QString &path,const QString &parent){
        if(!path.isEmpty())rows.append(QVariantMap{{"id",id},{"kind","link"},{"name",name},{"path",QDir::fromNativeSeparators(path)},{"folder",true},{"parent",parent},{"system",true}});
    };
    group("system-quick",text(u"\u5feb\u901f\u8bbf\u95ee"));
    location("system-desktop",text(u"\u684c\u9762"),QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),"system-quick");
    location("system-downloads",text(u"\u4e0b\u8f7d"),QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),"system-quick");
    location("system-documents",text(u"\u6587\u6863"),QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),"system-quick");
    location("system-pictures",text(u"\u56fe\u7247"),QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),"system-quick");
    location("system-music",text(u"\u97f3\u4e50"),QStandardPaths::writableLocation(QStandardPaths::MusicLocation),"system-quick");
    location("system-videos",text(u"\u89c6\u9891"),QStandardPaths::writableLocation(QStandardPaths::MoviesLocation),"system-quick");
    group("system-computer",text(u"\u6b64\u7535\u8111"));
    // QDir::drives queries the OS root inventory; never stat every volume here.
    for(const auto &drive:QDir::drives()){
        const auto path=QDir::fromNativeSeparators(drive.absoluteFilePath());
        const auto id="system-volume-"+QString::fromLatin1(QCryptographicHash::hash(path.toCaseFolded().toUtf8(),QCryptographicHash::Sha256).toHex());
        location(id,QDir::toNativeSeparators(path),path,"system-computer");
    }
    return rows;
}
QString RuntimePaths::logDirectory(){return QDir(userConfigDirectory()).filePath("runtime/logs");}
QString RuntimePaths::updateDirectory(){return QDir(userConfigDirectory()).filePath("runtime/updates");}
QString RuntimePaths::imageCacheDirectory(){return QDir(userConfigDirectory()).filePath("temp/images");}
QString RuntimePaths::iconCacheDirectory(){return QDir(userConfigDirectory()).filePath("temp/icons");}
QString RuntimePaths::historyCacheDirectory(){return QDir(userConfigDirectory()).filePath("temp/history");}
QString RuntimePaths::developerKeyFile(){
#ifdef FRAME_RUNTIME_TESTS
    if(activeRootValue().isEmpty())return {};
#endif
    return QDir(userConfigDirectory()).filePath("developer.key");
}
QString RuntimePaths::windowStateFile(){
#ifdef FRAME_RUNTIME_TESTS
    const QString isolated=qEnvironmentVariable("WIDGETS_DRIVE_STATE_DIR");
    if(!isolated.isEmpty()){QDir().mkpath(isolated);return QDir(isolated).filePath("settings.ini");}
#endif
    return QDir(userConfigDirectory()).filePath("settings.ini");
}
QSettings RuntimePaths::settings(){
#ifdef FRAME_RUNTIME_TESTS
    // Unit suites already inject Qt's settings path before constructing controls.
    if(activeRootValue().isEmpty())return QSettings();
#endif
    return QSettings(QDir(userConfigDirectory()).filePath("settings.ini"),QSettings::IniFormat);
}
QSettings RuntimePaths::windowSettings(){return QSettings(windowStateFile(),QSettings::IniFormat);}
bool RuntimePaths::initialize(const QString &root,bool migrateLegacy,QString *error){
    const auto executable=QCoreApplication::applicationDirPath();
    const auto next=root.isEmpty()?resolveApplicationRoot(executable,sourceRootHint(executable)):QDir(root).absolutePath();
    if(root.isEmpty()&&externalSourceBuild(executable)&&QDir::cleanPath(next)==QDir::cleanPath(executable))
        return fail(error,"Source build location is missing or invalid; rerun the source build from the current project directory");
    {std::unique_lock<std::shared_mutex> lock(rootChangeMutex,std::try_to_lock);
        if(!lock.owns_lock())return fail(error,"Runtime root has an active manifest transaction");
        std::atomic_store(&activeRoot,std::make_shared<const QString>(next));++rootGeneration;}
    if(!QDir().mkpath(logDirectory()))return fail(error,"Cannot create user config: "+userConfigDirectory());
    QTemporaryFile probe(QDir(userConfigDirectory()).filePath(".write-XXXXXX"));
    if(!probe.open())return fail(error,"User config is not writable: "+userConfigDirectory());
    auto current=settings();
    if(!mergeWindowSettings(QDir(userConfigDirectory()).filePath("window-state.ini"),current,error))return false;
    const auto finish=[] {if(!migrateUserData())qWarning("Private user data migration retained its original inputs");return true;};
    if(!migrateLegacy||settings().value("migration/legacyStorageCompleted",false).toBool())return finish();
    const auto product=QString::fromLatin1(ApplicationInfo::product);
    QSettings legacy(QSettings::NativeFormat,QSettings::UserScope,product,product);
    legacy.setFallbacksEnabled(false);
    return migrateLegacyStorage(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation),legacy,error)&&finish();
}
bool RuntimePaths::migrateLegacyStorage(const QString &directory,QSettings &preferences,QString *error){
    if(activeRootValue().isEmpty())return fail(error,"Runtime paths must be initialized before migration");
    auto current=settings();
    if(current.value("migration/legacyStorageCompleted",false).toBool())return true;
    const QFileInfo oldRoot(directory);
    if(oldRoot.isSymLink())return fail(error,"Unsafe legacy data directory");
    for(const auto &key:preferences.allKeys())if(!current.contains(key))current.setValue(key,preferences.value(key));
    current.sync();if(current.status()!=QSettings::NoError)return fail(error,"Cannot save migrated preferences");
    const QDir legacy(directory);
    const QFileInfo oldLogs(legacy.filePath("logs"));
    if(oldLogs.isSymLink())return fail(error,"Unsafe legacy log directory");
    for(const char *name:{"runtime.log","runtime.log.previous"})
        if(!moveOwnedFile(QDir(oldLogs.filePath()).filePath(name),QDir(logDirectory()).filePath(name),error))return false;
    if(!mergeWindowSettings(legacy.filePath("window-state.ini"),current,error))return false;
    for(const auto &archive:legacy.entryInfoList({QString::fromLatin1(ApplicationInfo::product)+"-logs-*.zip"},QDir::Files|QDir::NoSymLinks))
        if(!moveOwnedFile(archive.absoluteFilePath(),QDir(applicationRoot()).filePath(archive.fileName()),error))return false;
    if(!preferences.allKeys().isEmpty()){
        preferences.clear();preferences.sync();
        if(preferences.status()!=QSettings::NoError)return fail(error,"Cannot retire legacy preferences");
    }
    const QFileInfo oldPreferences(preferences.fileName());
    if(oldPreferences.isFile()&&oldPreferences.size()==0)QFile::remove(oldPreferences.filePath());
    current.setValue("migration/legacyStorageCompleted",true);current.sync();
    if(current.status()!=QSettings::NoError)return fail(error,"Cannot save migration completion");
    QDir().rmdir(oldLogs.filePath());QDir().rmdir(directory);
    if(oldRoot.dir().dirName()==QString::fromLatin1(ApplicationInfo::product))QDir().rmdir(oldRoot.absolutePath());
    return true;
}

QString RuntimePaths::locateConfigFile(const QStringList &roots,const QString &name) {
    if(name.isEmpty()||QFileInfo(name).fileName()!=name||name=="."||name=="..")return {};
    for(const auto &root:roots) {
        const QFileInfo file(QDir(root).filePath("ui_runtime/config/"+name));
        if(file.isFile())return file.absoluteFilePath();
    }
    return {};
}
QString RuntimePaths::configFile(const QString &name) {
    const QString executable=QCoreApplication::applicationDirPath();
    QStringList roots{executable};
    roots.append(resolveApplicationRoot(executable,sourceRootHint(executable)));
    return locateConfigFile(roots,name);
}
