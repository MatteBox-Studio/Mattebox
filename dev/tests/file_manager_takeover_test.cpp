#include <QtTest>
#include "helpers/widget_test_entry.h"
#include <QTemporaryDir>
#include <QFile>
#include <QTimer>
#include <QAbstractItemView>
#include <QSignalSpy>
#include <QDate>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QSettings>
#include <miniz.h>
#include "runtime/file_manager_takeover.h"
#include "runtime/file_shell_window_host.h"
#include "runtime/file_manager_channel.h"
#include <future>
#include "runtime/runtime_log.h"
#include "runtime/log_export.h"
#include "runtime/runtime_paths.h"
#include "runtime/background_process.h"
#include "generated_application_info.h"
#include "ui/pages/files_page.h"
#include "ui/controls/file_browser.h"
#include "ui/models/local_files.h"
#include "ui/windows/child_window_host.h"
#include "ui/theme/theme.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <servprov.h>
#include <exdisp.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include "runtime/file_shell_window_adapter.h"
namespace {
int explorerShows=0;
void CALLBACK observeExplorer(HWINEVENTHOOK,DWORD event,HWND hwnd,LONG object,LONG child,DWORD,DWORD){
    if((event!=EVENT_OBJECT_CREATE&&event!=EVENT_OBJECT_SHOW)||object!=OBJID_WINDOW||child!=CHILDID_SELF)return;
    wchar_t name[64]{};
    if(GetClassNameW(hwnd,name,64)&&wcscmp(name,L"CabinetWClass")==0)++explorerShows;
}
}
#endif

