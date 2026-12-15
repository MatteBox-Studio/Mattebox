#include "process_stats_backend.h"
#include <QDebug>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#endif

ProcessStatsBackend::~ProcessStatsBackend(){retireGpu();}
void ProcessStatsBackend::retireGpu(){
#ifdef Q_OS_WIN
    if(m_gpuQuery)PdhCloseQuery(reinterpret_cast<PDH_HQUERY>(m_gpuQuery));
#endif
    m_gpuQuery=0;m_gpuCounter=0;m_gpuPrimed=false;m_gpuScratch=QByteArray();m_gpuStatus="disabled";m_gpuError=0;
}
double ProcessStatsBackend::currentProcessGpuPercent(){
#ifdef Q_OS_WIN
    const auto failure=[this](const char *stage,PDH_STATUS code){
        if(m_gpuStatus!=stage||m_gpuError!=quint32(code))qInfo().nospace()<<"gpu-counter stage="<<stage<<" native_status=0x"<<Qt::hex<<quint32(code);
        m_gpuStatus=stage;m_gpuError=quint32(code);return -1.;
    };
    if(!m_gpuQuery){
        PDH_HQUERY query=nullptr;PDH_HCOUNTER counter=nullptr;
        auto code=PdhOpenQueryW(nullptr,0,&query);
        if(code!=ERROR_SUCCESS)return failure("query-unavailable",code);
        code=PdhAddEnglishCounterW(query,L"\\GPU Engine(*)\\Utilization Percentage",0,&counter);
        if(code!=ERROR_SUCCESS){PdhCloseQuery(query);return failure("provider-unavailable",code);}
        m_gpuQuery=reinterpret_cast<quintptr>(query);m_gpuCounter=reinterpret_cast<quintptr>(counter);
    }
    const auto query=reinterpret_cast<PDH_HQUERY>(m_gpuQuery);
    const auto counter=reinterpret_cast<PDH_HCOUNTER>(m_gpuCounter);
    auto code=PdhCollectQueryData(query);
    if(code!=ERROR_SUCCESS)return failure("collect-unavailable",code);
    if(!m_gpuPrimed){m_gpuPrimed=true;m_gpuStatus="warming";m_gpuError=0;return -1.;}
    DWORD bytes=0,count=0;
    code=PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&bytes,&count,nullptr);
    // GPU Engine instances are demand-created. A process with no active engine
    // can legitimately have no instance, and some drivers report INVALID_DATA
    // until their first engine instance exists. Both mean measured idle, not an
    // unavailable provider; keep the query alive for later active samples.
    if(code==PDH_CSTATUS_NO_INSTANCE||code==PDH_CSTATUS_INVALID_DATA){
        m_gpuScratch.clear();m_gpuStatus="idle";m_gpuError=0;return 0.;
    }
    if(code!=PDH_MORE_DATA)return failure("format-unavailable",code);
    constexpr DWORD limit=4*1024*1024;
    for(int attempt=0;attempt<2;++attempt){
        if(bytes<sizeof(PDH_FMT_COUNTERVALUE_ITEM_W)||bytes>limit){m_gpuScratch=QByteArray();return failure("capacity-unavailable",PDH_MEMORY_ALLOCATION_FAILURE);}
        m_gpuScratch.resize(int(bytes));DWORD available=DWORD(m_gpuScratch.size());
        auto *items=reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(m_gpuScratch.data());
        code=PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&available,&count,items);
        if(code==PDH_MORE_DATA){bytes=available;continue;}
        if(code!=ERROR_SUCCESS)return failure("format-unavailable",code);
        if(count>DWORD(m_gpuScratch.size()/sizeof(*items)))return failure("capacity-unavailable",PDH_INVALID_DATA);
        const auto prefix=QString("pid_%1_").arg(GetCurrentProcessId());double busiest=0.;bool valid=false;int matched=0;
        for(DWORD i=0;i<count;++i){
            const auto status=items[i].FmtValue.CStatus;
            if(status!=PDH_CSTATUS_VALID_DATA&&status!=PDH_CSTATUS_NEW_DATA)continue;
            const double value=items[i].FmtValue.doubleValue;if(!std::isfinite(value)||value<0)continue;
            valid=true;
            if(items[i].szName&&QString::fromWCharArray(items[i].szName).startsWith(prefix,Qt::CaseInsensitive)){
                ++matched;busiest=qMax(busiest,value);
            }
        }
        if(!valid)return failure("sample-unavailable",PDH_INVALID_DATA);
        if(!matched){m_gpuStatus="idle";m_gpuError=0;return 0.;}
        m_gpuStatus="ready";m_gpuError=0;return qBound(0.,busiest,100.);
    }
    return failure("format-unavailable",PDH_MORE_DATA);
#else
    m_gpuStatus="unsupported";return -1.;
#endif
}
