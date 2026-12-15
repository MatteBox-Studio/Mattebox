#include "runtime/file_locations.h"
#include "runtime/file_directory_snapshot.h"
#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QProcess>
#include <QSet>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QWidget>
#include <atomic>
#include <thread>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include "runtime/native_file_operations.h"
#include "runtime/linux_desktop_transfer.h"
#include "runtime/native_file_operation_host.h"
#include "runtime/native_file_move_proof.h"
#include "runtime/native_file_operation_status.h"
#include "runtime/file_operations.h"

class NativeFileOperationsTests final:public QObject {
    Q_OBJECT
    static bool write(const QString &path,const QByteArray &bytes){QFile file(path);return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size();}
    static QByteArray read(const QString &path){QFile file(path);return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();}
    static NativeFileOperations::Request request(const QStringList &sources,const QString &directory,bool copy=true){return {sources,directory,copy,false,false,0};}
    static QStringList entries(const QString &directory){return QDir(directory).entryList(QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot,QDir::Name);}
#ifdef Q_OS_WIN
    static bool ownedBy(HWND window,HWND owner){for(auto current=window;current;current=GetWindow(current,GW_OWNER))if(current==owner)return true;return false;}
    static QSet<quintptr> nativeWindows(){QSet<quintptr> result;EnumWindows([](HWND window,LPARAM data)->BOOL{
        DWORD pid=0;GetWindowThreadProcessId(window,&pid);if(pid!=GetCurrentProcessId())return TRUE;
        wchar_t type[128]{};GetClassNameW(window,type,128);const auto name=QString::fromWCharArray(type);
        if(name=="#32770"||name=="OperationStatusWindow")reinterpret_cast<QSet<quintptr> *>(data)->insert(reinterpret_cast<quintptr>(window));return TRUE;
    },reinterpret_cast<LPARAM>(&result));return result;}
#endif
private slots:
    void linuxDesktopFactsPreserveWindowAdmission(){
        using namespace LinuxDesktopEnvironment;
        for(const QString desktop:{QString(),QString("GNOME"),QString("X-Cinnamon:GNOME"),QString("KDE"),QString("plasma"),QString("XFCE"),QString("MATE"),QString("unknown")}){
            for(const QString extra:{QString(),QString("sway;custom,third|fourth")}){
                const Facts facts{{desktop,"", "", "custom"}};const auto joined=facts.joined();bool old=false;
                QStringList terms{"gnome","xfce","kde","plasma","cinnamon","mate"};auto addition=extra.toLower();addition.replace(';',' ');addition.replace(',',' ');addition.replace('|',' ');terms.append(addition.split(' ',Qt::SkipEmptyParts));
                for(const auto &term:terms)old|=joined.contains(term);QCOMPARE(facts.supportsCustomChrome(extra),old);
            }
        }
        QVERIFY((Facts{{"X-Cinnamon:GNOME"}}).family()==Family::Cinnamon);
        QVERIFY((Facts{{"ubuntu:GNOME"}}).family()==Family::Gnome);
        QVERIFY((Facts{{"XFCE"}}).family()==Family::Xfce);
        QVERIFY((Facts{{"KDE"}}).family()==Family::Kde);
    }
    void linuxTransferUsesSelectedDesktopInterface(){
        using namespace LinuxDesktopEnvironment;using namespace LinuxDesktopTransfer;
        const QStringList sources{"/tmp/a b","/tmp/quote'file"};
        const auto thunar=endpoint(Family::Xfce);const auto x=arguments(thunar,true,sources,"/tmp/to folder",":0","session");
        QCOMPARE(x.value(3),QString("org.xfce.FileManager"));QCOMPARE(x.value(5),QString("/org/xfce/FileManager"));
        QCOMPARE(x.value(7),QString("org.xfce.FileManager.CopyInto"));QCOMPARE(x.size(),13);QVERIFY(x.value(9).contains("a%20b"));
        const auto n=arguments(endpoint(Family::Cinnamon),false,sources,"/tmp/to folder",{},{});
        QCOMPARE(n.value(3),QString("org.Nemo"));QCOMPARE(n.value(5),QString("/org/Nemo"));QCOMPARE(n.value(7),QString("org.Nemo.FileOperations.MoveURIs"));QCOMPARE(n.size(),10);
        QVERIFY(endpoint(Family::Gnome).service.isEmpty());QVERIFY(endpoint(Family::Kde).service.isEmpty());QVERIFY(endpoint(Family::Unknown).service.isEmpty());
        const auto kio=kioArguments(false,sources,"/tmp/to folder");QCOMPARE(kio.value(0),QString("--interactive"));QCOMPARE(kio.value(1),QString("move"));
        QCOMPARE(kio.size(),5);QVERIFY(kio.value(2).contains("a%20b"));QVERIFY(kio.last().contains("to%20folder"));
        QVERIFY(kioOutcome(false)==KioOutcome::NotStarted);QVERIFY(kioOutcome(true)==KioOutcome::Unknown);
    }
    void linuxNativeHandoffDoesNotClaimCompletion(){
#ifndef Q_OS_LINUX
        QSKIP("Linux native desktop operation");
#else
        if(LinuxDesktopEnvironment::current().family()!=LinuxDesktopEnvironment::Family::Xfce)QSKIP("Requires an active XFCE session");
        QProcess names;names.start("gdbus",{"call","--session","--dest","org.freedesktop.DBus","--object-path","/org/freedesktop/DBus","--method","org.freedesktop.DBus.ListNames"});
        if(!names.waitForFinished(3000)||names.exitCode()!=0||!names.readAllStandardOutput().contains("'org.xfce.FileManager'"))QSKIP("No active Thunar D-Bus service");
        QTemporaryDir source,destination;const auto path=source.filePath("entry.txt");QVERIFY(write(path,"owned"));
        auto *operations=FileOperations::instance();QSignalSpy handedOff(operations,&FileOperations::transferHandedOff),finished(operations,&FileOperations::finished);
        const auto id=operations->transfer({path},destination.path(),true);QVERIFY(id);
        QTRY_COMPARE_WITH_TIMEOUT(handedOff.count(),1,15000);QCOMPARE(handedOff.first().at(0).toULongLong(),id);QCOMPARE(finished.count(),0);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(destination.filePath("entry.txt")),15000);
        QCOMPARE(finished.count(),0);
#endif
    }
    void linuxGnomeDoesNotUsePrivateNativeTransfer(){
#ifndef Q_OS_LINUX
        QSKIP("Linux desktop operation");
#else
        const auto old=qgetenv("XDG_CURRENT_DESKTOP");const bool had=qEnvironmentVariableIsSet("XDG_CURRENT_DESKTOP");
        const auto restore=qScopeGuard([&]{if(had)qputenv("XDG_CURRENT_DESKTOP",old);else qunsetenv("XDG_CURRENT_DESKTOP");});
        qputenv("XDG_CURRENT_DESKTOP","GNOME");QTemporaryDir source,destination;QVERIFY(source.isValid()&&destination.isValid());
        const auto path=source.filePath("entry");QVERIFY(write(path,"owned"));
        const auto result=NativeFileOperations::transfer(request({path},destination.path()));
        QVERIFY(result.error==std::make_error_code(std::errc::operation_not_supported));QVERIFY(!result.handedOff);QCOMPARE(result.completed,0);
        QVERIFY(!QFileInfo::exists(destination.filePath("entry")));
#endif
    }
    void linuxKioUnknownOutcomesAreSilentAndStartFailureIsReported(){
#ifndef Q_OS_LINUX
        QSKIP("Linux KIO process contract");
#else
        QTemporaryDir root;QVERIFY(root.isValid());const auto executable=root.filePath("kioclient6");
        const auto oldPath=qgetenv("PATH"),oldDesktop=qgetenv("XDG_CURRENT_DESKTOP");
        const bool hadPath=qEnvironmentVariableIsSet("PATH"),hadDesktop=qEnvironmentVariableIsSet("XDG_CURRENT_DESKTOP");
        const auto restore=qScopeGuard([&]{if(hadPath)qputenv("PATH",oldPath);else qunsetenv("PATH");if(hadDesktop)qputenv("XDG_CURRENT_DESKTOP",oldDesktop);else qunsetenv("XDG_CURRENT_DESKTOP");});
        qputenv("PATH",root.path().toUtf8());qputenv("XDG_CURRENT_DESKTOP","KDE");
        const auto source=root.filePath("source");QVERIFY(write(source,"owned"));QVERIFY(QDir(root.path()).mkdir("destination"));
        auto *operations=FileOperations::instance();QSignalSpy handedOff(operations,&FileOperations::transferHandedOff),finished(operations,&FileOperations::finished);
        for(int code:{0,1}){
            QVERIFY(write(executable,QByteArray("#!/bin/sh\nexit ")+QByteArray::number(code)+"\n"));
            QVERIFY(QFile::setPermissions(executable,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
            const auto id=operations->transfer({source},root.filePath("destination"),true);QVERIFY(id);
            QTRY_COMPARE_WITH_TIMEOUT(handedOff.count(),code+1,15000);QCOMPARE(handedOff.last().at(0).toULongLong(),id);QCOMPARE(finished.count(),0);
        }
        QVERIFY(QFile::remove(executable));const auto id=operations->transfer({source},root.filePath("destination"),true);QVERIFY(id);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(),1,15000);QCOMPARE(finished.first().at(0).toULongLong(),id);QVERIFY(!finished.first().at(1).toBool());
        QCOMPARE(handedOff.count(),2);
#endif
    }
    void nativeCancelStatusesStopFurtherCallbacks(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell cancellation status");
#else
        using namespace NativeFileOperations::Status;
        QVERIFY(userCancelled(COPYENGINE_E_USER_CANCELLED));QVERIFY(userCancelled(HRESULT_FROM_WIN32(ERROR_CANCELLED)));
        QVERIFY(userCancelled(HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED)));QVERIFY(userCancelled(E_ABORT));
        QVERIFY(!userCancelled(COPYENGINE_E_CANCELLED));QVERIFY(!userCancelled(COPYENGINE_E_REQUIRES_ELEVATION));
        QCOMPARE(callbackResult(COPYENGINE_E_USER_CANCELLED),COPYENGINE_E_USER_CANCELLED);
        QCOMPARE(callbackResult(HRESULT_FROM_WIN32(ERROR_CANCELLED)),HRESULT_FROM_WIN32(ERROR_CANCELLED));
        QCOMPARE(callbackResult(HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED)),HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED));
        QCOMPARE(callbackResult(E_ABORT),E_ABORT);QCOMPARE(callbackResult(COPYENGINE_E_CANCELLED),COPYENGINE_E_CANCELLED);
        QCOMPARE(callbackResult(COPYENGINE_E_REQUIRES_ELEVATION),S_OK);QCOMPARE(callbackResult(E_ACCESSDENIED),S_OK);
        QCOMPARE(operationStatus(S_OK,E_FAIL),E_FAIL);QCOMPARE(operationStatus(E_ACCESSDENIED,E_FAIL),E_ACCESSDENIED);
        QCOMPARE(operationStatus(S_OK,S_OK),S_OK);
        QVERIFY(canReconcileElevation(S_OK,COPYENGINE_E_REQUIRES_ELEVATION,false,false));
        QVERIFY(!canReconcileElevation(E_ACCESSDENIED,COPYENGINE_E_REQUIRES_ELEVATION,false,false));
        QVERIFY(!canReconcileElevation(S_OK,COPYENGINE_E_REQUIRES_ELEVATION,true,false));
        QVERIFY(!canReconcileElevation(S_OK,COPYENGINE_E_REQUIRES_ELEVATION,false,true));
        QVERIFY(acceptDirectoryReceipt(S_OK,S_OK,false,false,false));
        QVERIFY(!acceptDirectoryReceipt(S_OK,COPYENGINE_E_REQUIRES_ELEVATION,false,false,false));
        QVERIFY(acceptDirectoryReceipt(S_OK,COPYENGINE_E_REQUIRES_ELEVATION,false,false,true));
        QVERIFY(!acceptDirectoryReceipt(S_OK,COPYENGINE_E_USER_CANCELLED,false,true,true));
        QVERIFY(!acceptDirectoryReceipt(E_ACCESSDENIED,COPYENGINE_E_REQUIRES_ELEVATION,false,false,true));
