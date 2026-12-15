#pragma once
#include <QVariantMap>
#include <QByteArray>

class ProcessStatsBackend final {
public:
    ProcessStatsBackend();
    ~ProcessStatsBackend();
    ProcessStatsBackend(const ProcessStatsBackend &)=delete;
    ProcessStatsBackend &operator=(const ProcessStatsBackend &)=delete;
    QVariantMap sample(bool cpu,bool memory,bool gpu);
    QVariantMap systemSample();
    void retireGpu();
private:
    double currentProcessCpuPercent();
    double currentProcessGpuPercent();
    quint64 m_lastCpuProcessTime100ns=0,m_lastCpuWallTime100ns=0,m_lastCpuProcessTicks=0;
    qint64 m_lastCpuWallMs=0;
    long m_cpuClockTicks=1;
    int m_cpuProcessorCount=1,m_totalMemoryMb=0;
    quintptr m_gpuQuery=0,m_gpuCounter=0;
    QByteArray m_gpuScratch;
    bool m_gpuPrimed=false;
    quint64 m_systemIdle=0,m_systemTotal=0;
    QString m_gpuStatus="disabled";
    quint32 m_gpuError=0;
};
