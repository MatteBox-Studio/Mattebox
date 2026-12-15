#include <QtTest>
#include "helpers/shell_menu_artwork_probe.h"
#include "ui/theme/icons.h"
#include <QTemporaryDir>
#include <QFile>
#include <QAction>
#include <QWidgetAction>
#include <QCheckBox>
#include <QListView>
#include <QItemSelectionModel>
#include <QMenu>
#include <QSemaphore>
#include <QLockFile>
#include <QThreadPool>
#include <QThread>
#include <QRunnable>
#include <QScopeGuard>
#include <QTimer>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QStandardItemModel>
#include <QScrollBar>
#include <QStyleOptionSlider>
#include <QProcess>
#include <QJsonObject>
#include <QImage>
#include <QMetaMethod>
#include <QSettings>
#include <QUuid>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <memory>
#include "runtime/thunar_custom_actions.h"
#include <vector>
#include "ui/controls/menu_list.h"
#include "ui/controls/popup_surface.h"
#include "imported/runtime_smoke_input.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/action_button.h"
#include "ui/theme/theme.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_shell_registration_catalog.h"
#include "runtime/native_shell_menu.h"
#include "runtime/background_process.h"
#include "runtime/file_types.h"
#include "runtime/file_creation.h"
#include "runtime/runtime_paths.h"
#include "generated_application_info.h"
#include "ui/pages/files_page.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/windows/file_shell_registration.h"
#include "ui/models/local_files.h"
#include "ui/models/file_model.h"
#include "ui/models/local_file_snapshot.h"
#include "ui/models/system_file_icons.h"
#include "ui/controls/file_browser.h"
#include "helpers/menu_show_probe.h"
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#elif defined(Q_OS_LINUX)
#include <poll.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#include "helpers/file_shell_source_invocation_probe.h"
#include "helpers/file_shell_source_selection_probe.h"
#include "helpers/file_shell_context_lru_probe.h"
#include "helpers/file_shell_com_source_probe.h"

class PathRequestOwner final:public QObject {
public:
    int destructionConnections=0;
protected:
    void connectNotify(const QMetaMethod &signal)override{
        if(signal==QMetaMethod::fromSignal(&QObject::destroyed))++destructionConnections;
        QObject::connectNotify(signal);
    }
    void disconnectNotify(const QMetaMethod &signal)override{
        if(signal==QMetaMethod::fromSignal(&QObject::destroyed))--destructionConnections;
        QObject::disconnectNotify(signal);
    }
};

class FileShellPipelineTests final:public QObject {
    Q_OBJECT
    RuntimeSmokeInput m_input{false};
    static QSet<QString> ids(const QVariantList &rows){
        QSet<QString> result;for(const auto &value:rows)result.insert(value.toMap().value("id").toString());return result;
    }
private slots:
    void consoleCapacitySkipsAllDriveDiscovery();
    void treeCopyPastesIntoParentUntilSelectionChanges();
    void distinctShellOwnersSurviveCatalogueMerge(){
#ifdef Q_OS_WIN
        for(const auto &verb:{QStringLiteral("Edit"),QStringLiteral("Print"),QStringLiteral("InspectCommand")}){
            QCOMPARE(FileShellCommands::commandId(verb,{},"Command"),FileShellCommands::commandId(verb.toLower(),{},"Command"));
            QVERIFY(FileShellCommands::commandId(verb,{"Group A"},"Command")!=FileShellCommands::commandId(verb,{"Group B"},"Command"));
        }
#endif
        const auto first=ShellRegistrationCatalog::source("Directory\\shell\\inspect",{});
        const auto second=ShellRegistrationCatalog::source("Folder\\shell\\inspect",{"AppliesTo"});
        const auto combined=ShellRegistrationCatalog::mergeSources({first},{second,first});
        QCOMPARE(combined.size(),2);QVERIFY(combined[0].toMap().value("sourceId")!=combined[1].toMap().value("sourceId"));
        QCOMPARE(combined[1].toMap().value("dynamicConditions").toStringList(),QStringList{"AppliesTo"});
        const auto command=FileShellCommands::commandId("inspect",{},"Inspect");
        const auto directoryChoice=ShellRegistrationCatalog::source("Directory\\shell\\inspect",{},command,{"Group A"});
        const auto folderChoice=ShellRegistrationCatalog::source("Folder\\shell\\inspect",{},command,{"Group A"});
        const auto otherGroup=ShellRegistrationCatalog::source("Directory\\shell\\inspect",{},command,{"Group B"});
        const auto differentCase=ShellRegistrationCatalog::source("DIRECTORY\\SHELL\\INSPECT",{},command,{"Group A"});
        QCOMPARE(directoryChoice.value("choiceId").toString().size(),64);
        QVERIFY(directoryChoice.value("choiceId")!=folderChoice.value("choiceId"));QVERIFY(directoryChoice.value("choiceId")!=otherGroup.value("choiceId"));
        QCOMPARE(directoryChoice.value("choiceId"),differentCase.value("choiceId"));
        const auto replacement=ShellRegistrationCatalog::source("DIRECTORY\\SHELL\\INSPECT",{"CommandStateHandler"});
        const auto updated=ShellRegistrationCatalog::mergeSources(combined,{replacement});
        QCOMPARE(updated.size(),2);QCOMPARE(updated.first().toMap().value("dynamicConditions").toStringList(),QStringList{"CommandStateHandler"});
        FileShellCommands::setCatalogBackendForTesting({});const auto reset=qScopeGuard([]{FileShellCommands::setCatalogBackendForTesting({});});
        FileShellCommands owner(nullptr,[](QVariantMap,const auto &,auto){return QVariantMap{};});
        const auto id=FileShellCommands::commandId("collision-fixture",{},"Inspect");
        FileShellCommands::publishCatalog({QVariantMap{{"id",id},{"title","Inspect"},{"verb","collision-fixture"},{"sources",QVariantList{first}}}});
        FileShellCommands::publishCatalog({QVariantMap{{"id",id},{"title","Inspect"},{"verb","collision-fixture"},{"sources",QVariantList{second}}}});
        QCOMPARE(owner.rows().size(),1);QCOMPARE(owner.rows().first().toMap().value("sources").toList().size(),2);
    }
    void registeredCatalogueKeepsCollidingSources(){
#ifndef Q_OS_WIN
        QSKIP("Windows registry catalogue");
#else
        const auto token=QUuid::createUuid().toString(QUuid::Id128);const auto first=QStringLiteral(".crfa")+token,second=QStringLiteral(".crfb")+token;
        QSettings classes("HKEY_CURRENT_USER\\Software\\Classes",QSettings::NativeFormat);
        const auto cleanup=qScopeGuard([&]{classes.remove(first);classes.remove(second);classes.sync();});
        for(const auto &key:{first,second}){classes.setValue(key+"/shell/crfcollision/.","CRF collision fixture");classes.setValue(key+"/shell/crfcollision/command/.","fixture %1");}
        classes.setValue(second+"/shell/crfcollision/AppliesTo",QStringLiteral("System.Kind:=document"));classes.sync();QCOMPARE(classes.status(),QSettings::NoError);
        QProcess helper;const auto stop=qScopeGuard([&]{if(helper.state()!=QProcess::NotRunning){helper.kill();helper.waitForFinished(5000);}});
        helper.start(QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe"),{"--file-shell-host"});QVERIFY(helper.waitForStarted(5000));
        helper.write(QJsonDocument::fromVariant(QVariantMap{{"operation","catalog"},{"includeCatalog",true},{"streamCatalog",true}}).toJson(QJsonDocument::Compact));helper.closeWriteChannel();
        QByteArray bytes;QElapsedTimer elapsed;elapsed.start();while(!bytes.contains('\n')&&elapsed.elapsed()<15000){helper.waitForReadyRead(30);bytes+=helper.readAllStandardOutput();}
        QVERIFY(bytes.contains('\n'));const auto rows=QJsonDocument::fromJson(bytes.left(bytes.indexOf('\n'))).object().value("rows").toArray();
        const auto id=FileShellCommands::commandId("crfcollision",{},"CRF collision fixture");QVariantList sources;
        for(const auto &value:rows){const auto row=value.toObject().toVariantMap();if(row.value("id")==id)sources=row.value("sources").toList();}
        QHash<QString,QStringList> observed;QSet<QString> choices;for(const auto &value:sources){const auto source=value.toMap();observed.insert(source.value("registryKey").toString().toCaseFolded(),source.value("dynamicConditions").toStringList());choices.insert(source.value("choiceId").toString());}
        QCOMPARE(choices.size(),2);QVERIFY(!choices.contains(QString()));
        QVERIFY(observed.contains((first+"\\shell\\crfcollision").toCaseFolded()));QVERIFY(observed.contains((second+"\\shell\\crfcollision").toCaseFolded()));
        QVERIFY(observed.value((second+"\\shell\\crfcollision").toCaseFolded()).contains("AppliesTo"));
#endif
    }
    void staticShellSourceInvocationValidatesOwnerAndCommand(){verifyStaticShellSourceInvocation(m_input);}
    void sourceSelectionIsScopedAndInvalidatesDuringRefresh(){verifySourceSelectionAndPreAdmission();}
    void shellContextCacheEvictsLeastRecentlyUsed(){verifyShellContextLru();}
    void distinctComProvidersInvokeTheirOwnCommand(){verifyDistinctComShellSources();}
    void shellAssociationObserverSurvivesOwnerlessChanges(){verifyOwnerlessAssociationInvalidation();}
    void processRetirementThreadTransferProbe(){
        if(qEnvironmentVariableIsSet("FRAME_PROCESS_TRANSFER_CHILD")){QTest::qWait(10000);return;}
        struct State{std::atomic<int> started{0},finished{0},destroyed{0},moved{0};};
        const auto state=std::make_shared<State>();constexpr int attempts=8;
        for(int i=0;i<attempts;++i){
            QThreadPool::globalInstance()->start(QRunnable::create([state]{
                auto *process=new QProcess;auto env=QProcessEnvironment::systemEnvironment();env.insert("FRAME_PROCESS_TRANSFER_CHILD","1");process->setProcessEnvironment(env);
                process->start(QCoreApplication::applicationFilePath(),{"processRetirementThreadTransferProbe"});
                if(!process->waitForStarted(5000)){delete process;return;}
                ++state->started;QObject::connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),process,[state,process](int,QProcess::ExitStatus){++state->finished;process->deleteLater();});
                QObject::connect(process,&QObject::destroyed,qApp,[state]{++state->destroyed;});
                process->kill();const bool moved=process->moveToThread(qApp->thread());if(moved)++state->moved;
                QMetaObject::invokeMethod(process,[process]{if(process->state()==QProcess::NotRunning)process->deleteLater();},Qt::QueuedConnection);
            }));
        }
        QTRY_COMPARE_WITH_TIMEOUT(state->started.load(),attempts,15000);
        QTRY_COMPARE_WITH_TIMEOUT(state->moved.load(),attempts,15000);
        QTRY_COMPARE_WITH_TIMEOUT(state->destroyed.load(),attempts,15000);
        QCOMPARE(state->finished.load(),attempts);
    }
    void liveProcessWithPipesCanRetireAfterThreadTransferProbe(){
        if(qEnvironmentVariableIsSet("FRAME_PROCESS_TRANSFER_LIVE_CHILD")){QFile out;QVERIFY(out.open(stdout,QIODevice::WriteOnly));QCOMPARE(out.write("phase\n"),qint64(6));QVERIFY(out.flush());QTest::qWait(400);return;}
        struct State{std::atomic<int> started{0},moved{0},finished{0},destroyed{0};};const auto state=std::make_shared<State>();constexpr int attempts=6;
        for(int i=0;i<attempts;++i)QThreadPool::globalInstance()->start(QRunnable::create([state]{
            auto *process=new QProcess;auto env=QProcessEnvironment::systemEnvironment();env.insert("FRAME_PROCESS_TRANSFER_LIVE_CHILD","1");process->setProcessEnvironment(env);
            process->start(QCoreApplication::applicationFilePath(),{"liveProcessWithPipesCanRetireAfterThreadTransferProbe"});
            if(!process->waitForStarted(5000)){delete process;return;}++state->started;
            QObject::connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),process,[state,process](int,QProcess::ExitStatus){++state->finished;process->deleteLater();});
            QObject::connect(process,&QObject::destroyed,qApp,[state]{++state->destroyed;});
            if(process->moveToThread(qApp->thread()))++state->moved;
            QMetaObject::invokeMethod(process,[process]{if(process->state()==QProcess::NotRunning)process->deleteLater();},Qt::QueuedConnection);
        }));
        QTRY_COMPARE_WITH_TIMEOUT(state->started.load(),attempts,15000);QTRY_COMPARE_WITH_TIMEOUT(state->moved.load(),attempts,15000);
        QTRY_COMPARE_WITH_TIMEOUT(state->destroyed.load(),attempts,15000);QCOMPARE(state->finished.load(),attempts);
    }
    void systemCommandAndAssociationKeepTheirLaunchedProcess(){
#ifndef Q_OS_WIN
        QSKIP("Windows native Shell command invocation");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto token=QUuid::createUuid().toString(QUuid::Id128);
        const auto extension=QStringLiteral(".crftest")+token;const auto programId=QStringLiteral("CRoundedFrame.Test.")+token;
        QSettings classes("HKEY_CURRENT_USER\\Software\\Classes",QSettings::NativeFormat);
        const auto cleanup=qScopeGuard([&]{classes.remove(extension);classes.remove(programId);classes.sync();SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);});
        const auto script=directory.filePath("fixture.cmd"),target=directory.filePath("item"+extension),receipt=directory.filePath("receipt.txt");
        const QByteArray scriptText="@echo off\r\nping -n 2 127.0.0.1 >nul\r\necho alive>\"%~dp0receipt.txt\"\r\n";QFile file(script);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(scriptText),qint64(scriptText.size()));file.close();
        QFile selected(target);QVERIFY(selected.open(QIODevice::WriteOnly));selected.close();
        wchar_t system[MAX_PATH]{};QVERIFY(GetSystemDirectoryW(system,MAX_PATH)>0);const auto command=QStringLiteral("\"")+QDir::toNativeSeparators(QDir(QString::fromWCharArray(system)).filePath("cmd.exe"))+QStringLiteral("\" /d /c \"")+QDir::toNativeSeparators(script)+QStringLiteral("\"");
        classes.setValue(extension+"/.",programId);classes.setValue(extension+"/OpenWithProgids/"+programId,QString());classes.setValue(programId+"/.","CRF test handler");
        classes.setValue(programId+"/shell/open/command/.",command);classes.setValue(programId+"/shell/crfprobe/.","CRF probe");classes.setValue(programId+"/shell/crfprobe/command/.",command);classes.sync();QCOMPARE(classes.status(),QSettings::NoError);
        SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);FileShellCommands commands;commands.setContext(directory.path(),{target},{false});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        QString nativeId,associationId;for(const auto &value:commands.currentRows()){const auto row=value.toMap();const auto verb=row.value("verb").toString();if(verb.compare("crfprobe",Qt::CaseInsensitive)==0)nativeId=row.value("id").toString();if(verb.startsWith("assoc:")&&QFileInfo(verb.mid(6)).fileName().compare("cmd.exe",Qt::CaseInsensitive)==0)associationId=row.value("id").toString();}
        QVERIFY2(!nativeId.isEmpty(),"The registered native verb must be discoverable");QVERIFY2(!associationId.isEmpty(),"The registered association must be discoverable");
        for(const auto &id:{nativeId,associationId}){QFile::remove(receipt);bool done=false,okay=false;FileShellCommands::invoke(commands.context(),id,0,[&](QVariantMap result){okay=result.value("ok").toBool();done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);QVERIFY(okay);QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(receipt),10000);}
