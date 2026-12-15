#pragma once

// Compiled only in an explicitly requested benchmark build. Normal binaries
// contain no profile state, timing, branches, or retained data.
#ifdef FRAME_FIRST_SCREEN_PROFILE
#include <QElapsedTimer>
#include <QVector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <time.h>
#endif

namespace FirstScreenProfile {
enum class Kind { Ready, Signal, Coalesced, Followup, Queue, State, Capture, Encode, Serialize, Compress, Suppressed, Count };
struct Sample { Kind kind; quint64 epoch; qint64 ns; qint64 cpuNs; qint64 bytes; };
inline thread_local bool enabled=false;
inline thread_local bool abCounting=false, suppressActiveCapture=false;
inline thread_local quint64 abCounts[static_cast<int>(Kind::Count)]{};
inline void resetAb(){for(auto &count:abCounts)count=0;}
inline thread_local QVector<Sample> samples;
inline thread_local bool overflow=false;
inline thread_local quint64 epoch=0;
inline void reset(){samples.clear();overflow=false;epoch=0;}
inline qint64 threadCpuNs(){
#ifdef Q_OS_WIN
    FILETIME created{},exited{},kernel{},user{};if(!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user))return -1;
    const auto ticks=[](const FILETIME &time){return (quint64(time.dwHighDateTime)<<32)|time.dwLowDateTime;};return qint64((ticks(kernel)+ticks(user))*100);
#else
    timespec value{};if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&value)!=0)return -1;return qint64(value.tv_sec)*1000000000LL+value.tv_nsec;
#endif
}
inline void mark(Kind kind,qint64 ns=0,qint64 cpuNs=0,qint64 bytes=0){if(abCounting)++abCounts[static_cast<int>(kind)];if(!enabled)return;if(kind==Kind::Ready)++epoch;if(samples.size()<100000)samples.append({kind,epoch,ns,cpuNs,bytes});else overflow=true;}
class Scope final {
public:
    explicit Scope(Kind kind):m_kind(kind),m_enabled(enabled){if(m_enabled){m_cpu=threadCpuNs();m_clock.start();}}
    ~Scope(){if(m_enabled){const auto ns=m_clock.nsecsElapsed(),cpu=threadCpuNs();mark(m_kind,ns,cpu>=0&&m_cpu>=0?cpu-m_cpu:-1,m_bytes);}else if(abCounting)mark(m_kind);}
    void setBytes(qint64 bytes){m_bytes=bytes;}
private:
    Kind m_kind;bool m_enabled;QElapsedTimer m_clock;qint64 m_bytes=0,m_cpu=0;
};
}
#define FRAME_SCREEN_SCOPE(name,kind) FirstScreenProfile::Scope name{FirstScreenProfile::Kind::kind}
#define FRAME_SCREEN_MARK(kind) FirstScreenProfile::mark(FirstScreenProfile::Kind::kind)
#define FRAME_SCREEN_SIZE(name,bytes) name.setBytes(bytes)
#define FRAME_SCREEN_INLINE static inline
#else
#define FRAME_SCREEN_SCOPE(name,kind) do {} while(false)
#define FRAME_SCREEN_MARK(kind) do {} while(false)
#define FRAME_SCREEN_SIZE(name,bytes) do {} while(false)
#define FRAME_SCREEN_INLINE inline
#endif
