#include <QtTest>
#include "runtime/process_stats_backend.h"
#include "runtime/resource_monitor.h"
#include <QSignalSpy>
#include <QSemaphore>
#include <QScopeGuard>
#include <atomic>
#include <cmath>

class GpuCounterTests final:public QObject {
    Q_OBJECT
private slots:
    void disabledCountersHaveNoNativeQueryOrScratch(){
        ProcessStatsBackend backend;const auto sample=backend.sample(false,false,false);
        QCOMPARE(sample.value("gpu").toDouble(),-1.);QCOMPARE(sample.value("gpuStatus").toString(),QString("disabled"));
        QVERIFY(!sample.value("gpuQueryActive").toBool());QCOMPARE(sample.value("gpuScratchBytes").toInt(),0);
    }
    void nativeProviderSeparatesWarmupReadinessAndRetirement(){
        ProcessStatsBackend backend;const auto first=backend.sample(false,false,true);
#ifdef Q_OS_WIN
        if(first.value("gpuStatus")!="warming"){
            qInfo()<<"native-gpu-provider"<<first;
            QSKIP("This driver does not expose a usable GPU Engine provider; failure remains unavailable");
        }
        QCOMPARE(first.value("gpu").toDouble(),-1.);QVERIFY(first.value("gpuQueryActive").toBool());
        QTest::qWait(120);const auto second=backend.sample(false,false,true);qInfo()<<"native-gpu-sample"<<second;
        const auto status=second.value("gpuStatus").toString();
        QVERIFY(status=="ready"||status=="idle");
        const double value=second.value("gpu").toDouble();
        if(status=="ready")QVERIFY(std::isfinite(value)&&value>=0&&value<=100);
        else QCOMPARE(value,0.);
        QVERIFY(second.value("gpuScratchBytes").toInt()<=4*1024*1024);
#else
        QCOMPARE(first.value("gpuStatus").toString(),QString("unsupported"));QCOMPARE(first.value("gpu").toDouble(),-1.);
#endif
        backend.retireGpu();const auto retired=backend.sample(false,false,false);
        QVERIFY(!retired.value("gpuQueryActive").toBool());QCOMPARE(retired.value("gpuScratchBytes").toInt(),0);
        const auto reentry=backend.sample(false,false,true);
#ifdef Q_OS_WIN
        QCOMPARE(reentry.value("gpuStatus").toString(),QString("warming"));
#else
        QCOMPARE(reentry.value("gpuStatus").toString(),QString("unsupported"));
#endif
    }
    void visibleGpuUsesTheExistingMonitorWorkerAndStopsOnHide(){
        ResourceMonitor monitor;monitor.setEnabled(ResourceMonitor::Cpu,false);monitor.setEnabled(ResourceMonitor::Memory,false);monitor.setEnabled(ResourceMonitor::Gpu,true);
        QObject consumer;QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        monitor.setConsumerActive(&consumer,true);QTRY_VERIFY(!completed.isEmpty());QVERIFY(monitor.sample().value("gpuEnabled").toBool());
        monitor.setConsumerActive(&consumer,false);QVERIFY(!monitor.samplingActive());QVERIFY(monitor.sample().isEmpty());
        monitor.setConsumerActive(&consumer,true);const int count=completed.count();monitor.refresh();QTRY_VERIFY(completed.count()>count);
        monitor.setEnabled(ResourceMonitor::Gpu,false);QVERIFY(!monitor.samplingActive());QVERIFY(monitor.sample().isEmpty());
    }
    void visibilityChangeReplacesInFlightBackgroundSample(){
        QSemaphore entered,release;std::atomic_int calls{0};
        ResourceMonitor monitor(nullptr,[&](bool cpu,bool memory,bool){
            if(++calls==1){entered.release();release.acquire();}
            return QVariantMap{{"cpuEnabled",cpu},{"memoryEnabled",memory},{"memory",memory?42.:-1.}};
        });
        const auto unblock=qScopeGuard([&]{release.release();});
        monitor.setEnabled(ResourceMonitor::Cpu,true);monitor.setEnabled(ResourceMonitor::Memory,true);
        QObject background,consumer;QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        monitor.setBackgroundSampling(&background,true);QVERIFY(entered.tryAcquire(1,5000));
        monitor.setConsumerActive(&consumer,true);release.release();
        QTRY_VERIFY_WITH_TIMEOUT(!completed.isEmpty(),5000);
        QVERIFY(monitor.sample().value("cpuEnabled").toBool());
        QCOMPARE(monitor.sample().value("memory").toDouble(),42.);
        QVERIFY(calls.load()>=2);
    }
    void displayMetricsSurvivePartialFailureAndVisibilityChanges(){
        std::atomic_int phase{0};
        ResourceMonitor monitor(nullptr,[&](bool,bool memory,bool){
            const int current=phase.load();
            if(current==1)return QVariantMap{{"cpu",7.},{"memory",-1.},{"memoryPercent",-1.}};
            return QVariantMap{{"cpu",3.},{"memory",memory?(current==0?42.:64.):-1.},
                               {"memoryPercent",memory?(current==0?.42:.64):-1.}};
        });
        const bool oldMemory=monitor.enabled(ResourceMonitor::Memory);
        const bool oldCpu=monitor.enabled(ResourceMonitor::Cpu);
        const auto restore=qScopeGuard([&]{
            monitor.setEnabled(ResourceMonitor::Memory,oldMemory);
            monitor.setEnabled(ResourceMonitor::Cpu,oldCpu);
        });
        monitor.setEnabled(ResourceMonitor::Memory,true);
        monitor.setEnabled(ResourceMonitor::Cpu,true);
        QObject first,second;QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        monitor.setConsumerActive(&first,true);
        QTRY_COMPARE(monitor.displaySample().value("memory").toDouble(),42.);
        phase=1;monitor.refresh();
        QTRY_COMPARE(monitor.sample().value("memory").toDouble(),-1.);
        QCOMPARE(completed.last().first().toMap().value("memory").toDouble(),-1.);
        QCOMPARE(monitor.displaySample().value("memory").toDouble(),42.);
        QCOMPARE(monitor.displaySample().value("memoryPercent").toDouble(),.42);
        QCOMPARE(monitor.displaySample().value("cpu").toDouble(),7.);
        monitor.setConsumerActive(&first,false);
        QVERIFY(!monitor.samplingActive());QVERIFY(monitor.sample().isEmpty());
        monitor.setConsumerActive(&second,true);
        QCOMPARE(monitor.displaySample().value("memory").toDouble(),42.);
        phase=2;monitor.refresh();
        QTRY_COMPARE(monitor.displaySample().value("memory").toDouble(),64.);
        monitor.setEnabled(ResourceMonitor::Memory,false);
        QVERIFY(!monitor.displaySample().contains("memory"));
        QVERIFY(!monitor.displaySample().contains("memoryPercent"));
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(GpuCounterTests)
#include "gpu_counter_test.moc"