#endif
    }
    void shellInvocationKeepsLaunchedProgramsAlive(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell invocation job ownership");
#else
        const auto role=qgetenv("FRAME_SHELL_BREAKAWAY_TEST");
        const auto marker=qEnvironmentVariable("FRAME_SHELL_BREAKAWAY_MARKER");
        if(role=="target"){
            QTest::qWait(1200);QFile file(marker);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("alive"),qint64(5));return;
        }
        if(role=="helper"){
            qputenv("FRAME_SHELL_BREAKAWAY_TEST","target");const auto executable=QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
            auto command=(QStringLiteral("\"")+executable+QStringLiteral("\" shellInvocationKeepsLaunchedProgramsAlive")).toStdWString();
            STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
            QVERIFY(CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process));
            CloseHandle(process.hThread);CloseHandle(process.hProcess);return;
        }
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto output=directory.filePath("survived");
        auto *helper=new QProcess;auto env=QProcessEnvironment::systemEnvironment();env.insert("FRAME_SHELL_BREAKAWAY_TEST","helper");env.insert("FRAME_SHELL_BREAKAWAY_MARKER",output);helper->setProcessEnvironment(env);
        QVERIFY(BackgroundProcess::prepareShellExtensions(*helper,true));helper->start(QCoreApplication::applicationFilePath(),{"shellInvocationKeepsLaunchedProgramsAlive"});
        QVERIFY(helper->waitForStarted(5000));QVERIFY(helper->waitForFinished(5000));QCOMPARE(helper->exitCode(),0);
        BackgroundProcess::retire(*helper,0);delete helper;
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(output),5000);QFile receipt(output);QVERIFY(receipt.open(QIODevice::ReadOnly));QCOMPARE(receipt.readAll(),QByteArray("alive"));
#endif
    }
    void cancelledShellHelperRetiresItsProcessTree(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell helper job retirement");
#else
        const auto role=qgetenv("FRAME_SHELL_CANCEL_TREE_ROLE");
        if(role=="grandchild"){QTest::qWait(30000);return;}
        if(role=="helper"){
            qputenv("FRAME_SHELL_CANCEL_TREE_ROLE","grandchild");
            auto command=(QStringLiteral("\"")+QDir::toNativeSeparators(QCoreApplication::applicationFilePath())+
                QStringLiteral("\" cancelledShellHelperRetiresItsProcessTree")).toStdWString();
            STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
            QVERIFY(CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process));
            QFile marker(qEnvironmentVariable("FRAME_SHELL_CANCEL_TREE_MARKER"));QVERIFY(marker.open(QIODevice::WriteOnly));
            marker.write(QByteArray::number(process.dwProcessId));marker.close();CloseHandle(process.hThread);CloseHandle(process.hProcess);
            if(!qEnvironmentVariableIsSet("FRAME_SHELL_EXIT_HELPER_FIRST"))QTest::qWait(30000);return;
        }
        QTemporaryDir dir;QVERIFY(dir.isValid());const auto marker=dir.filePath("child-pid");
        QProcess helper;auto env=QProcessEnvironment::systemEnvironment();env.insert("FRAME_SHELL_CANCEL_TREE_ROLE","helper");env.insert("FRAME_SHELL_CANCEL_TREE_MARKER",marker);helper.setProcessEnvironment(env);
        QVERIFY(BackgroundProcess::prepareShellExtensions(helper));helper.start(QCoreApplication::applicationFilePath(),{"cancelledShellHelperRetiresItsProcessTree"});
        QVERIFY(helper.waitForStarted(5000));
        const auto cleanup=qScopeGuard([&]{if(helper.state()!=QProcess::NotRunning)BackgroundProcess::retire(helper,1000);});
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(marker).size()>0,10000);QFile pidFile(marker);QVERIFY(pidFile.open(QIODevice::ReadOnly));bool okay=false;
        const auto pid=pidFile.readAll().toULong(&okay);QVERIFY(okay);const auto process=OpenProcess(SYNCHRONIZE,FALSE,DWORD(pid));QVERIFY(process);
        const auto close=qScopeGuard([&]{CloseHandle(process);});
        QElapsedTimer elapsed;elapsed.start();BackgroundProcess::retire(helper,1000);
        QVERIFY2(elapsed.elapsed()<2500,"Helper retirement delayed cancellation");
        QCOMPARE(helper.state(),QProcess::NotRunning);QCOMPARE(WaitForSingleObject(process,5000),DWORD(WAIT_OBJECT_0));
#endif
    }
    void finishedShellHelperRetiresRemainingJobChildren(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell helper job retirement");
#else
        QTemporaryDir dir;QVERIFY(dir.isValid());const auto marker=dir.filePath("child-pid");
        QProcess helper;auto env=QProcessEnvironment::systemEnvironment();env.insert("FRAME_SHELL_CANCEL_TREE_ROLE","helper");
        env.insert("FRAME_SHELL_CANCEL_TREE_MARKER",marker);env.insert("FRAME_SHELL_EXIT_HELPER_FIRST","1");helper.setProcessEnvironment(env);
        QVERIFY(BackgroundProcess::prepareShellExtensions(helper));helper.start(QCoreApplication::applicationFilePath(),{"cancelledShellHelperRetiresItsProcessTree"});
        QVERIFY(helper.waitForStarted(5000));QVERIFY(helper.waitForFinished(10000));QCOMPARE(helper.exitCode(),0);
        QFile file(marker);QVERIFY(file.open(QIODevice::ReadOnly));bool okay=false;const auto pid=file.readAll().toULong(&okay);QVERIFY(okay);
        const auto process=OpenProcess(SYNCHRONIZE|PROCESS_TERMINATE,FALSE,DWORD(pid));QVERIFY(process);
        const auto cleanup=qScopeGuard([&]{TerminateProcess(process,1);CloseHandle(process);});
        QCOMPARE(WaitForSingleObject(process,0),DWORD(WAIT_TIMEOUT));
        BackgroundProcess::retire(helper,0);
        QCOMPARE(WaitForSingleObject(process,5000),DWORD(WAIT_OBJECT_0));
#endif
    }
    void ordinaryTabSnapshotDoesNotProbeAncestorVolumeCapacity(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        auto *volumes=FileVolumes::instance();QTRY_VERIFY_WITH_TIMEOUT(!volumes->m_job&&!volumes->m_capacityRequestQueued,15000);
        const auto savedVolumes=volumes->m_volumes;const auto savedRoots=volumes->m_rootPaths;const auto savedKnown=volumes->m_topologyKnown;
        const auto restore=qScopeGuard([&]{volumes->m_volumes=savedVolumes;volumes->m_rootPaths=savedRoots;volumes->m_topologyKnown=savedKnown;});
        const auto path=QDir::fromNativeSeparators(directory.path());
#ifdef Q_OS_WIN
        const auto root=path.left(3);
#else
        const auto root=QStringLiteral("/");
#endif
        const auto identity=LocalFiles::pathIdentity(root);volumes->m_volumes.clear();volumes->m_rootPaths={identity};volumes->m_topologyKnown=true;
        LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
        source.adoptSearchEntries(path,{QVariantMap{{"name","child"},{"folder",true}}},true);
        QVERIFY(source.isDirectoryLoaded(path));QVERIFY(LocalFileSnapshot::capture(&source,path,{}));
        QVERIFY(!volumes->m_capacityRequestQueued);QVERIFY(!volumes->m_jobCapacity);QVERIFY(!volumes->m_pendingCapacity);
        volumes->m_volumes.insert(identity,{1000,250});
        source.adoptSearchEntries({}, {QVariantMap{{"name",root},{"path",root},{"folder",true},{"listedRoot",true}}},true);
        QVERIFY(source.isDirectoryLoaded({}));const auto rows=LocalFileSnapshot::capture(&source,{},{});QVERIFY(rows);
        LocalFileSnapshot computer(rows,&source,nullptr);const auto volume=computer.indexForPath(root);QVERIFY(volume.isValid());
        QCOMPARE(volume.data(FileModel::VolumeTotalRole).toLongLong(),qint64(1000));
        QCOMPARE(volume.data(FileModel::VolumeAvailableRole).toLongLong(),qint64(250));
    }
    void linuxSessionGuardianReusesAndReleasesOnIdle(){
#ifndef Q_OS_LINUX
        QSKIP("Linux native session guardian");
#else
        QThreadPool pool;pool.setMaxThreadCount(1);pool.setExpiryTimeout(100);
        QVariantMap first,second;std::atomic_bool done{false};QSemaphore release;
        const QVariantList items{QVariantMap{{"path",QDir::homePath()},{"kind","folder"},{"side",32}}};
        pool.start(QRunnable::create([&]{const auto cancel=std::make_shared<std::atomic_bool>(false);
            first=FileShellCommands::readArtworkBatchInWorker(items,cancel);
            second=FileShellCommands::readArtworkBatchInWorker(items,cancel);done.store(true);release.acquire();}));
        const auto cleanup=qScopeGuard([&]{release.release();pool.waitForDone();});
        QTRY_VERIFY_WITH_TIMEOUT(done.load(),15000);QVERIFY(first.value("ok").toBool());QVERIFY(second.value("ok").toBool());
        const auto pid=first.value("helperPid").toLongLong();QVERIFY(pid>0);QCOMPARE(second.value("helperPid").toLongLong(),pid);
        QTRY_VERIFY_WITH_TIMEOUT(BackgroundProcess::productHelperProcessIds().contains(pid),5000);
        release.release();QTRY_VERIFY_WITH_TIMEOUT(!BackgroundProcess::productHelperProcessIds().contains(pid),10000);
#endif
    }
    void linuxSessionFallsBackWhenGuardianMissing(){
#ifndef Q_OS_LINUX
        QSKIP("Linux native session guardian fallback");
#else
        if(qEnvironmentVariableIsSet("FRAME_SESSION_GUARDIAN_MISSING")){
            const auto product=QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product));
            QVERIFY(!QFileInfo::exists(product+QStringLiteral("-session")));
            QThreadPool pool;pool.setMaxThreadCount(1);QVariantMap first,second;std::atomic_bool done{false};QSemaphore release;
            const QVariantList items{QVariantMap{{"path",QDir::homePath()},{"kind","folder"},{"side",32}}};
            pool.start(QRunnable::create([&]{const auto cancel=std::make_shared<std::atomic_bool>(false);
                first=FileShellCommands::readArtworkBatchInWorker(items,cancel);second=FileShellCommands::readArtworkBatchInWorker(items,cancel);
                done.store(true);release.acquire();}));
            const auto cleanup=qScopeGuard([&]{release.release();pool.waitForDone();});
            QTRY_VERIFY_WITH_TIMEOUT(done.load(),15000);QVERIFY(first.value("ok").toBool());QVERIFY(second.value("ok").toBool());
            const auto pid=first.value("helperPid").toLongLong();QVERIFY(pid>0);QCOMPARE(second.value("helperPid").toLongLong(),pid);
            QCOMPARE(QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).symLinkTarget(),QFileInfo(product).canonicalFilePath());
            return;
        }
        QTemporaryDir dir;QVERIFY(dir.isValid());const auto current=QCoreApplication::applicationFilePath();
        const auto testCopy=dir.filePath(QFileInfo(current).fileName());
        const auto product=QString::fromLatin1(ApplicationInfo::product);
        const auto productSource=QDir(QCoreApplication::applicationDirPath()).filePath(product);
        QVERIFY(QFile::copy(current,testCopy));QVERIFY(QFile::copy(productSource,dir.filePath(product)));
        QProcess isolated;auto env=QProcessEnvironment::systemEnvironment();env.insert("FRAME_SESSION_GUARDIAN_MISSING","1");isolated.setProcessEnvironment(env);
        isolated.setProcessChannelMode(QProcess::MergedChannels);isolated.start(testCopy,{"linuxSessionFallsBackWhenGuardianMissing"});
        QVERIFY(isolated.waitForStarted(5000));QVERIFY(isolated.waitForFinished(30000));
        const auto output=isolated.readAll();QVERIFY2(isolated.exitStatus()==QProcess::NormalExit&&isolated.exitCode()==0,output.constData());
        QVERIFY2(output.contains("Native session guardian failed to start; using direct helper"),output.constData());
#endif
    }
    void linuxSessionGuardianStopsAfterParentCrash(){
#if !defined(Q_OS_LINUX) || !defined(SYS_pidfd_open) || !defined(SYS_pidfd_send_signal)
        QSKIP("Linux pidfd is required for identity-safe cleanup");
#else
        const auto executable=QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product));
        if(qEnvironmentVariableIsSet("FRAME_SESSION_CRASH_DRIVER")){
            const auto program=(executable+QStringLiteral("-session")).toLocal8Bit(),worker=executable.toLocal8Bit();
            const auto parent=QByteArray::number(getpid());const auto guardian=fork();if(guardian<0)_exit(125);
            if(guardian==0){execl(program.constData(),program.constData(),parent.constData(),worker.constData(),nullptr);_exit(127);}
            QFile marker(qEnvironmentVariable("FRAME_SESSION_GUARDIAN_MARKER"));if(!marker.open(QIODevice::WriteOnly))_exit(125);
            marker.write(QByteArray::number(guardian));marker.close();const auto ready=qEnvironmentVariable("FRAME_SESSION_CRASH_READY");
            for(int i=0;i<500&&!QFileInfo::exists(ready);++i)QThread::msleep(10);
            _exit(QFileInfo::exists(ready)?0:125);
        }
        QTemporaryDir dir;QVERIFY(dir.isValid());const auto marker=dir.filePath("guardian"),ready=dir.filePath("ready");
        QProcess driver;auto env=QProcessEnvironment::systemEnvironment();env.insert("FRAME_SESSION_CRASH_DRIVER","1");
        env.insert("FRAME_SESSION_GUARDIAN_MARKER",marker);env.insert("FRAME_SESSION_CRASH_READY",ready);driver.setProcessEnvironment(env);
        driver.start(QCoreApplication::applicationFilePath(),{"linuxSessionGuardianStopsAfterParentCrash"});QVERIFY(driver.waitForStarted(5000));
        const auto stop=qScopeGuard([&]{if(driver.state()!=QProcess::NotRunning){driver.kill();driver.waitForFinished(1000);}});
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(marker).size()>0,5000);QFile file(marker);QVERIFY(file.open(QIODevice::ReadOnly));
        bool okay=false;const auto guardian=file.readAll().trimmed().toLongLong(&okay);QVERIFY(okay);QVERIFY(guardian>0);
        const int guardianFd=int(::syscall(SYS_pidfd_open,pid_t(guardian),0));QVERIFY(guardianFd>=0);
        const auto closeGuardian=qScopeGuard([&]{::syscall(SYS_pidfd_send_signal,guardianFd,SIGKILL,nullptr,0);::close(guardianFd);});
        qint64 worker=0;const auto findWorker=[&]{QFile children(QStringLiteral("/proc/%1/task/%1/children").arg(guardian));
            if(!children.open(QIODevice::ReadOnly))return false;bool valid=false;const auto value=children.readAll().trimmed().toLongLong(&valid);
            if(!valid||value<=0)return false;worker=value;return true;};
        QTRY_VERIFY_WITH_TIMEOUT(findWorker(),5000);const int workerFd=int(::syscall(SYS_pidfd_open,pid_t(worker),0));QVERIFY(workerFd>=0);
        const auto closeWorker=qScopeGuard([&]{::syscall(SYS_pidfd_send_signal,workerFd,SIGKILL,nullptr,0);::close(workerFd);});
        QFile signal(ready);QVERIFY(signal.open(QIODevice::WriteOnly));signal.close();QVERIFY(driver.waitForFinished(5000));QCOMPARE(driver.exitCode(),0);
        pollfd processes[]{{guardianFd,POLLIN,0},{workerFd,POLLIN,0}};
        QTRY_VERIFY_WITH_TIMEOUT(::poll(processes,2,0)==2,5000);
