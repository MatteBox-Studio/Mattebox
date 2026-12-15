#pragma once
#include <QStringList>
#include <QSettings>
#include <QStandardPaths>
#include <atomic>
namespace RuntimePaths {
QString resolveApplicationRoot(const QString &executableDirectory,const QString &sourceRoot);
QString applicationRoot();
QString launchTarget(const QString &executable);
QString userConfigDirectory();
QString loginAutoStartDirectory();
QString userTemplatesDirectory();
QString systemDataDirectory();
inline QStringList systemDataDirectories(){return QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);}
inline QStringList systemConfigDirectories(){return QStandardPaths::standardLocations(QStandardPaths::GenericConfigLocation);}
QString logDirectory();
QString updateDirectory();
QString imageCacheDirectory();
QString iconCacheDirectory();
QString historyCacheDirectory();
QString folderTabCacheDirectory();
QByteArray sealTemporaryCache(const QByteArray &plaintext);
QByteArray openTemporaryCache(const QByteArray &envelope);
QString windowStateFile();
QString developerKeyFile();
QSettings settings();
QSettings windowSettings();
QString userDataKeyFile();
QString userDataFile(const QString &key);
bool migrateUserData();
bool prepareLegacyUserData();
QVariant userData(const QString &key,bool *ok=nullptr);
QVariantMap tabManifestSnapshot(bool *ok=nullptr);
QStringList tabRecoveryRecords(bool *ok=nullptr);
QVariantMap tabRecoveryRecord(const QString &id,bool *ok=nullptr);
bool writeTabRecovery(const QString &expectedRoot,const QVariantMap &manifest,QString *id,const std::atomic_bool *cancel=nullptr,quint64 rootEpoch=0);
bool removeTabRecovery(const QString &id,const QString &expectedRoot={},quint64 rootEpoch=0);
bool setUserData(const QString &key,const QVariant &value);
// Worker-only commit after the caller has completed the normal migration read.
// The optimistic transaction authenticates both the prior record and key and
// holds the cross-process key lock only for revalidation and atomic commit.
bool commitTabManifest(const QString &expectedRoot,const QVariantMap &manifest,const std::atomic_bool *cancel=nullptr,quint64 rootEpoch=0,const QVariantMap *baseline=nullptr,bool *conflict=nullptr,QVariantMap *committed=nullptr);
QVariantMap tabManifestLocation(const QVariantMap &manifest);
bool updateTabManifestLocation(QVariantMap *manifest,const QVariantMap &location);
QVariantMap mergeTabManifest(const QVariantMap &previous,QVariantMap next);
QVariantList bookmarkLocations();
bool initialize(const QString &root={},bool migrateLegacy=true,QString *error=nullptr);
bool migrateLegacyStorage(const QString &directory,QSettings &preferences,QString *error=nullptr);
QString locateConfigFile(const QStringList &roots,const QString &name);
QString configFile(const QString &name);
}
