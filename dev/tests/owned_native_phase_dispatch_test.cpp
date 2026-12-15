#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include <atomic>
#include <qt_windows.h>
#include <tlhelp32.h>
#include "runtime/file_operations.h"
#include "runtime/runtime_paths.h"
#include "generated_application_info.h"

namespace {
QtMessageHandler previousMessageHandler=nullptr;
QByteArray observedStage;
std::atomic_bool observedPhaseBegin{false},observedPhaseEnd{false};
std::atomic<quint64> observedOperation{0};
void phaseMessageHandler(QtMsgType type,const QMessageLogContext &context,const QString &message){
    const auto line=message.toUtf8();const auto phase=QByteArray("stage=")+observedStage;
    const auto operation=QByteArray("id=")+QByteArray::number(observedOperation.load())+' ';
    if(observedOperation.load()&&line.contains("native-file-operation-phase")&&line.contains(phase)&&line.contains(operation)){
        if(line.contains("state=begin"))observedPhaseBegin=true;
        if(line.contains("state=end"))observedPhaseEnd=true;
    }
    if(previousMessageHandler)previousMessageHandler(type,context,message);
}
struct Gate {
    QString prefix;HANDLE entered=nullptr,release=nullptr;
    Gate(){prefix=QStringLiteral("Local\\CRF-Phase-")+QUuid::createUuid().toString(QUuid::Id128);
        const auto a=prefix+QStringLiteral("-entered"),b=prefix+QStringLiteral("-release");
        entered=CreateEventW(nullptr,TRUE,FALSE,reinterpret_cast<LPCWSTR>(a.utf16()));
        release=CreateEventW(nullptr,TRUE,FALSE,reinterpret_cast<LPCWSTR>(b.utf16()));}
    ~Gate(){if(release)SetEvent(release);if(entered)CloseHandle(entered);if(release)CloseHandle(release);}
};
DWORD ownedChild(){
    const auto snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snapshot==INVALID_HANDLE_VALUE)return 0;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);DWORD result=0;
    const auto helper=QString::fromLatin1(ApplicationInfo::product)+QStringLiteral(".exe");
    if(Process32FirstW(snapshot,&entry))do{if(entry.th32ParentProcessID==GetCurrentProcessId()&&QString::fromWCharArray(entry.szExeFile).compare(helper,Qt::CaseInsensitive)==0){result=entry.th32ProcessID;break;}}while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);return result;
}
HWND conflictWindow(DWORD pid){
    struct Search{DWORD pid;HWND found=nullptr;} search{pid};
    EnumWindows([](HWND hwnd,LPARAM data)->BOOL{auto *search=reinterpret_cast<Search *>(data);DWORD owner=0;GetWindowThreadProcessId(hwnd,&owner);
        wchar_t cls[64]{};GetClassNameW(hwnd,cls,64);if(owner==search->pid&&IsWindowVisible(hwnd)&&wcscmp(cls,L"OperationStatusWindow")==0){search->found=hwnd;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&search));
    return search.found;
}
QStringList visibleOwnedWindows(DWORD pid){
    struct Search{DWORD pid;QStringList classes;} search{pid,{}};
    EnumWindows([](HWND hwnd,LPARAM data)->BOOL{auto *search=reinterpret_cast<Search *>(data);DWORD owner=0;GetWindowThreadProcessId(hwnd,&owner);
        if(owner==search->pid&&IsWindowVisible(hwnd)){wchar_t cls[96]{};GetClassNameW(hwnd,cls,96);search->classes.append(QString::fromWCharArray(cls));}return TRUE;},reinterpret_cast<LPARAM>(&search));
    return search.classes;
}
}