#endif
    }
    void identicalArtworkRequestsShareInFlightWork(){
        QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(root.path(),false));auto *icons=SystemFileIcons::instance();
        bool cacheReady=false;icons->whenCacheReady(this,[&]{cacheReady=true;});QTRY_VERIFY_WITH_TIMEOUT(cacheReady,15000);
        QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
        auto *pool=qApp->findChild<QThreadPool *>("systemArtworkWorkers");QVERIFY(pool);
        auto *cachePool=qApp->findChild<QThreadPool *>("systemArtworkCacheWorker");QVERIFY(cachePool);
        QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release(2);pool->waitForDone(15000);cachePool->waitForDone(15000);});
        pool->start(QRunnable::create([&]{entered.release();release.acquire();}));cachePool->start(QRunnable::create([&]{entered.release();release.acquire();}));
        QTRY_COMPARE_WITH_TIMEOUT(entered.available(),2,15000);
        QObject owner;
        const auto before=icons->submittedJobs();const auto path=root.filePath("icon.uniqueartwork");
        const QVariantMap smallItem{{"path",path},{"modified",1},{"side",64}};
        const QVariantMap largeItem{{"path",path},{"modified",1},{"side",128}};
        bool joined=false,larger=false,firstStamp=false,secondStamp=false,cacheOnly=false,destroyedCalled=false,invalidCalled=false;
        icons->request(path,false,64,true,1);
        icons->preparePresentation({smallItem},&owner,[]{return true;},[&]{joined=true;});
        auto *destroyed=new QObject;icons->preparePresentation({smallItem},destroyed,[]{return true;},[&]{destroyedCalled=true;});delete destroyed;
        icons->preparePresentation({smallItem},&owner,[]{return false;},[&]{invalidCalled=true;});
        icons->preparePresentation({largeItem},&owner,[]{return true;},[&]{larger=true;});
        icons->preparePresentation({smallItem},&owner,[]{return true;},[&]{cacheOnly=true;},true);
        const auto app=root.filePath("stamp.exe");
        icons->preparePresentation({QVariantMap{{"path",app},{"modified",111},{"side",64}}},&owner,[]{return true;},[&]{firstStamp=true;});
        icons->preparePresentation({QVariantMap{{"path",app},{"modified",222},{"side",64}}},&owner,[]{return true;},[&]{secondStamp=true;});
        QCOMPARE(icons->submittedJobs()-before,quint64(5));QVERIFY(!joined);
        release.release(2);QTRY_VERIFY_WITH_TIMEOUT(joined&&larger&&firstStamp&&secondStamp&&cacheOnly,20000);
        QVERIFY(!destroyedCalled);QVERIFY(!invalidCalled);QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,20000);
        QSemaphore enteredAgain,releaseAgain;const auto unblockAgain=qScopeGuard([&]{releaseAgain.release(2);pool->waitForDone(15000);cachePool->waitForDone(15000);});
        pool->start(QRunnable::create([&]{enteredAgain.release();releaseAgain.acquire();}));cachePool->start(QRunnable::create([&]{enteredAgain.release();releaseAgain.acquire();}));
        QTRY_COMPARE_WITH_TIMEOUT(enteredAgain.available(),2,15000);
        const auto iconRoot=RuntimePaths::iconCacheDirectory();QVERIFY(QDir().mkpath(iconRoot));
        QLockFile diskLock(QDir(iconRoot).filePath("cache.lock"));diskLock.setStaleLockTime(0);QVERIFY(diskLock.tryLock());
        const auto invalidatedPath=root.filePath("icon.invalidatedartwork");bool invalidatedCalled=false;
        icons->request(invalidatedPath,false,64,true);
        icons->preparePresentation({QVariantMap{{"path",invalidatedPath},{"side",64}}},&owner,[]{return true;},[&]{invalidatedCalled=true;});
        QVariantList cancelledBatch;for(int i=0;i<16;++i)cancelledBatch.append(QVariantMap{{"path",root.filePath(QString("x.cancelled%1").arg(i))},{"side",64}});
        icons->preparePresentation(cancelledBatch,&owner,[]{return true;},[&]{invalidatedCalled=true;});
        icons->invalidate();releaseAgain.release(2);QTRY_COMPARE_WITH_TIMEOUT(pool->activeThreadCount(),0,2500);
        QCoreApplication::processEvents();QVERIFY(!invalidatedCalled);QCOMPARE(icons->runningJobs(),0);diskLock.unlock();
    }
    void nativeAssociationArtworkAgreesWithFullMenu(){
#ifndef Q_OS_WIN
        QSKIP("Windows association artwork");
#else
        QTemporaryDir data;QVERIFY(data.isValid());QStringList paths;
        for(const auto &name:{"fixture.txt","fixture.md"}){const auto path=data.filePath(name);QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("fixture\n");file.close();paths.append(path);}
        const auto query=[&](const QString &operation,const QStringList &selected){
            QProcess helper;helper.start(QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe"),{"--file-shell-host"});
            if(!helper.waitForStarted(5000))return QVariantMap{};
            helper.write(QJsonDocument::fromVariant(QVariantMap{{"operation",operation},{"directory",data.path()},{"paths",selected},{"includeCatalog",false}}).toJson(QJsonDocument::Compact));
            helper.closeWriteChannel();if(!helper.waitForFinished(15000)){helper.kill();helper.waitForFinished();return QVariantMap{};}
            return QJsonDocument::fromJson(helper.readAllStandardOutput()).object().toVariantMap();
        };
        for(const auto &selection:{QStringList{paths.first()},QStringList{paths.last()},paths}){
            const auto direct=query("associations",selection),full=query("list",selection);QVERIFY(direct.value("ok").toBool());QVERIFY(full.value("ok").toBool());
            QMap<QString,QVariantMap> expected,actual;
            for(const auto &value:direct.value("rows").toList()){const auto row=value.toMap();if(row.value("verb").toString().startsWith("assoc:"))expected.insert(row.value("id").toString(),row);}
            for(const auto &value:full.value("rows").toList()){const auto row=value.toMap();if(row.value("verb").toString().startsWith("assoc:"))actual.insert(row.value("id").toString(),row);}
            QCOMPARE(actual.keys(),expected.keys());
            for(auto it=expected.cbegin();it!=expected.cend();++it){
                QCOMPARE(actual.value(it.key()).value("title"),it.value().value("title"));
                QCOMPARE(actual.value(it.key()).value("icon"),it.value().value("icon"));
            }
        }
#endif
    }
    void shellSelectionUsesNativePathIdentity(){
        const QString existing=QStringLiteral("C:/Folder/Example.txt"),variant=QStringLiteral("c:/folder/example.txt");
        const QString other=QStringLiteral("C:/Folder/Other.txt");
#ifdef Q_OS_WIN
        QCOMPARE(FileShellRegistration::mergeSelection({existing},{variant},1),QStringList{existing});
        QCOMPARE(FileShellRegistration::mergeSelection({existing,other},{variant},0),QStringList{other});
#else
        QCOMPARE(FileShellRegistration::mergeSelection({existing},{variant},1),(QStringList{existing,variant}));
        QCOMPARE(FileShellRegistration::mergeSelection({existing,other},{variant},0),(QStringList{existing,other}));
#endif
        QCOMPARE(FileShellRegistration::mergeSelection({other},{existing},5),QStringList{existing});
    }
    void thunarCustomActionsRespectSelectionAndQuotePaths(){
#ifdef Q_OS_WIN
        QSKIP("Thunar custom actions are Linux-specific");
#else
        QTemporaryDir root;QVERIFY(root.isValid());QVERIFY(QDir(root.path()).mkpath("Thunar"));
        const auto previous=qgetenv("XDG_CONFIG_HOME");qputenv("XDG_CONFIG_HOME",root.path().toUtf8());
        const auto restore=qScopeGuard([&]{if(previous.isNull())qunsetenv("XDG_CONFIG_HOME");else qputenv("XDG_CONFIG_HOME",previous);});
        QFile script(root.filePath("capture.sh"));QVERIFY(script.open(QIODevice::WriteOnly));QVERIFY(script.write("printf '%s' \"$1\" > \"$2\"\n")>0);script.close();
        const auto output=root.filePath("captured.txt");QFile xml(root.filePath("Thunar/uca.xml"));QVERIFY(xml.open(QIODevice::WriteOnly));
        xml.write((QString("<actions><action><name>Folder action</name><unique-id>folder</unique-id><patterns>*</patterns><command>/bin/sh %1 %%f %2</command><directories/></action><action><name>Text action</name><unique-id>text</unique-id><patterns>*.txt</patterns><command>/bin/true %%f</command><text-files/></action></actions>").arg(script.fileName(),output).replace("%%f","%f")).toUtf8());xml.close();
        const auto actions=ThunarCustomActions::read();QCOMPARE(actions.size(),2);QVERIFY(QDir(root.path()).mkdir("dir 'with spaces"));
        const auto dir=root.filePath("dir 'with spaces");QFile file(root.filePath("word file.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QVERIFY(ThunarCustomActions::applies(actions[0],{dir}));QVERIFY(!ThunarCustomActions::applies(actions[0],{file.fileName()}));
        QVERIFY(ThunarCustomActions::applies(actions[1],{file.fileName()}));QVERIFY(!ThunarCustomActions::applies(actions[1],{dir}));
        QVERIFY(ThunarCustomActions::identity(actions[0])!=ThunarCustomActions::identity(actions[1]));QVERIFY(ThunarCustomActions::launch(actions[0],{dir},root.path()));
        QTRY_VERIFY(QFileInfo::exists(output));QFile captured(output);QVERIFY(captured.open(QIODevice::ReadOnly));QCOMPARE(QString::fromUtf8(captured.readAll()),dir);
#endif
    }
    void shortcutNativeCommandInventory(){
#ifndef Q_OS_WIN
        QSKIP("Windows shortcut command");
#else
        QTemporaryDir folder;QVERIFY(folder.isValid());const auto path=folder.filePath("probe.lnk");
        const auto init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);const auto done=qScopeGuard([&]{if(SUCCEEDED(init))CoUninitialize();});
        IShellLinkW *link=nullptr;QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
        const auto release=qScopeGuard([&]{link->Release();});QVERIFY(SUCCEEDED(link->SetPath(L"C:\\Windows\\System32\\notepad.exe")));
        IPersistFile *persist=nullptr;QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));
        const auto releasePersist=qScopeGuard([&]{persist->Release();});QVERIFY(SUCCEEDED(persist->Save(reinterpret_cast<LPCWSTR>(path.utf16()),TRUE)));
        FileShellCommands commands;commands.setContext(folder.path(),{path},{false});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        for(const auto &value:commands.currentRows()){const auto row=value.toMap();qInfo()<<"shortcut-command"<<row.value("title")<<row.value("verb")<<row.value("id");}
#endif
    }
    void shortcutLocationAppearsInOpenColdMenuAndOpensTarget(){
#ifndef Q_OS_WIN
        QSKIP("Windows shortcut command");
#else
        QTemporaryDir folder;QVERIFY(folder.isValid());const auto first=folder.filePath("first.lnk"),second=folder.filePath("second.lnk");
        const auto init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);const auto done=qScopeGuard([&]{if(SUCCEEDED(init))CoUninitialize();});
        IShellLinkW *link=nullptr;QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
        const auto releaseLink=qScopeGuard([&]{link->Release();});QVERIFY(QDir(folder.path()).mkdir("destination"));const auto target=folder.filePath("destination/target.txt");QFile file(target);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QVERIFY(SUCCEEDED(link->SetPath(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(target).utf16()))));IPersistFile *persist=nullptr;
        QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));const auto releasePersist=qScopeGuard([&]{persist->Release();});
        QVERIFY(SUCCEEDED(persist->Save(reinterpret_cast<LPCWSTR>(first.utf16()),TRUE)));QVERIFY(SUCCEEDED(persist->Save(reinterpret_cast<LPCWSTR>(second.utf16()),TRUE)));
        FileShellCommands inventory;inventory.setContext(folder.path(),{first},{false});QTRY_VERIFY_WITH_TIMEOUT(inventory.ready(),15000);
        QVariantMap choice;for(const auto &value:inventory.currentRows())if(value.toMap().value("verb").toString().compare("opencontaining",Qt::CaseInsensitive)==0)choice=value.toMap();
        QVERIFY(!choice.isEmpty());const auto id=choice.value("id").toString();const bool chosen=inventory.isChosen(id);QVERIFY(inventory.setChosen(choice,true));
        const auto restore=qScopeGuard([&]{if(!chosen)inventory.setChosen(choice,false);});
        TemplateWindow window;window.resize(1000,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *page=window.findChild<FilesPage *>();QVERIFY(page);QVERIFY(page->browser()->navigate(folder.path()));
        QTRY_VERIFY(page->browser()->settleRestoration());auto *commands=page->findChild<FileShellCommands *>();QVERIFY(commands);auto *tabs=WindowFolderTabs::forBrowser(page->browser());QVERIFY(tabs);
        auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers");QVERIFY(pool);QSemaphore started,release;
        const auto unblock=qScopeGuard([&]{release.release(3);pool->waitForDone(15000);});
        for(int i=0;i<3;++i)pool->start(QRunnable::create([&]{started.release();release.acquire();}));QTRY_COMPARE_WITH_TIMEOUT(started.available(),3,15000);
        page->browser()->selectIds({second});bool observed=false;MenuShowProbe probe;probe.owner=page;probe.menuName="fileContextMenu";
        const auto unwatch=qScopeGuard([&]{qApp->removeEventFilter(&probe);});qApp->installEventFilter(&probe);
        probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{
            const auto close=qScopeGuard([&]{menu->close();});QVERIFY(!commands->rootReady());
            QAction *firstFrame=nullptr;for(auto *action:menu->actions())if(action->property("menuRowId").toString()==id)firstFrame=action;
            QVERIFY(firstFrame);QVERIFY(firstFrame->isEnabled());release.release(3);
            QTRY_VERIFY_WITH_TIMEOUT(commands->rootReady(),15000);QAction *entry=nullptr;
            QTRY_VERIFY_WITH_TIMEOUT([&]{for(auto *action:menu->actions())if(action->property("menuRowId").toString()==id){entry=action;return true;}return false;}(),15000);
            auto *presented=qobject_cast<QWidgetAction *>(entry);QVERIFY(presented);auto *widget=presented->defaultWidget();QVERIFY(widget);
            auto *button=widget->findChild<QAbstractButton *>();QVERIFY(button);QTest::mouseClick(button,Qt::LeftButton);
            QTRY_COMPARE_WITH_TIMEOUT(tabs->count(),2,15000);QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(page->browser()->directory()),LocalFiles::pathIdentity(QFileInfo(target).absolutePath()),15000);
            QTRY_VERIFY_WITH_TIMEOUT(page->browser()->selectedIds().contains(target),15000);observed=true;
        },Qt::QueuedConnection);};
        auto *view=page->browser()->activeView();QTRY_VERIFY(!view->selectionModel()->selectedRows(0).isEmpty());const auto index=view->selectionModel()->selectedRows(0).first();
        page->browser()->moreRequested(view->viewport()->mapToGlobal(view->visualRect(index).center()));QVERIFY(observed);
#endif
    }
    void submenuSpeculationHasOneSlotAndDoesNotBlockForeground(){
        QTemporaryDir folder;QVERIFY(folder.isValid());
        const QVariantMap context{{"directory",folder.path()},{"paths",QStringList{}}};
        QObject owner;bool warm=false;
        QVERIFY(FileShellCommands::resolveSubmenu(context,{"first test branch"},&owner,[&](QVariantList){warm=true;},true));
        QTRY_VERIFY_WITH_TIMEOUT(warm,15000);
        auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation");QVERIFY(pool);QCOMPARE(pool->maxThreadCount(),1);
        QSemaphore started,release;auto unblock=qScopeGuard([&]{release.release();pool->waitForDone(15000);});
        pool->start(QRunnable::create([&]{started.release();release.acquire();}));QTRY_COMPARE_WITH_TIMEOUT(started.available(),1,5000);
        bool second=false;
        QVERIFY(FileShellCommands::resolveSubmenu(context,{"second test branch"},&owner,[&](QVariantList){second=true;},true));
        bool foreground=false;QVERIFY(FileShellCommands::resolveSubmenu(context,{"third test branch"},&owner,[&](QVariantList){foreground=true;}));
        QTRY_VERIFY_WITH_TIMEOUT(foreground,15000);
        QVERIFY(!second);release.release();QTRY_VERIFY_WITH_TIMEOUT(second,15000);
        unblock.dismiss();
    }
    void nativeSubmenuInitializesEveryRequestedAncestorAndUsesUncheckedArtwork(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell HMENU fixture");
#else
        struct Fixture final:IContextMenu3 {
            HMENU parent=nullptr,child=nullptr;int initialized=0;
            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void **out)override{if(!out)return E_POINTER;*out=nullptr;if(id==IID_IUnknown||id==IID_IContextMenu||id==IID_IContextMenu2||id==IID_IContextMenu3){*out=static_cast<IContextMenu3 *>(this);return S_OK;}return E_NOINTERFACE;}
            ULONG STDMETHODCALLTYPE AddRef()override{return 1;} ULONG STDMETHODCALLTYPE Release()override{return 1;}
            HRESULT STDMETHODCALLTYPE QueryContextMenu(HMENU,UINT,UINT,UINT,UINT)override{return E_NOTIMPL;}
            HRESULT STDMETHODCALLTYPE InvokeCommand(LPCMINVOKECOMMANDINFO)override{return E_NOTIMPL;}
            HRESULT STDMETHODCALLTYPE GetCommandString(UINT_PTR,UINT,UINT *,LPSTR,UINT)override{return E_NOTIMPL;}
            HRESULT STDMETHODCALLTYPE HandleMenuMsg(UINT message,WPARAM w,LPARAM l)override{return HandleMenuMsg2(message,w,l,nullptr);}
            HRESULT STDMETHODCALLTYPE HandleMenuMsg2(UINT message,WPARAM w,LPARAM,LRESULT *result)override{
                if(result)*result=0;if(message!=WM_INITMENUPOPUP)return E_NOTIMPL;
                const auto menu=reinterpret_cast<HMENU>(w);if(menu==parent){++initialized;AppendMenuW(parent,MF_POPUP,reinterpret_cast<UINT_PTR>(child),L"Nested");}
                else if(menu==child){++initialized;AppendMenuW(child,MF_STRING,41,L"Child");}return S_OK;
            }
        } fixture;
        HMENU root=CreatePopupMenu();QVERIFY(root);fixture.parent=CreatePopupMenu();fixture.child=CreatePopupMenu();QVERIFY(fixture.parent&&fixture.child);
        const auto cleanup=qScopeGuard([&]{DestroyMenu(root);});QVERIFY(AppendMenuW(root,MF_POPUP,reinterpret_cast<UINT_PTR>(fixture.parent),L"Root"));
        QCOMPARE(GetMenuItemCount(fixture.parent),0);NativeShellMenu::initialize(&fixture,nullptr,fixture.parent,0);
        QCOMPARE(GetMenuItemCount(fixture.parent),1);NativeShellMenu::initialize(&fixture,nullptr,fixture.child,0);
        QCOMPARE(GetMenuItemCount(fixture.child),1);QCOMPARE(fixture.initialized,2);
        const auto bitmap=CreateBitmap(2,2,1,32,nullptr);QVERIFY(bitmap);const auto freeBitmap=qScopeGuard([&]{DeleteObject(bitmap);});
        MENUITEMINFOW inserted{};inserted.cbSize=sizeof(inserted);inserted.fMask=MIIM_BITMAP|MIIM_CHECKMARKS;
        inserted.hbmpItem=HBMMENU_CALLBACK;inserted.hbmpUnchecked=bitmap;QVERIFY(SetMenuItemInfoW(fixture.child,0,TRUE,&inserted));
        MENUITEMINFOW read{};read.cbSize=sizeof(read);read.fMask=MIIM_BITMAP|MIIM_CHECKMARKS;QVERIFY(GetMenuItemInfoW(fixture.child,0,TRUE,&read));
        const auto convert=[bitmap](HBITMAP value){return value==bitmap?QStringLiteral("unchecked"):QString();};
        QCOMPARE(NativeShellMenu::artwork(read,convert),QStringLiteral("unchecked"));read.hbmpUnchecked=nullptr;
        QVERIFY(NativeShellMenu::artwork(read,convert).isEmpty());