#endif
    }
    void transfersCountCanonicalRootsAndCoveredDescendants_data(){
        QTest::addColumn<bool>("copying");QTest::newRow("copy")<<true;QTest::newRow("move")<<false;
    }
    void transfersCountCanonicalRootsAndCoveredDescendants(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell receipt roots; Linux desktop service has separate acceptance");
#else
        QFETCH(bool,copying);QTemporaryDir source,target;
        QVERIFY(QDir(source.path()).mkpath("folder/deep"));
        const auto folder=source.filePath("folder"),child=source.filePath("folder/deep/child.txt"),file=source.filePath("one.txt");
        QVERIFY(write(child,"child")&&write(file,"one"));
        const auto result=NativeFileOperations::transfer(request({child,folder,file,source.filePath("./folder")},target.path(),copying));
        QVERIFY2(result.ok(),result.error.message().c_str());QCOMPARE(result.completed,2);
        QCOMPARE(read(target.filePath("folder/deep/child.txt")),QByteArray("child"));
        QVERIFY(!QFileInfo::exists(target.filePath("child.txt")));
        QCOMPARE(QFileInfo::exists(folder),copying);
#endif
    }
    void deletionCountsCanonicalRootsAndCoveredDescendants_data(){
        QTest::addColumn<bool>("nested");QTest::newRow("duplicate")<<false;QTest::newRow("nested-and-duplicate")<<true;
    }
    void deletionCountsCanonicalRootsAndCoveredDescendants(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell deletion receipt contract");
#else
        QFETCH(bool,nested);QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("folder"));
        const auto file=root.filePath("one.txt"),child=root.filePath("folder/child.txt");QVERIFY(write(file,"owned")&&write(child,"child"));
        auto operation=request(nested?QStringList{child,root.filePath("folder"),file,root.filePath("./folder")}:QStringList{file,file},{});
        operation.action=NativeFileOperations::Action::Delete;operation.confirmedDeletion=true;
        const auto result=NativeFileOperations::transfer(operation);QVERIFY2(result.ok(),result.error.message().c_str());
        QCOMPARE(result.completed,nested?2:1);QVERIFY(!QFileInfo::exists(file));if(nested)QVERIFY(!QFileInfo::exists(child));
#endif
    }
    void failedDeletionDoesNotClaimThatRemainingRootsWereRemoved(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell deletion receipt contract");
#else
        QTemporaryDir root;const auto kept=root.filePath("kept.txt");QVERIFY(write(kept,"owned"));
        const auto native=QDir::toNativeSeparators(kept);const auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);const auto close=qScopeGuard([&]{CloseHandle(handle);});
        auto operation=request({kept},{});operation.action=NativeFileOperations::Action::Delete;operation.confirmedDeletion=true;
        const auto result=NativeFileOperations::transfer(operation);QVERIFY(!result.ok());QVERIFY(QFileInfo::exists(kept));QCOMPARE(result.completed,0);
#endif
    }
    void lockedItemReceiptsSurviveTheHostBoundary_data(){
        QTest::addColumn<bool>("hosted");QTest::newRow("direct")<<false;QTest::newRow("hosted")<<true;
    }
    void lockedItemReceiptsSurviveTheHostBoundary(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell item failure receipts");
#else
        QFETCH(bool,hosted);QTemporaryDir root;const auto kept=root.filePath("z-locked.txt"),other=root.filePath("a-other.txt");
        QVERIFY(write(kept,"locked")&&write(other,"other"));const auto native=QDir::toNativeSeparators(kept);
        const auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);const auto close=qScopeGuard([&]{CloseHandle(handle);});
        auto operation=request({other,kept},{});operation.action=NativeFileOperations::Action::Delete;operation.confirmedDeletion=true;
        const auto result=hosted?NativeFileOperationHost::transfer(operation):NativeFileOperations::transfer(operation);
        QVERIFY(!result.ok());QVERIFY(QFileInfo::exists(kept));QVERIFY(!result.failures.isEmpty());QVERIFY(!result.failuresTruncated);
        const auto failure=result.failures.first();QCOMPARE(QDir::cleanPath(failure.path).compare(QDir::cleanPath(kept),Qt::CaseInsensitive),0);
        QVERIFY(failure.nativeStatus==int(COPYENGINE_E_SHARING_VIOLATION_SRC)||failure.nativeStatus==int(HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION))||failure.nativeStatus==int(HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION)));
        for(const auto &completed:result.completedRoots){QVERIFY(completed.compare(kept,Qt::CaseInsensitive)!=0);QVERIFY(!QFileInfo::exists(completed));}
#endif
    }
    void incompleteDirectoryReceiptNeverClaimsTheRoot(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell partial directory receipts");
#else
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("folder"));const auto folder=root.filePath("folder"),kept=folder+"/z-locked.txt";
        QVERIFY(write(folder+"/a-other.txt","other")&&write(kept,"locked"));const auto native=QDir::toNativeSeparators(kept);
        const auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);const auto close=qScopeGuard([&]{CloseHandle(handle);});
        auto operation=request({folder},{});operation.action=NativeFileOperations::Action::Delete;operation.confirmedDeletion=true;
        const auto result=NativeFileOperationHost::transfer(operation);QVERIFY(!result.ok());QVERIFY(QFileInfo::exists(kept));
        QVERIFY(!result.failures.isEmpty());QVERIFY(result.completedRoots.isEmpty());QCOMPARE(result.completed,0);
        QVERIFY(std::any_of(result.failures.cbegin(),result.failures.cend(),[&](const auto &failure){return QDir::cleanPath(failure.path).compare(QDir::cleanPath(kept),Qt::CaseInsensitive)==0;}));