class FileManagerTakeoverTests final:public QObject {
    Q_OBJECT
    QTemporaryDir root;
private slots:
    void newExplorerSelectionHandsOffToPresentedBrowser(){
#ifdef Q_OS_WIN
        if(!qEnvironmentVariableIsSet("FRAME_DIRECT_REVEAL_PROBE"))QSKIP("Requires authorized current desktop and no existing Explorer folder windows");
        bool existing=false;
        EnumWindows([](HWND window,LPARAM context)->BOOL{
            wchar_t name[64]{};GetClassNameW(window,name,64);
            if(wcscmp(name,L"CabinetWClass")==0)*reinterpret_cast<bool *>(context)=true;
            return TRUE;
        },reinterpret_cast<LPARAM>(&existing));
        if(existing)QSKIP("Preserve existing Explorer folder windows");
        QTemporaryDir received;QVERIFY(received.isValid());
        QFile file(received.filePath("received file.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QWidget owner;owner.show();bool selected=false;
        const auto program=QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe");
        FileManagerTakeover service(nullptr,[&](const auto &intent,QObject *lifetime,auto done){
            FileBrowser::State state;state.mode=FileBrowser::Mode::Tree;state.directory=intent.directory;state.selection=intent.selection;
            if(!FileManagerIntegration::sameDirectory(state.directory,received.path())){done(false);return;}
            FilesPage::openVerifiedDirectory(&owner,state,lifetime,[&,done,state](bool ok){
                selected=ok&&state.selection.size()==1&&FileManagerIntegration::sameDirectory(state.selection.first(),file.fileName());done(selected);
            });
        },program,"--file-manager-takeover-host",[]{return false;});
        const auto old=qgetenv("CRF_TAKEOVER_TEST_ROOT");
        const auto reset=qScopeGuard([&]{if(old.isNull())qunsetenv("CRF_TAKEOVER_TEST_ROOT");else qputenv("CRF_TAKEOVER_TEST_ROOT",old);});
        qputenv("CRF_TAKEOVER_TEST_ROOT",received.path().toUtf8());service.synchronize(true);
        QTRY_VERIFY_WITH_TIMEOUT(service.m_ready,5000);
        wchar_t windows[MAX_PATH]{};QVERIFY(GetWindowsDirectoryW(windows,MAX_PATH));
        QProcess explorer;explorer.setProgram(QDir(QString::fromWCharArray(windows)).filePath("explorer.exe"));
        explorer.setNativeArguments("/n,/select,\""+QDir::toNativeSeparators(file.fileName())+'"');QVERIFY(explorer.startDetached());
        QTRY_VERIFY_WITH_TIMEOUT(selected,10000);QTRY_VERIFY_WITH_TIMEOUT(service.m_visibility.isEmpty(),8000);
        QVERIFY(service.m_ready);ChildWindowHost::forOwner(&owner)->closeChildren();
#else
        QSKIP("Windows Shell");
#endif
    }
    void genericFolderVerbsResolveBeforeBrowserCreation(){
#ifdef Q_OS_WIN
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(initialized));
        const auto release=qScopeGuard([]{CoUninitialize();});
        const QString prefix="Software\\CRoundedFrameTests\\generic-"+QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto cleanup=qScopeGuard([&]{RegDeleteTreeW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(prefix.utf16()));});
        const auto backend=FileManagerIntegration::nativeBackend(prefix);
        const auto plan=FileManagerIntegration::registration("C:/Apps With Spaces/CRoundedFrame.exe");
        QVariantMap journal;
        QVERIFY(FileManagerIntegration::apply(true,plan,backend,journal,[](const auto &){return true;}));
        HKEY folder=nullptr;const auto key=prefix+"\\Folder";
        QCOMPARE(RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(key.utf16()),0,KEY_READ,&folder),LONG(ERROR_SUCCESS));
        const auto close=qScopeGuard([&]{RegCloseKey(folder);});
        ASSOCIATIONELEMENT cls{ASSOCCLASS_PROGID_KEY,folder,nullptr};Microsoft::WRL::ComPtr<IQueryAssociations> association;
        QVERIFY(SUCCEEDED(AssocCreateForClasses(&cls,1,IID_PPV_ARGS(&association))));
        for(const auto *verb:{L"open",L"explore"}){
            wchar_t command[1024]{};DWORD length=1024;
            QVERIFY(SUCCEEDED(association->GetString(ASSOCF_NONE,ASSOCSTR_COMMAND,verb,command,&length)));
            for(const auto &target:QStringList{"C:\\","C:\\received files","\\\\server\\share","::{26EE0668-A00A-44D7-9371-BEB064C98683}","shell:PrintersFolder","C:\\files.zip\\member"}){
                const auto line=QString::fromWCharArray(command).replace("%1",target);int argc=0;
                auto **argv=CommandLineToArgvW(reinterpret_cast<LPCWSTR>(line.utf16()),&argc);QVERIFY(argv);
                const auto free=qScopeGuard([&]{LocalFree(argv);});QCOMPARE(argc,3);QCOMPARE(QString::fromWCharArray(argv[1]),QString("--shell-folder"));
                auto argument=QString::fromWCharArray(argv[2]);const bool physical=target=="C:\\"||target=="C:\\received files"||target.startsWith("\\\\server");
                QCOMPARE(FileManagerIntegration::routeFolderArgument(argument),physical?FileManagerIntegration::FolderRoute::Browser:FileManagerIntegration::FolderRoute::Explorer);
                if(physical)QCOMPARE(argument,QDir::fromNativeSeparators(target));
            }
        }
        for(const auto &key:{"Directory\\shell\\open\\command|","Drive\\shell\\open\\command|"}){
            const auto bytes=plan.value(key).toMap().value("data").toByteArray();
            const auto pattern=QString::fromUtf16(reinterpret_cast<const char16_t *>(bytes.constData()),bytes.size()/2-1);
            for(const auto &path:QStringList{"C:/","C:/with spaces/","//server/share/"}){
                auto command=pattern;
                command.replace("%1",QDir::toNativeSeparators(path));
                int count=0;
                auto **arguments=CommandLineToArgvW(reinterpret_cast<LPCWSTR>(command.utf16()),&count);
                QVERIFY(arguments);
                const auto release=qScopeGuard([&]{LocalFree(arguments);});
                QCOMPARE(count,3);
                QCOMPARE(QString::fromWCharArray(arguments[1]),QString("--shell-folder"));
                auto target=QString::fromWCharArray(arguments[2]);
                QCOMPARE(FileManagerIntegration::routeFolderArgument(target),FileManagerIntegration::FolderRoute::Browser);
                QCOMPARE(target,path);
            }
        }
        QVERIFY(FileManagerIntegration::apply(false,plan,backend,journal,[](const auto &){return true;}));
#else
        QSKIP("Windows folder class");
#endif
    }
    void systemRevealSelectsReceivedFileBeforeBrowserCreation(){
#ifdef Q_OS_WIN
        if(!qEnvironmentVariableIsSet("FRAME_SHELL_REAL_ENTRY_PROBE"))QSKIP("Current desktop Shell test requires authorization");
        QTemporaryDir installation,received;
        QVERIFY(installation.isValid()&&received.isValid());
        QFile file(received.filePath("received file.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        FileManagerChannelService resident(installation.path());QVERIFY(resident.listen());
        FileManagerIntegration::BrowseIntent delivered;QObject receiver;
        resident.setHandler(&receiver,[&](const auto &intent){delivered=intent;});
        QObject owner;
        explorerShows=0;
        auto hook=SetWinEventHook(EVENT_OBJECT_CREATE,EVENT_OBJECT_SHOW,nullptr,observeExplorer,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        QVERIFY(hook);const auto unhook=qScopeGuard([&]{UnhookWinEvent(hook);});
        QVERIFY(startFileShellBootstrap(received.path(),installation.path(),&owner));
        auto call=std::async(std::launch::async,[path=file.fileName()]()->HRESULT{
            auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))return hr;
            const auto com=qScopeGuard([]{CoUninitialize();});PIDLIST_ABSOLUTE item=nullptr;
            hr=SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()),nullptr,&item,0,nullptr);
            const auto free=qScopeGuard([&]{CoTaskMemFree(item);});return FAILED(hr)?hr:SHOpenFolderAndSelectItems(item,0,nullptr,0);
        });
        QTRY_VERIFY_WITH_TIMEOUT(call.wait_for(std::chrono::milliseconds(0))==std::future_status::ready,10000);
        QVERIFY(SUCCEEDED(call.get()));QTRY_COMPARE(delivered.selection,QStringList{file.fileName()});
        QVERIFY(FileManagerIntegration::sameDirectory(delivered.directory,received.path()));
        QTRY_VERIFY_WITH_TIMEOUT(owner.findChildren<QProcess *>().isEmpty(),5000);
        QCOMPARE(explorerShows,0);
#else
        QSKIP("Windows Shell test");
