#pragma once
#include <QTimer>
#include <functional>

class FileDragDwell final {
public:
    FileDragDwell(QObject *context,std::function<void()> activate);
    void arm(){m_deadline.start();}
    void cancel(){m_deadline.stop();}
private:
    QTimer m_deadline;
};
