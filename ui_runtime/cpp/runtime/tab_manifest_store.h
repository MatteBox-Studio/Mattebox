#pragma once
#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

// GUI-thread owner of one main-window manifest. Disk and encryption run in a
// single shared worker; callers flush asynchronously before releasing owners.
class TabManifestStore final : public QObject {
public:
    using Completion=std::function<void(bool)>;
    using Writer=std::function<bool(const QString &,const QVariantMap &,const std::atomic_bool *)>;
    explicit TabManifestStore(QVariantMap initial,QObject *parent=nullptr,Writer writer={},std::optional<QVariantMap> baseline=std::nullopt);
    ~TabManifestStore() override;
    QVariantMap current()const{return m_current;}
    QVariantMap location()const;
    bool submit(QVariantMap manifest,QObject *lifetime=nullptr,Completion complete={});
    bool updateLocation(const QVariantMap &location,QObject *lifetime=nullptr,Completion complete={});
    bool flush(QObject *lifetime,Completion complete);
    bool writeRecovery(QVariantMap manifest,QObject *lifetime,std::function<void(bool,QString)> complete);
    bool listRecoveries(QObject *lifetime,std::function<void(bool,QStringList)> complete);
    bool readRecovery(const QString &id,QObject *lifetime,std::function<void(bool,QVariantMap)> complete);
    bool removeRecovery(const QString &id,QObject *lifetime,Completion complete);
    bool resetIdle(QVariantMap manifest);
    bool idle()const{return !m_active&&!m_hasPending;}
    bool lastConflict()const{return m_lastConflict;}
    void setCommitObserver(std::function<void(const QVariantMap &,bool)> observer){m_observer=std::move(observer);}
private:
    struct Waiter {quint64 generation;QPointer<QObject> lifetime;Completion complete;bool exact;};
    void pump();
    void finished(quint64 generation,bool success,const QVariantMap &manifest);
    bool enqueue(QVariantMap manifest,QObject *lifetime,Completion complete);
    QString m_root;
    QVariantMap m_current,m_pending;
    QList<Waiter> m_waiters;
    Writer m_writer;
    std::function<void(const QVariantMap &,bool)> m_observer;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::shared_ptr<std::atomic_bool> m_conflict;
    std::shared_ptr<QVariantMap> m_committedResult;
    quint64 m_generation=0,m_pendingGeneration=0;
    quint64 m_rootEpoch=0;
    bool m_active=false,m_hasPending=false,m_lastOkay=true,m_lastConflict=false,m_recoveryActive=false;
};
