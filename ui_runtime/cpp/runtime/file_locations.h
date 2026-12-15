#pragma once
#include <QString>
#include <QStringView>
#include <QDir>
#include <QStringList>
#include <QProcessEnvironment>
#include <QVariantMap>
class QProcess;

namespace FileLocations {
#ifdef Q_OS_WIN
// Consult the DOS namespace only. No drive, share or provider is opened.
bool isMappedNetworkDrive(QChar driveLetter);
bool networkDosDevice(QStringView target);
#endif
// Directory receipts omit redundant child paths; every consumer resolves them
// through this lexical owner before deriving presentation/cache identities.
inline QString directoryEntryPath(const QString &directory,const QVariantMap &metadata){
    return directory.isEmpty()?metadata.value("path").toString():QDir(directory).filePath(metadata.value("name").toString());
}
// Native filesystem APIs share extended-length path conversion. No I/O.
inline QString nativeFilePath(const QString &path){
#ifdef Q_OS_WIN

    auto result=QDir::toNativeSeparators(path);
    if(result.size()<248||result.startsWith(QStringLiteral("\\\\?\\")))return result;
    return result.startsWith(QStringLiteral("\\\\"))?QStringLiteral("\\\\?\\UNC\\")+result.mid(2):QStringLiteral("\\\\?\\")+result;

#else
    return QDir::toNativeSeparators(path);
#endif
}
// Lexical only: mutation state must never probe a possibly disconnected path.
QString rebasePath(const QString &path,const QString &before,const QString &after);
struct BrowserLocation { bool valid=false; QString directory,title; bool nativePending=false; };
BrowserLocation browserLocation(QString address);
QVariantMap browserLocationInHelper(const QString &address);
QVariantMap openSystemNamespaceInHelper(const QString &address);
struct Terminal {
    QString program,directory;
    QStringList arguments;
    QProcessEnvironment environment;
};
bool terminalCommand(const QString &address);
Terminal terminal(const QString &address,const QString &directory);
bool openTerminal(const QString &address,const QString &directory);
void prepareTerminalProcess(QProcess &process);
QString localAddress(QString address,const QString &directory);
QString networkAddress(QString address);
// Classifies scheduling lanes without opening a drive, share or provider.
bool usesNetworkPathLane(const QString &path);
// A server namespace has shares, not ordinary filesystem entry attributes.
QString networkServer(const QString &address);
// Presentation text for a failed filesystem read. Classification is lexical
// so reporting never blocks again on a disconnected provider.
QString readFailureMessage(const QString &path,const QVariantMap &receipt={});
// Called in the isolated native helper, not a window thread.
QVariantMap directoryReadiness(const QString &path);
QVariantMap resolveNetworkLocation(const QString &address);
}