#endif
    }
    void callbackBitmapOffscreenFixtureMeasuresAndDrawsOnlyItsRectangle(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell callback bitmap fixture");
#else
        struct Fixture final:IContextMenu3 {
            int measured=0,drawn=0,mode=0;bool valid=true;quint32 *pixels=nullptr;
            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void **out)override{if(!out)return E_POINTER;*out=nullptr;if(id==IID_IUnknown||id==IID_IContextMenu||id==IID_IContextMenu2||id==IID_IContextMenu3){*out=static_cast<IContextMenu3 *>(this);return S_OK;}return E_NOINTERFACE;}
            ULONG STDMETHODCALLTYPE AddRef()override{return 1;} ULONG STDMETHODCALLTYPE Release()override{return 1;}
            HRESULT STDMETHODCALLTYPE QueryContextMenu(HMENU,UINT,UINT,UINT,UINT)override{return E_NOTIMPL;}
            HRESULT STDMETHODCALLTYPE InvokeCommand(LPCMINVOKECOMMANDINFO)override{return E_NOTIMPL;}
            HRESULT STDMETHODCALLTYPE GetCommandString(UINT_PTR,UINT,UINT *,LPSTR,UINT)override{return E_NOTIMPL;}
            HRESULT STDMETHODCALLTYPE HandleMenuMsg(UINT message,WPARAM w,LPARAM l)override{return HandleMenuMsg2(message,w,l,nullptr);}
            HRESULT STDMETHODCALLTYPE HandleMenuMsg2(UINT message,WPARAM,LPARAM l,LRESULT *result)override{
                if(result)*result=0;
                if(message==WM_MEASUREITEM){if(mode==3)return E_NOTIMPL;auto *measure=reinterpret_cast<MEASUREITEMSTRUCT *>(l);valid&=measure&&measure->CtlType==ODT_MENU&&measure->itemID==41;if(!valid)return E_INVALIDARG;measure->itemWidth=mode==4?65535:12;measure->itemHeight=mode==4?65535:8;++measured;return S_OK;}
                if(message==WM_DRAWITEM){auto *draw=reinterpret_cast<DRAWITEMSTRUCT *>(l);valid&=draw&&draw->CtlType==ODT_MENU&&draw->itemID==41&&draw->hDC;if(!valid)return E_INVALIDARG;
                    if(mode==3)return E_NOTIMPL;if(mode==1||mode==2){if(!pixels)return E_FAIL;for(int y=draw->rcItem.top;y<draw->rcItem.bottom;++y)for(int x=draw->rcItem.left;x<draw->rcItem.right;++x)pixels[y*16+x]=(mode==1?0xff2060c0u:0x80103060u);++drawn;return S_OK;}
                    const auto brush=CreateSolidBrush(RGB(32,96,192));if(!brush)return E_OUTOFMEMORY;const auto filled=FillRect(draw->hDC,&draw->rcItem,brush);DeleteObject(brush);if(!filled)return E_FAIL;++drawn;return S_OK;}
                return E_NOTIMPL;
            }
        } fixture;
        HMENU menu=CreatePopupMenu();QVERIFY(menu);const auto freeMenu=qScopeGuard([&]{DestroyMenu(menu);});
        QVERIFY(AppendMenuW(menu,MF_STRING,41,L"Callback"));MENUITEMINFOW item{};item.cbSize=sizeof(item);item.fMask=MIIM_BITMAP;item.hbmpItem=HBMMENU_CALLBACK;QVERIFY(SetMenuItemInfoW(menu,0,TRUE,&item));
        MENUITEMINFOW read{};read.cbSize=sizeof(read);read.fMask=MIIM_BITMAP;QVERIFY(GetMenuItemInfoW(menu,0,TRUE,&read));QVERIFY(read.hbmpItem==HBMMENU_CALLBACK);
        MEASUREITEMSTRUCT measure{};measure.CtlType=ODT_MENU;measure.itemID=41;LRESULT result=0;
        QCOMPARE(fixture.HandleMenuMsg2(WM_MEASUREITEM,0,reinterpret_cast<LPARAM>(&measure),&result),HRESULT(S_OK));QCOMPARE(measure.itemWidth,UINT(12));QCOMPARE(measure.itemHeight,UINT(8));
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=16;info.bmiHeader.biHeight=-12;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        void *bits=nullptr;HDC dc=CreateCompatibleDC(nullptr);QVERIFY(dc);const auto freeDc=qScopeGuard([&]{DeleteDC(dc);});
        HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);QVERIFY(bitmap&&bits);const auto freeBitmap=qScopeGuard([&]{DeleteObject(bitmap);});
        const auto old=SelectObject(dc,bitmap);QVERIFY(old&&old!=HGDI_ERROR);const auto restore=qScopeGuard([&]{SelectObject(dc,old);});
        auto *pixels=static_cast<quint32 *>(bits);fixture.pixels=pixels;std::fill_n(pixels,16*12,0u);
        DRAWITEMSTRUCT draw{};draw.CtlType=ODT_MENU;draw.itemID=41;draw.hDC=dc;draw.rcItem={2,2,14,10};
        QCOMPARE(fixture.HandleMenuMsg2(WM_DRAWITEM,0,reinterpret_cast<LPARAM>(&draw),&result),HRESULT(S_OK));GdiFlush();QVERIFY(fixture.valid);QCOMPARE(fixture.measured,1);QCOMPARE(fixture.drawn,1);
        for(int y=0;y<12;++y)for(int x=0;x<16;++x){const auto pixel=pixels[y*16+x];if(x>=2&&x<14&&y>=2&&y<10){QCOMPARE(pixel&0x00ffffffu,quint32(0x002060c0u));QCOMPARE(pixel>>24,quint32(0));}else QCOMPARE(pixel,quint32(0));}
        for(int mode:{1,2}){fixture.mode=mode;std::fill_n(pixels,16*12,0u);QCOMPARE(fixture.HandleMenuMsg2(WM_DRAWITEM,0,reinterpret_cast<LPARAM>(&draw),&result),HRESULT(S_OK));
            for(int y=0;y<12;++y)for(int x=0;x<16;++x)QCOMPARE(pixels[y*16+x],(x>=2&&x<14&&y>=2&&y<10)?quint32(mode==1?0xff2060c0u:0x80103060u):quint32(0));}
        fixture.mode=3;MEASUREITEMSTRUCT declined{};declined.CtlType=ODT_MENU;declined.itemID=41;QCOMPARE(fixture.HandleMenuMsg2(WM_MEASUREITEM,0,reinterpret_cast<LPARAM>(&declined),&result),HRESULT(E_NOTIMPL));QCOMPARE(declined.itemWidth,UINT(0));
        QCOMPARE(fixture.HandleMenuMsg2(WM_DRAWITEM,0,reinterpret_cast<LPARAM>(&draw),&result),HRESULT(E_NOTIMPL));
        fixture.mode=4;MEASUREITEMSTRUCT oversized{};oversized.CtlType=ODT_MENU;oversized.itemID=41;QCOMPARE(fixture.HandleMenuMsg2(WM_MEASUREITEM,0,reinterpret_cast<LPARAM>(&oversized),&result),HRESULT(S_OK));QCOMPARE(oversized.itemWidth,UINT(65535));QCOMPARE(oversized.itemHeight,UINT(65535));
        read.wID=41;fixture.mode=0;const auto extracted=NativeShellMenu::callbackArtwork(&fixture,nullptr,menu,read);
        QVERIFY(!extracted.isNull());QCOMPARE(extracted.size(),QSize(12,8));QCOMPARE(extracted.pixelColor(0,0),QColor(32,96,192,255));
        fixture.mode=3;QVERIFY(NativeShellMenu::callbackArtwork(&fixture,nullptr,menu,read).isNull());
        fixture.mode=4;QVERIFY(NativeShellMenu::callbackArtwork(&fixture,nullptr,menu,read).isNull());
#endif
    }
    void visibleSubmenuReusesSpeculationAndPublishesItsReceipt(){
        QTemporaryDir folder;QVERIFY(folder.isValid());
        QSemaphore started,release,ended;std::atomic_int calls{0};
        const auto cleanup=qScopeGuard([&]{release.release(4);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation"))pool->waitForDone(15000);FileShellCommands::setSubmenuBackendForTesting({});});
        FileShellCommands::setSubmenuBackendForTesting([&](QVariantMap,const auto &,auto){
            ++calls;started.release();release.acquire();ended.release();
            const QString title=QStringLiteral("Current child");
            return QVariantMap{{"ok",true},{"rows",QVariantList{QVariantMap{{"id",title},{"title",title},{"parents",QStringList{QStringLiteral("Branch")}},{"available",true},{"enabled",true}}}}};
        });
        FilesPage page(nullptr,nullptr,true);QVERIFY(page.m_shell);page.m_shell->setContext(folder.path(),{});
        AppMenu menu;auto *child=menu.addSubMenu(QStringLiteral("Branch"));QVERIFY(child);
        const QStringList group{QStringLiteral("Branch")};
        const QVariantMap row{{"id",FileShellCommands::commandId("@group",group,{})},{"groupPath",group},{"pending",true}};
        page.configureSystemCommand(child->menuAction(),row,page.m_shell->context());
        QTRY_COMPARE_WITH_TIMEOUT(started.available(),1,5000);
        QVERIFY(QMetaObject::invokeMethod(child,"aboutToShow",Qt::DirectConnection));
        QCOMPARE(calls.load(),1);
        const auto displayed=[&]{QStringList labels;for(auto *entry:child->actions())if(auto *widget=qobject_cast<QWidgetAction *>(entry))
            if(auto *row=widget->defaultWidget())for(auto *item:row->findChildren<QWidget *>())if(auto *button=dynamic_cast<ActionButton *>(item))if(!button->isHidden())labels.append(button->text());return labels;};
        release.release();QTRY_COMPARE_WITH_TIMEOUT(ended.available(),1,5000);QCoreApplication::processEvents();
        QVERIFY(displayed().contains(QStringLiteral("Current child")));QVERIFY(!displayed().contains(QStringLiteral("Stale child")));
        menu.close();
    }
    void closingPendingSubmenuCancelsItsRequest(){
        QTemporaryDir folder;QVERIFY(folder.isValid());QSemaphore started,release;std::shared_ptr<std::atomic_bool> token;
        const auto cleanup=qScopeGuard([&]{release.release();if(auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation"))pool->waitForDone(15000);FileShellCommands::setSubmenuBackendForTesting({});});
        FileShellCommands::setSubmenuBackendForTesting([&](QVariantMap,const auto &cancel,auto){token=cancel;started.release();release.acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};});
        FilesPage page(nullptr,nullptr,true);QVERIFY(page.m_shell);page.m_shell->setContext(folder.path(),{});
        auto *menu=new AppMenu;auto *child=menu->addSubMenu(QStringLiteral("Branch"));const QStringList group{QStringLiteral("Branch")};
        const QVariantMap row{{"id",FileShellCommands::commandId("@group",group,{})},{"groupPath",group},{"pending",true}};
        page.configureSystemCommand(child->menuAction(),row,page.m_shell->context());QTRY_COMPARE_WITH_TIMEOUT(started.available(),1,5000);
        delete menu;QVERIFY(token);QTRY_VERIFY_WITH_TIMEOUT(token->load(),5000);release.release();
    }
    void associationsArriveWhileNativeRootIsBlocked(){
        QTemporaryDir folder;QVERIFY(folder.isValid());QSemaphore started,release;
        const auto unblock=qScopeGuard([&]{release.release();});
        const QStringList parents{"Open with"};const QString verb="assoc:fixture",title="Fixture editor";
        const QVariantMap association{{"id",FileShellCommands::commandId(verb,parents,title)},{"title",title},
            {"verb",verb},{"parents",parents},{"enabled",true},{"openWith",true}};
        const auto root=[&](QVariantMap,const auto &,auto frame){started.release();release.acquire();
            frame({{"ok",true},{"phase","root"},{"rows",QVariantList{}}});
            return QVariantMap{{"ok",true},{"rows",QVariantList{association}}};};
        const auto apps=[association](QVariantMap,const auto &,auto){return QVariantMap{{"ok",true},{"rows",QVariantList{association}}};};
        FileShellCommands commands(nullptr,root,apps);commands.setContext(folder.path(),{folder.filePath("document.txt")},{false});
        QTRY_COMPARE_WITH_TIMEOUT(started.available(),1,5000);
        QTRY_VERIFY_WITH_TIMEOUT(commands.associationsReady(),5000);QVERIFY(!commands.rootReady());
        QVERIFY(ids(commands.currentRows()).contains(association.value("id").toString()));
        release.release();QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),5000);
        QVERIFY(ids(commands.currentRows()).contains(association.value("id").toString()));
    }
    void nativeFileSelectionHostAcceptsFrameBeforePipeEof(){
        QString executable=QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product));
#ifdef Q_OS_WIN
        executable+=".exe";
#endif
        QProcess child;child.start(executable,{"--file-shell-host"});QVERIFY(child.waitForStarted(5000));
        const QJsonObject request{{"operation","selectPaths"},{"owner",0},{"parentPid",0},{"mode",0}};
        auto frame=QJsonDocument(request).toJson(QJsonDocument::Compact);frame.append('\n');
        QCOMPARE(child.write(frame),qint64(frame.size()));QVERIFY(child.waitForBytesWritten(5000));
        // Leave stdin open: a complete frame must not wait for pipe EOF.
        QTRY_VERIFY_WITH_TIMEOUT(child.canReadLine(),5000);
        const auto response=QJsonDocument::fromJson(child.readLine()).object();
        QVERIFY(response.contains("selectionTiming"));QVERIFY(!response.value("ok").toBool());
        if(child.state()!=QProcess::NotRunning)QVERIFY(child.waitForFinished(5000));
    }
    void imagePreviewAndThumbnailKeepBinaryRepliesThroughHelper(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto path=directory.filePath("image.png");
        QImage source(3,2,QImage::Format_ARGB32);source.fill(QColor(23,91,177));QVERIFY(source.save(path));
        const auto nativePath=QFINDTESTDATA("../assets/exr/2by2.exr");QVERIFY(!nativePath.isEmpty());
        QThreadPool pool;pool.setMaxThreadCount(1);QImage preview,thumbnail;QSize size;std::atomic_bool done{false};
        pool.start(QRunnable::create([&]{const auto cancel=std::make_shared<std::atomic_bool>(false);
            preview=FileShellCommands::readThumbnailInWorker(path,32,cancel,true,&size);
            thumbnail=FileShellCommands::readThumbnailInWorker(nativePath,32,cancel,false);done.store(true);}));
        const auto cleanup=qScopeGuard([&]{pool.waitForDone();});
        QTRY_VERIFY_WITH_TIMEOUT(done.load(),30000);QVERIFY(!preview.isNull());QCOMPARE(size,QSize(3,2));
        QCOMPARE(preview.pixelColor(0,0),QColor(23,91,177));QVERIFY(!thumbnail.isNull());
    }
    void creationCatalogHelperPreservesNativeTypesAndCancellation(){
        QTemporaryDir templates;QVERIFY(templates.isValid());
        const auto expected=FileCreation::discover(templates.path());
        const auto cancel=std::make_shared<std::atomic_bool>(false);
        const auto reply=FileShellCommands::readCreationTypesInWorker(templates.path(),cancel);
        QVERIFY(reply.value("ok").toBool());const auto rows=reply.value("types").toList();
        QCOMPARE(rows.size(),expected.size());
        for(int index=0;index<expected.size();++index){
            const auto row=rows[index].toMap();const auto &type=expected[index];
            QCOMPARE(row.value("id").toString(),type.id);QCOMPARE(row.value("label").toString(),type.label);
            QCOMPARE(row.value("suffix").toString(),type.suffix);QCOMPARE(row.value("source").toString(),type.source);
            QCOMPARE(QByteArray::fromBase64(row.value("data").toString().toLatin1()),type.data);
            QCOMPARE(row.value("folder").toBool(),type.folder);
        }
        cancel->store(true);
        QVERIFY(FileShellCommands::readCreationTypesInWorker(templates.path(),cancel).isEmpty());
    }

    void disconnectedRememberedDriveProvidesImmediateDisconnect(){
#ifndef Q_OS_WIN
        QSKIP("Windows remembered network mappings");
#else
        wchar_t letter=L'Z';const DWORD drives=GetLogicalDrives();while(letter>=L'D'&&(drives&(1u<<(letter-L'A'))))--letter;QVERIFY(letter>=L'D');
        const auto subkey=QString("Software\\CRoundedFrame-tests\\network-%1").arg(QCoreApplication::applicationPid());
        HKEY isolated=nullptr;QCOMPARE(RegCreateKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(subkey.utf16()),0,nullptr,0,KEY_ALL_ACCESS,nullptr,&isolated,nullptr),LSTATUS(ERROR_SUCCESS));
        const auto cleanup=qScopeGuard([&]{RegOverridePredefKey(HKEY_CURRENT_USER,nullptr);RegCloseKey(isolated);RegDeleteTreeW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(subkey.utf16()));});
        const auto mapping=QString("Network\\%1").arg(QChar(letter));HKEY entry=nullptr;
        QCOMPARE(RegCreateKeyExW(isolated,reinterpret_cast<LPCWSTR>(mapping.utf16()),0,nullptr,0,KEY_ALL_ACCESS,nullptr,&entry,nullptr),LSTATUS(ERROR_SUCCESS));
        const wchar_t remote[]=L"\\\\offline.invalid\\share";QCOMPARE(RegSetValueExW(entry,L"RemotePath",0,REG_SZ,reinterpret_cast<const BYTE *>(remote),sizeof(remote)),LSTATUS(ERROR_SUCCESS));RegCloseKey(entry);
        QCOMPARE(RegOverridePredefKey(HKEY_CURRENT_USER,isolated),LSTATUS(ERROR_SUCCESS));
        const auto rows=FileShellCommands::knownContextRows({QString("%1:/").arg(QChar(letter))});QCOMPARE(rows.size(),1);QCOMPARE(rows.first().toMap().value("verb").toString(),QString("disconnect"));
