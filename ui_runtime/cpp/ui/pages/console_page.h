#pragma once
#include <QWidget>
class ResourceMonitor;
class ActionButton;
class TaskProgress;
class QLabel;
class QShowEvent;
class QHideEvent;

class ConsolePage final : public QWidget {
public:
    explicit ConsolePage(QWidget *parent=nullptr);
    ~ConsolePage() override;
protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    bool eventFilter(QObject *,QEvent *) override;
private:
    void updateActivity();
    void updateSample();
    void updateDisk();
    void updateAvatar();
    void chooseAvatar();
    ResourceMonitor *m_monitor;
    ActionButton *m_avatar=nullptr;
    TaskProgress *m_cpuBar=nullptr,*m_memoryBar=nullptr,*m_diskBar=nullptr;
};
