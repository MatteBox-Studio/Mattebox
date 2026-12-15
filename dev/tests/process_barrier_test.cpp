#include <QtTest>
#include <QCoreApplication>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <chrono>
#include <cstdio>
#include "runtime/update/process_barrier.h"
#ifdef _WIN32
#include <windows.h>
#endif

namespace fs=std::filesystem;
class ProcessBarrierTest final : public QObject {
    Q_OBJECT
    fs::path native(const QString &value){return fs::u8path(value.toUtf8().constData());}
    bool ready(QProcess &child){
        child.start(QCoreApplication::applicationFilePath(),{"--barrier-child"});
        if(!child.waitForStarted(5000))return false;
        while(!child.canReadLine())if(!child.waitForReadyRead(5000))return false;
        return child.readLine().trimmed()=="READY";
    }
private slots:
    void verifiedHeadlessRuntimeCannotHoldReplacementOpen(){
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("runtime"));
        const auto binary=root.filePath("runtime/"+QFileInfo(QCoreApplication::applicationFilePath()).fileName());
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(),binary));QProcess child;
        auto environment=QProcessEnvironment::systemEnvironment();
        environment.insert("PATH",QFileInfo(QCoreApplication::applicationFilePath()).absolutePath()+';'+environment.value("PATH"));
        child.setProcessEnvironment(environment);
        child.start(binary,{"--barrier-child"});QVERIFY(child.waitForStarted(5000));
        while(!child.canReadLine())QVERIFY(child.waitForReadyRead(5000));QCOMPARE(child.readLine().trimmed(),QByteArray("READY"));
        std::string error;QVERIFY2(NativeUpdate::waitForRuntimeExit(native(root.path()),100,&error),error.c_str());
        QVERIFY(child.waitForFinished(5000));
    }
    void realExitDuringIdentityInspectionIsNotAnExecutableMismatch(){
        QStringList failures;
        for(int iteration=0;iteration<120;++iteration){
            QProcess child;QVERIFY(ready(child));std::string error;
            const auto birth=NativeUpdate::processBirth(std::uint64_t(child.processId()),&error);
            QVERIFY2(!birth.empty(),error.c_str());
            child.write("exit\n");QVERIFY(child.waitForBytesWritten(5000));
            const auto result=NativeUpdate::waitForOwnedProcess(std::uint64_t(child.processId()),birth,
                native(QCoreApplication::applicationFilePath()),5000,&error);
            QVERIFY(child.waitForFinished(5000));
            if(!result)failures<<QString::number(iteration)+": "+QString::fromStdString(error);
        }
        QVERIFY2(failures.isEmpty(),qPrintable(failures.join('\n')));
    }
    void liveForeignExecutableRemainsRejectedAndUntouched(){
        QProcess child;QVERIFY(ready(child));std::string error;
        const auto birth=NativeUpdate::processBirth(std::uint64_t(child.processId()),&error);
        QTemporaryFile unrelated;QVERIFY(unrelated.open());unrelated.write("not the child");unrelated.flush();
        QVERIFY(!NativeUpdate::waitForOwnedProcess(std::uint64_t(child.processId()),birth,native(unrelated.fileName()),50,&error));
        QVERIFY(error.find("executable mismatch")!=std::string::npos);
        QCOMPARE(child.state(),QProcess::Running);
        child.write("exit\n");QVERIFY(child.waitForFinished(5000));
    }
    void verifiedHeadlessUpdateParentCannotDeadlockReplacement(){
        QProcess child;QVERIFY(ready(child));std::string error;
        const auto birth=NativeUpdate::processBirth(std::uint64_t(child.processId()),&error);
        QVERIFY2(!birth.empty(),error.c_str());
        const auto elapsed=std::chrono::steady_clock::now();
        QVERIFY2(NativeUpdate::waitForUpdateParentExit(std::uint64_t(child.processId()),birth,
            native(QCoreApplication::applicationFilePath()),100,&error,{},[](std::string *){return true;}),error.c_str());
        QVERIFY(child.waitForFinished(5000));
        QVERIFY(std::chrono::steady_clock::now()-elapsed<std::chrono::seconds(5));
    }
    void nativeShadowCannotDeadlockAuthorizedReplacement(){
#ifdef _WIN32
        QProcess child;child.start(QCoreApplication::applicationFilePath(),{"--barrier-window-child","FramelessNativeShadowWindow"});
        QVERIFY(child.waitForStarted(5000));while(!child.canReadLine())QVERIFY(child.waitForReadyRead(5000));
        QCOMPARE(child.readLine().trimmed(),QByteArray("READY"));std::string error;
        const auto birth=NativeUpdate::processBirth(std::uint64_t(child.processId()),&error);QVERIFY(!birth.empty());
        QVERIFY2(NativeUpdate::waitForUpdateParentExit(std::uint64_t(child.processId()),birth,
            native(QCoreApplication::applicationFilePath()),50,&error,{},[](std::string *){return true;}),error.c_str());
        QVERIFY(child.waitForFinished(5000));
#endif
    }
    void nativeShadowWithoutAuthorizationCannotBeRetired(){
#ifdef _WIN32
        QProcess child;child.start(QCoreApplication::applicationFilePath(),{"--barrier-window-child","FramelessNativeShadowWindow"});
        QVERIFY(child.waitForStarted(5000));while(!child.canReadLine())QVERIFY(child.waitForReadyRead(5000));
        QCOMPARE(child.readLine().trimmed(),QByteArray("READY"));std::string error;
        const auto birth=NativeUpdate::processBirth(std::uint64_t(child.processId()),&error);QVERIFY(!birth.empty());
        QVERIFY(!NativeUpdate::waitForUpdateParentExit(std::uint64_t(child.processId()),birth,
            native(QCoreApplication::applicationFilePath()),50,&error));
        QCOMPARE(child.state(),QProcess::Running);child.write("exit\n");QVERIFY(child.waitForFinished(5000));
#endif
    }
    void interactiveWindowStillVetoesRetirement(){
#ifdef _WIN32
        QProcess child;child.start(QCoreApplication::applicationFilePath(),{"--barrier-window-child","CRoundedFrameBarrierInteractive"});
        QVERIFY(child.waitForStarted(5000));while(!child.canReadLine())QVERIFY(child.waitForReadyRead(5000));
        QCOMPARE(child.readLine().trimmed(),QByteArray("READY"));std::string error;
        const auto birth=NativeUpdate::processBirth(std::uint64_t(child.processId()),&error);QVERIFY(!birth.empty());
        QVERIFY(!NativeUpdate::waitForUpdateParentExit(std::uint64_t(child.processId()),birth,
            native(QCoreApplication::applicationFilePath()),50,&error,{},[](std::string *){return true;}));
        QVERIFY(QString::fromStdString(error).startsWith("Update parent still has an interactive window"));
        QCOMPARE(child.state(),QProcess::Running);child.write("exit\n");QVERIFY(child.waitForFinished(5000));
#endif
    }
};
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    if(app.arguments().contains("--barrier-child")){
        std::puts("READY");std::fflush(stdout);return std::getchar()==EOF?1:0;
    }