#endif
    }
    void mappedRootKeepsOneExecutableDisconnectThroughoutDiscovery(){
#ifndef Q_OS_WIN
        QSKIP("Windows mapped-drive native command");
#else
        const auto root=qEnvironmentVariable("FRAME_NATIVE_MAPPED_TRANSFER_ROOT").left(3);
        if(root.isEmpty())QSKIP("Read-only mapped-drive fixture is not configured");
        const auto known=FileShellCommands::knownContextRows({root});QCOMPARE(known.size(),1);
        const auto canonical=known.first().toMap().value("id").toString();
        FileShellCommands commands;bool rootObserved=false;
        const auto verify=[&]{int count=0;for(const auto &value:commands.chosenRows()){
            const auto row=value.toMap();if(row.value("verb").toString().compare("disconnect",Qt::CaseInsensitive)==0){++count;QCOMPARE(row.value("id").toString(),canonical);}}
            QCOMPARE(count,1);};
        connect(&commands,&FileShellCommands::changed,&commands,[&]{if(commands.rootReady()&&!commands.ready()){rootObserved=true;verify();}});
        commands.setContext({},{root});verify();QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);verify();
        QVERIFY2(rootObserved,"The test must inspect the early native menu frame");
#endif
    }
    void directoryReadsReuseTheBoundedReadOnlyHelperSessions(){
        QTemporaryDir directory;QObject owner;QSet<qint64> helpers;
        for(int i=0;i<24;++i){
            QVariantMap receipt;bool ready=false;
            FileShellCommands::readDirectory(directory.path(),&owner,[&](QVariantMap result){receipt=std::move(result);ready=true;});
            QTRY_VERIFY(ready);QVERIFY(receipt.value("ok").toBool());
            const auto pid=receipt.value("helperPid").toLongLong();QVERIFY(pid>0);helpers.insert(pid);
        }
        QVERIFY2(helpers.size()<=4,qPrintable(QString::number(helpers.size())));
    }
    void disconnectedPathReadIsBoundedAndCannotBlockLocalReceipt(){
#ifndef Q_OS_WIN
        QSKIP("Windows provider timeout contract");
#else
        QTemporaryDir directory;QObject owner;QElapsedTimer elapsed;elapsed.start();
        bool remoteReady=false,localReady=false;QVariantMap remote,local;
        FileShellCommands::readDirectory(QStringLiteral("//192.0.2.1/crf-unavailable"),&owner,[&](QVariantMap value){remote=std::move(value);remoteReady=true;},FileShellCommands::PathRequestClass::Interactive);
        FileShellCommands::readDirectory(directory.path(),&owner,[&](QVariantMap value){local=std::move(value);localReady=true;},FileShellCommands::PathRequestClass::Interactive);
        QTRY_VERIFY_WITH_TIMEOUT(localReady,2000);QVERIFY(local.value("ok").toBool());QVERIFY(elapsed.elapsed()<2000);
        QTRY_VERIFY_WITH_TIMEOUT(remoteReady,8000);QVERIFY(!remote.value("ok").toBool());QVERIFY(elapsed.elapsed()<7500);
#endif
    }
    void completedSharedPathRequestsRetireDestructionConnections(){
        QTemporaryDir directory;PathRequestOwner owner;
        for(int round=0;round<8;++round){
            int replies=0;
            auto cancelled=FileShellCommands::readDirectory(directory.path(),&owner,[&](QVariantMap){QFAIL("Cancelled request received a reply");});
            FileShellCommands::readDirectory(directory.path(),&owner,[&](QVariantMap result){QVERIFY(result.value("ok").toBool());++replies;});
            cancelled->store(true);
            QCOMPARE(owner.destructionConnections,2);
            QTRY_COMPARE_WITH_TIMEOUT(replies,1,10000);
            QCOMPARE(owner.destructionConnections,0);
        }
    }
    void cancelledSharedDirectoryReadCannotCaptureItsReplacement(){
        QTemporaryDir directory;PathRequestOwner cancelledOwner;QObject replacementOwner;int replies=0;
        auto cancelled=FileShellCommands::readDirectory(directory.path(),&cancelledOwner,[&](QVariantMap){QFAIL("Cancelled request received a reply");});
        QCOMPARE(cancelledOwner.destructionConnections,1);cancelled->store(true);
        FileShellCommands::readDirectory(directory.path(),&replacementOwner,[&](QVariantMap result){QVERIFY(result.value("ok").toBool());++replies;});
        QCOMPARE(cancelledOwner.destructionConnections,0);
        QTRY_COMPARE_WITH_TIMEOUT(replies,1,10000);
    }
    void abandonedSharedDirectoryReadCannotCaptureItsReplacement(){
        QTemporaryDir directory;int retiredReplies=0,replacementReplies=0;QVariantMap replacement;
        PathRequestOwner cancelledOwner;
        auto cancelled=FileShellCommands::readDirectory(directory.path(),&cancelledOwner,[&](QVariantMap){QFAIL("Cancelled request received a reply");});
        cancelled->store(true);
        auto *retired=new QObject;
        FileShellCommands::readDirectory(directory.path(),retired,[&](QVariantMap){++retiredReplies;});
        delete retired;
        QObject owner;
        FileShellCommands::readDirectory(directory.path(),&owner,[&](QVariantMap result){replacement=std::move(result);++replacementReplies;});
        QTRY_COMPARE_WITH_TIMEOUT(replacementReplies,1,4000);
        QCOMPARE(retiredReplies,0);QVERIFY(replacement.value("ok").toBool());
        QTRY_COMPARE(cancelledOwner.destructionConnections,0);
    }
    void stagedArtworkSurvivesEmptyFinalWithoutCrossContextLeak(){
        QTemporaryDir directory;QSemaphore release;std::atomic_int started=0;
        const QString id=FileShellCommands::commandId("artwork-fixture",{},"Artwork fixture");
        FileShellCommands commands(nullptr,[&](QVariantMap request,const auto &,auto frame){
            const bool first=request.value("paths").toStringList().value(0).endsWith("first");
            QVariantMap row{{"id",id},{"title","Artwork fixture"},{"verb","artwork-fixture"}};
            if(first){row.insert("icon","fixture-icon");row.insert("parentIcons",QStringList{"fixture-parent"});frame({{"ok",true},{"phase","root"},{"rows",QVariantList{row}}});++started;release.acquire();row.remove("icon");row.remove("parentIcons");}
            return QVariantMap{{"ok",true},{"rows",QVariantList{row}}};
        });
        const auto cleanup=qScopeGuard([&]{release.release(4);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);});
        commands.setContext(directory.path(),{directory.filePath("first")});QTRY_VERIFY_WITH_TIMEOUT(started.load()>0,3000);
        QTRY_VERIFY_WITH_TIMEOUT(commands.rootReady(),3000);release.release();QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),3000);
        auto rows=commands.currentRows();QVERIFY(!rows.isEmpty());QCOMPARE(rows.first().toMap().value("icon").toString(),QString("fixture-icon"));
        commands.setContext(directory.path(),{directory.filePath("second")});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),3000);
        rows=commands.currentRows();QVERIFY(!rows.isEmpty());QVERIFY(rows.first().toMap().value("icon").toString().isEmpty());
    }
    void latestContextDoesNotWaitForObsoleteHelperRetirement(){
        QTemporaryDir directory;QSemaphore releaseOld;std::atomic_bool oldStarted=false,newStarted=false;
        std::atomic_int running=0;
        FileShellCommands commands(nullptr,[&](QVariantMap request,const auto &,auto frame){
            ++running;const auto retire=qScopeGuard([&]{--running;});
            const auto paths=request.value("paths").toStringList();
            if(paths.value(0).endsWith("old")){oldStarted=true;releaseOld.acquire();}
            else newStarted=true;
            const QVariantList rows{QVariantMap{{"id",FileShellCommands::commandId("fixture",{},"Native command")},{"title","Native command"},{"verb","fixture"}}};
            frame({{"ok",true},{"phase","root"},{"rows",rows}});
            return QVariantMap{{"ok",true},{"rows",rows}};
        });
        const auto cleanup=qScopeGuard([&]{releaseOld.release(4);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);});
        commands.setContext(directory.path(),{directory.filePath("old")});
        QTRY_VERIFY_WITH_TIMEOUT(oldStarted.load(),1000);
        commands.setContext(directory.path(),{directory.filePath("new")});
        QTRY_VERIFY_WITH_TIMEOUT(newStarted.load(),1000);
        QTRY_VERIFY_WITH_TIMEOUT(commands.rootReady(),1000);
        QVERIFY(running.load()>0); // obsolete teardown is still deliberately blocked
    }
    void aBlockedBurstKeepsOnlyTheLatestPendingContext(){
        QTemporaryDir directory;QSemaphore release;std::atomic_int started=0,active=0,peak=0;
        std::atomic_bool finalStarted=false,wrongCatalog=false;
        FileShellCommands commands(nullptr,[&](QVariantMap request,const auto &,auto frame){
            const int count=++active;int observed=peak.load();while(count>observed&&!peak.compare_exchange_weak(observed,count)){}
            const auto retire=qScopeGuard([&]{--active;});const int ordinal=++started;
            if(request.value("includeCatalog").toBool())wrongCatalog=true;
            if(ordinal<=3)release.acquire();
            const auto path=request.value("paths").toStringList().value(0);if(path.endsWith("entry999"))finalStarted=true;
            const QVariantList rows{QVariantMap{{"id",FileShellCommands::commandId("fixture",{},path)},{"title",path},{"verb","fixture"}}};
            frame({{"ok",true},{"phase","root"},{"rows",rows}});return QVariantMap{{"ok",true},{"rows",rows}};
        });
        const auto cleanup=qScopeGuard([&]{release.release(8);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);});
        for(int index=0;index<3;++index){commands.setContext(directory.path(),{directory.filePath(QString("entry%1").arg(index))});QTRY_COMPARE_WITH_TIMEOUT(started.load(),index+1,1000);}
        for(int index=3;index<1000;++index){commands.setContext(directory.path(),{directory.filePath(QString("entry%1").arg(index))});QCoreApplication::processEvents();}
        QCOMPARE(started.load(),3);QVERIFY(!commands.rootReady());release.release(3);
        QTRY_VERIFY_WITH_TIMEOUT(finalStarted.load(),2000);QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),2000);
        QCOMPARE(started.load(),4);QVERIFY(peak.load()<=3);QVERIFY(!wrongCatalog.load());
        QCOMPARE(commands.currentRows().first().toMap().value("title").toString(),directory.filePath("entry999"));
    }
    void destroyingAnOwnerRetiresItsQueuedRequest(){
        QTemporaryDir directory;QSemaphore release;std::atomic_int blockers=0,retiredOwnerCalls=0;
        std::vector<std::unique_ptr<FileShellCommands>> active;
        for(int index=0;index<3;++index){
            active.push_back(std::make_unique<FileShellCommands>(nullptr,[&](QVariantMap,const auto &,auto){++blockers;release.acquire();return QVariantMap{{"ok",false}};}));
            active.back()->setContext(directory.path(),{directory.filePath(QString("block%1").arg(index))});
            QTRY_COMPARE_WITH_TIMEOUT(blockers.load(),index+1,1000);
        }
        auto retired=std::make_unique<FileShellCommands>(nullptr,[&](QVariantMap,const auto &,auto){++retiredOwnerCalls;return QVariantMap{{"ok",true}};});
        retired->setContext(directory.path(),{directory.filePath("retired")});QCoreApplication::processEvents();retired.reset();
        release.release(3);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))QVERIFY(pool->waitForDone(10000));
        QCOMPARE(retiredOwnerCalls.load(),0);
    }
    void cataloguePublishesMetadataBeforeAnyContextPrototype(){
        QString executable=QString::fromLatin1(ApplicationInfo::product);
#ifdef Q_OS_WIN
        executable+=".exe";
#endif
        QProcess helper;const auto cleanup=qScopeGuard([&]{if(helper.state()!=QProcess::NotRunning){helper.kill();helper.waitForFinished(5000);}});
        QElapsedTimer elapsed;elapsed.start();helper.start(QDir(QCoreApplication::applicationDirPath()).filePath(executable),{"--file-shell-host"});
        QVERIFY(helper.waitForStarted());helper.write(QJsonDocument::fromVariant(QVariantMap{{"operation","catalog"},{"includeCatalog",true},{"streamCatalog",true}}).toJson(QJsonDocument::Compact));helper.closeWriteChannel();
        QByteArray output;while(!output.contains('\n')&&elapsed.elapsed()<10000){helper.waitForReadyRead(30);output+=helper.readAllStandardOutput();}
        QVERIFY2(output.contains('\n'),output.constData());const auto first=QJsonDocument::fromJson(output.left(output.indexOf('\n'))).object();
        QVERIFY(first.value("ok").toBool());QCOMPARE(first.value("phase").toString(),QString("catalog"));QVERIFY(!first.value("done").toBool());
#ifdef Q_OS_WIN
        QVERIFY(!first.value("rows").toArray().isEmpty());
#endif
        qInfo()<<"cold catalogue first metadata-ms"<<elapsed.elapsed();
    }
    void cachedContextsCannotRollBackTheSharedCatalogue(){
        QTemporaryDir directory;
        const auto backend=[](QVariantMap request,const auto &,auto frame){
            const auto title=QFileInfo(request.value("paths").toStringList().value(0)).fileName();
            const auto verb="catalogue-fixture-"+title;
            const QVariantList rows{QVariantMap{{"id",FileShellCommands::commandId(verb,{},title)},{"title",title},{"verb",verb}}};
            frame({{"ok",true},{"phase","root"},{"rows",rows}});return QVariantMap{{"ok",true},{"rows",rows}};
        };
        FileShellCommands first(nullptr,backend),second(nullptr,backend);
        first.setContext(directory.path(),{directory.filePath("alpha")});QTRY_VERIFY_WITH_TIMEOUT(first.ready(),1000);
        second.setContext(directory.path(),{directory.filePath("beta")});QTRY_VERIFY_WITH_TIMEOUT(second.ready(),1000);
        const auto beta=FileShellCommands::commandId("catalogue-fixture-beta",{},"beta");
        QVERIFY(ids(first.rows()).contains(beta));
        first.setContext(directory.path(),{directory.filePath("gamma")});QTRY_VERIFY_WITH_TIMEOUT(first.ready(),1000);
        first.setContext(directory.path(),{directory.filePath("alpha")});
        QVERIFY(first.rootReady());QVERIFY(ids(first.rows()).contains(beta));
        QTRY_VERIFY_WITH_TIMEOUT(first.ready(),1000);
    }
    void aPreparedRootSurvivesSupersessionBeforeAssociationsFinish(){
#ifndef Q_OS_WIN
        QSKIP("Windows native staged context query");
#else
        QTemporaryDir directory;QVERIFY(QDir().mkpath(directory.filePath("A")));QVERIFY(QDir().mkpath(directory.filePath("B")));
        auto gate=std::make_shared<QSemaphore>();const auto unblock=qScopeGuard([gate]{gate->release(4);});
        const auto association=[gate](QVariantMap,const auto &,auto){gate->acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};};
        FileShellCommands commands(nullptr,{},association);bool checked=false;
        connect(&commands,&FileShellCommands::changed,&commands,[&]{
            if(checked||!commands.rootReady()||commands.ready())return;
            checked=true;const auto rows=commands.currentRows();QVERIFY(!rows.isEmpty());
            commands.setContext(directory.path(),{directory.filePath("B")});
            commands.setContext(directory.path(),{directory.filePath("A")});
            QVERIFY(commands.rootReady());QCOMPARE(commands.currentRows(),rows);
            QVERIFY(!commands.associationsReady());QVERIFY(!commands.ready());
        });
        commands.setContext(directory.path(),{directory.filePath("A")});
        QTRY_VERIFY_WITH_TIMEOUT(checked,15000);gate->release(4);QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
