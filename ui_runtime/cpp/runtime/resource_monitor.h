#pragma once
#include <QObject>
#include <QTimer>
#include <QThreadPool>
#include <QVariantMap>
#include <QSet>
#include <memory>
#include <functional>
class ProcessStatsBackend;

class ResourceMonitor final : public QObject {
    Q_OBJECT
public:
    enum Option { Cpu,Memory,Gpu,MemoryPercent,OptionCount };
    static ResourceMonitor *instance();
    using Sampler=std::function<QVariantMap(bool,bool,bool)>;
    explicit ResourceMonitor(QObject *parent=nullptr,Sampler sampler={});
    ~ResourceMonitor() override;
    bool enabled(Option) const;
    void setEnabled(Option,bool);
    void setConsumerActive(QObject *,bool);
    void setSystemConsumerActive(QObject *,bool);
    void setBackgroundSampling(bool enabled);
    void setBackgroundSampling(QObject *owner,bool enabled);
    QVariantMap sample() const{return m_sample;}
    QVariantMap displaySample() const{return m_displaySample;}
    bool samplingActive() const{return m_timer.isActive();}
signals:
    void optionsChanged();
    void sampleChanged();
    void sampleCompleted(const QVariantMap &sample);
public slots:
    void refresh();
private:
    void updateActivity();
    bool m_options[OptionCount]={false,true,false,false};
    QTimer m_timer;
    QThreadPool m_pool;
    QSet<QObject *> m_consumers,m_registered;
    QSet<QObject *> m_systemConsumers,m_registeredSystem;
    std::shared_ptr<ProcessStatsBackend> m_backend;
    QVariantMap m_sample;
    QVariantMap m_displaySample;
    bool m_pending=false,m_refreshQueued=false;
    bool m_gpuSampling=false;
    quint64 m_revision=0;
    bool m_background=false;
    QSet<QObject *> m_backgroundOwners;
    QSet<QObject *> m_registeredBackground;
    Sampler m_sampler;
};
