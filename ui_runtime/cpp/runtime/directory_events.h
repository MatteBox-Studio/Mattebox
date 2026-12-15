#pragma once
#include <QObject>
#include <QStringList>
#include <memory>

// Worker-thread directory subscriptions include child metadata writes, not only
// names. Windows shares root sources; Linux subscribes by directory, never by row.
class DirectoryEvents final:public QObject {
    Q_OBJECT
public:
    explicit DirectoryEvents(QObject *parent=nullptr);
    ~DirectoryEvents()override;
    QStringList directories()const;
    // Optional case-normalized direct children of interest. Empty means all.
    // Overflow and loss remain conservative and are never filtered.
    bool addPath(const QString &,const QStringList &childNames={});
    bool lastAdmissionUnsupported()const;
    void removePath(const QString &);
signals:
    void subscriptionLost(const QString &);
    void directoryChanged(const QString &);
private:
    struct State;
    std::unique_ptr<State> m_state;
};