#endif
    }
    void folderExplorerArtworkIsCompleteAtEveryQueryPhase(){
#ifndef Q_OS_WIN
        QSKIP("Windows folder Explorer native artwork");
#else
        QTemporaryDir directory;QVERIFY(QDir().mkpath(directory.filePath("ColdFolder")));FileShellCommands commands;
        bool rootChecked=false,associationsChecked=false;
        const auto verify=[&]{
            int found=0;for(const auto &value:commands.chosenRows()){const auto row=value.toMap();if(row.value("verb").toString()!="@explore-directory")continue;
                ++found;const auto encoded=row.value("icon").toString();QVERIFY(!encoded.isEmpty());QVERIFY(!QImage::fromData(QByteArray::fromBase64(encoded.toLatin1()),"PNG").isNull());
            }QCOMPARE(found,1);
        };
        connect(&commands,&FileShellCommands::changed,&commands,[&]{
            if(commands.rootReady()&&!commands.associationsReady()){rootChecked=true;verify();}
            if(commands.associationsReady()&&!commands.ready()){associationsChecked=true;verify();}
        });
        commands.setContext(directory.path(),{directory.filePath("ColdFolder")},{true});verify();QVERIFY(!commands.rootReady());
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);QVERIFY(rootChecked);QVERIFY(associationsChecked);verify();
#endif
    }
    void explicitNativeRootsAndTheirChildrenHaveOneIdentity(){
        const QStringList path{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};
        const auto groupId=FileShellCommands::commandId("@group",path,{});
        const QVariantMap root{{"id",groupId},{"title",path.first()},{"groupPath",path},{"openWith",true},{"pending",true},{"enabled",true}};
        const auto childId=FileShellCommands::commandId("@choose",path,{});
        const QVariantMap child{{"id",childId},{"title","Choose"},{"parents",path},{"openWith",true},{"enabled",true}};
        for(const auto &input:{QVariantList{root,child,root,child},QVariantList{child,root,child,root}}){
            const auto rows=FileShellCommands::menuRows(input);QCOMPARE(rows.size(),1);
            const auto group=rows.first().toMap();QCOMPARE(group.value("id").toString(),groupId);QVERIFY(group.value("openWith").toBool());QVERIFY(group.value("pending").toBool());
            const auto children=group.value("children").toList();QCOMPARE(children.size(),1);QCOMPARE(children.first().toMap().value("id").toString(),childId);
        }
        const auto standalone=FileShellCommands::menuRows({child,child});QCOMPARE(standalone.size(),1);QCOMPARE(standalone.first().toMap().value("children").toList().size(),1);
    }
    void nativeMenuPreparationPhaseCosts(){
        QTemporaryDir directory;const auto path=directory.filePath("Timing.txt"),folder=directory.filePath("TimingFolder");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();QVERIFY(QDir().mkpath(folder));
        QVariantList samples;
        for(int kind=0;kind<3;++kind){
            FileShellCommands commands;QElapsedTimer elapsed;elapsed.start();qint64 root=-1,associations=-1,terminal=-1;
            connect(&commands,&FileShellCommands::changed,&commands,[&]{if(commands.rootReady()&&root<0)root=elapsed.elapsed();if(commands.associationsReady()&&associations<0)associations=elapsed.elapsed();if((commands.ready()||commands.failed())&&terminal<0)terminal=elapsed.elapsed();});
            commands.setContext(directory.path(),kind==0?QStringList{path}:kind==1?QStringList{folder}:QStringList{path,folder});
            QTRY_VERIFY_WITH_TIMEOUT(commands.ready()||commands.failed(),15000);
            const QVariantMap sample{{"kind",kind},{"rootMs",root},{"associationsMs",associations},{"terminalMs",terminal},{"ready",commands.ready()},{"failed",commands.failed()}};samples.append(sample);qInfo()<<"native-menu-phase-cost"<<sample;
        }
        QFile report(QCoreApplication::applicationDirPath()+"/native-menu-phase-costs.json");QVERIFY(report.open(QIODevice::WriteOnly));report.write(QJsonDocument::fromVariant(samples).toJson());
    }
    void scriptRunnerNeverLeaksIntoFolderOrMixedContextAtEitherAdmissionPhase(){
#ifndef Q_OS_WIN
        QSKIP("Windows native PowerShell command applicability");
#else
        QTemporaryDir directory;const auto script=directory.filePath("Scope.ps1"),folder=directory.filePath("Folder");QFile file(script);QVERIFY(file.open(QIODevice::WriteOnly));file.close();QVERIFY(QDir().mkpath(folder));
        FileShellCommands commands;commands.setContext(directory.path(),{script});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        QVariantMap runner;for(const auto &value:commands.currentRows()){const auto row=value.toMap();if(row.value("title").toString().contains("PowerShell",Qt::CaseInsensitive)&&!row.value("openWith").toBool()){runner=row;break;}}
        QVERIFY2(!runner.isEmpty(),"The native Windows fixture must offer its PowerShell runner for a script");const auto id=runner.value("id").toString();const bool wasChosen=commands.isChosen(id);QVERIFY(commands.setChosen(runner,true));const auto restore=qScopeGuard([&]{if(!wasChosen)commands.setChosen(runner,false);});
        for(const auto &paths:{QStringList{folder},QStringList{script,folder}}){
            commands.setContext(directory.path(),paths);QVERIFY(!ids(commands.chosenRows()).contains(id));
            bool rootChecked=false;const auto verifyRoot=connect(&commands,&FileShellCommands::changed,&commands,[&]{if(commands.rootReady()&&!commands.ready()){rootChecked=true;QVERIFY(!ids(commands.chosenRows()).contains(id));}});
            QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);QVERIFY(rootChecked);QVERIFY(!ids(commands.chosenRows()).contains(id));
            disconnect(verifyRoot);
        }