class OwnedNativePhaseDispatchTest final:public QObject {
    Q_OBJECT
private slots:
    void blockedNativePhaseDoesNotMultiplyOrBlockOtherTargets_data(){
        QTest::addColumn<QByteArray>("stage");
        QTest::newRow("source-item")<<QByteArray("source-item");
        QTest::newRow("attributes")<<QByteArray("attributes");
        QTest::newRow("perform")<<QByteArray("perform");
    }
    void blockedNativePhaseDoesNotMultiplyOrBlockOtherTargets(){
        QFETCH(QByteArray,stage);QTemporaryDir root,config;QVERIFY(root.isValid()&&config.isValid());
        const auto previous=RuntimePaths::applicationRoot();QVERIFY(RuntimePaths::initialize(config.path(),false));
        const auto paths=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QDir directory(root.path());
        QVERIFY(directory.mkdir("source"));QVERIFY(directory.mkdir("target"));QVERIFY(directory.mkdir("other"));
        const auto blocked=directory.filePath("source/blocked.bin"),independent=directory.filePath("source/independent.bin");
        const auto target=directory.filePath("target"),other=directory.filePath("other"),existing=directory.filePath("target/blocked.bin");
        const auto write=[](const QString &path,const QByteArray &bytes){QFile file(path);return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size();};
        const auto read=[](const QString &path){QFile file(path);return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();};
        QVERIFY(write(blocked,"replacement"));QVERIFY(write(independent,"independent"));QVERIFY(write(existing,"existing"));
        Gate gate;QVERIFY(gate.entered&&gate.release);qputenv("FRAME_OWNED_NATIVE_GATE",gate.prefix.toUtf8());qputenv("FRAME_OWNED_NATIVE_PHASE",stage);
        const auto environment=qScopeGuard([]{qunsetenv("FRAME_OWNED_NATIVE_GATE");qunsetenv("FRAME_OWNED_NATIVE_PHASE");});
        observedStage=stage;observedPhaseBegin=false;observedPhaseEnd=false;observedOperation=0;previousMessageHandler=qInstallMessageHandler(phaseMessageHandler);
        const auto logging=qScopeGuard([]{qInstallMessageHandler(previousMessageHandler);previousMessageHandler=nullptr;});
        auto *ops=FileOperations::instance();QSignalSpy results(ops,&FileOperations::finished),cancelled(ops,&FileOperations::transferCancelled);
        const auto sequence=GetClipboardSequenceNumber();const auto first=ops->transferClipboard({blocked},target,true);QVERIFY(first.id);QVERIFY(!first.duplicate);observedOperation=first.id;
        quint64 separate=0;const auto drain=qScopeGuard([&]{SetEvent(gate.release);ops->cancelTransfer(first.id);if(separate)ops->cancelTransfer(separate);
            QTest::qWaitFor([&]{return ops->pendingCount()==0;},15000);});
        QTRY_VERIFY_WITH_TIMEOUT(WaitForSingleObject(gate.entered,0)==WAIT_OBJECT_0,10000);const auto helper=ownedChild();QVERIFY(helper);
        QTRY_VERIFY_WITH_TIMEOUT(observedPhaseBegin.load(),5000);QVERIFY(!observedPhaseEnd.load());
        QTest::qWait(1200);qInfo()<<"owned-native-phase-visible-windows"<<stage<<visibleOwnedWindows(helper);
        for(int i=0;i<7;++i){QCOMPARE(GetClipboardSequenceNumber(),sequence);const auto repeated=ops->transferClipboard({blocked},target,true);QCOMPARE(repeated.id,first.id);QVERIFY(repeated.duplicate);}
        bool eventDelivered=false;QTimer::singleShot(0,this,[&]{eventDelivered=true;});QTRY_VERIFY_WITH_TIMEOUT(eventDelivered,1000);
        separate=ops->transfer({independent},other,true);QVERIFY(separate);QVERIFY(separate!=first.id);
        QTRY_COMPARE_WITH_TIMEOUT(read(directory.filePath("other/independent.bin")),QByteArray("independent"),15000);
        QCOMPARE(read(existing),QByteArray("existing"));SetEvent(gate.release);
        HWND conflict=nullptr;QTRY_VERIFY_WITH_TIMEOUT((conflict=conflictWindow(helper))!=nullptr,15000);
        QVERIFY(PostMessageW(conflict,WM_CLOSE,0,0));
        const auto firstTerminal=[&]{for(const auto &row:cancelled)if(row.first().toULongLong()==first.id)return true;
            for(const auto &row:results)if(row.first().toULongLong()==first.id)return true;return false;};
        QTRY_VERIFY_WITH_TIMEOUT(firstTerminal(),15000);
        QTRY_COMPARE_WITH_TIMEOUT(ops->pendingCount(),0,15000);QCOMPARE(read(existing),QByteArray("existing"));QVERIFY(QFile::exists(blocked));
        QTRY_VERIFY_WITH_TIMEOUT(observedPhaseEnd.load(),5000);
        int terminals=0;for(const auto &row:cancelled)if(row.first().toULongLong()==first.id)++terminals;
        for(const auto &row:results)if(row.first().toULongLong()==first.id)++terminals;QCOMPARE(terminals,1);
        QVERIFY2(!conflictWindow(helper),"The cancelled native conflict dialog must retire without queued copies reopening it");
    }
};
QTEST_MAIN(OwnedNativePhaseDispatchTest)
#include "owned_native_phase_dispatch_test.moc"
