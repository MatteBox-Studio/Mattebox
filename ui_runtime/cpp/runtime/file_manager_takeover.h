#pragma once
#include "file_manager_integration.h"
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QHash>
#include <QElapsedTimer>
#include <functional>

// Application-scoped extension of FileManagerIntegration. Native automation
// lives in a disposable STA process; the GUI receives value-only transactions.
class FileManagerTakeover final:public QObject {
public:
    using Completion=std::function<void(bool)>;
    using Open=std::function<void(const FileManagerIntegration::BrowseIntent &,QObject *,Completion)>;
    explicit FileManagerTakeover(QObject *parent,Open open);
    ~FileManagerTakeover() override;
    void synchronize(bool enabled);
    void stop();
    // Same bounded wire receiver is used by the isolated process fixture.
    void acceptFrame(const QByteArray &frame);
    static bool admitLocation(const QString &path,bool filesystem,bool folder,bool stream);
    static QStringList selectionFor(const QString &directory,const QStringList &paths,bool *valid=nullptr);
    enum class KeyDecision {Pass,Open,Swallow};
    static KeyDecision keyDecision(unsigned key,bool down,bool windows,bool shift,bool control,bool alt,bool &taken);
    static bool sourceConcealed(quintptr window,quintptr token);
    static bool hidePreparedSource(quintptr window,quintptr token);
    // Called on the GUI thread before an explicit Explorer command is launched.
    static void bypass(const QString &directory,QObject *lifetime,Completion complete);
private:
    FileManagerTakeover(QObject *parent,Open open,QString program,QString hostArgument,std::function<bool()> ownsRegistration);
    void receive();
    void send(const QVariantMap &);
    Open m_open;
    QString m_program,m_hostArgument;
    std::function<bool()> m_ownsRegistration;
    QPointer<QProcess> m_process;
    QByteArray m_output;
    QHash<QString,QPointer<QObject>> m_requests;
    QHash<QString,Completion> m_bypasses;
    QHash<QString,QVariantMap> m_visibility;
    void retireVisibility(const QString &id,bool closed=false);
    void recoverHost();
    QElapsedTimer m_restartWindow;
    int m_restarts=0;
    quint64 m_generation=0,m_next=0;
    bool m_ready=false;
    friend class FileManagerTakeoverTests;
};

int runFileManagerTakeoverHost(int argc,char **argv);