#ifdef _WIN32
    const auto windowIndex=app.arguments().indexOf("--barrier-window-child");
    if(windowIndex>=0&&windowIndex+1<app.arguments().size()){
        const auto className=app.arguments().at(windowIndex+1).toStdWString();
        WNDCLASSW type{};type.lpfnWndProc=DefWindowProcW;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=className.c_str();
        if(!RegisterClassW(&type)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return 2;
        const bool shadow=className==L"FramelessNativeShadowWindow";
        const auto window=CreateWindowExW(shadow?(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE):0,
            className.c_str(),L"barrier",shadow?(WS_POPUP|WS_DISABLED|WS_VISIBLE):(WS_OVERLAPPEDWINDOW|WS_VISIBLE),
            CW_USEDEFAULT,CW_USEDEFAULT,320,180,nullptr,nullptr,type.hInstance,nullptr);
        if(!window)return 3;std::puts("READY");std::fflush(stdout);
        while(true){
            if(WaitForSingleObject(GetStdHandle(STD_INPUT_HANDLE),0)==WAIT_OBJECT_0){char byte{};DWORD read=0;if(ReadFile(GetStdHandle(STD_INPUT_HANDLE),&byte,1,&read,nullptr)&&read)break;}
            MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
            Sleep(5);
        }
        DestroyWindow(window);return 0;
    }
#endif
    ProcessBarrierTest test;return QTest::qExec(&test,argc,argv);
}
#include "process_barrier_test.moc"
