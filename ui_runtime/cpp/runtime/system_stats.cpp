#include "process_stats_backend.h"
#include <QFile>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

QVariantMap ProcessStatsBackend::systemSample(){
    quint64 idle=0,total=0,memoryTotal=0,memoryAvailable=0;
#ifdef Q_OS_WIN
    FILETIME idleTime{},kernelTime{},userTime{};
    const auto ticks=[](FILETIME t){return (quint64(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    if(GetSystemTimes(&idleTime,&kernelTime,&userTime)){idle=ticks(idleTime);total=ticks(kernelTime)+ticks(userTime);}
    MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);
    if(GlobalMemoryStatusEx(&memory)){memoryTotal=memory.ullTotalPhys;memoryAvailable=memory.ullAvailPhys;}
#elif defined(Q_OS_LINUX)
    QFile stat(QStringLiteral("/proc/stat"));
    if(stat.open(QIODevice::ReadOnly)){
        const auto parts=stat.readLine(1024).simplified().split(' ');
        if(parts.size()>=5&&parts[0]=="cpu"){
            for(int i=1;i<qMin(parts.size(),qsizetype(9));++i)total+=parts[i].toULongLong();
            idle=parts[4].toULongLong()+(parts.size()>5?parts[5].toULongLong():0);
        }
    }
    QFile mem(QStringLiteral("/proc/meminfo"));
    if(mem.open(QIODevice::ReadOnly))while(true){
        const auto raw=mem.readLine(512);if(raw.isEmpty())break;
        const auto line=raw.simplified().split(' ');
        if(line.size()<2)continue;
        if(line[0]=="MemTotal:")memoryTotal=line[1].toULongLong()*1024;
        else if(line[0]=="MemAvailable:")memoryAvailable=line[1].toULongLong()*1024;
        if(memoryTotal&&memoryAvailable)break;
    }
#endif
    double cpu=-1;
    if(total>m_systemTotal&&idle>=m_systemIdle&&idle-m_systemIdle<=total-m_systemTotal&&m_systemTotal)
        cpu=100.*(1.-double(idle-m_systemIdle)/double(total-m_systemTotal));
    if(total){m_systemTotal=total;m_systemIdle=idle;}
    return {{"systemCpu",cpu},{"systemMemoryTotal",QVariant::fromValue(memoryTotal)},
            {"systemMemoryAvailable",QVariant::fromValue(memoryAvailable)}};
}
