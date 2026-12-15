#include "performance_policy.h"
#include "native_lifecycle_backend.h"
#ifdef Q_OS_LINUX
#include "linux_allocator_compact.h"
#endif
#include "imported/hot_memory_trim_policy.h"
#include "process_stats_backend.h"
#include "resource_monitor.h"
#include "runtime_paths.h"
#include "../windowing/frameless_window.h"
#include "../windowing/imported/native_widget_host_agent.h"
#include "../ui/theme/theme.h"
#include <QApplication>
#include <QFileInfo>
#include <QDir>
#include <QPointer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QEvent>
#include <utility>

PerformancePolicy::PerformancePolicy(QObject *parent):PerformancePolicy(parent,Backend{}){}
PerformancePolicy::PerformancePolicy(QObject *parent,Backend backend):QObject(parent),m_backend(std::move(backend)){
#ifdef Q_OS_LINUX
    m_nativeCompact=!m_backend.compact;m_nativeRelease=!m_backend.release;
#endif
    if(!m_backend.sample)m_backend.sample=[] {ProcessStatsBackend source;return source.sample(false,true,false).value("memoryDetails").toMap();};
    if(!m_backend.system)m_backend.system=NativeLifecycle::systemMemory;
    if(!m_backend.release)m_backend.release=NativeLifecycle::releaseHotMemory;
    if(!m_backend.compact)m_backend.compact=NativeLifecycle::compactAllocator;
    if(!m_backend.totalMemory)m_backend.totalMemory=NativeLifecycle::totalMemoryMb;
    m_releaseSuppressed=qEnvironmentVariableIntValue("FRAME_DIAG_SKIP_MEMORY_RELEASE")>0;
    auto settings=RuntimePaths::settings();
    const auto legacy=settings.value("performance/lowMemoryMode");
    m_profile=settings.value("performance/resourceProfile",legacy.isValid()?(legacy.toBool()?"low-memory":"normal"):"auto").toString();
    if(m_profile!="auto"&&m_profile!="normal"&&m_profile!="low-memory")m_profile="auto";
    m_auto=settings.value("performance/autoTrimMemory",true).toBool();
    m_diagnostics=settings.value("performance/uiDiagnosticsEnabled",false).toBool();
    m_systemNativeShadow=settings.value("developer/systemNativeShadow",false).toBool();
    m_key=RuntimePaths::developerKeyFile();
    m_unlocked=NativeLifecycle::developerKeyPresent(m_key);m_clock.start();
}
PerformancePolicy::~PerformancePolicy(){stop();}
PerformancePolicy *PerformancePolicy::instance(){
    static QPointer<PerformancePolicy> owner;
    if(!owner)owner=new PerformancePolicy(qApp);return owner;
}
QString PerformancePolicy::effectiveProfile() const{
    const int total=m_backend.totalMemory();
    return m_profile=="auto"?(total>0&&total<=4096?"low-memory":"normal"):m_profile;
}
bool PerformancePolicy::unlock(const QString &password){
    const QString override=QString::fromLocal8Bit(qgetenv("FRAMELESS_DEVELOPER_PASSWORD"));
    const QString configured=RuntimePaths::settings().value("developer/password","code").toString();
    m_unlockFailure=UnlockFailure::None;
    if(password!=(override.isEmpty()?configured:override)){m_unlockFailure=UnlockFailure::WrongPassword;return false;}
    if(m_unlocked&&NativeLifecycle::developerKeyPresent(m_key))return true;
    if(!NativeLifecycle::persistDeveloperKey(m_key)){m_unlockFailure=UnlockFailure::PersistenceFailed;return false;}
    if(!m_unlocked){m_unlocked=true;emit changed();}
    return true;
}
bool PerformancePolicy::lock(){
    if(!NativeLifecycle::lockDeveloperKey(m_key))return false;
    m_unlocked=false;emit changed();return true;
}
bool PerformancePolicy::setProfile(QString profile){
    if(!m_unlocked)return false;
    if(profile!="normal"&&profile!="low-memory")profile="auto";
    if(m_profile==profile)return true;
    m_profile=profile;RuntimePaths::settings().setValue("performance/resourceProfile",profile);
#ifdef Q_OS_LINUX
    m_lastIdleAllocatorAttempt=0;
#endif
    m_rearm=-1;m_cleanRearm=-1;m_baselinePending=false;m_lastAttempt=0;m_lastCleanAttempt=0;emit changed();request("setting-changed");return true;
}
bool PerformancePolicy::setAutoTrim(bool enabled){
    if(!m_unlocked)return false;
    if(m_auto==enabled)return true;
    m_auto=enabled;RuntimePaths::settings().setValue("performance/autoTrimMemory",enabled);
#ifdef Q_OS_LINUX
    m_lastIdleAllocatorAttempt=0;m_idleAllocatorPending=false;
#endif
    m_rearm=-1;m_cleanRearm=-1;m_baselinePending=false;m_lastAttempt=0;m_lastCleanAttempt=0;m_pressurePending=false;
    m_physicalPressure=false;m_commitPressure=false;m_automaticPending=false;
    if(!enabled){
        m_resizePending=false;
        if(!m_ordinary)m_reason.clear();
    }
    m_cachedSample.clear();m_sampleAt=-1;
    if(m_monitor)m_monitor->setBackgroundSampling(this,enabled);
    emit changed();
    if(enabled&&!m_stopped){observeSystem(m_backend.system());request("setting-changed",false);}
    return true;
}
bool PerformancePolicy::setDiagnostics(bool enabled){
    if(!m_unlocked)return false;
    m_diagnostics=enabled;RuntimePaths::settings().setValue("performance/uiDiagnosticsEnabled",enabled);
    Theme::uiDiagnosticsEnabled=enabled;emit changed();return true;
}
bool PerformancePolicy::setSystemNativeShadow(bool enabled){
    if(!m_unlocked)return false;
    if(m_systemNativeShadow==enabled)return true;
    m_systemNativeShadow=enabled;RuntimePaths::settings().setValue("developer/systemNativeShadow",enabled);
    emit changed();return true;
}
void PerformancePolicy::start(ResourceMonitor *monitor){
    if(m_started||m_stopped)return;m_started=true;Theme::uiDiagnosticsEnabled=m_diagnostics;
    qApp->installEventFilter(this);
    connect(qApp,&QCoreApplication::aboutToQuit,this,&PerformancePolicy::stop);
    m_monitor=monitor?monitor:ResourceMonitor::instance();
    connect(m_monitor,&ResourceMonitor::sampleCompleted,this,&PerformancePolicy::acceptSample);
    connect(m_monitor,&ResourceMonitor::sampleChanged,this,[this]{
        if(m_monitor&&m_monitor->sample().isEmpty()){m_cachedSample.clear();m_sampleAt=-1;}
    });
    m_monitor->setBackgroundSampling(this,m_auto);
}
void PerformancePolicy::stop(){
    if(m_stopped)return;
    m_stopped=true;m_started=false;
#ifdef Q_OS_LINUX
    delete m_allocatorCompact;m_allocatorCompact=nullptr;m_allocatorCompleted=false;m_idleAllocatorPending=false;
#endif
    if(qApp){qApp->removeEventFilter(this);disconnect(qApp,nullptr,this,nullptr);}
    if(m_monitor){
        disconnect(m_monitor,nullptr,this,nullptr);
        m_monitor->setBackgroundSampling(this,false);
        m_monitor.clear();
    }
    m_reason.clear();m_ordinary=false;m_resizePending=false;m_automaticPending=false;m_pressurePending=false;
    m_settling.clear();m_busy.clear();m_cachedSample.clear();m_sampleAt=-1;
}
void PerformancePolicy::observeSystem(const QVariantMap &system){
    if(system.isEmpty())return;
    const bool physical=systemMemoryPoolUnderPressure(system.value("totalMb",-1).toDouble(),system.value("availableMb",-1).toDouble(),m_physicalPressure);
    const bool commit=systemMemoryPoolUnderPressure(system.value("totalCommitMb",-1).toDouble(),system.value("availableCommitMb",-1).toDouble(),m_commitPressure);
    if(m_auto&&((physical&&!m_physicalPressure)||(commit&&!m_commitPressure)))m_pressurePending=true;
    if(!physical&&!commit)m_pressurePending=false;
    m_physicalPressure=physical;m_commitPressure=commit;
}
void PerformancePolicy::acceptSample(const QVariantMap &sample){
    if(m_stopped||!m_auto)return;
    // Completion is a heartbeat even when presentation values have not changed.
    observeSystem(m_backend.system());
    const auto source=sample.value("memoryDetails").toMap();
    if(source.isEmpty()){
        m_cachedSample.clear();m_sampleAt=-1;
        m_lastCheck={{"outcome","unavailable"},{"reason","sample-completed"}};
        return;
    }
    m_cachedSample=source;m_sampleAt=m_clock.elapsed();
    if(m_pressurePending){request("system-memory-pressure",false);return;}
#ifdef Q_OS_WIN
    const qint64 now=m_clock.elapsed()+1;
    // Qt and the CRT can retire font/page allocations after the last visual
    // settlement. Reuse the existing monitor heartbeat to return those now
    // empty heap subsegments; otherwise committed memory remains at the work
    // peak indefinitely. busy() still defers this away from input/animation.
    if(m_lastMonitor==0||now-m_lastMonitor>=15000){m_lastMonitor=now;request("idle-monitor");}
#elif defined(Q_OS_LINUX)
    // Use the already-running monitor heartbeat for idle growth as well as
    // lifecycle events.  Do not compact unconditionally on every heartbeat.
    const qint64 now=m_clock.elapsed()+1;
    if(m_lastMonitor==0||now-m_lastMonitor>=15000){
        m_lastMonitor=now;
        // Use the allocator's own top-chunk estimate; a large USS alone does
        // not mean malloc_trim can return pages. This is only an idle demand,
        // and reuses the existing monitor and cooldown.
        const bool pressureRelated=source.value("uss",0.).toDouble()>=thresholdMb()||
            (m_lastCleanAttempt>0&&now-m_lastCleanAttempt<kHotMemoryTrimCooldownMs);
        if(m_nativeCompact&&!m_allocatorCompleted&&pressureRelated&&source.value("allocator_releasable",0.).toDouble()>=2.0&&
           (m_lastIdleAllocatorAttempt==0||now-m_lastIdleAllocatorAttempt>=kHotMemoryTrimCooldownMs)){
            if(!m_idleAllocatorPending)++m_allocatorDemand;
            m_idleAllocatorPending=true;
        }
        request("idle-monitor",false);
    }
#endif
    queueCompletion();
}
void PerformancePolicy::attachWindow(FramelessWindow *window){
    if(!window||m_stopped||m_windows.contains(window))return;
    m_windows.insert(window);window->installEventFilter(this);
    auto *agent=window->findChild<NativeWidgetHostAgent *>();
    if(agent){connect(agent,&NativeWidgetHostAgent::nativeSizeMoveStarted,this,[this,window]{setBusy(window,true);});
        connect(agent,&NativeWidgetHostAgent::nativeSizeMoveFinished,this,[this,window]{afterFrame(window,"resize-settled");setBusy(window,false);});}
    connect(window,&FramelessWindow::resourceSettlementReady,this,[this,window]{
        const auto reason=m_settling.take(window);if(!reason.isEmpty())request(reason);
    });
    connect(window,&QObject::destroyed,this,[this,window]{m_windows.remove(window);m_busy.remove(window);m_settling.remove(window);request("child-windows-closed");});
}
void PerformancePolicy::afterFrame(FramelessWindow *window,const QString &reason){
    if(!window||m_stopped)return;
    attachWindow(window);
    if(!window->isVisible()){request(reason);return;}
    m_settling.insert(window,reason);window->requestResourceSettlement();
}
void PerformancePolicy::setBusy(QObject *owner,bool active){
    if(!owner||m_stopped)return;
    if(active){
        m_busy.insert(owner);
        if(!m_registeredBusy.contains(owner)){
            m_registeredBusy.insert(owner);
            connect(owner,&QObject::destroyed,this,[this,owner]{m_busy.remove(owner);m_registeredBusy.remove(owner);queueCompletion();});
        }
    }else if(!active){m_busy.remove(owner);queueCompletion();}
}
bool PerformancePolicy::busy() const{
    if(!m_busy.isEmpty()||!m_settling.isEmpty()||QApplication::mouseButtons()!=Qt::NoButton||QApplication::activePopupWidget())return true;
    for(auto *window:QApplication::topLevelWidgets())
        if(auto *fade=window->findChild<QWidget *>("themeFadeOverlay",Qt::FindDirectChildrenOnly);fade&&fade->isVisible())return true;
    return false;
}
void PerformancePolicy::request(const QString &reason,bool ordinary){
    if(m_stopped)return;
#ifdef Q_OS_LINUX
    if(ordinary||(m_auto&&reason=="resize-settled"))++m_allocatorDemand;
#endif
    if(ordinary){m_reason=reason;m_ordinary=true;}
    if(m_auto&&reason=="resize-settled")m_resizePending=true;
    if(m_auto){
        m_automaticPending=true;
        if(reason=="system-memory-pressure")m_pressurePending=true;
        if(m_reason.isEmpty())m_reason=reason=="system-memory-pressure"?QString("automatic-check"):reason;
    }
    queueCompletion();
}
void PerformancePolicy::queueCompletion(){
#ifdef Q_OS_LINUX
    if(m_allocatorCompact&&m_allocatorCompact->running())return;
#endif
    if(m_stopped||m_queued||(!m_ordinary&&!m_resizePending&&!m_automaticPending&&!m_pressurePending
#ifdef Q_OS_LINUX
        &&!m_idleAllocatorPending
#endif
        ))return;
    m_queued=true;
    QMetaObject::invokeMethod(this,[this]{
        m_queued=false;if(m_stopped||busy())return;
        const auto reason=m_pressurePending?QString("system-memory-pressure"):m_reason;
        m_reason.clear();
        const bool ordinary=std::exchange(m_ordinary,false);
        const bool resize=std::exchange(m_resizePending,false);
        const bool automatic=std::exchange(m_automaticPending,false)||m_pressurePending;
#ifdef Q_OS_LINUX
        const bool idleAllocator=std::exchange(m_idleAllocatorPending,false)&&m_auto;
        bool allocatorCompleted=std::exchange(m_allocatorCompleted,false)&&m_allocatorStartedDemand==m_allocatorDemand;
        const bool needsNativeAllocator=!m_releaseSuppressed&&
            ((ordinary&&m_nativeCompact)||(resize&&m_auto&&m_nativeRelease)||idleAllocator);
        if(needsNativeAllocator&&!allocatorCompleted){
            m_reason=reason;m_ordinary|=ordinary;m_resizePending|=resize;m_automaticPending|=automatic;
            m_idleAllocatorPending|=idleAllocator;
            const auto before=m_sampleAt>=0&&m_clock.elapsed()-m_sampleAt<=5000?m_cachedSample:QVariantMap{};
            if(startNativeAllocatorCompact(before,reason)){
                if(idleAllocator)m_lastIdleAllocatorAttempt=m_clock.elapsed()+1;
                return;
            }
            m_ordinary=false;m_resizePending=false;m_idleAllocatorPending=false;
            m_lastCheck={{"reason",reason},{"outcome","allocator-start-failed"}};
            return;
        }
#else
        const bool allocatorCompleted=false;
#endif
        if(ordinary&&!m_releaseSuppressed){
#ifdef Q_OS_LINUX
            if(!m_nativeCompact)
#endif
            m_backend.compact();m_cachedSample.clear();m_sampleAt=-1;
        }
        if(resize){releaseResizeMemory(allocatorCompleted);return;}
        if(!m_auto||m_releaseSuppressed){evaluate({}, {},reason,m_clock.elapsed()+1);return;}
        if(!automatic)return;
        if(m_sampleAt>=0&&m_clock.elapsed()-m_sampleAt<=5000){
            evaluateImpl(m_cachedSample,{},reason,m_clock.elapsed()+1,allocatorCompleted);
        }else if(m_monitor){
            // Defer until the shared worker completes, rather than sample on GUI.
            m_reason=reason;m_automaticPending=true;
#ifdef Q_OS_LINUX
            m_allocatorCompleted=allocatorCompleted;
#endif
            m_monitor->refresh();
        }else{
            evaluateImpl(m_backend.sample(),m_backend.system(),reason,m_clock.elapsed()+1,allocatorCompleted);
        }
    },Qt::QueuedConnection);
}
void PerformancePolicy::releaseResizeMemory(bool allocatorCompleted){
    m_lastCheck={{"reason","resize-settled"},{"thresholdMb",thresholdMb()}};
    if(!m_auto){m_lastCheck.insert("outcome","disabled");return;}
    if(m_releaseSuppressed){m_lastCheck.insert("outcome","diagnostic-release-suppressed");return;}
    QVariantMap result;
#ifdef Q_OS_LINUX
    if(m_nativeRelease&&allocatorCompleted)result={{"completed",true},{"allocatorCompleted",true}};
    else
#else
    Q_UNUSED(allocatorCompleted)
#endif
    result=m_backend.release(true,false);
    m_lastCheck.insert("release",result);
    m_lastCheck.insert("outcome",result.value("completed",result.value("released")).toBool()?"completed":"release-failed");
    m_cachedSample.clear();m_sampleAt=-1;
    if(m_auto){m_lastAttempt=m_clock.elapsed()+1;
#ifdef Q_OS_WIN
        m_baselinePending=result.value("released").toBool();
#endif
    }
    // The unconditional idle release also satisfies coalesced pressure work.
    m_pressurePending=false;
}
bool PerformancePolicy::eventFilter(QObject *owner,QEvent *event){
    if(m_stopped)return false;
    if(event->type()==QEvent::Hide&&m_windows.contains(owner)){
        m_busy.remove(owner);
        const auto reason=m_settling.take(owner);
        if(!reason.isEmpty())request(reason);
    }
    if(event->type()==QEvent::MouseButtonRelease||event->type()==QEvent::NonClientAreaMouseButtonRelease||
       event->type()==QEvent::KeyRelease||event->type()==QEvent::Hide)queueCompletion();
    return false;
}
void PerformancePolicy::evaluate(const QVariantMap &sample,const QVariantMap &system,const QString &reason,qint64 now){
    evaluateImpl(sample,system,reason,now,false);
}
void PerformancePolicy::evaluateImpl(const QVariantMap &sample,const QVariantMap &system,const QString &reason,qint64 now,bool allocatorCompleted){
    if(m_stopped)return;
    m_lastCheck={{"reason",reason},{"thresholdMb",thresholdMb()}};
    if(m_releaseSuppressed){m_lastCheck.insert("outcome","diagnostic-release-suppressed");return;}
    if(!m_auto){m_lastCheck.insert("outcome","disabled");return;}
#ifdef Q_OS_WIN
    const char *metric="ws_private";
#else
    const char *metric="private";
#endif
    const double resident=sample.value(metric,-1).toDouble();
    m_lastCheck.insert("metric",metric);m_lastCheck.insert("beforeMb",resident);
    if(resident<0){m_lastCheck.insert("outcome","unavailable");return;}
    observeSystem(system);
    if(busy()){m_lastCheck.insert("outcome","deferred-busy");request(reason,false);return;}
    const bool pressure=m_pressurePending||reason=="system-memory-pressure";
    if(m_baselinePending&&!pressure){
        m_rearm=hotMemoryTrimNextRearmMb(resident,thresholdMb());m_baselinePending=false;
        m_lastCheck.insert("outcome","post-trim-rearm");return;
    }
    const auto decision=hotMemoryTrimDecision(resident,thresholdMb(),m_rearm,now,m_lastAttempt,pressure);
    if(decision==HotMemoryTrimDecision::BelowThreshold){m_rearm=-1;m_lastAttempt=0;}
    bool clean=false;
#ifdef Q_OS_LINUX
    const double cleanMb=sample.value("private_clean").toDouble();
    if(cleanMb<16&&(m_lastCleanAttempt==0||now-m_lastCleanAttempt>=kHotMemoryTrimCooldownMs)){
        m_cleanRearm=-1;m_lastCleanAttempt=0;
    }
    clean=NativeLifecycle::cleanReclaimEnabled()&&sample.value("uss").toDouble()>=thresholdMb()&&cleanMb>=16
        &&(pressure||m_lastCleanAttempt==0||(now-m_lastCleanAttempt>=kHotMemoryTrimCooldownMs&&cleanMb>=m_cleanRearm));
#endif
    const bool privateDue=decision==HotMemoryTrimDecision::Trim;
#ifdef Q_OS_LINUX
    if(privateDue&&m_nativeRelease&&!allocatorCompleted){
        m_reason=reason;m_automaticPending=true;
        if(startNativeAllocatorCompact(sample,reason)){m_lastCheck.insert("outcome","allocator-pending");return;}
        m_automaticPending=false;m_lastCheck.insert("outcome","allocator-start-failed");return;
    }
#else
    Q_UNUSED(allocatorCompleted)
#endif
    if(!privateDue&&!clean){
        m_lastCheck.insert("outcome",decision==HotMemoryTrimDecision::BelowThreshold?"below-threshold":
            decision==HotMemoryTrimDecision::Cooldown?"cooldown":"growth-hysteresis");return;
    }
    if(privateDue)m_lastAttempt=now;
    if(clean)m_lastCleanAttempt=now;
    QVariantMap released,after;
#ifdef Q_OS_LINUX
    if(m_nativeRelease&&privateDue&&allocatorCompleted){
        released=clean?m_backend.release(false,true):QVariantMap{{"completed",true}};
        released.insert("allocatorCompleted",true);after=clean?m_backend.sample():sample;
        if(!clean&&!m_allocatorAfter.isEmpty())for(auto it=m_allocatorAfter.cbegin();it!=m_allocatorAfter.cend();++it)after.insert(it.key(),it.value());
        if(!clean&&m_allocatorAfter.isEmpty())released.insert("allocatorSampleUnavailable",true);
    }else
#endif
    {released=m_backend.release(privateDue,clean);after=m_backend.sample();}
    m_lastCheck.insert("release",released);
    if(!released.value("allocatorSampleUnavailable").toBool())m_lastCheck.insert("afterMb",after.value(metric));
    else m_lastCheck.insert("afterUnavailable",true);
    m_lastCheck.insert("outcome",released.value("completed",released.value("released")).toBool()?"completed":"release-failed");
    m_cachedSample.clear();m_sampleAt=-1;
    if(privateDue)m_rearm=hotMemoryTrimNextRearmMb(after.value(metric,resident).toDouble(),thresholdMb());
#ifdef Q_OS_LINUX
    if(clean)m_cleanRearm=released.value("completed",released.value("released")).toBool()
        ?hotMemoryTrimNextRearmMb(after.value("private_clean",cleanMb).toDouble(),16):16;
#endif
#ifdef Q_OS_WIN
    m_baselinePending=released.value("released").toBool();
#endif
    if(pressure)m_pressurePending=false;
    qInfo().noquote()<<"memory-trim-result"<<QJsonDocument(QJsonObject::fromVariantMap(m_lastCheck)).toJson(QJsonDocument::Compact);
}
#ifdef Q_OS_LINUX
bool PerformancePolicy::startNativeAllocatorCompact(const QVariantMap &before,const QString &reason){
    if(m_stopped||m_allocatorCompact)return false;
    auto *worker=m_backend.nativeCompactOperation
        ?new LinuxAllocatorCompact(this,m_backend.nativeCompactOperation):new LinuxAllocatorCompact(this);
    m_allocatorCompact=worker;
    m_allocatorStartedDemand=m_allocatorDemand;m_allocatorBefore.clear();m_allocatorAfter.clear();m_allocatorReason=reason;
    for(const auto *key:{"private","private_clean","uss","allocator_releasable"})
        if(before.contains(QLatin1String(key)))m_allocatorBefore.insert(QLatin1String(key),before.value(QLatin1String(key)));
    if(worker->start([this,worker](LinuxAllocatorCompact::Receipt receipt){
        if(m_allocatorCompact!=worker)return;m_allocatorCompact=nullptr;worker->deleteLater();
        if(m_stopped)return;m_allocatorCompleted=true;m_cachedSample.clear();m_sampleAt=-1;
        if(receipt.sampled){const double unit=1.0/1024.0;
            m_allocatorAfter={{"private",receipt.dirtyKiB*unit},{"private_clean",receipt.cleanKiB*unit},
                              {"uss",(receipt.dirtyKiB+receipt.cleanKiB)*unit}};}
        qInfo().noquote()<<"allocator-compact-completed"<<QJsonDocument(QJsonObject::fromVariantMap(
            {{"reason",m_allocatorReason},{"before",m_allocatorBefore},{"after",m_allocatorAfter},{"sampled",receipt.sampled}})).toJson(QJsonDocument::Compact);
        if(!m_ordinary&&!m_resizePending&&!m_automaticPending&&!m_pressurePending&&!m_idleAllocatorPending){m_allocatorCompleted=false;return;}
        queueCompletion();
    }))return true;
    m_allocatorCompact=nullptr;delete worker;return false;
}
#endif
