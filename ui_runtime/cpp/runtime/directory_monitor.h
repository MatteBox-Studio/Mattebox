#pragma once
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QSet>
#include <QHash>
#include <memory>
#include <atomic>
#include <functional>
class QThread;

// Native registration/removal can wait on a filesystem too. Never run it on UI.
class DirectoryMonitor final:public QObject {
    Q_OBJECT
public:
    explicit DirectoryMonitor(QObject *parent=nullptr);
    ~DirectoryMonitor()override;
    void setPaths(QStringList);
    // Optional direct child names per watched directory. Missing entries watch
    // every child; overflow and lost subscriptions remain conservative.
    void setChildNameInterests(QHash<QString,QStringList>);
    // Completion runs immediately on the GUI owner after notifications are
    // fenced. Native handle retirement is asynchronous and cannot gate I/O.
    // Keep the lease through mutation; its release restores current requests.
    static void prepareMutation(QStringList,QObject *receiver,std::function<void(std::shared_ptr<void>)>);
    static int activeWorkerThreads();
    QStringList paths()const{return m_requestedPaths;}
    QStringList registeredPaths()const;
    QStringList unsupportedPaths()const;
    bool isSettled()const;
    QStringList newlySubscribedPaths()const{return m_newlySubscribed;}
signals:
    void changed(const QString &path);
    void subscriptionLost(const QString &path);
    void settled();
private:
    friend class FileSynchronizationTests;
    DirectoryMonitor(QObject *parent,bool networkLane);
    QPointer<QThread> m_thread;
    QPointer<QObject> m_worker;
    QPointer<DirectoryMonitor> m_networkMonitor;
    QStringList m_requestedPaths;
    QStringList m_paths;
    QStringList m_candidates;
    QStringList m_newlySubscribed;
    QHash<QString,quint64> m_registrationTokens;
    QHash<QString,QStringList> m_childNameInterests;
    QSet<QString> m_deferredChanges;
    QSet<QString> m_unsupported;
    QSet<QString> m_rearmAttempted,m_lossChangePending;
    bool m_admissionPending=false;
    bool m_networkLane=false;
    bool m_rearmQueued=false;
    void applyPaths();
    std::shared_ptr<std::atomic<quint64>> m_generation;
};
