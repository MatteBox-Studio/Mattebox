#pragma once
#include <QtGlobal>
#ifdef Q_OS_WIN
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <functional>
#include <memory>

// Private platform adapter. All adapters share one demand-owned native broker;
// native directory handles belong to volume/share roots, never viewed folders.
class WindowsDirectoryEvents final {
public:
    WindowsDirectoryEvents(QObject *,std::function<void(const QString &)>,std::function<void(const QString &)> lost={});
    ~WindowsDirectoryEvents();
    bool addPath(const QString &,const QStringList &childNames={});
    bool lastAdmissionUnsupported()const;
    void removePath(const QString &);
    QStringList directories()const;
    static QVariantMap statistics();
private:
    struct State;
    std::unique_ptr<State> m_state;
};
#ifdef FRAME_DIRECTORY_TESTS
namespace DirectoryEventsTest {bool failNativeRoot(const QString &directory);}
#endif
#endif
