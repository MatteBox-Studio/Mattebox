#include "resource_monitor.h"
#include "process_stats_backend.h"
#include <QCoreApplication>
#include <QPointer>
#include <QSettings>
#include "runtime_paths.h"
#include <QFutureWatcher>
#include <QPromise>
#include <QRunnable>
#include <utility>
#include <cmath>

namespace {
const char *keys[]={"ui/showTitleBarCpu","ui/showTitleBarMemory","ui/showTitleBarGpu",
    "ui/showTitleBarMemoryPercent"};

void retainDisplayMetrics(QVariantMap &display,const QVariantMap &sample){
    for(const auto *key:{"cpu","memory","memoryPercent","gpu","systemCpu"}){
        const auto it=sample.constFind(QLatin1String(key));
        if(it==sample.cend())continue;
        bool okay=false;
        const double value=it->toDouble(&okay);
        if(okay&&std::isfinite(value)&&value>=0.)display.insert(QLatin1String(key),*it);
    }
    bool totalOkay=false,availableOkay=false;
    const auto total=sample.value("systemMemoryTotal").toULongLong(&totalOkay);
    const auto available=sample.value("systemMemoryAvailable").toULongLong(&availableOkay);
    if(totalOkay&&availableOkay&&total>0&&available<=total){
        display.insert("systemMemoryTotal",QVariant::fromValue(total));
        display.insert("systemMemoryAvailable",QVariant::fromValue(available));
    }
    if(sample.value("gpuStatus")==QStringLiteral("unsupported"))display.remove("gpu");
}
}
ResourceMonitor::ResourceMonitor(QObject *parent,Sampler sampler):QObject(parent),m_backend(std::make_shared<ProcessStatsBackend>()),m_sampler(std::move(sampler)){
    for(int i=0;i<OptionCount;++i)m_options[i]=RuntimePaths::settings().value(keys[i],m_options[i]).toBool();
    m_timer.setInterval(1000);m_timer.setTimerType(Qt::VeryCoarseTimer);
    // Reuse one sampling worker across the 1s visible / 5s background cadence.
    // Immediate expiry discarded its bounded native query scratch every sample.
    // Qt retires this worker after an idle interval, not on every refresh.
    m_pool.setMaxThreadCount(1);m_pool.setExpiryTimeout(6000);m_pool.setStackSize(256*1024);
    connect(&m_timer,&QTimer::timeout,this,&ResourceMonitor::refresh);
}
ResourceMonitor::~ResourceMonitor(){m_timer.stop();++m_revision;m_pool.waitForDone();}
ResourceMonitor *ResourceMonitor::instance(){
    static QPointer<ResourceMonitor> owner;
    if(!owner)owner=new ResourceMonitor(QCoreApplication::instance());return owner;
}
bool ResourceMonitor::enabled(Option option) const{return m_options[int(option)];}
void ResourceMonitor::setEnabled(Option option,bool enabled){
    if(m_options[int(option)]==enabled)return;
    ++m_revision;
    m_options[int(option)]=enabled;RuntimePaths::settings().setValue(keys[int(option)],enabled);
    if(!enabled){
        if(option==Cpu)m_displaySample.remove("cpu");
        if(option==Gpu)m_displaySample.remove("gpu");
        if(option==Memory){m_displaySample.remove("memory");m_displaySample.remove("memoryPercent");}
    }
    emit optionsChanged();const bool active=m_timer.isActive();updateActivity();if(active)refresh();
}
void ResourceMonitor::setConsumerActive(QObject *consumer,bool active){
    if(!consumer)return;
    if(!m_registered.contains(consumer)){
        m_registered.insert(consumer);
        connect(consumer,&QObject::destroyed,this,[this,consumer]{setConsumerActive(consumer,false);m_registered.remove(consumer);});
    }
    if(m_consumers.contains(consumer)==active)return;
    const bool wasVisible=!m_consumers.isEmpty(),wasActive=m_timer.isActive();
    if(active)m_consumers.insert(consumer);else m_consumers.remove(consumer);
    const bool visibleChanged=wasVisible!=(!m_consumers.isEmpty());
    if(visibleChanged)++m_revision;
    updateActivity();
    if(visibleChanged&&wasActive&&m_timer.isActive())refresh();
}
void ResourceMonitor::setSystemConsumerActive(QObject *consumer,bool active){
    if(!consumer)return;
    if(!m_registeredSystem.contains(consumer)){
        m_registeredSystem.insert(consumer);
        connect(consumer,&QObject::destroyed,this,[this,consumer]{setSystemConsumerActive(consumer,false);m_registeredSystem.remove(consumer);});
    }
    if(m_systemConsumers.contains(consumer)==active)return;
    if(active)m_systemConsumers.insert(consumer);else m_systemConsumers.remove(consumer);
    ++m_revision;const bool wasActive=m_timer.isActive();updateActivity();if(wasActive&&m_timer.isActive())refresh();
}
void ResourceMonitor::updateActivity(){
    const bool gpuActive=!m_consumers.isEmpty()&&enabled(Gpu);
    if(m_gpuSampling&&!gpuActive){const auto backend=m_backend;m_pool.start(QRunnable::create([backend]{backend->retireGpu();}));}
    m_gpuSampling=gpuActive;
    const bool visible=(!m_consumers.isEmpty()&&(enabled(Cpu)||enabled(Memory)||enabled(Gpu)))||!m_systemConsumers.isEmpty();
    const bool active=visible||m_background||!m_backgroundOwners.isEmpty();
    const int interval=visible?1000:5000;
    if(m_timer.interval()!=interval)m_timer.setInterval(interval);
    if(active){if(!m_timer.isActive()){m_timer.start();refresh();}}
    else {if(m_timer.isActive())++m_revision;m_timer.stop();m_refreshQueued=false;if(!m_sample.isEmpty()){m_sample.clear();emit sampleChanged();}}
}
void ResourceMonitor::setBackgroundSampling(QObject *owner,bool enabled){
    if(!owner)return;
    const bool wasActive=m_timer.isActive();
    if(enabled){
        if(m_backgroundOwners.contains(owner))return;
        m_backgroundOwners.insert(owner);
        if(!m_registeredBackground.contains(owner)){
            m_registeredBackground.insert(owner);
            connect(owner,&QObject::destroyed,this,[this,owner]{
                m_registeredBackground.remove(owner);
                if(m_backgroundOwners.remove(owner)){++m_revision;updateActivity();}
            });
        }
    }else if(!m_backgroundOwners.remove(owner))return;
    ++m_revision;updateActivity();
    if(wasActive&&m_timer.isActive())refresh();
}
void ResourceMonitor::setBackgroundSampling(bool enabled){
    if(m_background==enabled)return;
    m_background=enabled;++m_revision;updateActivity();
}
void ResourceMonitor::refresh(){
    if(!m_timer.isActive())return;
    if(m_pending){m_refreshQueued=true;return;}
    m_pending=true;
    auto *watcher=new QFutureWatcher<QVariantMap>(this);
    const quint64 revision=m_revision;
    connect(watcher,&QFutureWatcher<QVariantMap>::finished,this,[this,watcher,revision]{
        m_pending=false;const auto value=watcher->result();watcher->deleteLater();
        if(m_timer.isActive()&&revision==m_revision){
            const auto previousDisplay=m_displaySample;
            retainDisplayMetrics(m_displaySample,value);
            if(!enabled(Cpu))m_displaySample.remove("cpu");
            if(!enabled(Gpu))m_displaySample.remove("gpu");
            if(!enabled(Memory)){m_displaySample.remove("memory");m_displaySample.remove("memoryPercent");}
            if(value!=m_sample||m_displaySample!=previousDisplay){m_sample=value;emit sampleChanged();}
            // Clearing/reconfiguring from sampleChanged invalidates this completion.
            if(m_timer.isActive()&&revision==m_revision)emit sampleCompleted(value);
        }
        const bool queued=m_refreshQueued;m_refreshQueued=false;if(queued)refresh();
    });
    QPromise<QVariantMap> promise;watcher->setFuture(promise.future());
    const auto backend=m_backend;
    const auto sampler=m_sampler;
    const bool visible=!m_consumers.isEmpty();
    const bool cpu=visible&&enabled(Cpu),memory=(visible&&enabled(Memory))||m_background||!m_backgroundOwners.isEmpty(),gpu=visible&&enabled(Gpu);
    const bool system=!m_systemConsumers.isEmpty();
    m_pool.start(QRunnable::create([backend,sampler,cpu,memory,gpu,system,promise=std::move(promise)]() mutable {
        promise.start();auto result=sampler?sampler(cpu,memory,gpu):backend->sample(cpu,memory,gpu);
        if(system){const auto extra=backend->systemSample();for(auto it=extra.cbegin();it!=extra.cend();++it)result.insert(it.key(),it.value());}
        promise.addResult(result);promise.finish();
    }));
}