#endif
    }
    void savedLeafDoesNotFlashBeforeCurrentSelectionAdmission(){
        QTemporaryDir directory;FileShellCommands commands;
        const QString verb="runas",title="Saved application-specific runner";
        const QVariantMap choice{{"id",FileShellCommands::commandId(verb,{},title)},{"verb",verb},{"title",title}};
        QVERIFY(commands.setChosen(choice,true));commands.setContext(directory.path(),{directory.filePath("ordinary.txt")});QVERIFY(!commands.ready());
        QVERIFY(!ids(commands.chosenRows()).contains(choice.value("id").toString()));
        QVERIFY(commands.setChosen(choice,false));
    }
    void savedNativeGroupPublishesAStablePendingRootBeforeAdmission(){
        QTemporaryDir directory;FileShellCommands commands;
        const QStringList path{"Saved type-specific group"};
        const QVariantMap choice{{"id",FileShellCommands::commandId("@group",path,{})},{"groupPath",path},{"title",path.last()},{"icon",QStringLiteral("fixture-icon")}};
        QVERIFY(commands.setChosen(choice,true));commands.setContext(directory.path(),{directory.filePath("ordinary.txt")});QVERIFY(!commands.ready());
        const auto rows=commands.chosenRows();QVERIFY(ids(rows).contains(choice.value("id").toString()));
        QVERIFY(std::any_of(rows.cbegin(),rows.cend(),[&](const QVariant &row){return row.toMap().value("id")==choice.value("id")&&row.toMap().value("pending").toBool();}));
        for(const auto &value:rows)if(value.toMap().value("id")==choice.value("id"))QCOMPARE(value.toMap().value("icon").toString(),QStringLiteral("fixture-icon"));
        QVERIFY(commands.setChosen(choice,false));
    }
    void commonAndSpecialSectionsPreserveTheirScrollAnchor(){
        QStandardItemModel model(100,1);for(int row=0;row<100;++row)model.setData(model.index(row,0),QString("Row %1").arg(row));
        MenuList view;view.setCommandModel(&model,false);view.resize(400,250);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.verticalScrollBar()->setValue(423);const QPersistentModelIndex anchor(view.indexAt(QPoint(0,0)));QVERIFY(anchor.isValid());const int offset=view.visualRect(anchor).top();
        view.withPreservedScroll([&]{for(int row=0;row<20;++row)model.insertRow(0,new QStandardItem("Inserted"));view.resize(420,270);});
        QCOMPARE(view.indexAt(QPoint(0,0)),QModelIndex(anchor));QCOMPARE(view.visualRect(anchor).top(),offset);
        view.withPreservedScroll([&]{model.removeRows(0,20);});QCOMPARE(view.visualRect(anchor).top(),offset);
    }
    void popupTopologyCannotReenterARowTransition(){
        MenuList view;QStandardItemModel model(2,1);view.setCommandModel(&model);view.resize(420,200);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        const auto inside=view.viewport()->mapToGlobal(view.visualRect(model.index(0,0)).center());
        const auto outside=view.viewport()->mapToGlobal(QPoint(-10,-10));int depth=0,peak=0,entries=0;
        connect(&view,&MenuList::pointerEntered,&view,[&](const QModelIndex &){
            ++entries;++depth;peak=qMax(peak,depth);
            if(depth<8){view.reconcilePointer(outside);view.reconcilePointer(inside);}
            --depth;
        });
        view.reconcilePointer(inside);QCOMPARE(peak,1);QCOMPARE(entries,1);QVERIFY(view.pointerOver(model.index(0,0)));
    }
    void popupPointerRetirementDoesNotReenterTheSameList(){
        AppMenu menu;auto *view=new MenuList;QStandardItemModel model(1000,1);
        for(int row=0;row<model.rowCount();++row)model.setData(model.index(row,0),QString("Row %1").arg(row));
        view->setCommandModel(&model);menu.addContentWidget(view);menu.popup({100,100});QVERIFY(QTest::qWaitForWindowExposed(&menu));
        class LeaveLimit final:public QObject {
        public:QObject *target=nullptr;int count=0;
            bool eventFilter(QObject *object,QEvent *event)override{
                if(object==target&&event->type()==QEvent::Leave)return ++count>32;return false;
            }
        } limit;
        limit.target=view->viewport();qApp->installEventFilter(&limit);
        const auto outside=view->viewport()->mapToGlobal(QPoint(-10,-10));
        view->reconcilePointer(outside);
        QVERIFY2(limit.count<=1,qPrintable(QString("One pointer retirement recursively dispatched %1 leaves").arg(limit.count)));
        QPointer<AppMenu> child;int entries=0;
        connect(view,&MenuList::pointerEntered,&menu,[&](const QModelIndex &index){
            if(++entries>16)return;if(child){child->close();child->deleteLater();child.clear();}
            child=new AppMenu(&menu);child->addAction("Child");const QPersistentModelIndex stable(index);
            child->setContentAnchor(view->viewport(),[view,stable]{return view->visualRect(stable);});
            child->popup(view->viewport()->mapToGlobal(view->visualRect(index).topRight()));
        });
        const auto first=menu.mapFromGlobal(view->viewport()->mapToGlobal(view->visualRect(model.index(2,0)).center()));
        m_input.mouse(menu.windowHandle(),QEvent::MouseMove,first);
        for(int i=1;i<=8&&entries<=16;++i)view->verticalScrollBar()->setValue(i*view->sizeHintForRow(0));
        QVERIFY2(entries<=16,"Popup topology recursively reopened the row preview");
        auto *bar=view->verticalScrollBar();QVERIFY(bar->isVisible());
        const auto local=menu.mapFromGlobal(bar->mapToGlobal(bar->rect().center()));
        m_input.mouse(menu.windowHandle(),QEvent::MouseMove,local);
        m_input.mouse(menu.windowHandle(),QEvent::MouseButtonPress,local,Qt::LeftButton,Qt::LeftButton);
        for(int i=1;i<=8;++i)m_input.mouse(menu.windowHandle(),QEvent::MouseMove,local+QPoint(0,i*3),Qt::NoButton,Qt::LeftButton);
        m_input.mouse(menu.windowHandle(),QEvent::MouseButtonRelease,local+QPoint(0,24),Qt::LeftButton,Qt::NoButton);
        QVERIFY(limit.count<32);QVERIFY(entries<=16);menu.close();
    }
    void specialCommandsRemainAvailableWithoutClutteringCommonChoices(){
        QTemporaryDir directory;FileShellCommands commands;commands.setContext(directory.path(),{});
        commands.refreshCatalog();
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        const auto findSpecial=[&]{QVariantMap result;for(const auto &value:commands.rows()){
            const auto row=value.toMap();if(!row.value("registeredType").toString().isEmpty()&&!row.value("commonChoice").toBool()&&row.value("parents").toStringList().isEmpty())result=row;
        }return result;};
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(!findSpecial().isEmpty(),15000);
#endif
        const auto common=ids(commands.choices()),all=ids(commands.choices(true));const auto special=findSpecial();
        if(!special.isEmpty()){const auto id=special.value("id").toString();QVERIFY(!common.contains(id));QVERIFY(all.contains(id));}
#ifdef Q_OS_WIN
        QVERIFY(!special.isEmpty());QVERIFY(all.size()>common.size());
        const auto findRunner=[&]{for(const auto &value:commands.rows()){const auto row=value.toMap();if(row.value("registeredType")=="SystemFileAssociations\\.ps1"&&row.value("verb")=="0")return row;}return QVariantMap{};};
        QTRY_VERIFY_WITH_TIMEOUT(!findRunner().isEmpty(),15000);const auto runnerId=findRunner().value("id").toString();bool runnerVisible=false;
        for(const auto &value:commands.choices()){const auto row=value.toMap();runnerVisible|=row.value("id").toString()==runnerId||row.value("logicalId").toString()==runnerId;}QVERIFY(runnerVisible);
#endif
        if(!special.isEmpty()){
            QVERIFY(commands.setChosen(special,true));QVERIFY(ids(commands.choices()).contains(special.value("id").toString()));
            QVERIFY(commands.setChosen(special,false));QVERIFY(!ids(commands.choices()).contains(special.value("id").toString()));
        }
    }
    void cancellingARecursiveStreamRetiresFramesAndAllowsImmediateReplacement(){
        QTemporaryDir directory;
        for(int row=0;row<600;++row){QFile file(directory.filePath(QString("match-%1.png").arg(row)));QVERIFY(file.open(QIODevice::WriteOnly));}
        QObject owner;int cancelledFrames=0;bool cancelledReply=false;
        const QVariantList revision{QString(),false,int(FileTypes::Images),QString(),QString(),false};
        std::shared_ptr<std::atomic_bool> cancellation;
        cancellation=FileShellCommands::searchDirectory(directory.path(),revision,{},&owner,[&](QVariantMap){cancelledReply=true;},[&](QVariantMap frame){
            ++cancelledFrames;QVERIFY(frame.value("entries").toList().size()<=256);cancellation->store(true);
        });
        QTRY_COMPARE_WITH_TIMEOUT(cancelledFrames,1,10000);
        bool done=false;int rows=0;int frames=0;
        FileShellCommands::searchDirectory(directory.path(),revision,{},&owner,[&](QVariantMap receipt){QVERIFY(receipt.value("ok").toBool());done=true;},[&](QVariantMap frame){
            ++frames;const auto entries=frame.value("entries").toList();QVERIFY(entries.size()<=256);rows+=entries.size();
        });
        QTRY_VERIFY_WITH_TIMEOUT(done,10000);QCOMPARE(rows,600);QVERIFY(frames>=3);QCOMPARE(cancelledFrames,1);QVERIFY(!cancelledReply);
    }
    void rightPressPreparesTheExactMenuContext_data(){
        QTest::addColumn<int>("kind");QTest::newRow("unselected-file")<<0;QTest::newRow("background")<<1;QTest::newRow("multi-selection")<<2;
    }
    void rightPressPreparesTheExactMenuContext(){
        QFETCH(int,kind);QTemporaryDir directory;QVERIFY(directory.isValid());const auto first=directory.filePath("alpha.txt"),second=directory.filePath("beta.txt");
        for(const auto &path:{first,second}){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));}
        FilesPage page(nullptr,nullptr,true);page.resize(1000,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));QVERIFY(page.browser()->navigate(directory.path()));QTRY_VERIFY(page.browser()->settleRestoration());
        auto *view=page.browser()->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);auto *shell=page.m_shell;QVERIFY(shell);
        QSemaphore started,release;std::atomic_int calls{0};QVariantMap request;const auto row=QVariantMap{{"id",QStringLiteral("press-root")},{"title",QStringLiteral("Press root")},{"verb",QStringLiteral("fixture")},{"default",true},{"enabled",true}};
        shell->m_queryBackend=[&](QVariantMap input,const auto &,auto frame){request=input;++calls;started.release();release.acquire();frame({{"ok",true},{"phase","root"},{"rows",QVariantList{row}}});return QVariantMap{{"ok",true},{"rows",QVariantList{row}}};};
        const auto cleanup=qScopeGuard([&]{release.release(3);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation"))pool->waitForDone(10000);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);shell->m_queryBackend={};});
        page.browser()->selectIds(kind==2?QStringList{first,second}:QStringList{first});QTRY_COMPARE(page.browser()->selectedIds().size(),kind==2?2:1);
        QModelIndex target;for(int i=0;i<view->model()->rowCount(view->rootIndex());++i){const auto candidate=view->model()->index(i,0,view->rootIndex());if(candidate.data(FileModel::IdentityRole).toString()==second){target=candidate;break;}}QVERIFY(target.isValid());
        const QPoint pos=kind==1?QPoint(view->viewport()->width()/2,view->viewport()->height()-8):view->visualRect(target).center();if(kind==1)QVERIFY(!view->indexAt(pos).isValid());
        QTest::mousePress(view->viewport(),Qt::RightButton,Qt::NoModifier,pos);QTRY_COMPARE_WITH_TIMEOUT(started.available(),1,5000);
        QStringList expected=kind==0?QStringList{second}:kind==1?QStringList{}:QStringList{first,second};expected.sort();auto actual=request.value("paths").toStringList();actual.sort();QCOMPARE(actual,expected);
        QTest::mouseRelease(view->viewport(),Qt::RightButton,Qt::NoModifier,pos);release.release();QTRY_VERIFY_WITH_TIMEOUT(shell->rootReady(),5000);QCOMPARE(calls.load(),1);
        MenuShowProbe probe;probe.owner=&page;probe.menuName="fileContextMenu";bool shown=false;qApp->installEventFilter(&probe);
        const auto unwatch=qScopeGuard([&]{qApp->removeEventFilter(&probe);});probe.shown=[&](QMenu *menu){shown=true;QMetaObject::invokeMethod(menu,[menu]{menu->close();},Qt::QueuedConnection);};
        QContextMenuEvent context(QContextMenuEvent::Mouse,pos,view->viewport()->mapToGlobal(pos));QCoreApplication::sendEvent(view->viewport(),&context);QVERIFY(shown);
        QCOMPARE(calls.load(),1);auto after=shell->context().value("paths").toStringList();after.sort();QCOMPARE(after,expected);
    }
    void realSelectionPrefetchMemoryProbe_data(){QTest::addColumn<bool>("exercise");QTest::newRow("idle")<<false;QTest::newRow("keyboard")<<true;}
    void realSelectionPrefetchMemoryProbe(){
        QFETCH(bool,exercise);QTemporaryDir directory;QVERIFY(directory.isValid());for(int i=0;i<20;++i){QFile file(directory.filePath(QStringLiteral("sample-%1.txt").arg(i,2,10,QChar('0'))));QVERIFY(file.open(QIODevice::WriteOnly));}
        FilesPage page(nullptr,nullptr,true);page.resize(1000,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));QVERIFY(page.browser()->navigate(directory.path()));QTRY_VERIFY(page.browser()->settleRestoration());auto *view=page.browser()->activeView();
        QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),20);page.browser()->selectIds({directory.filePath("sample-00.txt")});view->setFocus();QTest::qWait(1200);
        if(exercise){for(int i=0;i<15;++i){QTest::keyClick(view,Qt::Key_Down);QTest::qWait(100);}}else QTest::qWait(1500);
        QTest::qWait(1500);
    }
    void keyboardSelectionDoesNotPrefetchButMenuKeyDoes(){
        QTemporaryDir directory;QVERIFY(directory.isValid());for(const auto &name:{"alpha.txt","beta.txt"}){QFile file(directory.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));}
        FilesPage page(nullptr,nullptr,true);page.resize(1000,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));QVERIFY(page.browser()->navigate(directory.path()));QTRY_VERIFY(page.browser()->settleRestoration());
        auto *view=page.browser()->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);page.browser()->selectIds({directory.filePath("alpha.txt")});
        QTRY_COMPARE(page.browser()->selectedIds(),QStringList{directory.filePath("alpha.txt")});QModelIndex alpha;
        for(int i=0;i<view->model()->rowCount(view->rootIndex());++i){const auto candidate=view->model()->index(i,0,view->rootIndex());if(candidate.data(FileModel::IdentityRole).toString()==directory.filePath("alpha.txt")){alpha=candidate;break;}}
        QVERIFY(alpha.isValid());view->selectionModel()->setCurrentIndex(alpha,QItemSelectionModel::NoUpdate);view->setFocus();
        auto *shell=page.m_shell;QVERIFY(shell);std::atomic_int calls{0};QSemaphore started,release;const auto cleanup=qScopeGuard([&]{release.release(2);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation"))pool->waitForDone(10000);shell->m_queryBackend={};});
        shell->m_queryBackend=[&](QVariantMap,const auto &,auto){++calls;started.release();release.acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};};
        QTest::keyClick(view,alpha.row()==0?Qt::Key_Down:Qt::Key_Up);QCoreApplication::processEvents();QCOMPARE(calls.load(),0);QTRY_COMPARE(page.browser()->selectedIds(),QStringList{directory.filePath("beta.txt")});
        QTest::keyPress(view,Qt::Key_Menu);QTRY_COMPARE_WITH_TIMEOUT(started.available(),1,5000);QCOMPARE(calls.load(),1);QCOMPARE(shell->context().value("paths").toStringList(),page.browser()->selectedIds());QTest::keyRelease(view,Qt::Key_Menu);release.release();QTRY_VERIFY_WITH_TIMEOUT(shell->ready(),5000);
    }
    void rightPressStillStartsWhenSpeculationPoolIsBusy(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QSemaphore busyStarted,releaseBusy,prewarmStarted,releasePrewarm,latestStarted;
        const auto cleanup=qScopeGuard([&]{releaseBusy.release(2);releasePrewarm.release(2);
            if(auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation"))pool->waitForDone(10000);
            if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);
            if(auto *pool=qApp->findChild<QThreadPool *>("fileShellRootPrewarmWorkers"))pool->waitForDone(10000);
            FileShellCommands::setSubmenuBackendForTesting({});});
        FileShellCommands::setSubmenuBackendForTesting([&](QVariantMap,const auto &,auto){busyStarted.release();releaseBusy.acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};});
        QObject owner;const QVariantMap context{{"directory",directory.path()},{"paths",QStringList{}}};
        QVERIFY(FileShellCommands::resolveSubmenu(context,{QStringLiteral("busy")},&owner,[](QVariantList){},true));
        QTRY_COMPARE_WITH_TIMEOUT(busyStarted.available(),1,5000);
        const auto oldPath=directory.filePath("old.txt"),newPath=directory.filePath("new.txt");
        std::shared_ptr<std::atomic_bool> oldCancel;
        FileShellCommands commands(nullptr,[&](QVariantMap input,const auto &cancel,auto){
            if(input.value("paths").toStringList().value(0)==oldPath){oldCancel=cancel;prewarmStarted.release();releasePrewarm.acquire();}
            else latestStarted.release();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};
        });
        commands.setContext(directory.path(),{oldPath},{false},true);
        QTRY_COMPARE_WITH_TIMEOUT(prewarmStarted.available(),1,5000);
        commands.setContext(directory.path(),{newPath},{false},false);
        QVERIFY(oldCancel&&oldCancel->load());
        QTRY_COMPARE_WITH_TIMEOUT(latestStarted.available(),1,5000);
        releasePrewarm.release();releaseBusy.release();
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),5000);
    }
    void runningFallbackPrewarmIsReusedByForeground(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QSemaphore busyStarted,releaseBusy,started,release;
        const auto cleanup=qScopeGuard([&]{releaseBusy.release(2);release.release(2);
            if(auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation"))pool->waitForDone(10000);
            if(auto *pool=qApp->findChild<QThreadPool *>("fileShellRootPrewarmWorkers"))pool->waitForDone(10000);
            if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);
            FileShellCommands::setSubmenuBackendForTesting({});});
        FileShellCommands::setSubmenuBackendForTesting([&](QVariantMap,const auto &,auto){busyStarted.release();releaseBusy.acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};});
        QObject owner;const QVariantMap context{{"directory",directory.path()},{"paths",QStringList{}}};
        QVERIFY(FileShellCommands::resolveSubmenu(context,{QStringLiteral("busy")},&owner,[](QVariantList){},true));
        QTRY_COMPARE_WITH_TIMEOUT(busyStarted.available(),1,5000);
        std::atomic_int calls{0};std::shared_ptr<std::atomic_bool> token;
        FileShellCommands commands(nullptr,[&](QVariantMap,const auto &cancel,auto){++calls;token=cancel;started.release();release.acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};});
        const QStringList target{directory.filePath("target.txt")};commands.setContext(directory.path(),target,{false},true);
        QTRY_COMPARE_WITH_TIMEOUT(started.available(),1,5000);
        commands.setContext(directory.path(),target,{false},false);
        QVERIFY(token&&!token->load());QCOMPARE(calls.load(),1);
        release.release();QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),5000);QCOMPARE(calls.load(),1);
        releaseBusy.release();
    }
    void queuedFallbackPrewarmPromotesToForeground(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QSemaphore busyStarted,releaseBusy,fallbackStarted,releaseFallback,foregroundStarted;
        const auto cleanup=qScopeGuard([&]{releaseBusy.release(2);releaseFallback.release(2);
            if(auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation"))pool->waitForDone(10000);
            if(auto *pool=qApp->findChild<QThreadPool *>("fileShellRootPrewarmWorkers"))pool->waitForDone(10000);
            if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);
            FileShellCommands::setSubmenuBackendForTesting({});});
        FileShellCommands::setSubmenuBackendForTesting([&](QVariantMap,const auto &,auto){busyStarted.release();releaseBusy.acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};});
        QObject owner;const QVariantMap context{{"directory",directory.path()},{"paths",QStringList{}}};
        QVERIFY(FileShellCommands::resolveSubmenu(context,{QStringLiteral("busy")},&owner,[](QVariantList){},true));
        QTRY_COMPARE_WITH_TIMEOUT(busyStarted.available(),1,5000);
        FileShellCommands first(nullptr,[&](QVariantMap,const auto &,auto){fallbackStarted.release();releaseFallback.acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};});
        first.setContext(directory.path(),{directory.filePath("first.txt")},{false},true);
        QTRY_COMPARE_WITH_TIMEOUT(fallbackStarted.available(),1,5000);
        FileShellCommands second(nullptr,[&](QVariantMap,const auto &,auto){foregroundStarted.release();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};});
        const QStringList target{directory.filePath("target.txt")};second.setContext(directory.path(),target,{false},true);
        QTRY_VERIFY_WITH_TIMEOUT(second.m_fallbackPrewarmState&&second.m_fallbackPrewarmState->load()==0,5000);
        second.setContext(directory.path(),target,{false},false);
        QTRY_COMPARE_WITH_TIMEOUT(foregroundStarted.available(),1,5000);
        QTRY_VERIFY_WITH_TIMEOUT(second.ready(),5000);
        releaseFallback.release();releaseBusy.release();
    }
    void committedQueuedPrewarmSurvivesBusySpeculationPool(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QSemaphore speculativeStarted,releaseSpeculative,foregroundStarted;
        const auto cleanup=qScopeGuard([&]{releaseSpeculative.release();if(auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation"))pool->waitForDone(10000);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);FileShellCommands::setSubmenuBackendForTesting({});});
        FileShellCommands::setSubmenuBackendForTesting([&](QVariantMap,const auto &,auto){speculativeStarted.release();releaseSpeculative.acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{}}};});
        QObject owner;const QVariantMap context{{"directory",directory.path()},{"paths",QStringList{}}};
        QVERIFY(FileShellCommands::resolveSubmenu(context,{QStringLiteral("busy")},&owner,[](QVariantList){},true));
        QTRY_COMPARE_WITH_TIMEOUT(speculativeStarted.available(),1,5000);
        std::atomic_int calls{0};FileShellCommands commands(nullptr,[&](QVariantMap,const auto &,auto frame){++calls;foregroundStarted.release();frame({{"ok",true},{"phase","root"},{"rows",QVariantList{}}});return QVariantMap{{"ok",true},{"rows",QVariantList{}}};});
        const QStringList paths{directory.filePath("selected.txt")};
        commands.setContext(directory.path(),paths,{false},true);
        commands.setContext(directory.path(),paths,{false},false);
        QTRY_COMPARE_WITH_TIMEOUT(foregroundStarted.available(),1,5000);
        QTRY_VERIFY_WITH_TIMEOUT(commands.rootReady(),5000);QCOMPARE(calls.load(),1);
    }
    void slowSpeculativeRootDoesNotBlockNewForegroundContext(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto firstPath=directory.filePath("old.txt"),secondPath=directory.filePath("new.txt");
        QSemaphore started,release;const auto cleanup=qScopeGuard([&]{release.release();if(auto *pool=qApp->findChild<QThreadPool *>("fileShellSubmenuSpeculation"))pool->waitForDone(10000);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);});
        const QVariantMap row{{"id",QStringLiteral("new-root")},{"title",QStringLiteral("New root")},{"verb",QStringLiteral("fixture")},{"default",true},{"enabled",true}};
        std::shared_ptr<std::atomic_bool> oldCancel;
        FileShellCommands commands(nullptr,[&](QVariantMap request,const auto &cancel,auto frame){
            if(request.value("paths").toStringList().value(0)==firstPath){oldCancel=cancel;started.release();release.acquire();frame({{"ok",true},{"phase","root"},{"rows",QVariantList{QVariantMap{{"id",QStringLiteral("obsolete")}}}}});return QVariantMap{{"ok",true},{"rows",QVariantList{}}};}
            frame({{"ok",true},{"phase","root"},{"rows",QVariantList{row}}});return QVariantMap{{"ok",true},{"rows",QVariantList{row}}};
        });
        commands.setContext(directory.path(),{firstPath},{false},true);QTRY_COMPARE_WITH_TIMEOUT(started.available(),1,5000);
        commands.setContext(directory.path(),{secondPath},{false});QVERIFY(oldCancel&&oldCancel->load());QTRY_VERIFY_WITH_TIMEOUT(commands.rootReady(),5000);
        bool found=false;for(const auto &item:commands.chosenRows())found|=item.toMap().value("id").toString()==QStringLiteral("new-root");QVERIFY(found);
        release.release();QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),5000);QCoreApplication::processEvents();
        for(const auto &item:commands.chosenRows())QVERIFY(item.toMap().value("id").toString()!=QStringLiteral("obsolete"));
    }
    void associationStageDoesNotPublishOrCacheRootReadiness(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto path=directory.filePath("association-first.txt");
        QSemaphore emitted,release;const auto cleanup=qScopeGuard([&]{release.release(2);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);});
        const QVariantMap row{{"id",QStringLiteral("early-association")},{"title",QStringLiteral("Editor")},{"openWith",true}};
        const auto backend=[&](QVariantMap,const auto &,auto frame){frame({{"ok",true},{"phase","associations"},{"rows",QVariantList{row}}});emitted.release();release.acquire();return QVariantMap{{"ok",true},{"rows",QVariantList{row}}};};
        FileShellCommands first(nullptr,backend);first.setContext(directory.path(),{path},{false});
        QTRY_VERIFY_WITH_TIMEOUT(emitted.available()>=1,5000);QTRY_VERIFY_WITH_TIMEOUT(first.associationsReady(),5000);QVERIFY(!first.rootReady());
        bool rootAdmitted=false;QObject lifetime;first.whenContextReady(&lifetime,[&](bool current){rootAdmitted=current;},false,true);QCoreApplication::processEvents();QVERIFY(!rootAdmitted);
        FileShellCommands second(nullptr,backend);second.setContext(directory.path(),{path},{false});QVERIFY(!second.rootReady());
        QTRY_VERIFY_WITH_TIMEOUT(emitted.available()>=2,5000);QVERIFY(!second.rootReady());release.release(2);
        QTRY_VERIFY_WITH_TIMEOUT(first.ready(),5000);QTRY_VERIFY_WITH_TIMEOUT(second.ready(),5000);QVERIFY(rootAdmitted);
    }
    void openWithIsInteractiveBeforeTheWholeNativeMenuCompletes(){
        QTemporaryDir directory;const auto path=directory.filePath("stage.txt");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QSemaphore finish;
        const QStringList parents{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};
        const QVariantList rows{QVariantMap{{"id",FileShellCommands::commandId("fixture",parents,"Editor")},{"title","Editor"},{"parents",parents},{"verb","fixture"},{"openWith",true},{"enabled",true}}};
        FileShellCommands commands(nullptr,[&](QVariantMap,const auto &,auto frame){
            frame({{"ok",true},{"phase","root"},{"rows",QVariantList{}}});
            frame({{"ok",true},{"phase","associations"},{"rows",rows}});
            finish.acquire();return QVariantMap{{"ok",true},{"rows",rows}};
        });
        const auto cleanup=qScopeGuard([&]{finish.release();if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);});
        QObject lifetime;bool stage=false,stageWasEarly=false;
        commands.setContext(directory.path(),{path});
        bool pendingGroup=false;
        for(const auto &value:commands.chosenRows())if(value.toMap().value("openWith").toBool()){
            pendingGroup=true;QVERIFY(value.toMap().value("enabled").toBool());QVERIFY(value.toMap().value("pending").toBool());
        }
        QVERIFY(pendingGroup);
        commands.whenContextReady(&lifetime,[&](bool current){stage=current;stageWasEarly=!commands.ready();},true);
        QTRY_VERIFY_WITH_TIMEOUT(stage,15000);QVERIFY(stageWasEarly);QVERIFY(commands.associationsReady());
        finish.release();
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        bool resolved=false;for(const auto &value:commands.chosenRows())if(value.toMap().value("openWith").toBool()){
            resolved=true;QVERIFY(!value.toMap().value("pending").toBool());
        }
        QVERIFY(resolved);
    }
    void lateNativeArtworkEnrichesTheEarlyCatalogue(){
        QTemporaryDir directory;FileShellCommands commands;commands.setContext(directory.path(),{});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        QHash<QString,QVariantMap> catalogue;for(const auto &value:commands.rows())catalogue.insert(value.toMap().value("id").toString(),value.toMap());
        for(const auto &value:commands.currentRows()){
            const auto row=value.toMap();const auto id=row.value("id").toString();
            if(row.value("icon").toString().isEmpty()||!catalogue.contains(id))continue;
            QVERIFY2(!catalogue[id].value("icon").toString().isEmpty(),qPrintable(row.value("title").toString()));
        }
    }
    void failedContextRetriesAfterTheFileAppears(){
        QTemporaryDir directory;const auto path=directory.filePath("later.txt");FileShellCommands commands;commands.setContext(directory.path(),{path});
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(commands.failed(),15000);
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();commands.setContext(directory.path(),{path});
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);QVERIFY(!commands.failed());QVERIFY(commands.associationsReady());
#else
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready()||commands.failed(),15000);
#endif
    }
    void contextPopupWaitsForNativeSnapshotAndNeverChangesVisibleRows_data(){
        QTest::addColumn<int>("kind");QTest::newRow("file")<<0;QTest::newRow("folder")<<1;QTest::newRow("multiple")<<2;
    }
    void repeatedBackgroundPopupKeepsItsDiscoveryUntilSelectionIsRequested(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto first=directory.filePath("first.txt"),second=directory.filePath("second.txt");
        for(const auto &path:{first,second}){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));}
        FilesPage page(nullptr,nullptr,true);page.resize(1000,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.browser()->navigate(directory.path()));QTRY_VERIFY(page.browser()->settleRestoration());
        QTRY_COMPARE(page.browser()->activeView()->model()->rowCount(page.browser()->activeView()->rootIndex()),2);
        auto *shell=page.m_shell;QVERIFY(shell);QSemaphore started,release;std::shared_ptr<std::atomic_bool> token;std::atomic_int calls{0};
        const QString id=FileShellCommands::commandId("fixture-background",{},QStringLiteral("Background fixture"));
        const QVariantMap item{{"id",id},{"title",QStringLiteral("Background fixture")},{"verb",QStringLiteral("fixture-background")},{"default",true},{"enabled",true}};
        shell->m_queryBackend=[&](QVariantMap request,const auto &cancel,auto frame){++calls;if(request.value("paths").toStringList().isEmpty()){
            token=cancel;started.release();release.acquire();frame({{"ok",true},{"phase","root"},{"rows",QVariantList{item}}});return QVariantMap{{"ok",true},{"rows",QVariantList{item}}};}
            return QVariantMap{{"ok",true},{"rows",QVariantList{}}};};
        const auto cleanup=qScopeGuard([&]{release.release(4);if(auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers"))pool->waitForDone(10000);shell->m_queryBackend={};});
        page.browser()->selectIds({first});QTRY_COMPARE(page.browser()->selectedIds(),QStringList{first});
        auto *view=page.browser()->activeView();const auto local=QPoint(view->viewport()->width()/2,view->viewport()->height()-8);QVERIFY(!view->indexAt(local).isValid());
        MenuShowProbe probe;probe.owner=&page;probe.menuName="fileContextMenu";qApp->installEventFilter(&probe);
        const auto unwatch=qScopeGuard([&]{qApp->removeEventFilter(&probe);});bool shown=false;
        probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{const auto close=qScopeGuard([&]{menu->close();});QTRY_COMPARE_WITH_TIMEOUT(started.available(),1,5000);started.acquire();shown=true;},Qt::QueuedConnection);};
        page.browser()->moreRequested(view->viewport()->mapToGlobal(local));QVERIFY(shown);QVERIFY(token);QVERIFY(!token->load());
        QVERIFY(shell->context().value("paths").toStringList().isEmpty());release.release();QTRY_VERIFY_WITH_TIMEOUT(shell->rootReady(),10000);
        bool offered=false;for(const auto &row:shell->chosenRows())offered|=row.toMap().value("id").toString()==id;QVERIFY(offered);
        const auto admitted=calls.load();probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[menu]{menu->close();},Qt::QueuedConnection);};
        page.browser()->moreRequested(view->viewport()->mapToGlobal(local));QCOMPARE(calls.load(),admitted);QVERIFY(shell->context().value("paths").toStringList().isEmpty());
        page.browser()->selectIds({second});QTRY_COMPARE(page.browser()->selectedIds(),QStringList{second});page.showSystemMenu();
        QCOMPARE(shell->context().value("paths").toStringList(),QStringList{second});
        if(auto *menu=page.findChild<QMenu *>("systemCommandsMenu"))menu->close();
    }
    void contextPopupWaitsForNativeSnapshotAndNeverChangesVisibleRows(){
        QFETCH(int,kind);
        QTemporaryDir directory;const auto path=directory.filePath("pending.txt");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        const auto folder=directory.filePath("Folder");QVERIFY(QDir().mkpath(folder));
        FilesPage page(nullptr,nullptr,true);page.resize(1000,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));QVERIFY(page.browser()->navigate(directory.path()));
        QTRY_VERIFY(page.browser()->settleRestoration());QTRY_COMPARE(page.browser()->activeView()->model()->rowCount(page.browser()->activeView()->rootIndex()),2);
        auto *commands=page.findChild<FileShellCommands *>();QVERIFY(commands);
        QCoreApplication::processEvents();QVERIFY(commands->context().isEmpty());QVERIFY(!commands->ready());
        auto *pool=qApp->findChild<QThreadPool *>("fileShellCommandWorkers");QVERIFY(pool);QSemaphore started,release;
        const auto unblock=qScopeGuard([&]{release.release(3);pool->waitForDone(15000);});
        for(int i=0;i<3;++i)pool->start(QRunnable::create([&]{started.release();release.acquire();}));
        QTRY_COMPARE_WITH_TIMEOUT(started.available(),3,15000);
        const QStringList group{QStringLiteral("Delayed artwork fixture %1").arg(kind)};
        const auto groupId=FileShellCommands::commandId("@group",group,{});
        const QVariantMap saved{{"id",groupId},{"groupPath",group},{"title",group.first()}};
        QVERIFY(commands->setChosen(saved,true));
        const auto forget=qScopeGuard([&]{commands->setChosen(saved,false);});
        const QStringList selected=kind==0?QStringList{path}:kind==1?QStringList{folder}:QStringList{path,folder};
        page.browser()->selectIds(selected);bool inspected=false;MenuShowProbe probe;probe.owner=&page;probe.menuName="fileContextMenu";
        const auto unwatch=qScopeGuard([&]{qApp->removeEventFilter(&probe);});qApp->installEventFilter(&probe);
        probe.shown=[&](QMenu *native){const bool completeAtShow=commands->ready();int expectedOpenWith=1;
            const auto visible=[native]{QStringList result;for(auto *action:native->actions())if(action->isVisible())result.append(action->objectName()+':'+action->data().toString()+':'+action->text());return result;};
            const auto rowsAtShow=visible();
            // The shared root publishes its stable command before the native
            // catalogue is ready on every platform; an empty pending receipt
            // must not remove that command or later insert another row.
            QMetaObject::invokeMethod(native,[&,native,completeAtShow,expectedOpenWith,visible,rowsAtShow]{
            const auto close=qScopeGuard([&]{native->close();});QVERIFY(!completeAtShow);
             QCOMPARE(visible(),rowsAtShow);
             QAction *groupAction=nullptr;
             for(auto *action:native->actions())if(action->data().toString()==groupId)groupAction=action;
             QVERIFY(groupAction);QVERIFY(groupAction->icon().isNull());
             QVERIFY(Icons::shellCommandIcon(saved).isNull());
             const int extent=Theme::actionIconSize();
             const auto receipt=ShellMenuArtworkProbe::withArtwork(saved);
             QVERIFY(receipt.contains("icon"));
             const auto menuGeometry=native->geometry();
             FileShellCommands::publishCatalog({receipt});
             QCOMPARE(groupAction->icon().pixmap(16,16).toImage().pixelColor(8,8),QColor(Qt::magenta));
             QCOMPARE(ShellMenuArtworkProbe::footprint(groupAction->icon(),extent),QSize(extent,extent));
             QCOMPARE(ShellMenuArtworkProbe::footprint(Icons::shellCommandIcon(receipt),extent),QSize(extent,extent));
             QCOMPARE(native->geometry(),menuGeometry);
             QCOMPARE(visible(),rowsAtShow);
            int openWithCount=0;for(auto *action:native->actions())if(action->isVisible()&&action->property("openWithCommand").toBool())++openWithCount;QCOMPARE(openWithCount,expectedOpenWith);
            const auto rows=visible();const auto geometry=native->geometry();QSignalSpy changes(commands,&FileShellCommands::changed);release.release(3);commands->refresh();
            QTRY_VERIFY_WITH_TIMEOUT(changes.count()>0,15000);QTest::qWait(200);QCOMPARE(visible(),rows);QCOMPARE(native->geometry(),geometry);
            for(auto *action:native->actions())if(action->property("openWithCommand").toBool()){
                QVERIFY(action->menu());m_input.mouse(native->windowHandle(),QEvent::MouseMove,native->actionGeometry(action).center());QTRY_VERIFY(action->menu()->isVisible());QCOMPARE(native->activeAction(),action);break;
            }
            inspected=true;
        },Qt::QueuedConnection);};
        auto *view=page.browser()->activeView();const auto item=view->selectionModel()->selectedRows(0).value(0);QVERIFY(item.isValid());
        page.browser()->moreRequested(view->viewport()->mapToGlobal(view->visualRect(item).center()));QVERIFY(inspected);
    }
    void coldCatalogueCommitsOnceAndSurvivesDismissal(){
        auto release=std::make_shared<QSemaphore>();auto started=std::make_shared<std::atomic_int>(0);
        const QString title="Cold catalogue fixture",verb="@cold-catalogue-fixture";
        const QVariantList rows{QVariantMap{{"id",FileShellCommands::commandId(verb,{},title)},{"title",title},{"verb",verb},{"commonChoice",true}}};
        FileShellCommands::setCatalogBackendForTesting([release,started,rows](QVariantMap,const auto &,auto frame){
            const int attempt=++*started;frame({{"ok",true},{"phase","catalog"},{"rows",rows}});
            release->acquire();return attempt==1?QVariantMap{{"ok",false}}:QVariantMap{{"ok",true},{"catalog",rows}};
        });
        const auto cleanup=qScopeGuard([&]{release->release(8);FileShellCommands::setCatalogBackendForTesting({});});
        QTemporaryDir directory;FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *commands=page.findChild<FileShellCommands *>();QVERIFY(commands);QTRY_VERIFY_WITH_TIMEOUT(started->load()>=1,15000);
        auto *action=page.findChild<QAction *>("systemMenuAction");QVERIFY(action);action->trigger();
        QPointer<QMenu> menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        auto *view=menu->findChild<QListView *>("systemCommandsList");QVERIFY(view);
        const auto hasMetadata=[&]{for(int row=0;row<view->model()->rowCount();++row)if(view->model()->index(row,0).data().toString()==title)return true;return false;};
        QTRY_VERIFY(hasMetadata());QVERIFY(commands->catalogueLoading());QVERIFY(!commands->catalogueReady());
        release->release();QTRY_VERIFY_WITH_TIMEOUT(commands->catalogueFailed(),15000);QVERIFY(!commands->catalogueReady());QVERIFY(hasMetadata());
        menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);action->trigger();
        menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());QTRY_VERIFY_WITH_TIMEOUT(started->load()>=2,15000);
        view=menu->findChild<QListView *>("systemCommandsList");QVERIFY(view);QVERIFY(hasMetadata());
        menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);release->release();
        QTRY_VERIFY_WITH_TIMEOUT(commands->catalogueReady(),15000);QVERIFY(!commands->catalogueFailed());
        action->trigger();menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        view=menu->findChild<QListView *>("systemCommandsList");QVERIFY(view);bool found=false;
        for(int row=0;row<view->model()->rowCount();++row)found|=view->model()->index(row,0).data(Qt::DisplayRole).toString()==title;
        QVERIFY(found);menu->close();
    }
    void prewarmedCatalogueDoesNotGrowDuringFirstVisiblePopup(){
        QTemporaryDir directory;QVERIFY(directory.isValid());FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *commands=page.findChild<FileShellCommands *>();QVERIFY(commands);
        // A real owner starts warming the shared catalogue before any chooser is opened.
        QVERIFY(commands->catalogueLoading()||commands->catalogueReady());QTRY_VERIFY_WITH_TIMEOUT(commands->catalogueReady(),15000);
        QVERIFY(page.browser()->navigate(directory.path()));commands->setContext(directory.path(),{});QTRY_VERIFY_WITH_TIMEOUT(commands->ready(),15000);
        auto *action=page.findChild<QAction *>("systemMenuAction");QVERIFY(action);action->trigger();
        auto *menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        auto *view=menu->findChild<QListView *>("systemCommandsList");QVERIFY(view);auto *model=view->model();const int original=model->rowCount();
        QSignalSpy inserted(model,&QAbstractItemModel::rowsInserted);QSignalSpy removed(model,&QAbstractItemModel::rowsRemoved);
        QTRY_VERIFY_WITH_TIMEOUT(!commands->catalogueLoading()&&commands->ready(),15000);QCoreApplication::processEvents();
        QCOMPARE(model->rowCount(),original);QCOMPARE(inserted.count(),0);QCOMPARE(removed.count(),0);
        const QString title="Late catalogue fixture",verb="@atomic-catalogue-fixture";
        const QVariantList extra{QVariantMap{{"id",FileShellCommands::commandId(verb,{},title)},{"title",title},{"verb",verb},{"commonChoice",true}}};
        FileShellCommands late(nullptr,[extra](QVariantMap,const auto &,auto){return QVariantMap{{"ok",true},{"rows",extra}};});
        QVERIFY(QDir(directory.path()).mkdir("late-catalogue"));late.setContext(directory.filePath("late-catalogue"),{});
        const auto published=[commands,title]{for(const auto &row:commands->choices(true))if(row.toMap().value("title").toString()==title)return true;return false;};
        QTRY_VERIFY_WITH_TIMEOUT(published(),15000);
        QCOMPARE(model->rowCount(),original);QCOMPARE(inserted.count(),0);QCOMPARE(removed.count(),0);
        menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);action->trigger();
        menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        view=menu->findChild<QListView *>("systemCommandsList");QVERIFY(view);bool found=false;
        for(int row=0;row<view->model()->rowCount();++row)found|=view->model()->index(row,0).data(Qt::DisplayRole).toString()==title;
        QVERIFY(found);menu->close();
    }
    void fullCatalogueFilterUsesStableRowsAndRemembersItsChoice(){
        RuntimePaths::setUserData("fileBrowser/includeSpecialShellCommands",false);
        QTemporaryDir directory;FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.browser()->navigate(directory.path()));auto *commands=page.findChild<FileShellCommands *>();QVERIFY(commands);
        QCoreApplication::processEvents();QVERIFY(commands->context().isEmpty());QVERIFY(!commands->ready());
        auto *action=page.findChild<QAction *>("systemMenuAction");QVERIFY(action);action->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(commands->ready()&&commands->context().value("directory")==directory.path(),15000);
        auto *menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        auto *filter=menu->findChild<QCheckBox *>("includeSpecialShellCommands");QVERIFY(filter);QVERIFY(!filter->isChecked());
        auto *view=menu->findChild<QListView *>("systemCommandsList");QVERIFY(view);auto *model=view->model();QSignalSpy resets(model,&QAbstractItemModel::modelReset);
        const int common=model->rowCount();QTest::mouseClick(filter,Qt::LeftButton,Qt::NoModifier,QPoint(10,filter->height()/2));
        QVERIFY(filter->isChecked());QVERIFY(RuntimePaths::userData("fileBrowser/includeSpecialShellCommands").toBool());QCOMPARE(view->model(),model);QCOMPARE(resets.count(),0);
        bool separator=false;for(int row=0;row<model->rowCount();++row){const auto index=model->index(row,0);
            if(index.data(MenuList::SeparatorRole).toBool()){QVERIFY(!separator);separator=true;QVERIFY(!(model->flags(index)&Qt::ItemIsEnabled));}
        }
