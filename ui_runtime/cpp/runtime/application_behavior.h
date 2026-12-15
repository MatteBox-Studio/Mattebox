#pragma once
#include <QObject>
#include <QPointer>
#include <QVariantMap>
class QThread;

class ApplicationBehavior final : public QObject {
    Q_OBJECT
public:
    enum class CloseAction { Ask, Exit, Tray };
    Q_ENUM(CloseAction)
    explicit ApplicationBehavior(QObject *parent=nullptr,const QString &launcher={},const QString &startupDirectory={});
    ~ApplicationBehavior() override;
    static ApplicationBehavior *instance();
    CloseAction closeAction() const { return m_close; }
    bool setCloseAction(CloseAction action);
    bool autoStartEnabled() const { return m_autoState.value("enabled").toBool(); }
    bool autoStartBusy() const { return !m_worker.isNull(); }
    QVariantMap autoStartState() const { return m_autoState; }
    void refreshAutoStart();
    void setAutoStartEnabled(bool enabled);
signals:
    void closeActionChanged();
    void autoStartChanged();
    void operationFinished(bool success,const QString &message);
private:
    void updateAutoStart(bool apply,bool enabled);
    CloseAction m_close=CloseAction::Ask;
    QString m_launcher,m_startupDirectory;
    QVariantMap m_autoState;
    QPointer<QThread> m_worker;
};