#endif
    }
    void dispatchedFolderVerbRegistersStandInBeforeForwarding(){
#ifdef Q_OS_WIN
        if(!qEnvironmentVariableIsSet("FRAME_FOLDER_VERB_PROBE"))QSKIP("Requires the isolated Shell verb probe");
        wchar_t desktop[256]{};DWORD needed=0;
        QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&needed));
        QVERIFY(QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"));
        QTemporaryDir installation,received;
        QVERIFY(installation.isValid()&&received.isValid());
        const QDir binary(QCoreApplication::applicationDirPath());
        const auto name=QString::fromLatin1(ApplicationInfo::product)+".exe";
        const auto program=installation.filePath(name);
        QSettings settings(installation.filePath("config/settings.ini"),QSettings::IniFormat);
        settings.setValue("migration/legacyStorageCompleted",true);
        settings.sync();QCOMPARE(settings.status(),QSettings::NoError);
        QVERIFY(QFile::copy(binary.filePath(name),program));
        for(const auto &dll:binary.entryList({"Qt6*.dll","libexpat*.dll"},QDir::Files))
            QVERIFY(QFile::copy(binary.filePath(dll),installation.filePath(dll)));
        QVERIFY(QDir(installation.path()).mkdir("platforms"));
        QVERIFY(QFile::copy(binary.filePath("platforms/qwindows.dll"),installation.filePath("platforms/qwindows.dll")));
        FileManagerChannelService resident(installation.path());QVERIFY(resident.listen());
        FileManagerIntegration::BrowseIntent delivered;QObject receiver;
        resident.setHandler(&receiver,[&](const auto &intent){delivered=intent;});

        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(initialized));
        const auto com=qScopeGuard([]{CoUninitialize();});
        const QString prefix="Software\\CRoundedFrameTests\\verb-"+QUuid::createUuid().toString(QUuid::Id128);
        const auto cleanup=qScopeGuard([&]{RegDeleteTreeW(HKEY_CURRENT_USER,reinterpret_cast<const wchar_t *>(prefix.utf16()));});
        const auto backend=FileManagerIntegration::nativeBackend(prefix);
        const auto plan=FileManagerIntegration::registration(program);
        for(const QString key:{"Folder\\shell\\open\\command|","Folder\\shell\\open\\command|DelegateExecute"})
            QVERIFY(backend.write(key,plan.value(key).toMap()));
        HKEY folder=nullptr;const auto key=prefix+"\\Folder";
        QCOMPARE(RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<const wchar_t *>(key.utf16()),0,KEY_READ,&folder),LONG(ERROR_SUCCESS));
        const auto close=qScopeGuard([&]{RegCloseKey(folder);});
        explorerShows=0;
        const auto hook=SetWinEventHook(EVENT_OBJECT_CREATE,EVENT_OBJECT_SHOW,nullptr,observeExplorer,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        QVERIFY(hook);const auto unhook=qScopeGuard([&]{UnhookWinEvent(hook);});
        const auto native=QDir::toNativeSeparators(received.path());
        SHELLEXECUTEINFOW launch{sizeof(launch)};
        launch.fMask=SEE_MASK_CLASSKEY|SEE_MASK_NOCLOSEPROCESS|SEE_MASK_FLAG_NO_UI;
        launch.hkeyClass=folder;launch.lpVerb=L"open";launch.lpFile=reinterpret_cast<const wchar_t *>(native.utf16());
        launch.nShow=SW_SHOWNORMAL;
        QVERIFY(ShellExecuteExW(&launch));QVERIFY(launch.hProcess);
        const auto process=qScopeGuard([&]{CloseHandle(launch.hProcess);});
        using Intent=FileManagerIntegration::BrowseIntent;
        QTRY_VERIFY_WITH_TIMEOUT(delivered.requested,5000);
        QCOMPARE(delivered.route,Intent::Route::FolderVerb);
        QCOMPARE(delivered.bootstrap,Intent::Bootstrap::Ready);
        QVERIFY(FileManagerIntegration::sameDirectory(delivered.directory,received.path()));
        QCOMPARE(WaitForSingleObject(launch.hProcess,0),DWORD(WAIT_TIMEOUT));
        QTRY_COMPARE(WaitForSingleObject(launch.hProcess,0),DWORD(WAIT_OBJECT_0));
        DWORD exitCode=0;QVERIFY(GetExitCodeProcess(launch.hProcess,&exitCode));QCOMPARE(exitCode,DWORD(0));
        QCOMPARE(explorerShows,0);
#else
        QSKIP("Windows Shell");
#endif
    }
    void initTestCase(){QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));Theme::applyApplicationDefaults();}
    void physicalAdmissionRejectsUnsupportedNamespaces(){
        for(const auto &path:QStringList{"C:/","Z:/mapped/share","//server/share/folder"})
            QVERIFY(FileManagerTakeover::admitLocation(path,true,true,false));
        for(const auto &path:QStringList{"shell:ControlPanelFolder","::{20D04FE0-3AEA-1069-A2D8-08002B30309D}","//server","//?/C:/x","//./PhysicalDrive0","relative","https://host/folder"})
            QVERIFY2(!FileManagerTakeover::admitLocation(path,true,true,false),qPrintable(path));
        QVERIFY(!FileManagerTakeover::admitLocation("C:/archive.zip",true,true,true));
        QVERIFY(!FileManagerTakeover::admitLocation("C:/archive.ZIP/member",true,true,false));
        QVERIFY(!FileManagerTakeover::admitLocation("//server/share/archive.cab/member",true,true,false));
        QVERIFY(!FileManagerTakeover::admitLocation("C:/folder",false,true,false));
        QVERIFY(!FileManagerTakeover::admitLocation("C:/file",true,false,false));
    }
    void selectionIsBoundedAndParentScoped(){
        QTemporaryDir directory;const auto path=directory.filePath("selected.txt");bool valid=false;
        QCOMPARE(FileManagerTakeover::selectionFor(directory.path(),{path,path},&valid),QStringList{path});QVERIFY(valid);
        QVERIFY(FileManagerTakeover::selectionFor(directory.path(),{directory.filePath("nested/file")},&valid).isEmpty());QVERIFY(!valid);
        QStringList oversized;for(int i=0;i<257;++i)oversized.append(path);
        QVERIFY(FileManagerTakeover::selectionFor(directory.path(),oversized,&valid).isEmpty());QVERIFY(!valid);
    }
    void winEOnlyConsumesItsOwnPressRepeatAndRelease(){
        using Decision=FileManagerTakeover::KeyDecision;bool taken=false;
        QCOMPARE(FileManagerTakeover::keyDecision('E',true,true,false,false,false,taken),Decision::Open);
        QCOMPARE(FileManagerTakeover::keyDecision('E',true,true,false,false,false,taken),Decision::Swallow);
        QCOMPARE(FileManagerTakeover::keyDecision('E',false,false,false,false,false,taken),Decision::Swallow);QVERIFY(!taken);
        QCOMPARE(FileManagerTakeover::keyDecision('E',true,false,false,false,false,taken),Decision::Pass);
        QCOMPARE(FileManagerTakeover::keyDecision('R',true,true,false,false,false,taken),Decision::Pass);
        for(int modifier=0;modifier<3;++modifier){
            QCOMPARE(FileManagerTakeover::keyDecision('E',true,true,modifier==0,modifier==1,modifier==2,taken),Decision::Pass);QVERIFY(!taken);
        }
    }
    void visibilityLeaseRestoresAnOwnedNativeWindowOnCancellation(){
#ifndef Q_OS_WIN
        QSKIP("Windows native visibility lease");
#else
        WNDCLASSW type{};type.lpfnWndProc=DefWindowProcW;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"CabinetWClass";
        const auto atom=RegisterClassW(&type);QVERIFY(atom);
        const auto unregister=qScopeGuard([&]{UnregisterClassW(type.lpszClassName,type.hInstance);});
        const auto window=CreateWindowExW(0,type.lpszClassName,L"owned takeover visibility fixture",WS_OVERLAPPEDWINDOW,0,0,300,200,nullptr,nullptr,type.hInstance,nullptr);QVERIFY(window);
        const auto destroy=qScopeGuard([&]{DestroyWindow(window);});ShowWindow(window,SW_SHOWNOACTIVATE);
        QTemporaryDir logs;QVERIFY(logs.isValid());QVERIFY(RuntimeLog::initialize(logs.path()));
        const auto shutdown=qScopeGuard([]{RuntimeLog::shutdown();});
        FileManagerTakeover service(nullptr,{});DWORD pid=0;const auto thread=GetWindowThreadProcessId(window,&pid);
        const auto conceal=[&](const QString &id){service.acceptFrame(QJsonDocument::fromVariant(QVariantMap{{"operation","conceal"},{"id",id},{"window",QString::number(quintptr(window))},{"pid",quint32(pid)},{"thread",quint32(thread)}}).toJson(QJsonDocument::Compact)+'\n');};
        const auto prepare=[&](const QString &id){service.acceptFrame(QJsonDocument::fromVariant(QVariantMap{{"operation","prepare-visibility"},{"id",id},{"window",QString::number(quintptr(window))},{"pid",quint32(pid)},{"thread",quint32(thread)}}).toJson(QJsonDocument::Compact)+'\n');};
        prepare("unused");QVERIFY(IsWindowVisible(window));ShowWindow(window,SW_HIDE);
        service.stop();QCoreApplication::processEvents();QVERIFY(!IsWindowVisible(window));
        ShowWindow(window,SW_SHOWNOACTIVATE);prepare("direct");
        const auto prepared=quintptr(service.m_visibility.value("direct").value("token").toULongLong());
        QVERIFY(!FileManagerTakeover::hidePreparedSource(quintptr(window),prepared+1));
        QVERIFY(FileManagerTakeover::hidePreparedSource(quintptr(window),prepared));QTRY_VERIFY(!IsWindowVisible(window));
        service.stop();QTRY_VERIFY(IsWindowVisible(window));
        conceal("hidden-1");QTRY_VERIFY(!IsWindowVisible(window));QCOMPARE(service.m_visibility.size(),1);
        const auto token=quintptr(service.m_visibility.value("hidden-1").value("token").toULongLong());
        QVERIFY(FileManagerTakeover::sourceConcealed(quintptr(window),token));
        ShowWindow(window,SW_SHOWNOACTIVATE);
        QVERIFY(!FileManagerTakeover::sourceConcealed(quintptr(window),token));
        // Explorer can show itself again while its STA is busy resolving
        // selection. No helper sample or GUI receipt drives this transition.
        QTRY_VERIFY(FileManagerTakeover::sourceConcealed(quintptr(window),token));
        QVERIFY(!FileManagerTakeover::sourceConcealed(quintptr(window),token+1));
        service.stop();QTRY_VERIFY(IsWindowVisible(window));QVERIFY(service.m_visibility.isEmpty());
        conceal("hidden-2");QTRY_VERIFY(!IsWindowVisible(window));
        service.acceptFrame("{\"operation\":\"visibility-release\",\"id\":\"hidden-2\",\"closed\":false}\n");
        QTRY_VERIFY(IsWindowVisible(window));QVERIFY(service.m_visibility.isEmpty());
        conceal("hidden-3");QTRY_VERIFY(!IsWindowVisible(window));
        QObject *pending=nullptr;FileManagerTakeover::Completion answer;
        service.m_open=[&](const auto &,QObject *owner,auto done){pending=owner;answer=std::move(done);};
        service.acceptFrame("{\"operation\":\"open\",\"id\":\"hidden-3\",\"source\":\"explorer\",\"directory\":\"C:/fixture\",\"selection\":[]}\n");
        QVERIFY(pending);const QPointer<QObject> guarded=pending;
        ShowWindow(window,SW_SHOWNOACTIVATE);
        const auto admittedToken=quintptr(service.m_visibility.value("hidden-3").value("token").toULongLong());
        QTRY_VERIFY(FileManagerTakeover::sourceConcealed(quintptr(window),admittedToken));
        service.retireVisibility("hidden-3");QVERIFY(!guarded);answer(true);
        QTRY_VERIFY(IsWindowVisible(window));QVERIFY(service.m_requests.isEmpty());
        conceal("hidden-4");QTRY_VERIFY(!IsWindowVisible(window));
        RemovePropW(window,L"CRoundedFrame.Takeover.VisibilityLease");
        service.stop();QVERIFY(!IsWindowVisible(window));ShowWindow(window,SW_SHOWNOACTIVATE);
        conceal("hidden-5");QTRY_VERIFY(!IsWindowVisible(window));
        service.retireVisibility("hidden-5",true);QCOMPARE(service.m_visibility.size(),1);
        service.acceptFrame("{\"operation\":\"retire\",\"id\":\"hidden-5\"}\n");
        QVERIFY(!IsWindowVisible(window));QCOMPARE(service.m_visibility.size(),1);
        service.stop();QTRY_VERIFY(IsWindowVisible(window));
        RuntimeLog::shutdown();
        LogExport exporter;QSignalSpy done(&exporter,&LogExport::finished);
        const auto zip=logs.filePath("export.zip");QVERIFY(exporter.start(zip,{logs.path()}));QTRY_COMPARE(done.size(),1);
        QFile output(zip);QVERIFY(output.open(QIODevice::ReadOnly));const auto bytes=output.readAll();mz_zip_archive archive{};
        QVERIFY(mz_zip_reader_init_mem(&archive,bytes.constData(),size_t(bytes.size()),0));
        const auto closeArchive=qScopeGuard([&]{mz_zip_reader_end(&archive);});
        const auto member=("logs/runtime-"+QDate::currentDate().toString(Qt::ISODate)+".log").toUtf8();size_t length=0;
        auto *data=mz_zip_reader_extract_file_to_heap(&archive,member.constData(),&length,0);QVERIFY(data);
        const QByteArray log(static_cast<char *>(data),qsizetype(length));mz_free(data);
        QVERIFY(log.contains("id=hidden-1 stage=show-watch-summary visible-shows=1 hide-posted=1 hide-failed=0"));
        QVERIFY(log.contains("id=hidden-1 stage=native-hide-event seen=1"));
        QVERIFY(log.contains("id=hidden-2 stage=show-watch-summary visible-shows=0 hide-posted=0 hide-failed=0"));
        const QRegularExpression showDuringAdmission(
            QStringLiteral("id=hidden-3 stage=show-watch-summary visible-shows=1 hide-posted=1 hide-failed=0 first-show-minus-admit-ms=[0-9]+ last-show-minus-admit-ms=[0-9]+ first-show-minus-paint-ms=n/a last-show-minus-paint-ms=n/a"));
        QVERIFY(showDuringAdmission.match(QString::fromUtf8(log)).hasMatch());
#endif
    }
    void nativeMultiSelectionUsesTheExistingShellAdapter(){
#ifndef Q_OS_WIN
        QSKIP("Windows native Shell selection adapter");
#else
        if(!qEnvironmentVariableIsSet("FRAME_SHELL_HIDDEN_PROBE"))QSKIP("Shell lookup requires the separately authorized current-desktop probe; private desktops cannot substitute it");
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(initialized));const auto release=qScopeGuard([]{CoUninitialize();});
        // A native message-only-window stand-in owned by the fixture; no global
        // folder registration, Explorer launch or input-desktop access.
        QWidget window;window.winId();QTemporaryDir files;QStringList paths;
        for(const auto *name:{"first.txt","second.txt"}){QFile file(files.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));file.close();paths.append(file.fileName());}
        QStringList selected;FileShellWindowAdapter adapter(quintptr(window.winId()),[&](const QStringList &items,unsigned){selected=items;},[]{});
        QVERIFY2(adapter.registerDirectory(files.path()),qPrintable(adapter.error()));QVERIFY(!adapter.cookies().isEmpty());QVERIFY(adapter.cookies().size()<=2);
        Microsoft::WRL::ComPtr<IShellWindows> windows;QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&windows))));
        VARIANT index{};long count=0;windows->get_Count(&count);Microsoft::WRL::ComPtr<IFolderView> view;
        for(long i=0;i<count;++i){index.vt=VT_I4;index.lVal=i;Microsoft::WRL::ComPtr<IDispatch> dispatch;if(FAILED(windows->Item(index,&dispatch)))continue;
            Microsoft::WRL::ComPtr<IWebBrowser2> browser;if(FAILED(dispatch.As(&browser)))continue;SHANDLE_PTR handle=0;browser->get_HWND(&handle);
            if(quintptr(handle)!=quintptr(window.winId()))continue;Microsoft::WRL::ComPtr<IServiceProvider> service;QVERIFY(SUCCEEDED(browser.As(&service)));
            Microsoft::WRL::ComPtr<IShellView> shellView;QVERIFY(SUCCEEDED(service->QueryService(SID_SFolderView,IID_PPV_ARGS(&shellView))));
            QVERIFY(SUCCEEDED(shellView->GetItemObject(SVGIO_BACKGROUND,IID_PPV_ARGS(&view))));break;
        }
        QVERIFY(view);PIDLIST_ABSOLUTE first=nullptr,second=nullptr;
        QVERIFY(SUCCEEDED(SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(paths[0]).utf16()),nullptr,&first,0,nullptr)));
        QVERIFY(SUCCEEDED(SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(paths[1]).utf16()),nullptr,&second,0,nullptr)));
        const auto free=qScopeGuard([&]{CoTaskMemFree(first);CoTaskMemFree(second);});PCUITEMID_CHILD items[]{ILFindLastID(first),ILFindLastID(second)};
        QVERIFY(SUCCEEDED(view->SelectAndPositionItems(2,items,nullptr,SVSI_SELECT|SVSI_DESELECTOTHERS|SVSI_FOCUSED|SVSI_ENSUREVISIBLE)));
        QCOMPARE(selected,paths);QVERIFY(FAILED(view->SelectAndPositionItems(257,items,nullptr,SVSI_SELECT)));adapter.revoke();QCOMPARE(adapter.cookie(),0L);QVERIFY(adapter.cookies().isEmpty());
