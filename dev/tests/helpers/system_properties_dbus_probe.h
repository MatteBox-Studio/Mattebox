#pragma once
#ifdef Q_OS_LINUX
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QProcess>
#include <QProcessEnvironment>

namespace SystemPropertiesDbusProbe {
class Service final : public QDBusVirtualObject {
public:
    QStringList uris;
    QString startupId;
    int calls=0;
    bool reject=false;
    QString introspect(const QString &) const override {return {};}
    bool handleMessage(const QDBusMessage &message,const QDBusConnection &connection) override {
        if(message.interface()!=QStringLiteral("org.freedesktop.FileManager1")||message.member()!=QStringLiteral("ShowItemProperties"))return false;
        const auto args=message.arguments();if(args.size()!=2)return false;
        uris=qdbus_cast<QStringList>(args.at(0));startupId=args.at(1).toString();++calls;
        return connection.send(reject?message.createErrorReply(QStringLiteral("org.freedesktop.DBus.Error.Failed"),QStringLiteral("fixture error")):message.createReply());
    }
};
inline void run(){
    if(!qEnvironmentVariableIsSet("WIDGETS_ISOLATED_PROPERTIES_DBUS")){
        QProcess child;auto environment=QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("WIDGETS_ISOLATED_PROPERTIES_DBUS"),QStringLiteral("1"));child.setProcessEnvironment(environment);
        child.start(QStringLiteral("dbus-run-session"),{QStringLiteral("--"),QCoreApplication::applicationFilePath(),QStringLiteral("systemPropertiesUsesFileManagerInterface")});
        QVERIFY(child.waitForStarted(5000));QTRY_COMPARE_WITH_TIMEOUT(child.state(),QProcess::NotRunning,15000);
        const auto output=child.readAllStandardOutput()+child.readAllStandardError();
        QVERIFY2(child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0,output.constData());return;
    }
    auto bus=QDBusConnection::sessionBus();QVERIFY(bus.isConnected());
    Service service;QVERIFY(bus.registerService(QStringLiteral("org.freedesktop.FileManager1")));
    const auto unregisterService=qScopeGuard([&]{bus.unregisterObject(QStringLiteral("/org/freedesktop/FileManager1"));bus.unregisterService(QStringLiteral("org.freedesktop.FileManager1"));});
    QVERIFY(bus.registerVirtualObject(QStringLiteral("/org/freedesktop/FileManager1"),&service));
    QTemporaryDir directory;QVERIFY(directory.isValid());const QStringList paths{directory.filePath("one file.txt"),directory.filePath("folder")};
    QWidget owner;bool completed=false,result=false;
    FileShellCommands::showSystemProperties(paths,&owner,[&](bool ok){completed=true;result=ok;});
    QTRY_VERIFY_WITH_TIMEOUT(completed,5000);QVERIFY(result);QCOMPARE(service.calls,1);
    QStringList expected;for(const auto &path:paths)expected.append(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded));
    QCOMPARE(service.uris,expected);QVERIFY(service.startupId.isEmpty());
    service.reject=true;completed=false;result=true;
    FileShellCommands::showSystemProperties(paths,&owner,[&](bool ok){completed=true;result=ok;});
    QTRY_VERIFY_WITH_TIMEOUT(completed,5000);QVERIFY(!result);QCOMPARE(service.calls,2);
    completed=false;result=true;FileShellCommands::showSystemProperties({QStringLiteral("relative/path")},&owner,[&](bool ok){completed=true;result=ok;});
    QVERIFY(completed);QVERIFY(!result);QCOMPARE(service.calls,2);
}
}
#else
namespace SystemPropertiesDbusProbe {inline void run(){QSKIP("Linux D-Bus contract");}}
#endif
