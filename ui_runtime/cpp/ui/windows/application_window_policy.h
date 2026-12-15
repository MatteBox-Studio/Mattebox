#pragma once
#include <QObject>
#include <QPointer>
#include <functional>
#include <utility>
class TemplateWindow;
class QWidget;
class ApplicationBehavior;
class QSystemTrayIcon;
class AppDialog;

// Opt-in main-application policy; independent child windows retain normal close.
class ApplicationWindowPolicy final : public QObject {
    Q_OBJECT
public:
    explicit ApplicationWindowPolicy(TemplateWindow *window,ApplicationBehavior *behavior=nullptr,
        std::function<bool(QSystemTrayIcon *)> publishTray={});
    ~ApplicationWindowPolicy() override;
    void restore();
    static void reveal(QWidget *window);
    static void showSavedState(TemplateWindow *);
    void requestExit();
    void setExitBarrier(std::function<void(std::function<void()>)> barrier,std::function<void()> cancel={}){m_exitBarrier=std::move(barrier);m_cancelExitBarrier=std::move(cancel);}
signals:
    void exitRequested();
protected:
    bool eventFilter(QObject *,QEvent *) override;
private:
    void minimize();
    bool publishTray();
    void prompt();
    void suspendPresentation();
    QPointer<TemplateWindow> m_window;
    ApplicationBehavior *m_behavior;
    QSystemTrayIcon *m_tray=nullptr;
    QPointer<AppDialog> m_prompt;
    std::function<bool(QSystemTrayIcon *)> m_publishTray;
    std::function<void(std::function<void()>)> m_exitBarrier;
    std::function<void()> m_cancelExitBarrier;
    bool m_forceExit=false,m_exitCommitted=false,m_exitPending=false,m_exitPrepared=false;
    bool m_trayPublished=false;
  bool m_restoring=false;
  bool m_mappingRestore=false;
    quint64 m_restoreGeneration=0;
    quint64 m_exitGeneration=0;
    bool m_suspensionQueued=false;
    quint64 m_suspensionGeneration=0;
};
