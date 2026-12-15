#pragma once
#include <QTimer>
#include <functional>

// 单一宿主拥有任务。重复 schedule 合并更新，宿主销毁时撤销回调。
class UiSchedule final : public QObject {
public:
    UiSchedule(QObject *host, std::function<void()> action, bool repeat = false)
        : QObject(host) {
        timer.setSingleShot(!repeat);
        connect(&timer, &QTimer::timeout, this, std::move(action));
    }
    void start(int ms) { timer.start(ms); }
    void stop() { timer.stop(); }
    static void retry(QObject *host, int ms, int remaining, std::function<int()> send) {
        if (send() == -1 && remaining > 0)
            QTimer::singleShot(ms, host, [host, ms, remaining, send] {
                retry(host, ms, remaining - 1, send);
            });
    }
private:
    QTimer timer;
};
