#pragma once
#include <QObject>
#include <QVariantMap>
#include <QElapsedTimer>
#include <QSet>
#include <QHash>
#include <functional>
#include <QPointer>
class FramelessWindow;
class ResourceMonitor;
#ifdef Q_OS_LINUX
class LinuxAllocatorCompact;
#endif

class PerformancePolicy final : public QObject {
    Q_OBJECT
public:
    struct Backend {
        std::function<QVariantMap()> sample,system;
        std::function<QVariantMap(bool,bool)> release;
        std::function<void()> compact;
        std::function<int()> totalMemory;
#ifdef Q_OS_LINUX
        void (*nativeCompactOperation)()=nullptr;
#endif
    };
    explicit PerformancePolicy(QObject *parent=nullptr);
    PerformancePolicy(QObject *parent,Backend backend);
    ~PerformancePolicy() override;
    static PerformancePolicy *instance();
    bool unlocked() const{return m_unlocked;}
    enum class UnlockFailure { None, WrongPassword, PersistenceFailed };
    UnlockFailure unlockFailure() const{return m_unlockFailure;}
    bool unlock(const QString &password);
    bool lock();
    QString profile() const{return m_profile;}
    QString effectiveProfile() const;
    int thresholdMb() const{return effectiveProfile()=="low-memory"?30:50;}
    bool autoTrim() const{return m_auto;}
    bool diagnostics() const{return m_diagnostics;}
    bool systemNativeShadow() const{return m_systemNativeShadow;}
    bool setProfile(QString profile);
    bool setAutoTrim(bool enabled);
    bool setDiagnostics(bool enabled);
    bool setSystemNativeShadow(bool enabled);
    void start(ResourceMonitor *monitor=nullptr);
    void stop();
    void attachWindow(FramelessWindow *);
    void afterFrame(FramelessWindow *,const QString &reason);
    void setBusy(QObject *owner,bool busy);
    void request(const QString &reason,bool ordinary=true);
    void evaluate(const QVariantMap &sample,const QVariantMap &system,const QString &reason,qint64 nowMs);
    QVariantMap lastCheck() const{return m_lastCheck;}
signals:
    void changed();
protected:
    bool eventFilter(QObject *,QEvent *) override;
private:
    void observeSystem(const QVariantMap &system);
    void acceptSample(const QVariantMap &sample);
    void releaseResizeMemory(bool allocatorCompleted=false);
    void evaluateImpl(const QVariantMap &sample,const QVariantMap &system,const QString &reason,qint64 nowMs,bool allocatorCompleted);
    void queueCompletion();
    bool busy() const;
#ifdef Q_OS_LINUX
    bool startNativeAllocatorCompact(const QVariantMap &before,const QString &reason);
#endif
    Backend m_backend;
    QSet<QObject *> m_busy,m_registeredBusy;
    QHash<QObject *,QString> m_settling;
    QSet<QObject *> m_windows;
    QString m_profile,m_reason,m_key;
    bool m_unlocked=false,m_auto=true,m_diagnostics=false,m_systemNativeShadow=false,m_queued=false,m_ordinary=false,m_started=false;
    bool m_physicalPressure=false,m_commitPressure=false,m_pressurePending=false,m_baselinePending=false;
    qint64 m_lastAttempt=0,m_lastCleanAttempt=0,m_lastMonitor=0;
    double m_rearm=-1,m_cleanRearm=-1;
    QElapsedTimer m_clock;
    QVariantMap m_lastCheck;
    UnlockFailure m_unlockFailure=UnlockFailure::None;
    bool m_releaseSuppressed=false;
    bool m_stopped=false,m_automaticPending=false,m_resizePending=false;
    QPointer<ResourceMonitor> m_monitor;
    QVariantMap m_cachedSample;
    qint64 m_sampleAt=-1;
#ifdef Q_OS_LINUX
    LinuxAllocatorCompact *m_allocatorCompact=nullptr;
    bool m_nativeCompact=false,m_nativeRelease=false,m_allocatorCompleted=false,m_idleAllocatorPending=false;
    QVariantMap m_allocatorBefore,m_allocatorAfter;
    QString m_allocatorReason;
    quint64 m_allocatorDemand=0,m_allocatorStartedDemand=0;
    qint64 m_lastIdleAllocatorAttempt=0;
#endif
};
