#include "update_schedule.h"
#include "update_controller.h"
#include <QTimer>

namespace UpdateProtocol {
int millisecondsUntilNextUpdateHour(const QDateTime &now) {
    if (!now.isValid()) return 60 * 60 * 1000;
    auto next = now;
    next.setTime(QTime(now.time().hour(), 0));
    next = next.addSecs(60 * 60);
    return int(qBound<qint64>(qint64(1), now.msecsTo(next), qint64(60 * 60 * 1000)));
}
namespace {
class AutomaticChecks final : public QObject {
public:
    explicit AutomaticChecks(UpdateController *owner):QObject(owner),m_owner(owner) {
        m_timer.setSingleShot(true);
        m_timer.setTimerType(Qt::PreciseTimer);
        m_timer.setParent(this);
        m_timer.setObjectName("automaticUpdateClock");
        connect(&m_timer,&QTimer::timeout,this,[this] {
            if(m_owner->snapshot().busy)return;
            m_first=false;
            m_owner->check(false);
        });
        connect(owner,&UpdateController::changed,this,[this] { refresh(); });
        refresh();
    }
private:
    void refresh() {
        const auto value=m_owner->snapshot();
        using State=UpdateSnapshot::State;
        if(value.state==State::Checking||(!value.restoredFromDisk&&(value.state==State::Available||value.state==State::Current))
            ||value.state==State::Failed||value.state==State::Maintenance)m_first=false;
        if(value.busy||value.state==State::Disabled||value.state==State::Ready
            ||value.state==State::Preparing||value.state==State::Refreshing||value.replacement){
            m_timer.stop();return;
        }
        const bool developerRetry=m_owner->developerAudience()&&(value.state==State::Failed||value.state==State::Maintenance);
        m_timer.start(m_first?0:developerRetry?30000:millisecondsUntilNextUpdateHour(QDateTime::currentDateTime()));
    }
    UpdateController *m_owner;
    QTimer m_timer;
    bool m_first=true;
};
}
bool UpdateController::startAutomaticChecks() {
    if(!m_options.enabled||m_automaticChecks)return false;
    m_automaticChecks=new AutomaticChecks(this);
    return true;
}
}