#endif
    }
    void registryRestoreRemovesEmptyOverridesButPreservesForeignValues(){
#ifndef Q_OS_WIN
        QSKIP("Windows per-user Classes override cleanup");
#else
        const auto prefix=QString("Software\\CRoundedFrameTests\\takeover-")+QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto cleanup=qScopeGuard([&]{RegDeleteTreeW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(prefix.utf16()));});
        const auto backend=FileManagerIntegration::nativeBackend(prefix);const auto plan=FileManagerIntegration::registration("C:/Fixture/CRoundedFrame.exe");
        QVariantMap journal;QVERIFY(FileManagerIntegration::apply(true,plan,backend,journal,[](const auto &){return true;}));
        const auto key=QString("Directory\\shell\\open\\command");
        QVERIFY(backend.write(key+"|foreign",plan.value(key+'|').toMap()));
        QVERIFY(FileManagerIntegration::apply(false,plan,backend,journal,[](const auto &){return true;}));
        HKEY existing=nullptr;const auto path=prefix+'\\'+key;
        QCOMPARE(RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(path.utf16()),0,KEY_QUERY_VALUE,&existing),LONG(ERROR_SUCCESS));RegCloseKey(existing);
        QVariantMap foreign;QVERIFY(backend.read(key+"|foreign",foreign));QVERIFY(foreign.value("exists").toBool());
        const auto winE=prefix+"\\CLSID\\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}\\shell\\opennewwindow\\command";
        QCOMPARE(RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(winE.utf16()),0,KEY_READ,&existing),LONG(ERROR_FILE_NOT_FOUND));
