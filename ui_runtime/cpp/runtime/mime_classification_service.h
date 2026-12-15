#pragma once
#include "mime_classification_cache.h"
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QSet>
#include <functional>

class DirectoryMonitor;
class MimeBatchOwner;
class QTimer;

// One application owner for verified, bounded filename classification.
class MimeClassificationService final:public QObject {
    Q_OBJECT
public:
    using Completion=std::function<void(bool,QList<int>)>;
    static MimeClassificationService *instance();
    static MimeClassificationService *existingInstance();
    explicit MimeClassificationService(MimeBatchOwner *,QObject *parent=nullptr);
    void retain(QObject *lifetime);
    void release(QObject *lifetime);
    void retainMediaConsumer(QObject *lifetime);
    void releaseMediaConsumer(QObject *lifetime);
    bool hasMediaConsumers()const{return !m_mediaConsumers.isEmpty();}
    bool available()const{return !m_batch.isNull();}
    bool request(QStringList names,QObject *lifetime,Completion complete);
    bool lookup(const QString &name,int *flags)const;
    quint64 providerGeneration()const{return m_generation;}
    void invalidate();
signals:
    void changed();
    void capacityAvailable();
private:
    struct Request {QStringList names;QPointer<QObject> lifetime;Completion complete;qsizetype bytes=0;quint64 generation=0;};
    void pump();
    void monitorSettled();
    void finish(bool okay);
    void retireOwner(QObject *);
    QPointer<MimeBatchOwner> m_batch;
    DirectoryMonitor *m_monitor=nullptr;
    QTimer *m_monitorDeadline=nullptr;
    MimeClassificationCache m_cache;
    QList<Request> m_pending;
    Request m_active;
    QList<int> m_flags;
    QByteArray m_identity;
    QStringList m_watch;
    QHash<QObject *,QMetaObject::Connection> m_owners;
    QSet<QObject *> m_mediaConsumers;
    qsizetype m_queuedBytes=0;
    quint64 m_generation=1;
    quint64 m_requestId=0;
    bool m_busy=false,m_waitingMonitor=false,m_verified=false;
};