#endif
    }
    void forceRetryRejectsAReplacedSource(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell sharing failures and stable file IDs");
#else
        QTemporaryDir root;const auto path=root.filePath("locked.txt");QVERIFY(write(path,"before"));
        const auto native=QDir::toNativeSeparators(path);
        auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);const auto unlock=qScopeGuard([&]{if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);});
        const auto interactive=qApp->property("nativeFileOperationInteractive");qApp->setProperty("nativeFileOperationInteractive",false);
        const auto restore=qScopeGuard([&]{qApp->setProperty("nativeFileOperationInteractive",interactive);});
        QObject requester;auto *service=FileOperations::instance();QSignalSpy failures(service,&FileOperations::nativeFailure);
        QSignalSpy rejected(service,&FileOperations::nativeFailureRetryRejected);QSignalSpy started(service,&FileOperations::nativeFailureRetryStarted);
        const auto id=service->removePermanently({path},&requester,true);QVERIFY(id);
        QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(),15000);
        const auto receipt=failures.last().at(2).toMap();QVERIFY(receipt.value("retrySafe").toBool());
        QVERIFY(receipt.value("sourceIdentity").toByteArray().startsWith("w128"));QCOMPARE(receipt.value("failedPath").toString(),path);
        CloseHandle(handle);handle=INVALID_HANDLE_VALUE;QVERIFY(QFile::remove(path));QVERIFY(write(path,"replacement"));
        QVERIFY(service->retryNativeFailure(id));QTRY_VERIFY_WITH_TIMEOUT(!rejected.isEmpty(),15000);
        QVERIFY(started.isEmpty());QCOMPARE(read(path),QByteArray("replacement"));QVERIFY(!service->retryNativeFailure(id));
#endif
    }
    void forceRetryAfterUnlockRunsOnceAndOwnerDestructionCancels(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell sharing failures and stable file IDs");
#else
        QTemporaryDir root;const auto path=root.filePath("locked.txt");QVERIFY(write(path,"before"));
        const auto native=QDir::toNativeSeparators(path);
        auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);const auto unlock=qScopeGuard([&]{if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);});
        const auto interactive=qApp->property("nativeFileOperationInteractive");qApp->setProperty("nativeFileOperationInteractive",false);
        const auto restore=qScopeGuard([&]{qApp->setProperty("nativeFileOperationInteractive",interactive);});
        auto *service=FileOperations::instance();QSignalSpy failures(service,&FileOperations::nativeFailure),finished(service,&FileOperations::finished);
        QSignalSpy rejected(service,&FileOperations::nativeFailureRetryRejected),started(service,&FileOperations::nativeFailureRetryStarted);
        auto requester=std::make_unique<QObject>();const auto cancelled=service->removePermanently({path},requester.get(),true);QVERIFY(cancelled);
        QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(),15000);QVERIFY(failures.last().at(2).toMap().value("retrySafe").toBool());
        requester.reset();QVERIFY(!service->retryNativeFailure(cancelled));QVERIFY(QFileInfo::exists(path));
        QObject second;const auto id=service->removePermanently({path},&second,true);QVERIFY(id);
        QTRY_VERIFY_WITH_TIMEOUT(failures.size()>=2,15000);QVERIFY(failures.last().at(2).toMap().value("retrySafe").toBool());
        CloseHandle(handle);handle=INVALID_HANDLE_VALUE;const auto before=finished.size();
        QVERIFY(service->retryNativeFailure(id));QVERIFY(!service->retryNativeFailure(id));
        QTRY_VERIFY_WITH_TIMEOUT(!started.isEmpty(),15000);QTRY_VERIFY_WITH_TIMEOUT(finished.size()>before,15000);
        QVERIFY(rejected.isEmpty());QVERIFY(finished.last().at(1).toBool());QVERIFY(!QFileInfo::exists(path));
#endif
    }
    void forceBatchRetryDoesNotRepeatCompletedRoots(){
#ifndef Q_OS_WIN
        QSKIP("Windows batch sharing failures and stable file IDs");
#else
        QTemporaryDir root;const auto done=root.filePath("a-done.txt"),locked=root.filePath("z-locked.txt");
        QVERIFY(write(done,"original")&&write(locked,"locked"));const auto native=QDir::toNativeSeparators(locked);
        auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);const auto unlock=qScopeGuard([&]{if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);});
        const auto interactive=qApp->property("nativeFileOperationInteractive");qApp->setProperty("nativeFileOperationInteractive",false);
        const auto restore=qScopeGuard([&]{qApp->setProperty("nativeFileOperationInteractive",interactive);});
        QObject requester;auto *service=FileOperations::instance();QSignalSpy failures(service,&FileOperations::nativeFailure),finished(service,&FileOperations::finished);
        const auto id=service->removePermanently({done,locked},&requester,true);QVERIFY(id);
        QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(),15000);const auto receipt=failures.last().at(2).toMap();
        QVERIFY(receipt.value("retrySafe").toBool());QVERIFY(receipt.value("completedRootsComplete").toBool());
        QVERIFY(!QFileInfo::exists(done));QVERIFY(write(done,"replacement"));CloseHandle(handle);handle=INVALID_HANDLE_VALUE;
        const auto before=finished.size();QVERIFY(service->retryNativeFailure(id));QTRY_VERIFY_WITH_TIMEOUT(finished.size()>before,15000);
        QVERIFY(finished.last().at(1).toBool());QCOMPARE(read(done),QByteArray("replacement"));QVERIFY(!QFileInfo::exists(locked));
#endif
    }
    void forceRenameRetryPreservesDestinationCollision(){
#ifndef Q_OS_WIN
        QSKIP("Windows rename sharing failures and stable file IDs");
#else
        QTemporaryDir root;const auto source=root.filePath("before.txt"),target=root.filePath("after.txt");QVERIFY(write(source,"before"));
        const auto native=QDir::toNativeSeparators(source);
        auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);const auto unlock=qScopeGuard([&]{if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);});
        QObject requester;auto *service=FileOperations::instance();QSignalSpy failures(service,&FileOperations::nativeFailure),finished(service,&FileOperations::finished);
        const auto id=service->rename(source,"after.txt",&requester);QVERIFY(id);
        QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(),15000);const auto receipt=failures.last().at(2).toMap();
        QCOMPARE(receipt.value("action").toString(),QStringLiteral("rename"));QVERIFY(receipt.value("retrySafe").toBool());
        CloseHandle(handle);handle=INVALID_HANDLE_VALUE;QVERIFY(write(target,"existing"));const auto before=finished.size();
        QVERIFY(service->retryNativeFailure(id));QTRY_VERIFY_WITH_TIMEOUT(finished.size()>before,15000);
        QVERIFY(!finished.last().at(1).toBool());QCOMPARE(read(source),QByteArray("before"));QCOMPARE(read(target),QByteArray("existing"));
#endif
    }
    void forceRetryOccupiedDirectoryRoot_data(){
        QTest::addColumn<bool>("move");QTest::newRow("move")<<true;QTest::newRow("delete")<<false;
    }
    void forceRetryOccupiedDirectoryRoot(){
#ifndef Q_OS_WIN
        QSKIP("Windows directory root sharing failures");
#else
        QFETCH(bool,move);QTemporaryDir root;QVERIFY(QDir(root.path()).mkdir("source"));QVERIFY(QDir(root.path()).mkdir("target"));
        const auto path=root.filePath("source"),native=QDir::toNativeSeparators(path);
        auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
            nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);const auto unlock=qScopeGuard([&]{if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);});
        const auto interactive=qApp->property("nativeFileOperationInteractive");qApp->setProperty("nativeFileOperationInteractive",false);
        const auto restore=qScopeGuard([&]{qApp->setProperty("nativeFileOperationInteractive",interactive);});
        QObject requester;auto *service=FileOperations::instance();QSignalSpy failures(service,&FileOperations::nativeFailure),finished(service,&FileOperations::finished);
        const auto id=move?service->transfer({path},root.filePath("target"),false,{},&requester):service->removePermanently({path},&requester,true);QVERIFY(id);
        QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(),15000);const auto receipt=failures.last().at(2).toMap();
        QVERIFY(receipt.value("retrySafe").toBool());QCOMPARE(receipt.value("remainingRoots").toStringList(),QStringList{path});
        CloseHandle(handle);handle=INVALID_HANDLE_VALUE;const auto before=finished.size();
        QVERIFY(service->retryNativeFailure(id));QTRY_VERIFY_WITH_TIMEOUT(finished.size()>before,15000);QVERIFY(finished.last().at(1).toBool());
        QVERIFY(!QFileInfo::exists(path));if(move)QVERIFY(QFileInfo::exists(root.filePath("target/source")));