#endif
    }
    void realHostProtocolBoundsBypassesAndExitsWithoutShellAccess(){
#ifndef Q_OS_WIN
        QSKIP("Windows STA host; Linux has no observer process");
#else
        QProcess process;BackgroundProcess::prepare(process);QByteArray pending;QList<QVariantMap> receipts;
        connect(&process,&QProcess::readyReadStandardOutput,&process,[&]{pending+=process.readAllStandardOutput();
            while(pending.contains('\n')){const auto end=pending.indexOf('\n');receipts.append(QJsonDocument::fromJson(pending.left(end)).toVariant().toMap());pending.remove(0,end+1);}
        });
        process.start(QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe"),{"--file-manager-takeover-protocol-probe"});
        const auto stop=qScopeGuard([&]{BackgroundProcess::retire(process,2000);});
        QTRY_VERIFY_WITH_TIMEOUT(!receipts.isEmpty(),5000);QVERIFY(receipts.first().value("ok").toBool());
        for(int i=0;i<33;++i){auto frame=QJsonDocument::fromVariant(QVariantMap{{"operation","bypass"},{"id",QString::number(i)},{"directory","C:/owned-fixture"}}).toJson(QJsonDocument::Compact)+'\n';process.write(frame);}
        QTRY_COMPARE_WITH_TIMEOUT(receipts.size(),34,5000);
        for(int i=1;i<=32;++i)QVERIFY(receipts[i].value("ok").toBool());QVERIFY(!receipts.last().value("ok").toBool());
        process.write("{\"operation\":\"quit\"}\n");process.closeWriteChannel();QTRY_COMPARE_WITH_TIMEOUT(process.state(),QProcess::NotRunning,5000);QCOMPARE(process.exitCode(),0);
#endif
    }
    void unexpectedHostExitRearmsOnlyWhileOwned(){
#ifdef Q_OS_WIN
        bool owned=true;int ownershipChecks=0;
        const auto helper=QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe");
        FileManagerTakeover service(nullptr,{},helper,"--file-manager-takeover-protocol-probe",[&]{++ownershipChecks;return owned;});
        service.synchronize(true);
        QTRY_VERIFY_WITH_TIMEOUT(service.m_ready,5000);
        const auto pid=service.m_process->processId();service.m_process->kill();
        QTRY_VERIFY_WITH_TIMEOUT(service.m_ready&&service.m_process&&service.m_process->processId()!=pid,5000);
        QCOMPARE(ownershipChecks,1);owned=false;service.m_process->kill();
        QTRY_COMPARE_WITH_TIMEOUT(ownershipChecks,2,5000);QVERIFY(!service.m_ready);QVERIFY(!service.m_process);
#else
        QSKIP("Windows observer lifecycle");
#endif
    }
    void wireReceiptsReachTheActualExportAndCancelStaleGuiWork(){
        QTemporaryDir logs,files;QVERIFY(RuntimeLog::initialize(logs.path()));
        const auto shutdown=qScopeGuard([]{RuntimeLog::shutdown();});
        FileManagerChannelService resident(files.path());QVERIFY(resident.listen());
        QObject receiver;bool delivered=false;
        resident.setHandler(&receiver,[&](const auto &intent){FileManagerChannel::logAdmission(intent,true);delivered=true;});
        FileManagerIntegration::BrowseIntent incoming;incoming.requested=true;incoming.directory=files.path();
        incoming.route=FileManagerIntegration::BrowseIntent::Route::FolderVerb;
        incoming.bootstrap=FileManagerIntegration::BrowseIntent::Bootstrap::Ready;
        incoming.bootstrapElapsedMs=47;
        FileManagerChannel sender(files.path());QCOMPARE(sender.forward(incoming),FileManagerChannel::Delivery::Accepted);
        QTRY_VERIFY(delivered);
        QPointer<QObject> pending;FileManagerTakeover::Completion answer;int opens=0;
        FileManagerTakeover service(nullptr,[&](const auto &,QObject *lifetime,auto complete){++opens;pending=lifetime;answer=std::move(complete);});
        const auto frame=[&](QVariantMap row){service.acceptFrame(QJsonDocument::fromVariant(row).toJson(QJsonDocument::Compact)+'\n');};
        const QString directory="//private-test-server/private-test-folder";
        const auto sendOpen=[&](const QString &id){frame({{"operation","open"},{"id",id},{"source","explorer"},{"directory",directory},{"selection",QStringList{directory+"/selected.txt"}}});};
        frame({{"operation","diagnostic"},{"id","wire-1"},{"stage","admission"},{"result","new-window"},{"source","explorer"},{"selection",1},{"elapsed",12}});
        frame({{"operation","diagnostic"},{"id","wire-1"},{"stage","conceal-request"},{"result","navigation-url"},{"source","explorer"},{"elapsed",13}});
        frame({{"operation","diagnostic"},{"id","wire-1"},{"stage","concealed"},{"result","awaiting-view-selection"},{"source","explorer"},{"elapsed",15}});
        frame({{"operation","diagnostic"},{"id","wire-1"},{"stage","source-visibility"},{"result","observed-hidden"},{"source","explorer"},{"elapsed",16}});
        sendOpen("wire-1");QCOMPARE(opens,1);QVERIFY(pending);answer(true);
        frame({{"operation","diagnostic"},{"id","wire-1"},{"stage","native-commit"},{"result","closed"},{"source","explorer"},{"selection",1},{"elapsed",53}});
        sendOpen("wire-2");QCOMPARE(opens,2);QVERIFY(pending);
        frame({{"operation","retire"},{"id","wire-2"}});QVERIFY(!pending);answer(true);
        frame({{"operation","diagnostic"},{"id","wire-2"},{"stage","retire"},{"result","gui-timeout"},{"source","explorer"},{"elapsed",2501}});
        service.stop();RuntimeLog::shutdown();
        LogExport exporter;QSignalSpy done(&exporter,&LogExport::finished);const auto zip=logs.filePath("export.zip");
        QVERIFY(exporter.start(zip,{logs.path()}));QTRY_COMPARE(done.size(),1);QCOMPARE(done.first()[1].toString(),QString());
        QFile archiveFile(zip);QVERIFY(archiveFile.open(QIODevice::ReadOnly));const auto bytes=archiveFile.readAll();mz_zip_archive archive{};
        QVERIFY(mz_zip_reader_init_mem(&archive,bytes.constData(),size_t(bytes.size()),0));
        const auto member=("logs/runtime-"+QDate::currentDate().toString(Qt::ISODate)+".log").toUtf8();size_t size=0;
        auto *data=mz_zip_reader_extract_file_to_heap(&archive,member.constData(),&size,0);QVERIFY(data);
        const QByteArray log(static_cast<char *>(data),qsizetype(size));mz_free(data);mz_zip_reader_end(&archive);
        QVERIFY(log.contains("id=wire-1"));QVERIFY(log.contains("stage=gui-admit"));QVERIFY(log.contains("selection=1"));
        QVERIFY(log.contains("stage=conceal-request result=navigation-url"));QVERIFY(log.contains("stage=concealed"));
        QVERIFY(log.contains("stage=source-visibility result=observed-hidden"));
        QVERIFY(log.contains("stage=gui-presented result=1"));QVERIFY(log.contains("stage=native-commit result=closed"));
        QVERIFY(log.contains("elapsed-ms=53"));QVERIFY(log.contains("result=gui-timeout"));QVERIFY(log.contains("result=cancelled"));
        QVERIFY(!log.contains("private-test-folder"));
        QVERIFY(log.contains("external-folder-entry stage=admit source=folder-verb delivery=forwarded sender="+QByteArray::number(QCoreApplication::applicationPid())+" bootstrap=ready selection=0 bootstrap-elapsed-ms=47"));
    }
    void wireAdmissionIsBoundedAndStopCancelsEveryOwner(){
        int opens=0;QList<QPointer<QObject>> owners;QList<FileManagerTakeover::Completion> completions;
        FileManagerTakeover service(nullptr,[&](const auto &,QObject *lifetime,auto done){++opens;owners.append(lifetime);completions.append(std::move(done));});
        for(int i=0;i<9;++i)service.acceptFrame(QJsonDocument::fromVariant(QVariantMap{{"operation","open"},{"id",QString::number(i)},
            {"source","explorer"},{"directory","//fixture/share"},{"selection",QStringList{}}}).toJson(QJsonDocument::Compact)+'\n');
        QCOMPARE(opens,8);QCOMPARE(service.m_requests.size(),8);service.stop();QVERIFY(service.m_requests.isEmpty());
        for(const auto &owner:owners)QVERIFY(!owner);for(const auto &done:completions)done(true);QVERIFY(service.m_requests.isEmpty());
        service.acceptFrame(QByteArray(1024*1024+1,'x'));QVERIFY(service.m_output.isEmpty());
    }
    void malformedSelectionCannotBecomeASuccessfulEmptySelection(){
        int opens=0;FileManagerTakeover service(nullptr,[&](const auto &,QObject *,auto){++opens;});
        for(const auto &selection:QVariantList{QVariantMap{},QString("not-an-array"),QVariantList{42},QVariantList{"relative.txt"}}){
            service.acceptFrame(QJsonDocument::fromVariant(QVariantMap{{"operation","open"},{"id","invalid"},{"source","explorer"},{"directory","//fixture/share"},{"selection",selection}}).toJson(QJsonDocument::Compact)+'\n');
        }
        QCOMPARE(opens,0);QVERIFY(service.m_requests.isEmpty());
    }
    void openCallbackCanRetireTheIntegrationWithoutUseAfterFree(){
        FileManagerTakeover *service=nullptr;
        service=new FileManagerTakeover(nullptr,[&](const auto &,QObject *,auto){delete service;service=nullptr;});
        service->acceptFrame("{\"operation\":\"open\",\"id\":\"reentrant\",\"source\":\"explorer\",\"directory\":\"//fixture/share\",\"selection\":[]}\n");
        QVERIFY(!service);
    }
    void verifiedEntryWaitsForActualSelectionAndReleases(){
        QTemporaryDir directory;QFile file(directory.filePath("selected.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("fixture");file.close();
        QWidget owner;owner.resize(400,300);owner.show();QObject lifetime;
        FileBrowser::State state;state.mode=FileBrowser::Mode::Tree;state.directory=directory.path();state.selection={file.fileName()};
        bool called=false,okay=false;
        FilesPage::openVerifiedDirectory(&owner,state,&lifetime,[&](bool success){called=true;okay=success;});
        QTRY_VERIFY_WITH_TIMEOUT(called,5000);QVERIFY(okay);
        called=false;okay=false;
        FilesPage::openVerifiedDirectory(&owner,state,&lifetime,[&](bool success){called=true;okay=success;});
        QTRY_VERIFY_WITH_TIMEOUT(called,5000);QVERIFY(okay);
        auto *host=ChildWindowHost::forOwner(&owner);QCOMPARE(host->windowCount(),1);
        QVERIFY(host->closeChildren());QTRY_COMPARE(host->windowCount(),0);
    }
    void verifiedEntryDoesNotAcknowledgeAMissingDirectory(){
        QWidget owner;owner.show();QObject lifetime;FileBrowser::State state;state.directory=root.filePath("missing-directory");
        bool called=false,okay=true;
        FilesPage::openVerifiedDirectory(&owner,state,&lifetime,[&](bool success){called=true;okay=success;});
        QTRY_VERIFY_WITH_TIMEOUT(called,5000);QVERIFY(!okay);ChildWindowHost::forOwner(&owner)->closeChildren();
    }
    void cancelledVerifiedEntryCannotDeliverALateReceipt(){
        QTemporaryDir directory;QWidget owner;owner.show();auto *lifetime=new QObject;
        FileBrowser::State state;state.directory=directory.path();bool called=false;
        FilesPage::openVerifiedDirectory(&owner,state,lifetime,[&](bool){called=true;});delete lifetime;
        QCoreApplication::sendPostedEvents();QCoreApplication::processEvents();QVERIFY(!called);ChildWindowHost::forOwner(&owner)->closeChildren();
    }
};
FRAME_WIDGET_TEST_MAIN(FileManagerTakeoverTests)
#include "file_manager_takeover_test.moc"
