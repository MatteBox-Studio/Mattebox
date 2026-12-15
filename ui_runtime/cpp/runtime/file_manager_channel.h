#pragma once
#include "file_manager_integration.h"
#include <QObject>
#include <QSet>
#include <QThread>
#include <functional>
class QLocalServer;
class QLocalSocket;

class FileManagerChannel final:public QObject {
public:
    enum class Delivery { Absent, Accepted, Busy };
    explicit FileManagerChannel(const QString &applicationRoot,QObject *parent=nullptr);
    QString endpoint()const{return m_name;}
    Delivery forward(const FileManagerIntegration::BrowseIntent &,int timeout=1000)const;
    static void logAdmission(const FileManagerIntegration::BrowseIntent &,bool forwarded);
    bool listen();
    void setHandler(std::function<void(const FileManagerIntegration::BrowseIntent &)> handler);
    bool listenForUpdateExit(std::function<void()> handler);
private:
    QString m_name;
    QLocalServer *m_server;
    QString m_root;
    QLocalServer *m_exitServer=nullptr;
    bool m_exitRequested=false;
    QSet<QLocalSocket *> m_peers;
    QList<FileManagerIntegration::BrowseIntent> m_pending;
    std::function<void(const FileManagerIntegration::BrowseIntent &)> m_handler;
};

// Owns the listening channel independently of main-window initialization.
class FileManagerChannelService final {
public:
    explicit FileManagerChannelService(const QString &applicationRoot);
    ~FileManagerChannelService();
    FileManagerChannelService(const FileManagerChannelService &)=delete;
    FileManagerChannelService &operator=(const FileManagerChannelService &)=delete;
    bool listen();
    void setHandler(QObject *receiver,std::function<void(const FileManagerIntegration::BrowseIntent &)> handler);
private:
    QThread m_thread;
    FileManagerChannel *m_channel;
};
