#pragma once
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <functional>

class QProcess;
class QTimer;

// Bounded single-lane request owner. Results require a separately verified
// provider epoch before they may be reused by a view or a saved snapshot.
class MimeBatchOwner final : public QObject {
public:
    using Completion = std::function<void(bool, QList<int>)>;
    using VerifiedCompletion = std::function<void(bool, QList<int>, QByteArray)>;
    using DetailedCompletion = std::function<void(bool, QList<int>, QByteArray, QStringList)>;
    static MimeBatchOwner *instance();
    explicit MimeBatchOwner(QString executable, QObject *parent = nullptr, QStringList arguments = {},int timeoutMs=120000);
    ~MimeBatchOwner() override;
    bool submit(QStringList names, QObject *owner, Completion completion);
    bool submitVerified(QStringList names, QObject *owner, VerifiedCompletion completion);
    bool submitDetailed(QStringList names, QObject *owner, DetailedCompletion completion);
    bool submitSession(QStringList names,QObject *owner,DetailedCompletion prepared,DetailedCompletion completion);
    bool confirmSession();
    // Invalidate queued and active receipts when provider inputs change.
    void invalidate();
    int pendingCount() const;
private:
    struct Request {
        QPointer<QObject> owner;
        QByteArray input;
        int count = 0;
        quint64 generation = 0;
        DetailedCompletion completion;
        DetailedCompletion prepared;
        bool session=false;
    };
    void pump();
    bool consume();
    void abort();
    void finish(bool success);
    void cancelOwner(QObject *owner);
    void releaseOwnerIfIdle(QObject *owner);
    bool enqueue(QStringList,QObject *,DetailedCompletion,DetailedCompletion,bool);
    QString m_executable;
    QStringList m_arguments;
    QList<Request> m_pending;
    Request m_active;
    QProcess *m_process = nullptr;
    QTimer *m_deadline = nullptr;
    int m_timeoutMs;
    QByteArray m_output;
    qsizetype m_pendingBytes = 0;
    bool m_completing = false;
    bool m_aborting = false;
    bool m_sessionReady=false,m_sessionConfirmed=false;
    QList<int> m_sessionFlags;
    QByteArray m_sessionIdentity;
    QStringList m_sessionWatch;
    quint64 m_generation = 1;
    QHash<QObject *, QMetaObject::Connection> m_ownerConnections;
};
