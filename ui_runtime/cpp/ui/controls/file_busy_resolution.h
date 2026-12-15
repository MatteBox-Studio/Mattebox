#pragma once
#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <atomic>
#include <memory>
class QWidget;

// Owns a single pending explicit user decision. No worker can act on a process
// unless the user selected that exact process identity in the dialog.
class FileBusyResolution final : public QObject {
public:
    explicit FileBusyResolution(QWidget *host);
    ~FileBusyResolution() override;
    void offer(quint64 id,const QVariantMap &receipt);
private:
    QPointer<QWidget> m_host;
    quint64 m_pending=0;
    std::shared_ptr<std::atomic_bool> m_cancel;
};
