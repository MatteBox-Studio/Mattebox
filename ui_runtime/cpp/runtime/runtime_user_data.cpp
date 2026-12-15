#include "runtime_paths.h"
#include "runtime_paths_internal.h"
#include "first_screen_codec.h"
#include "imported/user_data_crypto.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QSysInfo>
#include <algorithm>
#include <atomic>
#include <memory>

namespace {
constexpr qint64 maximumRecord=2*1024*1024;
constexpr auto privateFile=QFileDevice::ReadOwner|QFileDevice::WriteOwner;
QMutex storageMutex;
#ifdef FRAME_RUNTIME_TESTS
std::atomic<void (*)()> temporaryCacheKeyReadHook{nullptr};
#endif
QSet<QString> legacyHandoffs;
std::shared_ptr<const QString> manifestHandoffRoot;
QString secureRoot(){return QDir(RuntimePaths::userConfigDirectory()).filePath("secure");}
QString legacyKey(){return QDir(RuntimePaths::userConfigDirectory()).filePath("user-data.key");}
QString flatKey(){return QDir(RuntimePaths::userConfigDirectory()).filePath("user-data-key.bin");}
bool ordinaryRecord(const QString &name){return name=="fileBrowser/includeSpecialShellCommands"||name=="fileBrowser/documentPreviewPlacement"||(name.startsWith("fileBrowser/systemCommands/")&&name.endsWith("/openWithInitialized"));}
QString rawRecordFile(const QString &name){
    if(name.isEmpty()||name.size()>256||name=="fileBrowser/tab-cache")return {};
    static const QRegularExpression safe("\\A[A-Za-z0-9_-]+(?:/[A-Za-z0-9_-]+)*\\z");
    if(!safe.match(name).hasMatch())return {};
    QString relative;
    if(name=="fileBrowser/bookmarks")relative="browser/bookmarks";
    else if(name=="fileBrowser/location")relative="browser/session";
    else {if(!name.contains('/')||name.section('/',0,0)=="browser"||name=="fileBrowser/session")return {};
        relative=name.startsWith("fileBrowser/")?"browser/"+name.mid(12):name;}
    return QDir(secureRoot()).filePath(relative+".bin");
}
QString containerKey(const QString &name){
    if(name=="fileBrowser/applicationCommands"||(name.startsWith("fileBrowser/systemCommands/")&&!ordinaryRecord(name)))return "fileBrowser/menuChoices";
    if(name=="fileBrowser/location")return "fileBrowser/tabs";
    return name;
}
bool sameBrowserDirectory(QString a,QString b){
    a=QDir::cleanPath(QDir::fromNativeSeparators(a));b=QDir::cleanPath(QDir::fromNativeSeparators(b));
#ifdef Q_OS_WIN
    return a.compare(b,Qt::CaseInsensitive)==0;
#else
    return a==b;
#endif
}
QVariantMap browserLocation(const QVariantMap &container){
    const auto tabs=container.value("tabs").toList();const int current=container.value("current",-1).toInt();
    if(container.contains("_location")){auto location=container.value("_location").toMap();
        if(container.value("schema").toInt()==1&&current>=0&&current<tabs.size()){
            const auto tab=tabs.at(current).toMap();if(tab.value("cacheStale").toBool()&&sameBrowserDirectory(tab.value("directory").toString(),location.value("directory").toString())){location.remove("firstScreen");location.insert("cacheStale",true);}}
        return location;}
    if(container.value("schema").toInt()!=1||current<0||current>=tabs.size())return container.value("_location").toMap();
    const auto tab=tabs.at(current).toMap();QVariantMap location{{"schema",1},{"directory",tab.value("directory")},{"expanded",tab.value("expanded")},
        {"mode",tab.value("mode")},{"sortColumn",tab.value("sort",-1)},{"sortOrder",tab.value("descending").toBool()?int(Qt::DescendingOrder):int(Qt::AscendingOrder)},
        {"scrollX",tab.value("x")},{"scrollY",tab.value("y")},{"scrollIdentity",tab.value("anchor")},{"scrollOffset",tab.value("offset")},
        {"volumeLabels",container.value("volumeLabels")}};
    const bool stale=tab.value("cacheStale").toBool();if(stale)location.insert("cacheStale",true);
    const auto screen=stale?QVariantMap{}:FirstScreenCodec::decode(QByteArray::fromBase64(tab.value("firstScreen").toByteArray()));
    if(!screen.isEmpty())location.insert("firstScreen",screen);
    return location;
}
void storeBrowserLocation(QVariantMap &container,const QVariantMap &location){
    auto tabs=container.value("tabs").toList();const int current=container.value("current",-1).toInt();
    if(container.value("schema").toInt()!=1||current<0||current>=tabs.size()||
       !sameBrowserDirectory(tabs.at(current).toMap().value("directory").toString(),location.value("directory").toString())){
        container.insert("_location",location);return;
    }
    auto tab=tabs.at(current).toMap();
    for(const auto &pair:{qMakePair("expanded","expanded"),qMakePair("mode","mode"),qMakePair("sortColumn","sort"),qMakePair("scrollX","x"),qMakePair("scrollY","y"),qMakePair("scrollIdentity","anchor"),qMakePair("scrollOffset","offset")})
        if(location.contains(pair.first))tab.insert(pair.second,location.value(pair.first));
    if(location.contains("sortOrder"))tab.insert("descending",location.value("sortOrder").toInt()==int(Qt::DescendingOrder));
    if(!tab.value("cacheStale").toBool()&&location.contains("firstScreen"))tab.insert("firstScreen",QString::fromLatin1(QJsonDocument::fromVariant(location.value("firstScreen")).toJson(QJsonDocument::Compact).toBase64()));
    else if(tab.value("cacheStale").toBool())tab.remove("firstScreen");
    if(location.contains("volumeLabels"))container.insert("volumeLabels",location.value("volumeLabels"));
    tabs[current]=tab;container.insert("tabs",tabs);container.remove("_location");
}
bool safePath(const QString &path){
    if(path.isEmpty())return false;
    const auto root=QDir(RuntimePaths::userConfigDirectory()).absolutePath();
    const auto relative=QDir(root).relativeFilePath(path);
    if(relative==".."||relative.startsWith("../")||QDir::isAbsolutePath(relative))return false;
    QString current=root;if(QFileInfo(current).isSymLink())return false;
    for(const auto &part:relative.split('/')){current=QDir(current).filePath(part);if(QFileInfo(current).isSymLink())return false;}
    return true;
}
QByteArray readBounded(const QString &path,qint64 limit=maximumRecord){
    QFile file(path);if(!safePath(path)||!file.open(QIODevice::ReadOnly)||file.size()>limit)return {};
    return file.readAll();
}
bool writePrivate(const QString &path,const QByteArray &bytes){
    if(!safePath(path))return false;
    const auto parent=QFileInfo(path).absolutePath();
    if(!QDir().mkpath(parent)||!QFile::setPermissions(parent,privateFile|QFileDevice::ExeOwner))return false;
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly)&&file.setPermissions(privateFile)
        &&file.write(bytes)==bytes.size()&&file.commit()&&readBounded(path)==bytes;
}
QByteArray keyFrom(const QByteArray &bytes){
    const auto record=QJsonDocument::fromJson(bytes).object();
    if(record.value("schema").toString()!="CRoundedFrame.UserDataKey.v1")return {};
    const auto decoded=QByteArray::fromBase64Encoding(record.value("key").toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    return decoded&&decoded.decoded.size()==32?decoded.decoded:QByteArray();
}
QStringList recordFiles(bool *ok){
    *ok=false;QStringList files;if(!safePath(secureRoot()))return {};
    QDirIterator iterator(secureRoot(),QDir::AllEntries|QDir::NoDotAndDotDot,QDirIterator::Subdirectories);
    int count=0;while(iterator.hasNext()){
        const auto path=iterator.next();if(QDir::fromNativeSeparators(path).startsWith(QDir::fromNativeSeparators(RuntimePaths::folderTabCacheDirectory())+'/'))continue;if(++count>4096||!safePath(path))return {};
        if(iterator.fileInfo().isFile()&&path.endsWith(".bin")&&path!=RuntimePaths::userDataKeyFile())files.append(path);
    }
    *ok=true;return files;
}
QByteArray dataKey(bool create){
    const auto path=RuntimePaths::userDataKeyFile();if(!safePath(path)||!safePath(legacyKey()))return {};
    if(QFileInfo::exists(path))return keyFrom(readBounded(path,4096));
    if(QFileInfo::exists(legacyKey()))return keyFrom(readBounded(legacyKey(),4096));
    if(QFileInfo::exists(flatKey()))return keyFrom(readBounded(flatKey(),4096));
    if(!create)return {};
    if(!QDir(RuntimePaths::folderTabCacheDirectory()).entryList({"*.bin"},QDir::Files|QDir::Hidden).isEmpty())return {};
    if(QFileInfo::exists(QDir(secureRoot()).filePath("file-browser"))
        ||QFileInfo::exists(QDir(RuntimePaths::userConfigDirectory()).filePath("bookmarks.bin"))
        ||QFileInfo::exists(QDir(RuntimePaths::userConfigDirectory()).filePath("browser-session.bin")))return {};
    bool inventoryOk=false;const auto records=recordFiles(&inventoryOk);
    if(!inventoryOk||!records.isEmpty())return {};
    auto preferences=RuntimePaths::settings();
    for(const auto &name:preferences.allKeys())if(UserDataCrypto::isPortable(preferences.value(name).toByteArray()))return {};
    auto key=UserDataCrypto::randomKey();const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});
    if(key.size()!=32)return {};
    const auto bytes=QJsonDocument(QJsonObject{{"schema","CRoundedFrame.UserDataKey.v1"},{"key",QString::fromLatin1(key.toBase64())}}).toJson(QJsonDocument::Compact);
    return writePrivate(path,bytes)?keyFrom(readBounded(path,4096)):QByteArray();
}
bool decode(const QString &name,const QByteArray &envelope,const QByteArray &key,QVariant *value){
    if(envelope.size()>maximumRecord||!UserDataCrypto::isPortable(envelope)||key.size()!=32)return false;
    auto plain=UserDataCrypto::open(key,envelope);const auto clear=qScopeGuard([&]{UserDataCrypto::clear(plain);});
    QJsonParseError error;const auto object=QJsonDocument::fromJson(plain,&error).object();
    if(error.error!=QJsonParseError::NoError||object.value("key").toString()!=name||!object.contains("value"))return false;
    if(value)*value=object.value("value").toVariant();return true;
}
QByteArray encode(const QString &name,const QVariant &value,const QByteArray &key){
    auto plain=QJsonDocument(QJsonObject{{"key",name},{"value",QJsonValue::fromVariant(value)}}).toJson(QJsonDocument::Compact);
    const auto clear=qScopeGuard([&]{UserDataCrypto::clear(plain);});
    return plain.size()<=maximumRecord-64?UserDataCrypto::seal(key,plain):QByteArray();
}
bool legacyName(const QString &name){
    return name=="fileBrowser/bookmarks"||name=="fileBrowser/location"||name.startsWith("fileBrowser/systemCommands/");
}
bool aliasSourcesExist(){
    return QFileInfo::exists(rawRecordFile("fileBrowser/location"))||QFileInfo::exists(rawRecordFile("fileBrowser/applicationCommands"))||
        !QDir(QDir(secureRoot()).filePath("browser/systemCommands")).entryList({"*.bin"},QDir::Files|QDir::Hidden).isEmpty();
}
bool beginWrite(QLockFile &lock){
    const auto directory=secureRoot();
    if(!safePath(directory)||!QDir().mkpath(directory))return false;
    lock.setStaleLockTime(0);
    if(lock.tryLock(0))return true;
    if(lock.error()!=QLockFile::LockFailedError||!lock.removeStaleLockFile())return false;
    return lock.tryLock(0);
}
// Validate every legacy record before retiring any input. A partial disk write
// leaves the original INI/key available for a verified retry.
bool migrateLocked(){
    if(legacyHandoffs.contains(RuntimePaths::applicationRoot()))return true;
    auto preferences=RuntimePaths::settings();QMap<QString,QVariant> originals;
    for(const auto &name:preferences.allKeys()){
        const auto value=preferences.value(name);
        if((legacyName(name)&&!ordinaryRecord(name))||UserDataCrypto::isPortable(value.toByteArray()))originals.insert(name,value);
    }
    const auto oldDirectory=QDir(secureRoot()).filePath("file-browser");
    QStringList sources;
    const auto ordinarySwitch=rawRecordFile("fileBrowser/includeSpecialShellCommands");
    if(QFileInfo::exists(ordinarySwitch))sources.append(ordinarySwitch);
    const auto ordinaryPreview=rawRecordFile("fileBrowser/documentPreviewPlacement");
    if(QFileInfo::exists(ordinaryPreview))sources.append(ordinaryPreview);
    const auto ordinaryInitialization=rawRecordFile("fileBrowser/systemCommands/"+QSysInfo::kernelType()+"/openWithInitialized");
    if(QFileInfo::exists(ordinaryInitialization))sources.append(ordinaryInitialization);
    const auto systemDirectory=QDir(secureRoot()).filePath("browser/systemCommands");
    if(QFileInfo::exists(systemDirectory)){
        if(!safePath(systemDirectory))return false;
        QDirIterator markers(systemDirectory,{"openWithInitialized.bin"},QDir::Files|QDir::Hidden,QDirIterator::Subdirectories);
        while(markers.hasNext()){const auto marker=markers.next();if(!sources.contains(marker))sources.append(marker);if(sources.size()>4096)return false;}
    }
    for(const auto *name:{"bookmarks.bin","browser-session.bin"}){
        const auto path=QDir(RuntimePaths::userConfigDirectory()).filePath(QString::fromLatin1(name));if(QFileInfo::exists(path))sources.append(path);
    }
    for(const auto *name:{"browser-bookmarks.bin","browser-session.bin"}){
        const auto path=QDir(secureRoot()).filePath(QString::fromLatin1(name));if(QFileInfo::exists(path))sources.append(path);
    }
    if(QFileInfo::exists(oldDirectory)){
        if(!safePath(oldDirectory))return false;
        QDirIterator iterator(oldDirectory,{"*.bin"},QDir::Files,QDirIterator::Subdirectories);
        while(iterator.hasNext()){if(sources.size()>=4096)return false;sources.append(iterator.next());}
    }
    if(originals.isEmpty()&&sources.isEmpty()&&!QFileInfo::exists(legacyKey())&&!QFileInfo::exists(flatKey()))return true;
    QLockFile lock(RuntimePaths::userDataKeyFile()+".lock");if(!beginWrite(lock))return false;
    auto key=dataKey(true);const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});if(key.size()!=32)return false;
    const auto oldBytes=readBounded(QFileInfo::exists(legacyKey())?legacyKey():flatKey(),4096);
    for(const auto &path:{legacyKey(),flatKey()})if(QFileInfo::exists(path)&&keyFrom(readBounded(path,4096))!=key)return false;
    QMap<QString,QByteArray> nested;
    {
        for(const auto &path:sources){
            const auto bytes=readBounded(path);auto plain=UserDataCrypto::open(key,bytes);const auto clear=qScopeGuard([&]{UserDataCrypto::clear(plain);});
            const auto name=QJsonDocument::fromJson(plain).object().value("key").toString();
            if(rawRecordFile(name).isEmpty()||!decode(name,bytes,key,nullptr))return false;
            if(path!=rawRecordFile(name)||ordinaryRecord(name))nested.insert(path,bytes);
            if(!originals.contains(name)&&!(ordinaryRecord(name)&&preferences.contains(name)))originals.insert(name,bytes);
        }
    }
    QMap<QString,QByteArray> records;
    QMap<QString,QVariant> ordinary;
    for(auto item=originals.cbegin();item!=originals.cend();++item){
        const auto path=rawRecordFile(item.key());if(path.isEmpty()||!safePath(path))return false;
        QByteArray bytes;
        if(item.value().metaType()==QMetaType::fromType<QByteArray>())bytes=item.value().toByteArray();
        else bytes=encode(item.key(),item.value(),key);
        if(!decode(item.key(),bytes,key,nullptr))return false;
        if(ordinaryRecord(item.key())){QVariant value;decode(item.key(),bytes,key,&value);ordinary.insert(item.key(),value);continue;}
        if(QFileInfo::exists(path)&&!decode(item.key(),readBounded(path),key,nullptr))return false;
        records.insert(path,bytes);
    }
    if(!QFileInfo::exists(RuntimePaths::userDataKeyFile())&&!writePrivate(RuntimePaths::userDataKeyFile(),oldBytes))return false;
    for(auto item=records.cbegin();item!=records.cend();++item)if(!writePrivate(item.key(),item.value()))return false;
    for(auto item=originals.cbegin();item!=originals.cend();++item){
        if(preferences.contains(item.key())&&preferences.value(item.key())!=item.value())return false;
        if(ordinary.contains(item.key()))preferences.setValue(item.key(),ordinary.value(item.key()));else preferences.remove(item.key());
    }
    preferences.sync();if(preferences.status()!=QSettings::NoError)return false;
    for(auto item=nested.cbegin();item!=nested.cend();++item){if(!QFile::remove(item.key()))return false;
        if(QDir::fromNativeSeparators(item.key()).startsWith(QDir::fromNativeSeparators(systemDirectory)+'/'))QDir().rmdir(QFileInfo(item.key()).absolutePath());}
    QDir().rmdir(QFileInfo(ordinaryInitialization).absolutePath());
    if(!aliasSourcesExist())for(const auto &path:{legacyKey(),flatKey()})if(QFileInfo::exists(path)&&!QFile::remove(path))return false;
    for(const auto *name:{"file-browser/system-menu","file-browser"})QDir().rmdir(QDir(secureRoot()).filePath(QString::fromLatin1(name)));
    return true;
}
bool consolidateLocked(){
    QStringList sources{rawRecordFile("fileBrowser/location"),rawRecordFile("fileBrowser/applicationCommands")};
    const auto systemDirectory=QDir(secureRoot()).filePath("browser/systemCommands");
    if(!safePath(systemDirectory))return false;
    const auto systemFiles=QDir(systemDirectory).entryList({"*.bin"},QDir::Files|QDir::Hidden);
    if(systemFiles.size()>256)return false;
    for(const auto &file:systemFiles)sources.append(QDir(systemDirectory).filePath(file));
    sources.erase(std::remove_if(sources.begin(),sources.end(),[](const QString &path){return !QFileInfo::exists(path);}),sources.end());
    if(sources.isEmpty()){QDir().rmdir(systemDirectory);return true;}
    QLockFile lock(RuntimePaths::userDataKeyFile()+".lock");if(!beginWrite(lock))return false;
    auto key=dataKey(false);const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});if(key.size()!=32)return false;
    QMap<QString,QVariantMap> containers;QStringList retired;qint64 sourceBytes=0;
    const bool handedOff=QFileInfo::exists(legacyKey())&&!legacyHandoffs.contains(RuntimePaths::applicationRoot());
    for(const auto &path:sources){
        if(!QFileInfo::exists(path))continue;
        sourceBytes+=QFileInfo(path).size();if(sourceBytes>maximumRecord*2)return false;
        const auto bytes=readBounded(path);auto plain=UserDataCrypto::open(key,bytes);const auto clear=qScopeGuard([&]{UserDataCrypto::clear(plain);});
        const auto name=QJsonDocument::fromJson(plain).object().value("key").toString();QVariant value;
        if(rawRecordFile(name)!=path||!decode(name,bytes,key,&value)||containerKey(name)==name)return false;
        const auto owner=containerKey(name);const auto destination=rawRecordFile(owner);
        if(!containers.contains(owner)){
            QVariant existing;if(QFileInfo::exists(destination)&&!decode(owner,readBounded(destination),key,&existing))return false;
            if(existing.isValid()&&existing.metaType().id()!=QMetaType::QVariantMap)return false;
            containers.insert(owner,existing.toMap());
        }
        auto &container=containers[owner];
        if(name=="fileBrowser/location"){
            if(value.metaType().id()!=QMetaType::QVariantMap)return false;
            if(!handedOff&&container.contains("_location")&&QJsonValue::fromVariant(container.value("_location"))!=QJsonValue::fromVariant(value))return false;
            storeBrowserLocation(container,value.toMap());
        }else{
            if(!handedOff&&container.contains(name)&&QJsonValue::fromVariant(container.value(name))!=QJsonValue::fromVariant(value))return false;
            if(handedOff&&name.startsWith("fileBrowser/systemCommands/")&&container.contains(name)){
                if(container.value(name).metaType().id()!=QMetaType::QVariantMap||value.metaType().id()!=QMetaType::QVariantMap)return false;
                auto merged=container.value(name).toMap();const auto incoming=value.toMap();
                for(auto it=incoming.cbegin();it!=incoming.cend();++it)merged.insert(it.key(),it.value());container.insert(name,merged);
            }else container.insert(name,value);
        }
        retired.append(path);
    }
    for(auto it=containers.cbegin();it!=containers.cend();++it){const auto bytes=encode(it.key(),it.value(),key);
        if(!decode(it.key(),bytes,key,nullptr)||!writePrivate(rawRecordFile(it.key()),bytes))return false;}
    for(const auto &path:retired)if(!QFile::remove(path))return false;
    if(handedOff)for(const auto &path:{legacyKey(),flatKey()})if(QFileInfo::exists(path)&&!QFile::remove(path))return false;
    QDir().rmdir(systemDirectory);return true;
}
}
QString RuntimePaths::userDataKeyFile(){return QDir(secureRoot()).filePath("user-data-key.bin");}
QString RuntimePaths::folderTabCacheDirectory(){return QDir(secureRoot()).filePath("browser/tabs");}
QString RuntimePaths::userDataFile(const QString &name){
    if(rawRecordFile(name).isEmpty())return {};
    return rawRecordFile(containerKey(name));
}
bool RuntimePaths::migrateUserData(){
    QMutexLocker guard(&storageMutex);legacyHandoffs.remove(applicationRoot());
    const auto handoff=std::atomic_load(&manifestHandoffRoot);if(handoff&&*handoff==applicationRoot())std::atomic_store(&manifestHandoffRoot,std::shared_ptr<const QString>{});
    return migrateLocked()&&consolidateLocked();
}
QVariant RuntimePaths::userData(const QString &name,bool *ok){
    QMutexLocker guard(&storageMutex);if(ok)*ok=false;
    const auto path=userDataFile(name);if(path.isEmpty()||!safePath(path)||!migrateLocked()||!consolidateLocked())return {};
    if(ordinaryRecord(name)){auto preferences=settings();const auto value=preferences.value(name);if(ok)*ok=preferences.status()==QSettings::NoError;return value;}
    if(!QFileInfo::exists(path)){if(ok)*ok=true;return {};}
    auto key=dataKey(false);const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});QVariant value;
    const auto owner=containerKey(name);const bool valid=decode(owner,readBounded(path),key,&value);if(ok)*ok=valid;if(!valid)return {};
    if((owner!=name||name=="fileBrowser/tabs"||name=="fileBrowser/menuChoices")&&value.metaType().id()!=QMetaType::QVariantMap){if(ok)*ok=false;return {};}
    if(owner!=name)return name=="fileBrowser/location"?QVariant(browserLocation(value.toMap())):value.toMap().value(name);
    if(name=="fileBrowser/tabs"){
        auto tabs=value.toMap();if(!tabs.contains("schema"))return {};
        tabs.remove("_location");tabs.remove("volumeLabels");return tabs;
    }
    return value;
}
QVariantMap RuntimePaths::tabManifestSnapshot(bool *ok){
    QMutexLocker guard(&storageMutex);if(ok)*ok=false;
    if(!migrateLocked()||!consolidateLocked())return {};
    const auto path=rawRecordFile("fileBrowser/tabs");if(!QFileInfo::exists(path)){if(ok)*ok=true;return {};}
    auto key=dataKey(false);const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});QVariant value;
    if(!decode("fileBrowser/tabs",readBounded(path),key,&value)||value.metaType().id()!=QMetaType::QVariantMap)return {};
    if(ok)*ok=true;return value.toMap();
}
QStringList RuntimePaths::tabRecoveryRecords(bool *ok){
    if(ok)*ok=false;const auto directory=folderTabCacheDirectory();if(!safePath(directory))return {};
    QDir dir(directory);if(!dir.exists()){if(ok)*ok=true;return {};}
    static const QRegularExpression pattern(QStringLiteral("\\Arecovery-([0-9a-f]{16})\\.bin\\z"));
    QStringList ids;QDirIterator entries(directory,{QStringLiteral("recovery-*.bin")},QDir::Files|QDir::Hidden);
    while(entries.hasNext()){entries.next();const auto name=entries.fileName();const auto match=pattern.match(name);if(ids.size()>=256||!match.hasMatch()||!safePath(entries.filePath()))return {};ids.append(match.captured(1));}
    ids.sort();
    if(ok)*ok=true;return ids;
}
QVariantMap RuntimePaths::tabRecoveryRecord(const QString &id,bool *ok){
    if(ok)*ok=false;static const QRegularExpression pattern(QStringLiteral("\\A[0-9a-f]{16}\\z"));if(!pattern.match(id).hasMatch())return {};
    const auto path=QDir(folderTabCacheDirectory()).filePath(QStringLiteral("recovery-")+id+QStringLiteral(".bin"));
    auto key=dataKey(false);const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});QVariant value;
    if(!decode("fileBrowser/tabRecovery",readBounded(path),key,&value)||value.metaType().id()!=QMetaType::QVariantMap)return {};
    const auto record=value.toMap(),manifest=record.value("manifest").toMap();
    if(record.value("schema").toInt()!=1||record.value("id").toString()!=id||manifest.value("schema").toInt()!=1||manifest.value("tabs").metaType().id()!=QMetaType::QVariantList)return {};
    if(ok)*ok=true;return manifest;
}
bool RuntimePaths::writeTabRecovery(const QString &expectedRoot,const QVariantMap &manifest,QString *id,const std::atomic_bool *cancel,quint64 rootEpoch){
    std::shared_lock<std::shared_mutex> rootLease(RuntimePathsInternal::rootMutex());
    if(id)id->clear();if((rootEpoch&&rootEpoch!=RuntimePathsInternal::rootEpoch())||expectedRoot!=applicationRoot()||(cancel&&cancel->load())||manifest.value("schema").toInt()!=1||
       manifest.value("tabs").metaType().id()!=QMetaType::QVariantList||QJsonDocument::fromVariant(manifest).toJson(QJsonDocument::Compact).size()>1024*1024)return false;
    auto key=dataKey(false);const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});if(key.size()!=32)return false;
    const auto directory=folderTabCacheDirectory();if(!safePath(directory)||!QDir().mkpath(directory))return false;
    QLockFile lock(QDir(directory).filePath(QStringLiteral("recovery.lock")));lock.setStaleLockTime(0);if(!lock.tryLock(1000))return false;
    bool listed=false;const auto records=tabRecoveryRecords(&listed);if(!listed||records.size()>=256)return false;
    for(int attempt=0;attempt<4;++attempt){
        auto random=UserDataCrypto::randomKey();const auto clear=qScopeGuard([&]{UserDataCrypto::clear(random);});if(random.size()!=32)return false;
        const auto name=QString::fromLatin1(random.toHex().left(16));const auto path=QDir(directory).filePath(QStringLiteral("recovery-")+name+QStringLiteral(".bin"));
        if(QFileInfo::exists(path))continue;
        const QVariantMap record{{"schema",1},{"id",name},{"manifest",manifest}};const auto bytes=encode("fileBrowser/tabRecovery",record,key);
        if((cancel&&cancel->load())||!decode("fileBrowser/tabRecovery",bytes,key,nullptr)||!writePrivate(path,bytes))return false;
        if(id)*id=name;return true;
    }
    return false;
}
bool RuntimePaths::removeTabRecovery(const QString &id,const QString &expectedRoot,quint64 rootEpoch){
    std::shared_lock<std::shared_mutex> rootLease(RuntimePathsInternal::rootMutex());
    if((rootEpoch&&rootEpoch!=RuntimePathsInternal::rootEpoch())||(!expectedRoot.isEmpty()&&expectedRoot!=applicationRoot()))return false;
    const auto directory=folderTabCacheDirectory();if(!safePath(directory))return false;
    QLockFile lock(QDir(directory).filePath(QStringLiteral("recovery.lock")));lock.setStaleLockTime(0);if(!lock.tryLock(1000))return false;
    bool valid=false;tabRecoveryRecord(id,&valid);if(!valid)return false;
    const auto path=QDir(directory).filePath(QStringLiteral("recovery-")+id+QStringLiteral(".bin"));
    return safePath(path)&&QFile::remove(path);
}
bool RuntimePaths::setUserData(const QString &name,const QVariant &value){
    QMutexLocker guard(&storageMutex);const auto path=userDataFile(name);
    if(path.isEmpty()||!safePath(path)||!migrateLocked()||!consolidateLocked())return false;
    if(ordinaryRecord(name)){
        auto preferences=settings();if(QJsonValue::fromVariant(preferences.value(name))==QJsonValue::fromVariant(value))return true;
        preferences.setValue(name,value);preferences.sync();return preferences.status()==QSettings::NoError;
    }
    QLockFile lock(userDataKeyFile()+".lock");if(!beginWrite(lock))return false;
    auto key=dataKey(true);const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});if(key.size()!=32)return false;
    const auto owner=containerKey(name);QVariant previous;
    if(QFileInfo::exists(path)&&!decode(owner,readBounded(path),key,&previous))return false;
    if(previous.isValid()&&(owner!=name||name=="fileBrowser/tabs"||name=="fileBrowser/menuChoices")&&previous.metaType().id()!=QMetaType::QVariantMap)return false;
    if(name=="fileBrowser/tabs"&&value.metaType().id()!=QMetaType::QVariantMap)return false;
    QVariant next=value;
    if(owner!=name){auto records=previous.toMap();if(name=="fileBrowser/location"){
            if(value.metaType().id()!=QMetaType::QVariantMap)return false;storeBrowserLocation(records,value.toMap());
        }else records.insert(name,value);next=records;}
    else if(name=="fileBrowser/tabs"){
        auto records=value.toMap();const auto old=previous.toMap();
        if(old.contains("volumeLabels"))records.insert("volumeLabels",old.value("volumeLabels"));
        if(old.contains("_location"))storeBrowserLocation(records,old.value("_location").toMap());next=records;
    }
    if(QJsonValue::fromVariant(previous)==QJsonValue::fromVariant(next))return true;
    const auto bytes=encode(owner,next,key);if(!decode(owner,bytes,key,nullptr)||!writePrivate(path,bytes))return false;
    if(legacyHandoffs.contains(applicationRoot())){
        const auto legacy=encode(name,value,key);if(!decode(name,legacy,key,nullptr))return false;
        auto preferences=settings();preferences.setValue(name,legacy);preferences.sync();return preferences.status()==QSettings::NoError;
    }
    return true;
}
bool RuntimePaths::prepareLegacyUserData(){
    QMutexLocker guard(&storageMutex);if(!migrateLocked()||!consolidateLocked())return false;
    QLockFile lock(userDataKeyFile()+".lock");if(!beginWrite(lock))return false;
    bool valid=false;const auto files=recordFiles(&valid);if(!valid)return false;
    if(files.isEmpty())return true;
    auto key=dataKey(false);const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});if(key.size()!=32)return false;
    QMap<QString,QByteArray> records;
    for(const auto &path:files){
        const auto bytes=readBounded(path);auto plain=UserDataCrypto::open(key,bytes);
        const auto clear=qScopeGuard([&]{UserDataCrypto::clear(plain);});
        const auto name=QJsonDocument::fromJson(plain).object().value("key").toString();
        QVariant value;if(userDataFile(name)!=path||!decode(name,bytes,key,&value))return false;
        if(name=="fileBrowser/menuChoices"){
            const auto entries=value.toMap();for(auto it=entries.cbegin();it!=entries.cend();++it){const auto legacy=encode(it.key(),it.value(),key);if(!decode(it.key(),legacy,key,nullptr))return false;records.insert(it.key(),legacy);}
        }else if(name=="fileBrowser/tabs"){
            auto tabs=value.toMap();const auto location=browserLocation(tabs);tabs.remove("_location");
            if(!location.isEmpty()){const auto legacy=encode("fileBrowser/location",location,key);if(!decode("fileBrowser/location",legacy,key,nullptr))return false;records.insert("fileBrowser/location",legacy);}
            if(tabs.contains("schema")){const auto legacy=encode(name,tabs,key);if(!decode(name,legacy,key,nullptr))return false;records.insert(name,legacy);}
        }else records.insert(name,bytes);
    }
    if(!writePrivate(legacyKey(),readBounded(userDataKeyFile(),4096)))return false;
    auto preferences=settings();for(auto item=records.cbegin();item!=records.cend();++item)preferences.setValue(item.key(),item.value());
    preferences.sync();if(preferences.status()!=QSettings::NoError)return false;
    legacyHandoffs.insert(applicationRoot());std::atomic_store(&manifestHandoffRoot,std::make_shared<const QString>(applicationRoot()));return true;
}
QVariantMap RuntimePaths::tabManifestLocation(const QVariantMap &manifest){return browserLocation(manifest);}
bool RuntimePaths::updateTabManifestLocation(QVariantMap *manifest,const QVariantMap &location){
    if(!manifest)return false;storeBrowserLocation(*manifest,location);return true;
}
QVariantMap RuntimePaths::mergeTabManifest(const QVariantMap &previous,QVariantMap next){
    if(previous.contains("volumeLabels"))next.insert("volumeLabels",previous.value("volumeLabels"));
    if(!next.contains("recoveryImports")&&previous.contains("recoveryImports"))next.insert("recoveryImports",previous.value("recoveryImports"));
    if(previous.contains("_location"))storeBrowserLocation(next,previous.value("_location").toMap());
    return next;
}
bool RuntimePaths::commitTabManifest(const QString &expectedRoot,const QVariantMap &manifest,const std::atomic_bool *cancel,quint64 rootEpoch,const QVariantMap *baseline,bool *conflict,QVariantMap *committed){
    if(conflict)*conflict=false;
    const auto failure=[](const char *stage){qWarning("tab-manifest-commit-failed stage=%s",stage);return false;};
    std::shared_lock<std::shared_mutex> rootLease(RuntimePathsInternal::rootMutex());
    if((cancel&&cancel->load())||(rootEpoch&&rootEpoch!=RuntimePathsInternal::rootEpoch())||expectedRoot!=applicationRoot()||manifest.value("schema").toInt()!=1||
       QJsonDocument::fromVariant(manifest).toJson(QJsonDocument::Compact).size()>1024*1024)return failure("admission");
    const auto path=rawRecordFile("fileBrowser/tabs"),keyPath=userDataKeyFile();
    if(!safePath(path)||!safePath(keyPath))return failure("unsafe-path");
    const auto secureDirectory=QFileInfo(keyPath).absolutePath();
    if(!safePath(secureDirectory)||!QDir().mkpath(secureDirectory)||!safePath(secureDirectory))return failure("secure-directory");
    if(!QFileInfo::exists(keyPath)){
        QLockFile initialize(keyPath+".lock");initialize.setStaleLockTime(0);if(!initialize.tryLock(1000))return failure("key-initialize-lock");
        auto generated=dataKey(true);const auto clear=qScopeGuard([&]{UserDataCrypto::clear(generated);});
        if(generated.size()!=32||!QFileInfo::exists(keyPath))return failure("key-initialize");
    }
    for(int attempt=0;attempt<3;++attempt){
        if(cancel&&cancel->load())return failure("cancelled");
        const auto keyBytes=readBounded(keyPath,4096);auto key=keyFrom(keyBytes);const auto clear=qScopeGuard([&]{UserDataCrypto::clear(key);});
        if(key.size()!=32)return failure("key-read");
        const bool hadRecord=QFileInfo::exists(path);const auto before=hadRecord?readBounded(path):QByteArray();QVariant existing;
        if(hadRecord&&(!decode("fileBrowser/tabs",before,key,&existing)||existing.metaType().id()!=QMetaType::QVariantMap))return failure("manifest-read");
        auto next=manifest;const auto disk=existing.toMap();
        if(baseline){auto current=disk,expected=*baseline;current.remove("volumeLabels");expected.remove("volumeLabels");
            if(QJsonValue::fromVariant(current)!=QJsonValue::fromVariant(expected)){if(conflict)*conflict=true;return failure("baseline-conflict");}
            const auto original=QJsonValue::fromVariant(baseline->value("volumeLabels"));const auto local=QJsonValue::fromVariant(manifest.value("volumeLabels"));
            const auto remote=QJsonValue::fromVariant(disk.value("volumeLabels"));
            if(local==original){if(disk.contains("volumeLabels"))next.insert("volumeLabels",disk.value("volumeLabels"));else next.remove("volumeLabels");}
            else if(remote!=original&&remote!=local){if(conflict)*conflict=true;return failure("labels-conflict");}
        }
        const bool unchanged=QJsonValue::fromVariant(existing)==QJsonValue::fromVariant(next);
        const auto encrypted=unchanged?QByteArray():encode("fileBrowser/tabs",next,key);
        if(!unchanged&&!decode("fileBrowser/tabs",encrypted,key,nullptr))return failure("manifest-seal");
        QLockFile lock(keyPath+".lock");lock.setStaleLockTime(0);if(!lock.tryLock(1000))return failure("commit-lock");
        if((cancel&&cancel->load())||expectedRoot!=applicationRoot()||readBounded(keyPath,4096)!=keyBytes)return failure("commit-context");
        if(QFileInfo::exists(path)!=hadRecord||(hadRecord&&readBounded(path)!=before))continue;
        if(unchanged){if(committed)*committed=next;return true;}
        const auto parent=QFileInfo(path).absolutePath();
        if(!QDir().mkpath(parent)||!QFile::setPermissions(parent,privateFile|QFileDevice::ExeOwner))return failure("manifest-directory");
        QSaveFile file(path);
        const auto fileFailure=[&](const char *stage){qWarning("tab-manifest-file-error stage=%s code=%d",stage,int(file.error()));return failure(stage);};
        if(!file.open(QIODevice::WriteOnly))return fileFailure("manifest-open");
        if(!file.setPermissions(privateFile))return fileFailure("manifest-permissions");
        if(file.write(encrypted)!=encrypted.size())return fileFailure("manifest-write");
        if(!file.commit())return fileFailure("manifest-commit");
        const auto handoff=std::atomic_load(&manifestHandoffRoot);
        if(handoff&&*handoff==expectedRoot){
            auto legacy=next;const auto location=browserLocation(legacy);legacy.remove("_location");
            auto preferences=settings();preferences.setValue("fileBrowser/tabs",encode("fileBrowser/tabs",legacy,key));
            if(!location.isEmpty())preferences.setValue("fileBrowser/location",encode("fileBrowser/location",location,key));
            preferences.sync();if(preferences.status()!=QSettings::NoError)qWarning("Legacy tab handoff could not be updated after committing the manifest");
        }
        if(committed)*committed=next;return true;
    }
    return failure("concurrent-replacement");
}
QByteArray RuntimePaths::sealTemporaryCache(const QByteArray &plaintext){
    if(plaintext.isEmpty()||plaintext.size()>8*1024*1024)return {};
    QByteArray key;
    {
        QMutexLocker guard(&storageMutex);key=dataKey(false);
        if(key.isEmpty()){QLockFile lock(userDataKeyFile()+".lock");if(!beginWrite(lock))return {};key=dataKey(true);}
    }
    const auto wipe=qScopeGuard([&]{UserDataCrypto::clear(key);});if(key.size()!=32)return {};
    auto payload=QByteArrayLiteral("CRoundedFrame.TempCache.v1\0")+plaintext;
    const auto clear=qScopeGuard([&]{UserDataCrypto::clear(payload);});return UserDataCrypto::seal(key,payload);
}
RuntimePathsInternal::TemporaryCacheReadContext::TemporaryCacheReadContext()
    :m_epoch(RuntimePathsInternal::rootEpoch()){
    m_root=RuntimePaths::applicationRoot();
    m_key=dataKey(false);
    if(m_epoch!=RuntimePathsInternal::rootEpoch()||m_root!=RuntimePaths::applicationRoot())UserDataCrypto::clear(m_key);
#ifdef FRAME_RUNTIME_TESTS
    if(const auto hook=temporaryCacheKeyReadHook.load())hook();
#endif
}
RuntimePathsInternal::TemporaryCacheReadContext::~TemporaryCacheReadContext(){UserDataCrypto::clear(m_key);}
QByteArray RuntimePathsInternal::TemporaryCacheReadContext::open(const QByteArray &envelope)const{
    if(m_key.size()!=32||envelope.isEmpty()||envelope.size()>8*1024*1024+1024)return {};
    auto payload=UserDataCrypto::open(m_key,envelope);const auto clear=qScopeGuard([&]{UserDataCrypto::clear(payload);});
    const auto prefix=QByteArrayLiteral("CRoundedFrame.TempCache.v1\0");
    return payload.startsWith(prefix)?payload.mid(prefix.size()):QByteArray();
}
bool RuntimePathsInternal::TemporaryCacheReadContext::stillValid()const{
    if(m_key.size()!=32||m_epoch!=RuntimePathsInternal::rootEpoch()||m_root!=RuntimePaths::applicationRoot())return false;
    auto currentKey=dataKey(false);const auto clearCurrent=qScopeGuard([&]{UserDataCrypto::clear(currentKey);});
    return currentKey==m_key&&m_epoch==RuntimePathsInternal::rootEpoch()&&m_root==RuntimePaths::applicationRoot();
}
QByteArray RuntimePaths::openTemporaryCache(const QByteArray &envelope){
    RuntimePathsInternal::TemporaryCacheReadContext context;
    auto result=context.open(envelope);
    if(!context.stillValid()){UserDataCrypto::clear(result);return {};}
    return result;
}

#ifdef FRAME_RUNTIME_TESTS
void RuntimePathsInternal::withStorageMutexForTest(const std::function<void()> &operation){
    QMutexLocker guard(&storageMutex);operation();
}
void RuntimePathsInternal::setTemporaryCacheKeyReadHookForTest(void (*hook)()){
    temporaryCacheKeyReadHook.store(hook);
}
#endif