#endif
    }
    void forceRetryDoesNotRecurseIntoAnOccupiedDirectory(){
#ifndef Q_OS_WIN
        QSKIP("Windows directory sharing failures");
#else
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkdir("locked-directory"));const auto path=root.filePath("locked-directory"),child=path+"/locked.txt";
        QVERIFY(write(child,"locked"));const auto native=QDir::toNativeSeparators(child);
        const auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,
            FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);const auto unlock=qScopeGuard([&]{CloseHandle(handle);});
        const auto interactive=qApp->property("nativeFileOperationInteractive");qApp->setProperty("nativeFileOperationInteractive",false);
        const auto restore=qScopeGuard([&]{qApp->setProperty("nativeFileOperationInteractive",interactive);});
        QObject requester;auto *service=FileOperations::instance();QSignalSpy failures(service,&FileOperations::nativeFailure);
        const auto id=service->removePermanently({path},&requester,true);QVERIFY(id);
        QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(),15000);const auto receipt=failures.last().at(2).toMap();
        QVERIFY(!receipt.value("retrySafe").toBool());QVERIFY(receipt.value("sourceIdentity").toByteArray().isEmpty());
        QVERIFY(!service->retryNativeFailure(id));QVERIFY(QFileInfo::exists(path));
#endif
    }
    void moveProofReusesObservedSourceAttributes(){
#ifndef Q_OS_WIN
        QSKIP("Windows move receipt reconciliation");
#else
        QTemporaryDir root;const auto source=root.filePath("source.bin"),target=root.filePath("target.bin");
        QVERIFY(write(source,"owned file"));const auto native=QDir::toNativeSeparators(source);WIN32_FILE_ATTRIBUTE_DATA observed{};
        QVERIFY(GetFileAttributesExW(reinterpret_cast<LPCWSTR>(native.utf16()),GetFileExInfoStandard,&observed));
        const auto proof=NativeFileOperations::MoveProof::capture(source,target,observed);QVERIFY(proof.eligible);
        QCOMPARE(proof.before.nFileSizeLow,observed.nFileSizeLow);QCOMPARE(proof.before.ftLastWriteTime.dwLowDateTime,observed.ftLastWriteTime.dwLowDateTime);
        auto linkAttributes=observed;linkAttributes.dwFileAttributes|=FILE_ATTRIBUTE_REPARSE_POINT;
        QVERIFY(!NativeFileOperations::MoveProof::capture(source,target,linkAttributes).eligible);
        QVERIFY(write(target,"existing"));QVERIFY(!NativeFileOperations::MoveProof::capture(source,target,observed).eligible);
        QVERIFY(QFile::remove(target));QVERIFY(QFile::rename(source,target));QVERIFY(proof.completed());
#endif
    }
    void elevationFallbackRequiresACompletedNewRegularFileMove(){
#ifndef Q_OS_WIN
        QSKIP("Windows elevation receipt reconciliation");
#else
        QTemporaryDir source,target;
        const auto from=source.filePath("owned.txt"),to=target.filePath("owned.txt");
        QVERIFY(write(from,"owned file"));
        const auto proof=NativeFileOperations::MoveProof::capture(from,to);
        QVERIFY(proof.eligible);
        QVERIFY(!proof.completed());
        QVERIFY(QFile::rename(from,to));
        QVERIFY(proof.completed());
        QVERIFY(write(from,"owned file"));
        const auto collision=NativeFileOperations::MoveProof::capture(from,to);
        QVERIFY(!collision.eligible);
        QVERIFY(QFile::remove(from));
        QVERIFY(!collision.completed());
        QVERIFY(!collision.completed(S_OK,COPYENGINE_E_REQUIRES_ELEVATION,false,false));
        QVERIFY(!collision.completed(E_ACCESSDENIED,COPYENGINE_E_REQUIRES_ELEVATION,false,false));
        QVERIFY(!collision.completed(S_OK,COPYENGINE_E_REQUIRES_ELEVATION,true,false));
        QVERIFY(!collision.completed(S_OK,COPYENGINE_E_REQUIRES_ELEVATION,false,true));
        QVERIFY(QFile::remove(to));
        const auto missing=NativeFileOperations::MoveProof::capture(from,to);
        QVERIFY(!missing.completed(S_OK,S_OK,false,false));
        QVERIFY(write(from,"another file"));
        const auto changed=NativeFileOperations::MoveProof::capture(from,to);
        QVERIFY(QFile::rename(from,to));
        QVERIFY(write(to,"different size"));
        QVERIFY(!changed.completed());
#endif
    }
    void elevationFallbackAcceptsOnlyMatchingNewPlainDirectoryMoves(){
#ifndef Q_OS_WIN
        QSKIP("Windows elevation receipt reconciliation");
#else
        QTemporaryDir root;const auto from=root.filePath("source"),to=root.filePath("target");
        QVERIFY(QDir().mkpath(from+"/child"));QVERIFY(write(from+"/child/file","owned"));
        const auto proof=NativeFileOperations::MoveProof::capture(from,to);QVERIFY(proof.eligible);QVERIFY(!proof.completed());
        QVERIFY(QDir().rename(from,to));QVERIFY(proof.completed());
        QVERIFY(QDir().mkpath(from));const auto collision=NativeFileOperations::MoveProof::capture(from,to);QVERIFY(!collision.eligible);
        QVERIFY(QDir().rmdir(from));QVERIFY(!collision.completed());
        const auto changed=NativeFileOperations::MoveProof::capture(to,from);QVERIFY(QDir().rename(to,from));
        const auto native=QDir::toNativeSeparators(from);
        HANDLE directory=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        QVERIFY(directory!=INVALID_HANDLE_VALUE);FILETIME time{};GetSystemTimeAsFileTime(&time);time.dwHighDateTime+=1;
        const bool updated=SetFileTime(directory,nullptr,nullptr,&time);CloseHandle(directory);QVERIFY(updated);QVERIFY(!changed.completed());
        QVERIFY(changed.completed(S_OK,S_OK,false,false));
        QVERIFY(!changed.completed(E_ACCESSDENIED,S_OK,false,false));
        QVERIFY(!changed.completed(S_OK,E_ACCESSDENIED,false,false));
        QVERIFY(!changed.completed(S_OK,S_OK,true,false));
        QVERIFY(!changed.completed(S_OK,S_OK,false,true));
        HANDLE replacement=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        QVERIFY(replacement!=INVALID_HANDLE_VALUE);const bool changedCreation=SetFileTime(replacement,&time,nullptr,nullptr);CloseHandle(replacement);QVERIFY(changedCreation);
        QVERIFY(!changed.completed(S_OK,S_OK,false,false));
#endif
    }
    void crossVolumeDirectoryMoveReportsTheActualResult(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell cross-volume directory receipt");
#else
        const auto parent=qEnvironmentVariable("FRAME_NATIVE_CROSS_VOLUME_ROOT");
        if(parent.isEmpty())QSKIP("Explicit cross-volume fixture parent required");
        QTemporaryDir source,destination(QDir(parent).filePath(".crf-owned-transfer-XXXXXX"));
        QVERIFY(source.isValid()&&destination.isValid());
        QVERIFY(QDir::cleanPath(destination.path()).startsWith(QDir::cleanPath(QDir(parent).filePath(".crf-owned-transfer-")),Qt::CaseInsensitive));
        const auto folder=source.filePath("tree");QVERIFY(QDir().mkpath(folder+"/child"));
        for(int i=0;i<200;++i)QVERIFY(write(folder+"/child/"+QString::number(i),QByteArray::number(i)));
        const auto result=NativeFileOperations::transfer(request({folder},destination.path(),false));
        QVERIFY2(result.ok(),result.error.message().c_str());QCOMPARE(result.completed,1);
        QCOMPARE(result.outputs,QStringList{destination.filePath("tree")});
        QVERIFY(!QFileInfo::exists(folder));
        for(int i=0;i<200;++i)QCOMPARE(read(destination.filePath("tree/child/"+QString::number(i))),QByteArray::number(i));
#endif
    }

    void crossVolumeDanglingJunctionDoesNotReportSuccess(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell junction transfer");
#else
        const auto parent=qEnvironmentVariable("FRAME_NATIVE_CROSS_VOLUME_ROOT");
        if(parent.isEmpty())QSKIP("Explicit cross-volume fixture parent required");
        QTemporaryDir source,destination(QDir(parent).filePath(".crf-owned-junction-XXXXXX"));
        QVERIFY(source.isValid()&&destination.isValid());const auto folder=source.filePath("tree");QVERIFY(QDir().mkpath(folder));
        const auto link=QDir::toNativeSeparators(folder+"/exr"),missing=QDir::toNativeSeparators(source.filePath("missing"));
        QCOMPARE(QProcess::execute("cmd.exe",{"/d","/c","mklink","/J",link,missing}),0);
        const auto result=NativeFileOperations::transfer(request({folder},destination.path(),false));
        QVERIFY(!result.ok());QCOMPARE(result.completed,0);QVERIFY(QFileInfo(folder).isDir());
        const DWORD attributes=GetFileAttributesW(reinterpret_cast<LPCWSTR>(link.utf16()));
        QVERIFY(attributes!=INVALID_FILE_ATTRIBUTES);QVERIFY(attributes&FILE_ATTRIBUTE_REPARSE_POINT);
#endif
    }
    void mappedProviderRecyclingUsesTheNativeDecisionAndCancellation(){
#ifndef Q_OS_WIN
        QSKIP("Windows mapped-provider native operation acceptance");
#else
        const auto parent=qEnvironmentVariable("FRAME_NATIVE_REMOTE_DELETE_ROOT");
        if(parent.isEmpty())QSKIP("Mapped-provider acceptance requires an explicit owned fixture parent");
        wchar_t desktop[256]{};DWORD size=0;
        QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&size));
        if(!QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"))QSKIP("Owned desktop required");
        QVERIFY(QDir::isAbsolutePath(parent));
        QTemporaryDir files(QDir(parent).filePath(".crf-delete-probe-XXXXXX"));QVERIFY(files.isValid());
        QVERIFY(QDir::cleanPath(files.path()).startsWith(QDir::cleanPath(parent)+"/.crf-delete-probe-",Qt::CaseInsensitive));
        const auto source=files.filePath("owned-folder");QVERIFY(QDir().mkpath(source));
        const auto payload=QDir(source).filePath("owned.txt");QVERIFY(write(payload,"owned probe only"));
        QWidget host;host.resize(320,180);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto native=request({source},{});native.action=NativeFileOperations::Action::Recycle;native.interactive=true;native.owner=quintptr(host.winId());
        std::atomic_bool done=false,stop=false,recycled=false;NativeFileOperations::Result result;
        native.recycled=[&](const QString &,const QByteArray &){recycled.store(true);};
        const auto dialog=[&host]()->HWND{struct Search { HWND owner; HWND found; } search{reinterpret_cast<HWND>(host.winId()),nullptr};EnumWindows([](HWND window,LPARAM value)->BOOL{
            auto *search=reinterpret_cast<Search *>(value);if(!IsWindowVisible(window))return TRUE;
            wchar_t type[128]{};GetClassNameW(window,type,128);
            if(QString::fromWCharArray(type)=="#32770"||QString::fromWCharArray(type)=="OperationStatusWindow"){
                for(auto owner=window;owner;owner=GetWindow(owner,GW_OWNER))if(owner==search->owner){search->found=window;return FALSE;}}
            return TRUE;
        },reinterpret_cast<LPARAM>(&search));return search.found;};
        std::thread worker([&]{result=NativeFileOperations::transfer(native,[&]{return stop.load();});done.store(true);});
        const auto cleanup=qScopeGuard([&]{stop.store(true);if(auto window=dialog())PostMessageW(window,WM_CLOSE,0,0);worker.join();});
        QTRY_VERIFY_WITH_TIMEOUT(done.load()||dialog()!=nullptr,15000);
        const bool nativeUi=dialog()!=nullptr;
        if(auto window=dialog()){stop.store(true);QVERIFY(PostMessageW(window,WM_CLOSE,0,0));}
        QTRY_VERIFY_WITH_TIMEOUT(done.load(),15000);
        qInfo()<<"mapped-delete-provider"<<result.provider<<"native-ui"<<nativeUi<<"cancelled"<<result.cancelled<<"recycled"<<recycled.load()<<"error"<<result.error.value();
        QCOMPARE(result.provider,QString("IFileOperation"));
        if(result.cancelled)QCOMPARE(read(payload),QByteArray("owned probe only"));
        else if(result.ok()){QVERIFY(!QFileInfo::exists(source));QVERIFY(nativeUi||recycled.load());}
        else {QVERIFY(bool(result.error));QCOMPARE(read(payload),QByteArray("owned probe only"));}
#endif
    }
    void publicPermanentDeletionShowsTheNativeErrorInsteadOfFailingSilently(){
#ifndef Q_OS_WIN
        QSKIP("Windows owned native delete error dialog contract");
#else
        wchar_t desktop[256]{};DWORD size=0;
        QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&size));
        if(!QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"))QSKIP("Owned desktop required");
        QWidget host;host.resize(320,180);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QTemporaryDir files;const auto path=files.filePath("locked.txt");QVERIFY(write(path,"retained"));
        const auto native=QDir::toNativeSeparators(path);
        const auto locked=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(locked!=INVALID_HANDLE_VALUE);
        const auto old=qApp->property("nativeFileOperationInteractive");qApp->setProperty("nativeFileOperationInteractive",true);
        // The test desktop is isolated; Shell's dialog can belong to its helper process.
        const auto dialog=[]()->HWND{HWND found=nullptr;EnumWindows([](HWND window,LPARAM value)->BOOL{
            if(!IsWindowVisible(window))return TRUE;
            wchar_t type[128]{};GetClassNameW(window,type,128);
            if(QString::fromWCharArray(type)=="#32770"||QString::fromWCharArray(type)=="OperationStatusWindow"){
                *reinterpret_cast<HWND *>(value)=window;return FALSE;}return TRUE;
        },reinterpret_cast<LPARAM>(&found));return found;};
        auto *operations=FileOperations::instance();QSignalSpy finished(operations,&FileOperations::finished),cancelled(operations,&FileOperations::transferCancelled);
        quint64 id=0;const auto cleanup=qScopeGuard([&]{if(auto window=dialog())PostMessageW(window,WM_CLOSE,0,0);if(id)operations->cancelTransfer(id);CloseHandle(locked);
            for(int i=0;i<200&&operations->pendingCount();++i)QTest::qWait(50);qApp->setProperty("nativeFileOperationInteractive",old);});
        id=operations->removePermanently({path},&host);QVERIFY(id);
        QTRY_VERIFY_WITH_TIMEOUT(dialog()!=nullptr||!finished.isEmpty()||!cancelled.isEmpty(),10000);
        QVERIFY2(dialog()!=nullptr,"Public deletion completed without presenting the native error/decision UI");
        bool owned=false;for(auto window=dialog();window;window=GetWindow(window,GW_OWNER))if(window==reinterpret_cast<HWND>(host.winId())){owned=true;break;}
        QVERIFY2(owned,"Native decision window must belong to the requesting application window");
        QVERIFY(PostMessageW(dialog(),WM_CLOSE,0,0));
        QTRY_COMPARE_WITH_TIMEOUT(operations->pendingCount(),0,10000);
        QCOMPARE(finished.size()+cancelled.size(),1);
        if(!finished.isEmpty())QVERIFY(!finished.first()[1].toBool());
        QCOMPARE(read(path),QByteArray("retained"));
#endif
    }
    void ownedNativeDeletionProgressCanBeClosed(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell deletion progress");
#else
        if(!qEnvironmentVariableIsSet("FRAME_NATIVE_DELETE_CANCEL_PROBE"))QSKIP("Opt-in owned native progress probe");
        wchar_t desktop[256]{};DWORD size=0;
        QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&size));
        if(!QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"))QSKIP("Owned desktop required");
        QTemporaryDir files;QVERIFY(files.isValid());const auto folder=files.filePath("owned");QVERIFY(QDir().mkpath(folder));
        for(int i=0;i<5000;++i)QVERIFY(write(QDir(folder).filePath(QString::number(i)),""));
        QWidget host;host.resize(320,180);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto native=request({folder},{});native.action=NativeFileOperations::Action::Delete;native.confirmedDeletion=true;
        native.interactive=true;native.owner=quintptr(host.winId());native.diagnosticId=900001;
        const auto progress=[]()->HWND{HWND found=nullptr;EnumWindows([](HWND window,LPARAM value)->BOOL{
            DWORD pid=0;GetWindowThreadProcessId(window,&pid);if(pid!=GetCurrentProcessId()||!IsWindowVisible(window))return TRUE;
            wchar_t type[128]{};GetClassNameW(window,type,128);if(QString::fromWCharArray(type)=="OperationStatusWindow"){
                *reinterpret_cast<HWND *>(value)=window;return FALSE;}return TRUE;
        },reinterpret_cast<LPARAM>(&found));return found;};
        std::atomic_bool done=false,stop=false;NativeFileOperations::Result result;
        std::thread worker([&]{result=NativeFileOperations::transfer(native,[&]{return stop.load();});done.store(true);});
        const auto cleanup=qScopeGuard([&]{stop.store(true);if(auto window=progress())PostMessageW(window,WM_CLOSE,0,0);worker.join();});
        QTRY_VERIFY_WITH_TIMEOUT(done.load()||progress()!=nullptr,30000);
        const auto window=progress();if(!window){QVERIFY(done.load());QSKIP("The Shell completed without exposing its progress window");}
        QVERIFY(PostMessageW(window,WM_CLOSE,0,0));QTRY_VERIFY_WITH_TIMEOUT(done.load(),30000);
        qInfo()<<"owned-native-delete-close"<<"cancelled"<<result.cancelled<<"completed"<<result.completed<<"remaining"<<QFileInfo::exists(folder)<<"error"<<result.error.value();
        if(result.cancelled&&QFileInfo::exists(folder))QCOMPARE(result.completed,0);
        if(result.ok())QVERIFY(!QFileInfo::exists(folder));
        else QVERIFY(result.cancelled||bool(result.error));
#endif
    }
    void ownedNativeCrossVolumeMoveProgressCanBeClosed(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell cross-volume cancellation");
#else
        const auto parent=qEnvironmentVariable("FRAME_NATIVE_CROSS_VOLUME_ROOT");
        if(!qEnvironmentVariableIsSet("FRAME_NATIVE_MOVE_CANCEL_PROBE")||parent.isEmpty())QSKIP("Explicit owned cross-volume cancellation probe");
        wchar_t desktop[256]{};DWORD desktopBytes=0;
        QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&desktopBytes));
        if(!QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"))QSKIP("Owned desktop required");
        QTemporaryDir source,destination(QDir(parent).filePath(".crf-owned-cancel-XXXXXX"));QVERIFY(source.isValid()&&destination.isValid());
        const auto folder=source.filePath("moving");QVERIFY(QDir().mkpath(folder));
        for(int d=0;d<26;++d){const auto sub=folder+"/"+QString::number(d);QVERIFY(QDir().mkpath(sub));
            for(int i=0;i<990;++i)QVERIFY(write(sub+"/"+QString::number(i),{}));}
        if(qEnvironmentVariableIsSet("FRAME_NATIVE_MOVE_CANCEL_JUNCTION")){
            const auto link=QDir::toNativeSeparators(folder+"/12/exr"),missing=QDir::toNativeSeparators(source.filePath("missing"));
            QCOMPARE(QProcess::execute("cmd.exe",{"/d","/c","mklink","/J",link,missing}),0);
        }
        HANDLE locked=INVALID_HANDLE_VALUE;
        if(qEnvironmentVariableIsSet("FRAME_NATIVE_MOVE_CANCEL_LOCKED")){
            const auto path=QDir::toNativeSeparators(folder+"/25/989");
            locked=CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
            QVERIFY(locked!=INVALID_HANDLE_VALUE);
        }
        const auto unlock=qScopeGuard([&]{if(locked!=INVALID_HANDLE_VALUE)CloseHandle(locked);});
        QWidget host;host.resize(320,180);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const bool copying=qEnvironmentVariableIsSet("FRAME_NATIVE_CANCEL_COPY");
        auto operation=request({folder},destination.path(),copying);operation.interactive=true;operation.owner=quintptr(host.winId());
        operation.recordUndo=qEnvironmentVariableIsSet("FRAME_NATIVE_CANCEL_WITH_UNDO");
        const auto previous=nativeWindows();
        struct Progress {HWND owner=nullptr,window=nullptr;int percent=-1;QSet<quintptr> previous;};
        const auto progress=[owner=reinterpret_cast<HWND>(host.winId()),previous](){Progress found;found.owner=owner;found.previous=previous;EnumWindows([](HWND window,LPARAM value)->BOOL{
            if(!IsWindowVisible(window))return TRUE;
            auto *found=reinterpret_cast<Progress *>(value);if(!ownedBy(window,found->owner))return TRUE;
            wchar_t type[128]{},title[512]{};GetClassNameW(window,type,128);if(QString::fromWCharArray(type)!="OperationStatusWindow")return TRUE;
            GetWindowTextW(window,title,512);const auto match=QRegularExpression(QStringLiteral("(\\d+)\\s*%")).match(QString::fromWCharArray(title));
            if(match.hasMatch()){found->window=window;found->percent=match.captured(1).toInt();}return TRUE;
        },reinterpret_cast<LPARAM>(&found));return found;};
        const auto decision=[owner=reinterpret_cast<HWND>(host.winId()),previous](){Progress found;found.owner=owner;found.previous=previous;EnumWindows([](HWND window,LPARAM value)->BOOL{
            if(!IsWindowVisible(window))return TRUE;
            auto *found=reinterpret_cast<Progress *>(value);if(!ownedBy(window,found->owner))return TRUE;
            wchar_t type[128]{};GetClassNameW(window,type,128);if(QString::fromWCharArray(type)=="#32770")found->window=window;
            return TRUE;
        },reinterpret_cast<LPARAM>(&found));return found.window;};
        std::atomic_bool done=false,stop=false;NativeFileOperations::Result result;
        std::thread worker([&]{result=NativeFileOperationHost::transfer(operation,[&]{return stop.load();});done.store(true);});
        const auto cleanup=qScopeGuard([&]{stop.store(true);if(auto window=progress().window)PostMessageW(window,WM_CLOSE,0,0);worker.join();});
        const bool checkDecision=qEnvironmentVariableIsSet("FRAME_NATIVE_MOVE_CANCEL_JUNCTION");
        QTRY_VERIFY_WITH_TIMEOUT(done.load()||progress().percent>=66||(checkDecision&&decision()),120000);
        if(done.load()){
            if(qEnvironmentVariableIsSet("FRAME_NATIVE_MOVE_CANCEL_JUNCTION")){QVERIFY(!result.ok());return;}
            QSKIP("The Shell completed before 66 percent could be observed");
        }
        if(auto dialog=checkDecision?decision():nullptr){
            QVERIFY(PostMessageW(dialog,WM_CLOSE,0,0));QTRY_VERIFY_WITH_TIMEOUT(done.load(),30000);QVERIFY(!result.ok());
            qInfo()<<"owned-cross-volume-move-decision-closed"<<"cancelled"<<result.cancelled<<"error"<<result.error.value();return;
        }
        const auto visible=progress();QVERIFY(visible.window);QVERIFY(PostMessageW(visible.window,WM_CLOSE,0,0));
        QTRY_VERIFY_WITH_TIMEOUT(done.load(),30000);QVERIFY(result.cancelled);QVERIFY(!result.ok());
        QCOMPARE(result.completed,0);QVERIFY(result.outputs.isEmpty());
        if(copying)QVERIFY(QFileInfo::exists(folder));
        qInfo()<<"owned-cross-volume-move-close"<<"copy"<<copying<<"percent"<<visible.percent<<"cancelled"<<result.cancelled<<"completed"<<result.completed;
#endif
    }
    void invalidRequestsNeverMutateAFile(){
        QTemporaryDir files;const auto source=files.filePath("retained");QVERIFY(write(source,"original"));
        auto bad=request({source},"relative");QVERIFY(!NativeFileOperations::transfer(bad).ok());
        bad=request({},files.path());QVERIFY(!NativeFileOperations::transfer(bad).ok());
        QCOMPARE(read(source),QByteArray("original"));QCOMPARE(entries(files.path()),QStringList{"retained"});
    }
    void cancellationBeforeDispatchLeavesBothSidesUntouched(){
        QTemporaryDir files,destination;const auto source=files.filePath("entry");QVERIFY(write(source,"original"));
        QVERIFY(write(destination.filePath("entry"),"retained destination"));
        const auto result=NativeFileOperations::transfer(request({source},destination.path()),[]{return true;});
        QVERIFY(result.cancelled);QVERIFY(!result.ok());QCOMPARE(read(source),QByteArray("original"));
        QCOMPARE(read(destination.filePath("entry")),QByteArray("retained destination"));QCOMPARE(entries(destination.path()),QStringList{"entry"});
    }
    void mappedRootUsesSharedNetworkClassification(){
#ifndef Q_OS_WIN
        QSKIP("Windows DOS device mapping");
#else
        const auto root=qEnvironmentVariable("FRAME_NATIVE_MAPPED_TRANSFER_ROOT").left(3);
        if(root.isEmpty())QSKIP("Mapped root acceptance requires an explicit drive");
        QVERIFY(FileLocations::isMappedNetworkDrive(root.front()));
        const auto computer=FileDirectorySnapshot::read({});
        QVERIFY(computer.value("ok").toBool());
        bool listedAsNetwork=false;
        for(const auto &entry:computer.value("entries").toList()){
            const auto row=entry.toMap();
            if(row.value("path").toString().compare(QDir::fromNativeSeparators(root),Qt::CaseInsensitive)==0)
                listedAsNetwork=row.value("kind").toString()=="network-drive";
        }
        QVERIFY(listedAsNetwork);
#endif
    }
    void mappedTransferCopiesAndMovesFromLocalStorage(){
#ifndef Q_OS_WIN
        QSKIP("Windows mapped-provider native operation acceptance");
#else
        const auto parent=qEnvironmentVariable("FRAME_NATIVE_MAPPED_TRANSFER_ROOT");
        if(parent.isEmpty())QSKIP("Mapped transfer requires an explicit fixture parent");
        wchar_t desktop[256]{};DWORD size=0;
        QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&size));
        QVERIFY(QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"));
        HANDLE token=nullptr;
        QVERIFY(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token));
        const auto closeToken=qScopeGuard([&]{CloseHandle(token);});
        TOKEN_ELEVATION elevation{};
        QVERIFY(GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&size));
        if(elevation.TokenIsElevated)QSKIP("Mapped transfer acceptance requires a non-elevated process");
        const auto root=QDir::toNativeSeparators(parent.left(3));
        QCOMPARE(GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16())),UINT(DRIVE_REMOTE));
        QTemporaryDir source,destination(QDir(parent).filePath(".crf-transfer-probe-XXXXXX"));
        QVERIFY(source.isValid()&&destination.isValid());
        const auto copy=source.filePath("copy.txt"),move=source.filePath("move.txt");
        QVERIFY(write(copy,"copy contents")&&write(move,"move contents"));
        for(bool copying:{true,false}){
            const auto path=copying?copy:move;
            const auto folder=source.filePath(copying?"copied-folder":"moved-folder");QVERIFY(QDir().mkpath(folder+"/deep"));
            const auto child=folder+"/deep/child.txt";QVERIFY(write(child,"nested contents"));
            auto operation=request({path,child,folder,folder+"/."},destination.path(),copying);
            operation.interactive=true;
            const auto result=NativeFileOperations::transfer(operation);
            QVERIFY2(result.ok(),result.error.message().c_str());
            QCOMPARE(read(destination.filePath(QFileInfo(path).fileName())),copying?QByteArray("copy contents"):QByteArray("move contents"));
            QCOMPARE(QFileInfo::exists(path),copying);
            QCOMPARE(result.completed,2);QCOMPARE(QFileInfo::exists(folder),copying);
            QCOMPARE(read(destination.filePath(QFileInfo(folder).fileName()+"/deep/child.txt")),QByteArray("nested contents"));
            QVERIFY(!QFileInfo::exists(destination.filePath("child.txt")));
        }
