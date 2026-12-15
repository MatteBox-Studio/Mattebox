#include "runtime/imported/crash_diagnostics.h"
#include "runtime/runtime_health_monitor.h"
#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <csignal>
#include <exception>
#include <thread>
#include <atomic>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

class NativeDiagnosticsTests final:public QObject {
    Q_OBJECT
private slots:
    void realChildFaultPreservesNativeEvidence_data(){
        QTest::addColumn<QString>("mode");
        for(const auto *mode:{"normal","fault","terminate","snapshot"})QTest::newRow(mode)<<QString(mode);
#ifdef Q_OS_WIN
        for(int i=0;i<12;++i)QTest::newRow(qPrintable(QString("fail-fast-%1").arg(i)))<<QString("fail-fast");
#endif
    }
    void realChildFaultPreservesNativeEvidence(){
        QFETCH(QString,mode);QTemporaryDir directory;QVERIFY(directory.isValid());
        QProcess child;child.start(QCoreApplication::applicationFilePath(),{"--probe",mode,directory.path()});
        QVERIFY(child.waitForStarted());
        if(!child.waitForFinished(20000)){
            directory.setAutoRemove(false);
            qWarning()<<"Diagnostic child did not exit; evidence retained at"<<directory.path()<<"pid"<<child.processId();
            child.kill();child.waitForFinished();QFAIL("Owned diagnostic child timed out; preserved native evidence");
        }
        const bool fault=mode!="normal"&&mode!="snapshot";QCOMPARE(child.exitCode()==0,!fault);
        QByteArray log;
        const auto logs=QDir(directory.path()).entryList({"diagnostic-*.log"},QDir::Files);
        QVERIFY(!logs.isEmpty());
        for(const auto &name:logs){QFile file(directory.filePath(name));QVERIFY(file.open(QIODevice::ReadOnly));log+=file.readAll();}
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(([&]{QByteArray all;for(const auto &name:logs){QFile file(directory.filePath(name));if(file.open(QIODevice::ReadOnly))all+=file.readAll();}return all.contains("ui-process-exit");})(),10000);
        const auto dumps=QDir(directory.path()).entryList({"*.dmp"},QDir::Files);
        if(fault||mode=="snapshot"){
            QVERIFY2(!dumps.isEmpty(),log.constData());QFile dump(directory.filePath(dumps.first()));QVERIFY(dump.open(QIODevice::ReadOnly));
            QCOMPARE(dump.read(4),QByteArray("MDMP"));QVERIFY(dump.size()>1024);
        }else QVERIFY(dumps.isEmpty());
#else
        if(fault||mode=="snapshot"){QVERIFY2(log.contains("native-crash"),log.constData());
            if(mode!="terminate"){QVERIFY(log.contains("native-crash-registers"));QVERIFY(log.contains("native-crash-frames"));QVERIFY(log.contains("native-crash-maps"));}}
#endif
    }
    void stalledGuiEvidenceIsBoundedAndTheMonitorStopsWithoutWaitingForItsInterval(){
        std::atomic_int captures=0;QElapsedTimer elapsed;elapsed.start();
        {UiHealthMonitor monitor(nullptr,20,100,[&]{++captures;return true;});
            QTest::qSleep(300);QCOMPARE(captures.load(),1);QCoreApplication::processEvents();
            QTest::qWait(80);QTest::qSleep(250);QCOMPARE(captures.load(),2);
            QTest::qWait(80);QTest::qSleep(250);QCOMPARE(captures.load(),3);
            QTest::qWait(80);QTest::qSleep(250);QCOMPARE(captures.load(),3);}
        const auto before=elapsed.elapsed();{UiHealthMonitor monitor(nullptr,30000,60000,[]{return true;});}
        QVERIFY(elapsed.elapsed()-before<500);
    }
};

int main(int argc,char **argv){
    int code=0;if(NativeDiagnostics::runExitObserverIfRequested(&code))return code;
    if(argc==4&&std::string(argv[1])=="--probe"){
        const auto path=std::filesystem::u8path(argv[3]);
#ifdef Q_OS_WIN
        // Exercise the owner's policy, regardless of the runner's inherited mode.
        constexpr UINT callerMode=SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX;
        SetErrorMode(callerMode);
#endif
        NativeDiagnostics::install(path,"test-child");NativeDiagnostics::startExitObserver(path);
#ifdef Q_OS_WIN
        if((GetErrorMode()&(callerMode|SEM_NOGPFAULTERRORBOX))!=(callerMode|SEM_NOGPFAULTERRORBOX))return 4;
#endif
        NativeDiagnostics::appendRecord("probe","initialized");
        const std::string mode=argv[2];
        if(mode=="normal")return 0;
        if(mode=="snapshot"){
            const auto gui=NativeDiagnostics::currentThreadId();bool ok=false;
            std::thread worker([&]{ok=NativeDiagnostics::captureSnapshot(gui);});worker.join();return ok?0:2;
        }
        if(mode=="terminate")std::terminate();
#ifdef Q_OS_WIN
        if(mode=="fail-fast")RaiseFailFastException(nullptr,nullptr,0);
        RaiseException(EXCEPTION_ACCESS_VIOLATION,EXCEPTION_NONCONTINUABLE,0,nullptr);
#else
        std::raise(SIGSEGV);
#endif
        return 99;
    }
    QCoreApplication app(argc,argv);NativeDiagnosticsTests test;return QTest::qExec(&test,argc,argv);
}
#include "native_diagnostics_test.moc"