#ifdef Q_OS_WIN
        QVERIFY(model->rowCount()>common);QVERIFY(separator);
#endif
        QTest::mouseClick(filter,Qt::LeftButton,Qt::NoModifier,QPoint(10,filter->height()/2));QVERIFY(!filter->isChecked());QCOMPARE(model->rowCount(),common);QCOMPARE(resets.count(),0);
        menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);action->trigger();
        menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);filter=menu->findChild<QCheckBox *>("includeSpecialShellCommands");QVERIFY(filter);QVERIFY(!filter->isChecked());menu->close();
    }
    void realCatalogueScrollAcrossPreviewRowsRemainsResponsive(){
        RuntimePaths::setUserData("fileBrowser/includeSpecialShellCommands",true);
        QTemporaryDir directory;FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.browser()->navigate(directory.path()));auto *commands=page.findChild<FileShellCommands *>();QVERIFY(commands);QVERIFY(commands->context().isEmpty());
        auto *action=page.findChild<QAction *>("systemMenuAction");QVERIFY(action);action->trigger();QPointer<QMenu> menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(commands->ready(),15000);
        auto *view=menu->findChild<MenuList *>("systemCommandsList");QVERIFY(view);QModelIndex target;
        for(int row=0;row<view->model()->rowCount();++row)if(view->model()->index(row,0).data(MenuList::SubmenuRole).toBool()){target=view->model()->index(row,0);break;}
        if(!target.isValid()){menu->close();QSKIP("Native catalogue on this host has no child group");}
        const int rowHeight=view->sizeHintForRow(target.row());
        view->setFixedHeight(qBound(Theme::dp(16),rowHeight*view->model()->rowCount()-Theme::dp(12),Theme::dp(140)));
        view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        static_cast<AppMenu *>(menu.data())->refreshContentLayout();
        QTRY_VERIFY(view->verticalScrollBar()->isVisible()&&view->verticalScrollBar()->maximum()>0);
        for(int cycle=0;cycle<5;++cycle){
            view->scrollTo(target,QAbstractItemView::PositionAtCenter);view->doItemsLayout();
            const auto point=menu->mapFromGlobal(view->viewport()->mapToGlobal(view->visualRect(target).center()));
            m_input.mouse(menu->windowHandle(),QEvent::MouseMove,point);QCoreApplication::processEvents();QVERIFY(menu&&menu->isVisible());
            auto *bar=view->verticalScrollBar();QStyleOptionSlider option;option.initFrom(bar);option.rect=bar->rect();option.orientation=Qt::Vertical;
            option.minimum=bar->minimum();option.maximum=bar->maximum();option.pageStep=bar->pageStep();option.sliderPosition=bar->sliderPosition();
            const auto thumb=bar->style()->subControlRect(QStyle::CC_ScrollBar,&option,QStyle::SC_ScrollBarSlider,bar);
            const auto position=menu->mapFromGlobal(bar->mapToGlobal(thumb.center()));
            m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,position,Qt::LeftButton,Qt::LeftButton);
            QVERIFY(bar->isSliderDown());
            for(int step=0;step<8;++step){
                m_input.mouse(menu->windowHandle(),QEvent::MouseMove,position+QPoint(0,step*3),Qt::NoButton,Qt::LeftButton);
                QCoreApplication::processEvents();
                for(auto *child:menu->findChildren<QMenu *>("systemCommandsSubmenu"))QVERIFY(!child->isVisible());
            }
            m_input.mouse(menu->windowHandle(),QEvent::MouseButtonRelease,position+QPoint(0,21),Qt::LeftButton,Qt::NoButton);
            m_input.mouse(menu->windowHandle(),QEvent::MouseMove,QPoint(menu->width()/2,5));
            QTRY_COMPARE(bar->property("scrollExpansion").toReal(),0.0);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(menu&&menu->isVisible());
            int visible=0;for(auto *child:menu->findChildren<QMenu *>("systemCommandsSubmenu"))visible+=child->isVisible();QVERIFY(visible<=1);
        }
        menu->close();RuntimePaths::setUserData("fileBrowser/includeSpecialShellCommands",false);
    }
};
#include "helpers/widget_test_entry.h"
#include "helpers/console_and_tree_paste_probe.h"
FRAME_WIDGET_TEST_MAIN(FileShellPipelineTests)
#include "file_shell_pipeline_test.moc"
