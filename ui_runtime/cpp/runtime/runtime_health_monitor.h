#pragma once
#include <QObject>
#include <functional>
#include <memory>
#include <thread>

// One bounded process health owner; deadlines collect evidence, never hide,
// restart, unblock or terminate the application's GUI thread.
class UiHealthMonitor final:public QObject {
public:
    explicit UiHealthMonitor(QObject *parent=nullptr,int intervalMs=2000,int stallMs=10000,
        std::function<bool()> capture={});
    ~UiHealthMonitor()override;
private:
    struct State;
    std::shared_ptr<State> m_state;
    std::thread m_worker;
};
