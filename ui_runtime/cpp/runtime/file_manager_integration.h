#pragma once
#include <QStringList>
#include <QVariantMap>
#include <functional>
#include <QObject>

namespace FileManagerIntegration {
class Notifier final:public QObject {
    Q_OBJECT
public:using QObject::QObject;
signals:void enabledChanged(bool enabled);
};
Notifier *notifier();
struct BrowseIntent {
    bool requested=false;
    QString directory;
    QStringList selection;
    enum class Route { Unspecified, Browse, FolderVerb, Selection, BootstrapSelection };
    Route route=Route::Unspecified;
    enum class Bootstrap { NotRequested, Ready, Failed };
    Bootstrap bootstrap=Bootstrap::NotRequested;
    quint64 senderPid=0;
    int bootstrapElapsedMs=-1;
};
BrowseIntent browseIntent(const QStringList &arguments);
#ifdef Q_OS_WIN
enum class FolderRoute { Browser, Explorer, Invalid };
FolderRoute routeFolderArgument(QString &target);
bool launchSystemExplorer(const QString &target);
#endif
bool sameDirectory(const QString &left,const QString &right);
bool enabled();
bool setEnabled(bool enabled,const QString &launcher,QString *error=nullptr);
bool reconcile(const QString &launcher,QString *error=nullptr);

// The same reversible transaction serves platform storage and isolated tests.
struct Backend {
    std::function<bool(const QString &,QVariantMap &)> read;
    std::function<bool(const QString &,const QVariantMap &)> write;
};
QVariantMap registration(const QString &launcher);
Backend nativeBackend(const QString &isolatedRegistryRoot={});
bool apply(bool enable,const QVariantMap &desired,const Backend &,QVariantMap &journal,
           const std::function<bool(const QVariantMap &)> &save,QString *error=nullptr);
bool reconcile(const QVariantMap &desired,const Backend &,QVariantMap &journal,
           const std::function<bool(const QVariantMap &)> &save,QString *error=nullptr);
}