#endif
    }
    void nativeShellCopiesAndMovesWithoutPrivateStagingOrUndoBytes(){
#ifndef Q_OS_WIN
        QSKIP("Windows synchronous native Shell contract; Linux service handoff has separate acceptance");
#else
        QTemporaryDir source,destination,moved;QStringList sources;
        for(int i=0;i<20;++i){const auto path=source.filePath(QString::number(i));QVERIFY(write(path,QByteArray::number(i)));sources.append(path);}
        auto result=NativeFileOperations::transfer(request(sources,destination.path()));QVERIFY2(result.ok(),result.error.message().c_str());
        QCOMPARE(result.provider,QString("IFileOperation"));QVERIFY(result.completed>0);QVERIFY(!result.handedOff);
        QCOMPARE(entries(destination.path()).size(),20);
        QStringList copies;for(const auto &path:sources){const auto copy=destination.filePath(QFileInfo(path).fileName());QCOMPARE(read(copy),read(path));copies.append(copy);}
        result=NativeFileOperations::transfer(request(copies,moved.path(),false));QVERIFY2(result.ok(),result.error.message().c_str());
        QVERIFY(entries(destination.path()).isEmpty());QCOMPARE(entries(moved.path()).size(),20);
        for(const auto &path:copies)QCOMPARE(read(moved.filePath(QFileInfo(path).fileName())),read(source.filePath(QFileInfo(path).fileName())));
#endif
    }
    void nestedDirectoryMoveCountsRequestedRootsOnly(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell directory receipts");
#else
        QTemporaryDir source,target;
        QVERIFY(QDir().mkpath(source.filePath("tree/child")));
        QVERIFY(QDir().mkpath(source.filePath("empty")));
        QVERIFY(write(source.filePath("tree/child/owned.txt"),"nested contents"));
        auto result=NativeFileOperations::transfer(request({source.filePath("tree"),source.filePath("empty")},target.path(),false));
        QVERIFY2(result.ok(),result.error.message().c_str());
        QCOMPARE(result.completed,2);
        QVERIFY(!QFileInfo::exists(source.filePath("tree")));
        QVERIFY(!QFileInfo::exists(source.filePath("empty")));
        QCOMPARE(read(target.filePath("tree/child/owned.txt")),QByteArray("nested contents"));
        QVERIFY(QFileInfo(target.filePath("empty")).isDir());
#endif
    }
    void missingBatchSourceFailsBeforeTheSystemStartsMutation(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell queues and validates the complete batch");
#else
        QTemporaryDir source,destination;const auto path=source.filePath("retained.txt");QVERIFY(write(path,"retained"));
        const auto result=NativeFileOperations::transfer(request({path,source.filePath("missing.txt")},destination.path(),false));
        QVERIFY(!result.ok());QCOMPARE(result.completed,0);QCOMPARE(read(path),QByteArray("retained"));
        QVERIFY(entries(destination.path()).isEmpty());
#endif
    }
    void confirmedDeletionDeletionDoesNotRequestConfirmationAgain(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell confirmation contract");
#else
        QTemporaryDir files;
        const auto path=files.filePath("owned.txt");
        QVERIFY(write(path,"owned"));
        auto operation=request({path},{});
        operation.action=NativeFileOperations::Action::Delete;
        operation.confirmedDeletion=true;
        operation.interactive=true;
        const auto result=NativeFileOperations::transfer(operation);
        QVERIFY2(result.ok(),result.error.message().c_str());
        QVERIFY(!QFileInfo::exists(path));
        QCOMPARE(result.completed,1);
#endif
    }
    void nativeOverwriteKeepsNoApplicationOwnedOldCopy(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell collision policy in an owned noninteractive fixture");
#else
        QTemporaryDir source,destination;const auto path=source.filePath("entry");QVERIFY(write(path,"new"));QVERIFY(write(destination.filePath("entry"),"old"));
        const auto result=NativeFileOperations::transfer(request({path},destination.path()));QVERIFY2(result.ok(),result.error.message().c_str());
        QCOMPARE(read(destination.filePath("entry")),QByteArray("new"));QCOMPARE(read(path),QByteArray("new"));
        QCOMPARE(result.outputs,QStringList{destination.filePath("entry")});
        QCOMPARE(entries(destination.path()),QStringList{"entry"});QCOMPARE(entries(source.path()),QStringList{"entry"});
#endif
    }
    void existingDirectoryMergeReportsCompletedRoot(){
#ifndef Q_OS_WIN
        QSKIP("Windows native directory merge");
#else
        const auto crossVolumeRoot=qEnvironmentVariable("FRAME_NATIVE_CROSS_VOLUME_ROOT");
        QTemporaryDir source,destination(crossVolumeRoot.isEmpty()
            ?QDir::tempPath()+"/crf-collision-XXXXXX"
            :QDir(crossVolumeRoot).filePath(".crf-owned-collision-XXXXXX"));
        QVERIFY(source.isValid()&&destination.isValid());
        QVERIFY(QDir().mkpath(source.filePath("folder/nested")));
        QVERIFY(QDir().mkpath(destination.filePath("folder/nested")));
        QVERIFY(write(source.filePath("folder/nested/item.txt"),"new"));
        QVERIFY(write(destination.filePath("folder/nested/item.txt"),"old"));
        QVERIFY(write(destination.filePath("folder/retained.txt"),"retained"));
        const auto result=NativeFileOperations::transfer(request({source.filePath("folder")},destination.path()));
        QVERIFY2(result.ok(),result.error.message().c_str());
        QCOMPARE(result.completed,1);
        QCOMPARE(read(destination.filePath("folder/nested/item.txt")),QByteArray("new"));
        QCOMPARE(read(destination.filePath("folder/retained.txt")),QByteArray("retained"));
#endif
    }
    void interactiveDirectoryCollisionProbe(){
#ifndef Q_OS_WIN
        QSKIP("Windows native collision dialog");
#else
        const auto choice=qgetenv("FRAME_COLLISION_PROBE");
        if(choice.isEmpty())QSKIP("Interactive collision probe requires an explicit choice");
        const auto crossVolumeRoot=qEnvironmentVariable("FRAME_NATIVE_CROSS_VOLUME_ROOT");
        QTemporaryDir source,destination(crossVolumeRoot.isEmpty()
            ?QDir::tempPath()+"/crf-collision-XXXXXX"
            :QDir(crossVolumeRoot).filePath(".crf-owned-collision-XXXXXX"));
        QVERIFY(source.isValid()&&destination.isValid());
        QVERIFY(QDir().mkpath(source.filePath("folder/nested")));
        QVERIFY(QDir().mkpath(destination.filePath("folder/nested")));
        QVERIFY(write(source.filePath("folder/nested/item.txt"),"incoming new"));
        QVERIFY(write(destination.filePath("folder/nested/item.txt"),"original"));
        QVERIFY(write(destination.filePath("folder/keep.txt"),"keep"));
        QWidget host;host.setWindowTitle("CRF collision probe");host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto operation=request({source.filePath("folder")},destination.path(),choice!="move"&&choice!="skip");
        operation.interactive=true;operation.owner=quintptr(host.winId());operation.recordUndo=false;
        std::atomic_bool stop=false;NativeFileOperations::Result result;std::atomic_bool done=false;
        std::thread worker([&]{result=NativeFileOperations::transfer(operation,[&]{return stop.load();});done=true;});
        const auto cleanup=qScopeGuard([&]{stop=true;worker.join();});
        QTRY_VERIFY_WITH_TIMEOUT(done.load(),90000);
        qInfo()<<"collision-probe"<<choice<<"completed"<<result.completed<<"cancelled"<<result.cancelled
               <<"error"<<result.error.value()<<"target"<<read(destination.filePath("folder/nested/item.txt"));
        if(choice=="cancel"){QVERIFY(result.cancelled);QCOMPARE(read(destination.filePath("folder/nested/item.txt")),QByteArray("original"));}
        else if(choice=="skip"){QVERIFY(!result.ok());QCOMPARE(read(destination.filePath("folder/nested/item.txt")),QByteArray("original"));}
        else {QVERIFY2(result.ok(),result.error.message().c_str());QCOMPARE(result.completed,1);QCOMPARE(read(destination.filePath("folder/nested/item.txt")),QByteArray("incoming new"));
            QCOMPARE(QFileInfo::exists(source.filePath("folder")),choice!="move");}
        QCOMPARE(read(destination.filePath("folder/keep.txt")),QByteArray("keep"));
#endif
    }
    void sameDirectoryCopiesUseTheSystemGeneratedName(){
#ifndef Q_OS_WIN
        QSKIP("Windows native collision naming");
#else
        QTemporaryDir directory;const auto source=directory.filePath("original.txt");QVERIFY(write(source,"retained"));
        const auto result=NativeFileOperations::transfer(request({source},directory.path()));QVERIFY2(result.ok(),result.error.message().c_str());
        const auto names=entries(directory.path());QCOMPARE(names.size(),2);QVERIFY(names.contains("original.txt"));
        for(const auto &name:names){QVERIFY(!name.startsWith(".crf-"));QCOMPARE(read(directory.filePath(name)),QByteArray("retained"));}
#endif
    }
    void publicTransferDelegatesCollisionWithoutCreatingPrivateHistory(){
#ifndef Q_OS_WIN
        QSKIP("Windows synchronous public native transfer contract");
#else
        QTemporaryDir source,destination;const auto path=source.filePath("entry.txt");
        QVERIFY(write(path,"incoming"));QVERIFY(write(destination.filePath("entry.txt"),"old"));
        auto &operations=*FileOperations::instance();QVERIFY(operations.clearHistory());QSignalSpy finished(&operations,&FileOperations::finished);
        QSignalSpy conflicts(&operations,&FileOperations::transferConflict),changed(&operations,&FileOperations::directoryContentsChanged);
        const auto id=operations.transfer({path},destination.path(),true);QVERIFY(id);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(),1,15000);
        QCOMPARE(finished.first()[0].toULongLong(),id);QVERIFY(finished.first()[1].toBool());
        QCOMPARE(operations.pendingCount(),0);QCOMPARE(conflicts.count(),0);QVERIFY(!changed.isEmpty());
        QCOMPARE(operations.undoCount(),0);QCOMPARE(operations.redoCount(),0);
        QCOMPARE(read(destination.filePath("entry.txt")),QByteArray("incoming"));
        QCOMPARE(entries(destination.path()),QStringList{"entry.txt"});QCOMPARE(read(path),QByteArray("incoming"));
