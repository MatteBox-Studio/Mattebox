#pragma once
#include <QObject>
#include <QHash>
#include <QStringList>
#include <atomic>
#include <memory>
class QTimer;

// Demand-owned verification for remote directories and unsupported watchers.
class DirectoryFallback final:public QObject {
    Q_OBJECT
public:
    explicit DirectoryFallback(QObject *parent=nullptr);
    ~DirectoryFallback()override;
    void setPaths(QStringList paths);
    void invalidate(const QString &path);
signals:
    void changed(const QString &path);
private:
    void poll();
    void pump();
    void cancel();
    QTimer *m_timer=nullptr;
    QStringList m_paths;
    QHash<QString,QByteArray> m_signatures;
    QHash<QString,std::shared_ptr<std::atomic_bool>> m_jobs;
    quint64 m_generation=0;
    int m_cursor=0;
    bool m_laneRetained=false;
};
