#include "runtime_health_monitor.h"
#include "imported/crash_diagnostics.h"
#include <QMetaObject>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace {using Clock=std::chrono::steady_clock;}
struct UiHealthMonitor::State {
    std::mutex mutex;std::condition_variable wake;bool stopped=false;
    std::atomic_bool awaiting{false};
    std::atomic<Clock::rep> last{Clock::now().time_since_epoch().count()};
};
UiHealthMonitor::UiHealthMonitor(QObject *parent,int intervalMs,int stallMs,std::function<bool()> capture)
    :QObject(parent),m_state(std::make_shared<State>()){
    setObjectName("sharedUiHealthMonitor");const auto thread=NativeDiagnostics::currentThreadId();
    if(!capture)capture=[thread]{return NativeDiagnostics::captureSnapshot(thread);};
    m_worker=std::thread([this,state=m_state,thread,intervalMs=qMax(10,intervalMs),stallMs=qMax(20,stallMs),capture=std::move(capture)]{
        bool captured=false;int snapshots=0;
        std::unique_lock lock(state->mutex);
        while(!state->wake.wait_for(lock,std::chrono::milliseconds(intervalMs),[&]{return state->stopped;})){
            lock.unlock();
            if(!state->awaiting.exchange(true)){
                captured=false;
                QMetaObject::invokeMethod(this,[state]{state->last=Clock::now().time_since_epoch().count();state->awaiting=false;},Qt::QueuedConnection);
            }else if(!captured&&snapshots<3){
                const auto age=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()-Clock::duration(state->last.load())).count();
                // A Windows OLE drag can service native messages without Qt's
                // queued callbacks. Responsive native windows are not a hang.
                if(age>=stallMs&&!NativeDiagnostics::nativeThreadResponsive(thread)){
                    captured=true;++snapshots;
                    NativeDiagnostics::appendRecord("ui-unresponsive","GUI deadline missed; requesting local native thread snapshot");
                    const bool ok=capture();
                    NativeDiagnostics::appendRecord("ui-unresponsive",ok?"snapshot request completed; application retained":"snapshot request failed; application retained");
                }
            }
            lock.lock();
        }
    });
}
UiHealthMonitor::~UiHealthMonitor(){
    {std::lock_guard lock(m_state->mutex);m_state->stopped=true;}
    m_state->wake.notify_all();if(m_worker.joinable())m_worker.join();
}