#endif
    }
    void closingNativeCollisionDialogCancelsWithoutReplacingTheDestination(){
#ifndef Q_OS_WIN
        QSKIP("Windows native collision UI contract");
#else
        wchar_t desktop[256]{};DWORD size=0;
        QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&size));
        if(!QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"))QSKIP("Native UI requires the owned isolated desktop");
        QWidget host;host.resize(320,180);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QTemporaryDir source,destination;const auto path=source.filePath("conflict.txt");
        QVERIFY(write(path,"incoming"));QVERIFY(write(destination.filePath("conflict.txt"),"retained"));
        auto native=request({path},destination.path());native.interactive=true;native.owner=quintptr(host.winId());
        const auto previous=nativeWindows();std::atomic_bool done=false,stop=false;NativeFileOperations::Result result;
        std::thread worker([&]{result=NativeFileOperations::transfer(native,[&]{return stop.load();});done.store(true);});
        const auto dialog=[owner=reinterpret_cast<HWND>(host.winId()),previous]()->HWND{
            struct Probe {HWND owner,found;QSet<quintptr> previous;};Probe probe{owner,nullptr,previous};
            EnumWindows([](HWND window,LPARAM opaque)->BOOL{
                DWORD pid=0;GetWindowThreadProcessId(window,&pid);
                if(pid!=GetCurrentProcessId()||!IsWindowVisible(window))return TRUE;
                auto *probe=reinterpret_cast<Probe *>(opaque);if(!ownedBy(window,probe->owner)&&probe->previous.contains(reinterpret_cast<quintptr>(window)))return TRUE;
                wchar_t name[128]{};GetClassNameW(window,name,128);
                const auto type=QString::fromWCharArray(name);
                if(type=="#32770"||type=="OperationStatusWindow"){probe->found=window;return FALSE;}
                return TRUE;
            },reinterpret_cast<LPARAM>(&probe));return probe.found;
        };
        const auto cleanup=qScopeGuard([&]{stop.store(true);if(auto window=dialog())PostMessageW(window,WM_CLOSE,0,0);worker.join();});
        QTRY_VERIFY_WITH_TIMEOUT(dialog()!=nullptr,10000);
        QVERIFY(PostMessageW(dialog(),WM_CLOSE,0,0));QTRY_VERIFY_WITH_TIMEOUT(done.load(),10000);
        QVERIFY(result.cancelled);QVERIFY(!result.ok());
        QCOMPARE(read(destination.filePath("conflict.txt")),QByteArray("retained"));
        QCOMPARE(read(path),QByteArray("incoming"));QCOMPARE(entries(destination.path()),QStringList{"conflict.txt"});
#endif
    }
    void nativeShellPreservesExtendedLengthNames(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell extended-length path contract");
#else
        QTemporaryDir source,destination;QString parent=source.path();
        while(parent.size()<280)parent+="/owned-long-path-segment";
        QVERIFY(QDir().mkpath(parent));const auto path=QDir(parent).filePath("original.txt");
        QVERIFY(write(path,"long-path-content"));
        const auto result=NativeFileOperations::transfer(request({path},destination.path()));
        QVERIFY2(result.ok(),result.error.message().c_str());
        QCOMPARE(read(destination.filePath("original.txt")),QByteArray("long-path-content"));
        QCOMPARE(read(path),QByteArray("long-path-content"));
        QCOMPARE(entries(destination.path()),QStringList{"original.txt"});
#endif
    }
    void shellLinksRemainShellLinks(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell shortcut copying");
#else
        QTemporaryDir source,destination;const auto target=source.filePath("original.txt"),link=source.filePath("selected.lnk");
        QVERIFY(write(target,"link-target"));QVERIFY(QFile::link(target,link));
        const auto result=NativeFileOperations::transfer(request({link},destination.path()));QVERIFY2(result.ok(),result.error.message().c_str());
        const QFileInfo copy(destination.filePath("selected.lnk"));QVERIFY(copy.isSymLink());QCOMPARE(copy.symLinkTarget(),QFileInfo(link).symLinkTarget());
#endif
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(NativeFileOperationsTests)
#include "native_file_operations_test.moc"
