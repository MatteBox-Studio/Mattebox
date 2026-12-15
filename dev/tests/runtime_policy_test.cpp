#include <QtTest>
#include <QAbstractItemView>
#include <future>
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <QSemaphore>
#include <QThreadPool>
#include <QThread>
#include <QTimer>
#include <QElapsedTimer>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include "runtime/resource_monitor.h"
#include "runtime/native_lifecycle_backend.h"
#include "windowing/frameless_window.h"
#include "runtime/performance_policy.h"
#include "runtime/runtime_paths.h"
#include "runtime/background_process.h"
#include "runtime/linux_shell_supervisor.h"
#include "runtime/file_shell_window_adapter.h"
#include "ui/windows/file_shell_registration.h"
#include "ui/windows/child_window_host.h"
#include "ui/pages/files_page.h"
#ifdef Q_OS_WIN
#include <shldisp.h>
#endif
#include "runtime/proxy_settings.h"
#include "runtime/process_stats_backend.h"
#include <QStandardPaths>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <uiautomation.h>
#endif
#include "runtime/imported/user_data_crypto.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_locations.h"
#include "runtime/file_path_request.h"
#include "runtime/file_manager_integration.h"
#include "ui/controls/file_browser.h"
#include "ui/models/local_files.h"
#include "ui/models/file_model.h"
#include <QUuid>
#include "generated_application_info.h"
#include <QProcess>
#include <QSysInfo>
#ifdef Q_OS_LINUX
#include <signal.h>
#include <poll.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

class RuntimePolicyTest final : public QObject {
    Q_OBJECT
    QTemporaryDir root;
    int samples=0, systems=0, releases=0, compactions=0;
    QVariantMap memory{{"ws_private",40.0},{"private",40.0},{"uss",40.0},{"private_clean",0.0}};
    QVariantMap system;
    QByteArray savedPasswordOverride;
    bool hadPasswordOverride=false;
    QByteArray keyBytes() const{
        QFile file(RuntimePaths::developerKeyFile());
        return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();
    }
    bool writeKey(const QByteArray &bytes){
        QFile file(RuntimePaths::developerKeyFile());
        return file.open(QIODevice::WriteOnly|QIODevice::Truncate)&&file.write(bytes)==bytes.size();
    }
    QByteArray dataBytes(const QString &name)const{
        QFile file(RuntimePaths::userDataFile(name));return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();
    }
    bool writeData(const QString &name,const QByteArray &bytes){
        const auto path=RuntimePaths::userDataFile(name);QDir().mkpath(QFileInfo(path).absolutePath());QFile file(path);
        return file.open(QIODevice::WriteOnly|QIODevice::Truncate)&&file.write(bytes)==bytes.size();
    }
    PerformancePolicy::Backend backend(){
        PerformancePolicy::Backend b;
        b.sample=[this]{++samples;return memory;};
        b.system=[this]{++systems;return system;};
        b.compact=[this]{++compactions;};
        b.release=[this](bool,bool){++releases;return QVariantMap{{"released",true}};};
        b.totalMemory=[] {return 2048;};
        return b;
    }
    void shellSelectionProbe(bool realSystemEntry){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell protocol registration");
#else
        if(!qEnvironmentVariableIsSet(realSystemEntry?"FRAME_SHELL_REAL_ENTRY_PROBE":"FRAME_SHELL_HIDDEN_PROBE"))QSKIP("This current-desktop Shell probe requires its separate explicit authorization");
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        QVERIFY(SUCCEEDED(initialized));const auto release=qScopeGuard([&]{CoUninitialize();});
        QTemporaryDir files;const auto path=files.filePath("selected file.md");QFile item(path);QVERIFY(item.open(QIODevice::WriteOnly));item.write("fixture");item.close();
        FileBrowser visible;visible.setAttribute(Qt::WA_ShowWithoutActivating);visible.winId();QVERIFY(!visible.isVisible());
        QVERIFY(visible.navigate(files.path()));QTRY_VERIFY(visible.localFiles()->isDirectoryLoaded(files.path()));
        if(realSystemEntry){
            visible.resize(900,600);visible.show();QVERIFY(QTest::qWaitForWindowExposed(&visible));QTRY_VERIFY(visible.settleRestoration());
            // Use the production IPC/selection owner without changing the
            // user's global default-folder registration for this owned fixture.
            FileShellRegistration registration(&visible);
            auto ready=std::async(std::launch::async,[folder=files.path(),ownedWindow=quintptr(visible.winId())]{
                const auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(init))return init;
                const auto close=qScopeGuard([]{CoUninitialize();});Microsoft::WRL::ComPtr<IShellWindows> windows;
                auto result=CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(windows.GetAddressOf()));if(FAILED(result))return result;
                PIDLIST_ABSOLUTE item=nullptr;result=SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(folder).utf16()),nullptr,&item,0,nullptr);if(FAILED(result))return result;
                VARIANT location{},root{};result=InitVariantFromBuffer(item,ILGetSize(item),&location);CoTaskMemFree(item);if(FAILED(result))return result;
                const auto clear=qScopeGuard([&]{VariantClear(&location);});QElapsedTimer deadline;deadline.start();
                do{
                    long hwnd=0;Microsoft::WRL::ComPtr<IDispatch> dispatch;
                    result=windows->FindWindowSW(&location,&root,SWC_BROWSER,&hwnd,SWFO_NEEDDISPATCH,dispatch.GetAddressOf());
                    if(SUCCEEDED(result)&&dispatch&&hwnd==HandleToLong(reinterpret_cast<HWND>(ownedWindow)))return S_OK;
                    Sleep(10);
                }while(deadline.elapsed()<10000);
                return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            });
            QTRY_VERIFY_WITH_TIMEOUT(ready.wait_for(std::chrono::milliseconds(0))==std::future_status::ready,15000);QVERIFY(SUCCEEDED(ready.get()));
            qInfo()<<"authorized-real-system-selection-target"<<path;
            auto call=std::async(std::launch::async,[path]{
                const auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(init))return init;
                const auto close=qScopeGuard([]{CoUninitialize();});PIDLIST_ABSOLUTE item=nullptr;
                const auto parsed=SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()),nullptr,&item,0,nullptr);
                const auto free=qScopeGuard([&]{CoTaskMemFree(item);});return FAILED(parsed)?parsed:SHOpenFolderAndSelectItems(item,0,nullptr,0);
            });
            QTRY_VERIFY_WITH_TIMEOUT(call.wait_for(std::chrono::milliseconds(0))==std::future_status::ready,15000);
            const auto status=call.get();qInfo()<<"real-system-selection-status"<<QString::number(quint32(status),16);QVERIFY(SUCCEEDED(status));
            QTRY_COMPARE(visible.selectedIds(),QStringList{QDir::fromNativeSeparators(path)});
            auto *view=visible.activeView();QTRY_COMPARE(view->selectionModel()->selectedRows(0).size(),1);
            QCOMPARE(view->selectionModel()->selectedRows(0).first().data(FileModel::IdentityRole).toString(),QDir::fromNativeSeparators(path));
            return;
        }
        QStringList selected;QList<QStringList> selections;int deliveries=0;
        QProcess host;BackgroundProcess::prepare(host);QByteArray pending;QVariantMap ready;
        connect(&host,&QProcess::readyReadStandardOutput,&host,[&]{
            pending+=host.readAllStandardOutput();qsizetype end=0;
            while((end=pending.indexOf('\n'))>=0){const auto row=QJsonDocument::fromJson(pending.left(end)).object().toVariantMap();pending.remove(0,end+1);
                if(row.value("operation")=="ready")ready=row;
                else if(row.value("operation")=="selection"){selected=row.value("paths").toStringList();selections.append(selected);++deliveries;visible.selectIds(selected,true);}
            }
        });
        host.start(QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe"),{"--file-shell-window-host"});
        const auto stop=qScopeGuard([&]{if(host.state()!=QProcess::NotRunning){host.kill();host.waitForFinished(5000);}});
        QTRY_COMPARE(host.state(),QProcess::Running);
        auto request=QJsonDocument::fromVariant(QVariantMap{{"window",QString::number(quintptr(visible.winId()))},{"directory",files.path()},{"generation",1}}).toJson(QJsonDocument::Compact);request+='\n';host.write(request);
        QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(),10000);QVERIFY2(ready.value("ok").toBool(),qPrintable(ready.value("error").toString()));QVERIFY(ready.value("cookie").toInt()>0);
        auto future=std::async(std::launch::async,[folder=files.path(),path,ownedWindow=quintptr(visible.winId())]{
            const auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(init))return init;
            const auto close=qScopeGuard([]{CoUninitialize();});
            Microsoft::WRL::ComPtr<IShellWindows> windows;
            HRESULT result=CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(windows.GetAddressOf()));if(FAILED(result))return result;
            VARIANT location{},root{};PIDLIST_ABSOLUTE folderId=nullptr;
            result=SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(folder).utf16()),nullptr,&folderId,0,nullptr);if(FAILED(result))return result;
            result=InitVariantFromBuffer(folderId,ILGetSize(folderId),&location);CoTaskMemFree(folderId);if(FAILED(result))return result;
            const auto clear=qScopeGuard([&]{VariantClear(&location);});long hwnd=0;Microsoft::WRL::ComPtr<IDispatch> dispatch;
            result=windows->FindWindowSW(&location,&root,SWC_BROWSER,&hwnd,SWFO_NEEDDISPATCH,dispatch.GetAddressOf());
            if(FAILED(result)||!dispatch)return E_FAIL;
            if(HandleToLong(reinterpret_cast<HWND>(ownedWindow))!=hwnd)return E_ACCESSDENIED;
            Microsoft::WRL::ComPtr<IServiceProvider> service;result=dispatch.As(&service);if(FAILED(result))return result;
            Microsoft::WRL::ComPtr<IShellBrowser> browser;result=service->QueryService(SID_STopLevelBrowser,IID_PPV_ARGS(browser.GetAddressOf()));if(FAILED(result))return result;
            Microsoft::WRL::ComPtr<IShellView> view;result=browser->QueryActiveShellView(view.GetAddressOf());if(FAILED(result))return result;
            PIDLIST_ABSOLUTE pidl=nullptr;result=SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()),nullptr,&pidl,0,nullptr);
            if(FAILED(result))return result;const auto free=qScopeGuard([&]{CoTaskMemFree(pidl);});
            result=view->SelectItem(ILFindLastID(pidl),SVSI_SELECT|SVSI_FOCUSED|SVSI_ENSUREVISIBLE);if(FAILED(result))return result;
            Microsoft::WRL::ComPtr<IWebBrowser2> application;result=dispatch.As(&application);if(FAILED(result))return result;
            Microsoft::WRL::ComPtr<IDispatch> document;result=application->get_Document(document.GetAddressOf());if(FAILED(result))return result;
            Microsoft::WRL::ComPtr<IServiceProvider> folderService;result=document.As(&folderService);if(FAILED(result))return result;
            Microsoft::WRL::ComPtr<IShellView> folderView;result=folderService->QueryService(SID_SFolderView,IID_PPV_ARGS(folderView.GetAddressOf()));if(FAILED(result))return result;
            result=folderView->SelectItem(ILFindLastID(pidl),SVSI_SELECT|SVSI_DESELECTOTHERS|SVSI_FOCUSED|SVSI_ENSUREVISIBLE);if(FAILED(result))return result;
            Microsoft::WRL::ComPtr<IShellView> foreignService;if(folderService->QueryService(GUID_NULL,IID_PPV_ARGS(foreignService.GetAddressOf()))!=E_NOINTERFACE||foreignService)return E_UNEXPECTED;
            Microsoft::WRL::ComPtr<IShellFolderViewDual> automation;result=dispatch.As(&automation);if(FAILED(result))return result;
            VARIANT chosen{};chosen.vt=VT_BSTR;const auto name=QFileInfo(path).fileName();chosen.bstrVal=SysAllocString(reinterpret_cast<LPCWSTR>(name.utf16()));
            const auto status=automation->SelectItem(&chosen,SVSI_SELECT|SVSI_DESELECTOTHERS|SVSI_FOCUSED|SVSI_ENSUREVISIBLE);VariantClear(&chosen);return status;
        });
        QTRY_VERIFY_WITH_TIMEOUT(future.wait_for(std::chrono::milliseconds(0))==std::future_status::ready,10000);
        const auto status=future.get();
        QVERIFY2(SUCCEEDED(status),qPrintable(QString::number(quint32(status),16)));
        QTRY_COMPARE(deliveries,3);QCOMPARE(selected,QStringList{QDir::fromNativeSeparators(path)});QCOMPARE(visible.selectedIds(),selected);
        for(const auto &receipt:selections)QCOMPARE(receipt,QStringList{QDir::fromNativeSeparators(path)});
        QVERIFY(!visible.isVisible());
        host.write("{\"operation\":\"quit\"}\n");host.closeWriteChannel();QTRY_COMPARE(host.state(),QProcess::NotRunning);QCOMPARE(host.exitCode(),0);
#endif
    }
    void productionIndependentBrowserProbe(bool realEntry){
#ifdef Q_OS_WIN
        if(realEntry&&!qEnvironmentVariableIsSet("FRAME_SHELL_REAL_ENTRY_PROBE"))QSKIP("Real desktop Shell entry requires separate explicit authorization");
        wchar_t desktop[256]{};DWORD size=0;
        QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&size));
        if(!realEntry&&!QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"))QSKIP("Production activation requires the owned non-input desktop");
#endif
        QTemporaryDir mainDirectory,externalDirectory;
        const auto path=externalDirectory.filePath("production selected file.md");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("production-route");file.close();
        FramelessWindow main;FileBrowser::State mainState;mainState.directory=mainDirectory.path();
        auto *mainPage=new FilesPage(nullptr,nullptr,true,FilesPage::Presentation::Browser,&mainState);
        main.setContent(mainPage);main.show();QVERIFY(QTest::qWaitForWindowExposed(&main));
        QTRY_VERIFY(mainPage->browser()->localFiles()->isDirectoryLoaded(mainDirectory.path()));
        const auto originalDirectory=mainPage->browser()->directory();const auto originalSelection=mainPage->browser()->selectedIds();
        FileBrowser::State requested;requested.directory=externalDirectory.path();requested.selection={path};
        FilesPage::openDirectory(&main,requested);auto *children=ChildWindowHost::forOwner(&main);
        const auto close=qScopeGuard([&]{children->closeChildren();});
        FramelessWindow *child=nullptr;
        for(auto *top:QApplication::topLevelWidgets())if(top->property("childWindowKey").toString()=="browser:"+externalDirectory.path())child=qobject_cast<FramelessWindow *>(top);
        QVERIFY(child);auto *page=child->findChild<FilesPage *>();QVERIFY(page);auto *browser=page->browser();QVERIFY(browser!=mainPage->browser());
        QVERIFY(QTest::qWaitForWindowExposed(child));QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(externalDirectory.path()));
        QTRY_COMPARE(browser->selectedIds(),QStringList{path});
        QTRY_COMPARE(browser->activeView()->selectionModel()->selectedRows(0).size(),1);
        QCOMPARE(browser->activeView()->selectionModel()->selectedRows(0).first().data(FileModel::IdentityRole).toString(),path);
        QCOMPARE(mainPage->browser()->directory(),originalDirectory);QCOMPARE(mainPage->browser()->selectedIds(),originalSelection);
#ifdef Q_OS_WIN
        if(realEntry){
        // Use the production registrar without changing global associations.
        QVERIFY(!FileManagerIntegration::enabled());auto *registration=new FileShellRegistration(browser);
        QTRY_VERIFY_WITH_TIMEOUT(registration->cookie()>0,5000);
        QCOMPARE(registration->windowHandle(),quintptr(child->winId()));
        QCOMPARE(browser->window(),static_cast<QWidget *>(child));
        qInfo()<<"production-shell-registration"<<registration->cookie()<<registration->windowHandle()
               <<quintptr(child->winId())<<IsWindow(reinterpret_cast<HWND>(child->winId()));
        const auto systemSelected=externalDirectory.filePath("system selected second file.md");
        QFile second(systemSelected);QVERIFY(second.open(QIODevice::WriteOnly));second.write("system-protocol");second.close();
        QTRY_VERIFY(browser->localFiles()->index(systemSelected).isValid());
        auto systemCall=std::async(std::launch::async,[folder=externalDirectory.path(),systemSelected,realEntry,ownedWindow=quintptr(child->winId())]{
            const auto initialized=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(initialized))return initialized;
            const auto uninitialize=qScopeGuard([]{CoUninitialize();});
            Microsoft::WRL::ComPtr<IShellWindows> windows;
            HRESULT status=CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(windows.GetAddressOf()));if(FAILED(status))return status;
            PIDLIST_ABSOLUTE folderId=nullptr;status=SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(folder).utf16()),nullptr,&folderId,0,nullptr);if(FAILED(status))return status;
            VARIANT location{},root{};status=InitVariantFromBuffer(folderId,ILGetSize(folderId),&location);CoTaskMemFree(folderId);if(FAILED(status))return status;
            const auto clear=qScopeGuard([&]{VariantClear(&location);});Microsoft::WRL::ComPtr<IDispatch> dispatch;QElapsedTimer deadline;deadline.start();
            do{
                long hwnd=0;dispatch.Reset();status=windows->FindWindowSW(&location,&root,SWC_BROWSER,&hwnd,SWFO_NEEDDISPATCH,dispatch.GetAddressOf());
                if(SUCCEEDED(status)&&dispatch){if(hwnd!=HandleToLong(reinterpret_cast<HWND>(ownedWindow)))return E_ACCESSDENIED;break;}
                Sleep(10);
            }while(deadline.elapsed()<10000);
            if(!dispatch)return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            Microsoft::WRL::ComPtr<IWebBrowser2> application;status=dispatch.As(&application);if(FAILED(status))return status;
            Microsoft::WRL::ComPtr<IDispatch> document;status=application->get_Document(document.GetAddressOf());if(FAILED(status))return status;
            Microsoft::WRL::ComPtr<IServiceProvider> service;status=document.As(&service);if(FAILED(status))return status;
            Microsoft::WRL::ComPtr<IShellView> view;status=service->QueryService(SID_SFolderView,IID_PPV_ARGS(view.GetAddressOf()));if(FAILED(status))return status;
            PIDLIST_ABSOLUTE item=nullptr;status=SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(systemSelected).utf16()),nullptr,&item,0,nullptr);if(FAILED(status))return status;
            const auto free=qScopeGuard([&]{CoTaskMemFree(item);});
            return SHOpenFolderAndSelectItems(item,0,nullptr,0);
        });
        QTRY_VERIFY_WITH_TIMEOUT(systemCall.wait_for(std::chrono::milliseconds(0))==std::future_status::ready,15000);
        const auto status=systemCall.get();QVERIFY2(SUCCEEDED(status),qPrintable(QString::number(quint32(status),16)));
        QTRY_COMPARE(browser->selectedIds(),QStringList{systemSelected});
        QTRY_COMPARE_WITH_TIMEOUT(quintptr(GetForegroundWindow()),quintptr(child->winId()),5000);
        QTRY_COMPARE(browser->activeView()->selectionModel()->selectedRows(0).size(),1);
        QCOMPARE(browser->activeView()->selectionModel()->selectedRows(0).first().data(FileModel::IdentityRole).toString(),systemSelected);
        QCOMPARE(mainPage->browser()->directory(),originalDirectory);QCOMPARE(mainPage->browser()->selectedIds(),originalSelection);
        }
#endif
        FilesPage::openDirectory(&main,requested);QCOMPARE(children->windowCount(),1);
        QCOMPARE(mainPage->browser()->directory(),originalDirectory);QCOMPARE(mainPage->browser()->selectedIds(),originalSelection);
        QPointer<FramelessWindow> retired=child;QVERIFY(children->closeChildren());
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QTRY_VERIFY(retired.isNull());
    }
private slots:
    void productionIndependentBrowserReceivesExternalSelectionWithoutChangingMain(){productionIndependentBrowserProbe(false);}
    void productionIndependentBrowserReceivesTheRealSystemSelectionEntry(){
#ifdef Q_OS_WIN
        productionIndependentBrowserProbe(true);
#else
        QSKIP("Windows real system selection entry");
#endif
    }
    void registeredShellWindowReceivesNativeSelectionWithoutAnExplorerWindow(){shellSelectionProbe(false);}
    void registeredShellWindowReceivesTheRealSystemSelectionEntry(){shellSelectionProbe(true);}
    void applicationContextCommandsDefaultOnAndKeepTheirOwnPreferences(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        FileShellCommands commands,otherWindow;
        for(const auto &name:QStringList{"copyPaths","openInNewWindow"}){
            const auto id=FileShellCommands::applicationCommandId(name);QVERIFY(commands.isChosen(id));bool offered=false;
            for(const auto &row:commands.choices())if(row.toMap().value("id")==id){offered=true;QVERIFY(row.toMap().value("available").toBool());}
            QVERIFY(offered);QVERIFY(commands.setChosen(id,false));QVERIFY(!commands.isChosen(id));QVERIFY(!otherWindow.isChosen(id));
            FileShellCommands reopened;QVERIFY(!reopened.isChosen(id));QVERIFY(reopened.setChosen(id,true));QVERIFY(commands.isChosen(id));QVERIFY(otherWindow.isChosen(id));
            for(const auto &row:reopened.chosenRows())QVERIFY(!row.toMap().value("applicationCommand").toBool());
        }
    }
    void folderScopeMigrationRestoresObsoleteKeysAndPreservesTheOriginalOwner(){
        const QVariantMap absent{{"exists",false}},original{{"exists",true},{"data","original"}},old{{"exists",true},{"data","legacy"}},next{{"exists",true},{"data","narrow"}};
        QVariantMap storage{{"Folder",old},{"Common",old},{"Directory",original}},journal{{"before",QVariantMap{{"Folder",absent},{"Common",original}}},{"installed",QVariantMap{{"Folder",old},{"Common",old}}}},durable=journal;
        FileManagerIntegration::Backend backend{[&](const QString &key,QVariantMap &out){out=storage.value(key,absent).toMap();return true;},[&](const QString &key,const QVariantMap &value){storage.insert(key,value);return true;}};
        const QVariantMap desired{{"Directory",next},{"Common",next}};const auto save=[&](const QVariantMap &record){durable=record;return true;};
        QVERIFY(FileManagerIntegration::reconcile(desired,backend,journal,save));QCOMPARE(storage.value("Folder").toMap(),absent);QCOMPARE(storage.value("Directory").toMap(),next);
        QCOMPARE(journal.value("before").toMap().value("Common").toMap(),original);QCOMPARE(journal.value("before").toMap().value("Directory").toMap(),original);QCOMPARE(journal,durable);QVERIFY(!journal.contains("previousInstalled"));
        QVERIFY(FileManagerIntegration::apply(false,desired,backend,journal,save));QCOMPARE(storage.value("Common").toMap(),original);QCOMPARE(storage.value("Directory").toMap(),original);QVERIFY(journal.isEmpty());
    }
    void failedScopeMigrationRetiresTheLegacyVirtualFolderTakeover(){
        const QVariantMap absent{{"exists",false}},old{{"exists",true},{"data","legacy"}},next{{"exists",true},{"data","narrow"}};
        QVariantMap storage{{"Folder",old}},journal{{"before",QVariantMap{{"Folder",absent}}},{"installed",QVariantMap{{"Folder",old}}}};
        FileManagerIntegration::Backend backend{[&](const QString &key,QVariantMap &out){out=storage.value(key,absent).toMap();return true;},[&](const QString &key,const QVariantMap &value){if(key=="Directory"&&value==next)return false;storage.insert(key,value);return true;}};
        QVERIFY(!FileManagerIntegration::reconcile(QVariantMap{{"Directory",next}},backend,journal,[](const QVariantMap &){return true;}));QCOMPARE(storage.value("Folder").toMap(),absent);QVERIFY(journal.isEmpty());
    }
    void interruptedScopeMigrationRecoversOnlyItsOwnValues(){
        const QVariantMap absent{{"exists",false}},old{{"exists",true},{"data","legacy"}},next{{"exists",true},{"data","narrow"}},foreign{{"exists",true},{"data","another application"}};
        QVariantMap storage{{"Folder",old},{"Directory",next},{"Common",foreign}};
        QVariantMap journal{{"before",QVariantMap{{"Folder",absent},{"Directory",absent},{"Common",absent}}},{"installed",QVariantMap{{"Folder",absent},{"Directory",next},{"Common",next}}},{"previousInstalled",QVariantMap{{"Folder",old},{"Common",old}}}};
        FileManagerIntegration::Backend backend{[&](const QString &key,QVariantMap &out){out=storage.value(key,absent).toMap();return true;},[&](const QString &key,const QVariantMap &value){storage.insert(key,value);return true;}};
        QVERIFY(!FileManagerIntegration::reconcile(QVariantMap{{"Directory",next},{"Common",next}},backend,journal,[](const QVariantMap &){return true;}));
        QCOMPARE(storage.value("Folder").toMap(),absent);QCOMPARE(storage.value("Directory").toMap(),absent);QCOMPARE(storage.value("Common").toMap(),foreign);QVERIFY(journal.isEmpty());
    }
    void shellNamespacesExcludeNonFilesystemSystemLocations(){
#ifndef Q_OS_WIN
        QSKIP("Windows virtual Shell namespaces; Linux keeps its inode/directory association");
#else
        for(const auto &address:QStringList{"shell:ControlPanelFolder","::{26EE0668-A00A-44D7-9371-BEB064C98683}","shell:PrintersFolder","shell:ConnectionsFolder"}){
            QVariantMap receipt;bool done=false;QObject lifetime;FileShellCommands::resolveBrowserLocation(address,&lifetime,[&](QVariantMap result){receipt=std::move(result);done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);
            QVERIFY2(receipt.value("systemNamespace").toBool(),qPrintable(address));QVERIFY(!receipt.value("ok").toBool());QVERIFY(receipt.value("path").toString().isEmpty());
        }
        for(const auto &address:QStringList{"shell:MyComputerFolder",QUrl::fromLocalFile(QDir::homePath()).toString()}){
            QVariantMap receipt;bool done=false;QObject lifetime;FileShellCommands::resolveBrowserLocation(address,&lifetime,[&](QVariantMap result){receipt=std::move(result);done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);QVERIFY(receipt.value("ok").toBool());QVERIFY(!receipt.value("systemNamespace").toBool());
        }
#endif
    }
    void defaultFolderRegistrationRestoresOnlyItsOwnChanges(){
        const QVariantMap old{{"exists",true},{"type",1},{"data",QByteArray("old")}},ours{{"exists",true},{"type",1},{"data",QByteArray("ours")}},foreign{{"exists",true},{"type",1},{"data",QByteArray("foreign")}},absent{{"exists",false}};
        QVariantMap storage{{"open",old},{"explore",absent}},journal,durable;int writes=0;
        FileManagerIntegration::Backend backend{
            [&](const QString &key,QVariantMap &out){out=storage.value(key,absent).toMap();return true;},
            [&](const QString &key,const QVariantMap &entry){++writes;storage.insert(key,entry);return true;}};
        const QVariantMap desired{{"open",ours},{"explore",ours}};
        const auto save=[&](const QVariantMap &record){durable=record;return true;};
        QVERIFY(FileManagerIntegration::apply(true,desired,backend,journal,save));QCOMPARE(writes,2);QCOMPARE(journal,durable);
        QVERIFY(FileManagerIntegration::apply(true,desired,backend,journal,save));QCOMPARE(writes,2);
        storage.insert("open",foreign);
        QVERIFY(FileManagerIntegration::apply(false,desired,backend,journal,save));QCOMPARE(storage.value("open").toMap(),foreign);QCOMPARE(storage.value("explore").toMap(),absent);QVERIFY(journal.isEmpty());QVERIFY(durable.isEmpty());
    }
    void failedFolderRegistrationRollsBackAndRequiresDurableBackup(){
        const QVariantMap absent{{"exists",false}},ours{{"exists",true},{"data",QByteArray("ours")}};
        QVariantMap storage,journal;int writes=0;bool rejectSecond=true;
        FileManagerIntegration::Backend backend{
            [&](const QString &key,QVariantMap &out){out=storage.value(key,absent).toMap();return true;},
            [&](const QString &key,const QVariantMap &entry){++writes;if(key=="b"&&rejectSecond)return false;storage.insert(key,entry);return true;}};
        const QVariantMap desired{{"a",ours},{"b",ours}};
        QVERIFY(!FileManagerIntegration::apply(true,desired,backend,journal,[](const auto &){return false;}));QCOMPARE(writes,0);QVERIFY(journal.isEmpty());
        QVERIFY(!FileManagerIntegration::apply(true,desired,backend,journal,[](const auto &){return true;}));QCOMPARE(storage.value("a").toMap(),absent);QVERIFY(journal.isEmpty());
        rejectSecond=false;QVERIFY(FileManagerIntegration::apply(true,desired,backend,journal,[](const auto &){return true;}));
        QVERIFY(FileManagerIntegration::apply(false,desired,backend,journal,[](const auto &){return true;}));QCOMPARE(storage.value("b").toMap(),absent);
    }
    void nativeDirectoryReadinessDistinguishesEmptyFromFailure(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto empty=FileLocations::directoryReadiness(directory.path());QVERIFY(empty.value("ok").toBool());QVERIFY(empty.value("empty").toBool());
        QFile file(directory.filePath("entry.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("entry");file.close();
        const auto populated=FileLocations::directoryReadiness(directory.path());QVERIFY(populated.value("ok").toBool());QVERIFY(!populated.value("empty").toBool());
        for(const auto &path:QStringList{directory.filePath("missing"),file.fileName()}){const auto failed=FileLocations::directoryReadiness(path);QVERIFY(!failed.value("ok").toBool());QVERIFY(!failed.contains("empty"));QVERIFY(failed.contains("nativeStatus"));}
    }
    void shellComputerAliasesUseTheCanonicalBrowserRoot(){
#ifdef Q_OS_WIN
        for(const auto &address:QStringList{"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}","::{20D04FE0-3AEA-1069-A2D8-08002B30309D}/","shell:MyComputerFolder"}){
            const auto intent=FileManagerIntegration::browseIntent({"application","--browse",address});
            QVERIFY2(intent.requested,qPrintable(address));QCOMPARE(intent.directory,QString());QVERIFY(intent.selection.isEmpty());
            const auto location=FileLocations::browserLocation(address);QVERIFY(location.valid);QVERIFY(!location.title.startsWith("::{"));
        }
        const auto downloads=FileLocations::browserLocation("shell:Downloads");QVERIFY(downloads.valid);QVERIFY(downloads.nativePending);
        bool complete=false;QVariantMap receipt;
        FileShellCommands::resolveBrowserLocation(downloads.directory,this,[&](QVariantMap value){receipt=value;complete=true;});QVERIFY(!complete);
        QTRY_VERIFY_WITH_TIMEOUT(complete,10000);QVERIFY(receipt.value("ok").toBool());
        QCOMPARE(QDir::cleanPath(receipt.value("path").toString()).toCaseFolded(),QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).toCaseFolded());
        complete=false;FileShellCommands::resolveBrowserLocation("::{00000000-0000-0000-0000-000000000000}",this,[&](QVariantMap value){receipt=value;complete=true;});
        QTRY_VERIFY_WITH_TIMEOUT(complete,10000);QVERIFY(!receipt.value("ok").toBool());
        QVERIFY(!FileLocations::browserLocationInHelper(downloads.directory).value("ok").toBool());
#else
        QSKIP("Windows Shell namespace aliases");
#endif
    }
    void externalFolderIntentsKeepPathsAndSelectedItems(){
        QTemporaryDir files;const auto folder=files.filePath("with spaces"),file=QDir(folder).filePath("item.txt");
        const auto normal=FileManagerIntegration::browseIntent({"application","--screenshot","preview.png"});QVERIFY(!normal.requested);
        const auto home=FileManagerIntegration::browseIntent({"application","--browse"});QVERIFY(home.requested);QVERIFY(home.directory.isEmpty());
        const auto browsed=FileManagerIntegration::browseIntent({"application","--browse",QUrl::fromLocalFile(folder).toString()});QVERIFY(browsed.requested);QCOMPARE(browsed.directory,QDir::cleanPath(folder));QVERIFY(browsed.selection.isEmpty());
        const auto selected=FileManagerIntegration::browseIntent({"application","--select",file,QDir(folder).filePath("other.txt")});QVERIFY(selected.requested);QCOMPARE(selected.directory,QDir::cleanPath(folder));QCOMPARE(selected.selection.size(),2);
        QVERIFY(!FileManagerIntegration::browseIntent({"application","--browse","https://example.invalid"}).requested);
        QVERIFY(!FileManagerIntegration::browseIntent({"application","--browse","relative"}).requested);
    }
    void linuxNativeFolderDefaultRoundTrip(){
#ifndef Q_OS_LINUX
        QSKIP("GIO default-directory association; Windows uses an isolated native registry");
#else
        if(!qEnvironmentVariableIsSet("FRAME_ASSOCIATION_CHILD")){
            QTemporaryDir isolated(QDir::tempPath()+"/CRF-association-XXXXXX");QVERIFY(isolated.isValid());
            const auto home=isolated.filePath("home"),data=isolated.filePath("data"),config=isolated.filePath("config");
            for(const auto &path:{home,data+"/applications",config})QVERIFY(QDir().mkpath(path));
            QFile original(data+"/applications/crf-association-original.desktop");QVERIFY(original.open(QIODevice::WriteOnly));
            QVERIFY(original.write("[Desktop Entry]\nType=Application\nName=Original directory handler\nExec=/usr/bin/true %U\nMimeType=inode/directory;\n")>0);original.close();
            QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("HOME",home);environment.insert("XDG_DATA_HOME",data);environment.insert("XDG_CONFIG_HOME",config);environment.insert("FRAME_ASSOCIATION_CHILD",isolated.path());child.setProcessEnvironment(environment);BackgroundProcess::prepare(child);
            const auto report=isolated.filePath("child.txt");child.start(QCoreApplication::applicationFilePath(),{"linuxNativeFolderDefaultRoundTrip","-o",report+",txt"});QVERIFY(child.waitForStarted());QTRY_VERIFY_WITH_TIMEOUT(child.state()==QProcess::NotRunning,30000);
            QFile output(report);QVERIFY(output.open(QIODevice::ReadOnly));const auto detail=output.readAll();QVERIFY2(child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0,detail.constData());return;
        }
        const QFileInfo isolation(qEnvironmentVariable("FRAME_ASSOCIATION_CHILD"));QVERIFY(isolation.fileName().startsWith("CRF-association-"));QCOMPARE(isolation.absolutePath(),QDir::tempPath());
        QVERIFY(qEnvironmentVariable("XDG_CONFIG_HOME").startsWith(isolation.absoluteFilePath()+'/'));
        const auto backend=FileManagerIntegration::nativeBackend();const QVariantMap original{{"exists",true},{"type",0},{"data",QByteArray("crf-association-original.desktop")}};
        QVERIFY(backend.write("inode/directory",original));QVariantMap before;QVERIFY(backend.read("inode/directory",before));QCOMPARE(before,original);
        QString error;QVERIFY2(FileManagerIntegration::setEnabled(true,QCoreApplication::applicationFilePath(),&error),qPrintable(error));QVERIFY(FileManagerIntegration::enabled());
        QVERIFY2(FileManagerIntegration::setEnabled(false,QCoreApplication::applicationFilePath(),&error),qPrintable(error));QVERIFY(!FileManagerIntegration::enabled());QVariantMap restored;QVERIFY(backend.read("inode/directory",restored));QCOMPARE(restored,original);
#endif
    }
    void windowsFolderRegistrationUsesAnIsolatedNativeRegistry(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell registration; Linux shares the reversible transaction through GIO");
#else
        const auto prefix=QString("Software\\CRoundedFrameTests\\folder-handler-")+QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto cleanup=qScopeGuard([&]{QVERIFY(prefix.startsWith("Software\\CRoundedFrameTests\\folder-handler-"));RegDeleteTreeW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(prefix.utf16()));});
        const auto plan=FileManagerIntegration::registration("C:/Applications/CRoundedFrame/CRoundedFrame.exe");QCOMPARE(plan.size(),25);
        const auto computer=plan.value("CLSID\\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\\shell|").toMap().value("data").toByteArray();
        QCOMPARE(QString::fromUtf16(reinterpret_cast<const char16_t *>(computer.constData()),computer.size()/2-1),QString("open"));
        for(const auto *type:{"Directory","Drive"}){
            const auto key=QString::fromLatin1(type)+"\\shell";
            const auto bytes=plan.value(key+'|').toMap().value("data").toByteArray();
            QCOMPARE(QString::fromUtf16(reinterpret_cast<const char16_t *>(bytes.constData()),bytes.size()/2-1),QString("open"));
            QVERIFY(plan.contains(key+"\\opennewwindow\\command|"));
        }
        QVERIFY(!plan.contains("Folder\\shell|"));
        const auto backend=FileManagerIntegration::nativeBackend(prefix);QVariantMap journal;
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(initialized));
        const auto release=qScopeGuard([&]{CoUninitialize();});
        auto original=plan.value("Directory\\shell|").toMap();const QString none=QStringLiteral("none")+QChar::Null;
        original.insert("data",QByteArray(reinterpret_cast<const char *>(none.utf16()),none.size()*2));
        QVERIFY(backend.write("Directory\\shell|",original));
        const auto previousOpen=plan.value("Directory\\shell\\open\\command|").toMap();
        QVERIFY(backend.write("Directory\\shell\\open\\command|",previousOpen));
        const auto defaultCommand=[&](const wchar_t *verb=nullptr)->QString{
            HKEY key=nullptr;const auto path=prefix+"\\Directory";
            if(RegOpenKeyExW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(path.utf16()),0,KEY_READ,&key)!=ERROR_SUCCESS)return {};
            const auto close=qScopeGuard([&]{RegCloseKey(key);});
            const ASSOCIATIONELEMENT classes[]{{ASSOCCLASS_PROGID_KEY,key,nullptr},{ASSOCCLASS_FOLDER,nullptr,nullptr}};
            Microsoft::WRL::ComPtr<IQueryAssociations> association;
            if(FAILED(AssocCreateForClasses(classes,2,IID_PPV_ARGS(&association))))return {};
            wchar_t command[32768]{};DWORD length=32768;
            return SUCCEEDED(association->GetString(ASSOCF_NONE,ASSOCSTR_COMMAND,verb,command,&length))?QString::fromWCharArray(command):QString();
        };
        const auto previousCommand=defaultCommand();QVERIFY(!previousCommand.isEmpty());
        const auto explicitCommand=defaultCommand(L"open");QVERIFY(!explicitCommand.isEmpty());
        QVERIFY2(previousCommand!=explicitCommand,"The fixture must reproduce default action falling back despite an explicit open command");
        QVERIFY(FileManagerIntegration::apply(true,plan,backend,journal,[](const auto &){return true;}));
        for(auto it=plan.begin();it!=plan.end();++it){QVariantMap actual;QVERIFY(backend.read(it.key(),actual));QCOMPARE(actual,it.value().toMap());}
        const auto commandBytes=plan.value("Directory\\shell\\open\\command|").toMap().value("data").toByteArray();
        QCOMPARE(defaultCommand(),QString::fromUtf16(reinterpret_cast<const char16_t *>(commandBytes.constData()),commandBytes.size()/2-1));
        QVERIFY(FileManagerIntegration::apply(false,plan,backend,journal,[](const auto &){return true;}));
        for(auto it=plan.begin();it!=plan.end();++it){QVariantMap actual;QVERIFY(backend.read(it.key(),actual));if(it.key()=="Directory\\shell|")QCOMPARE(actual,original);else if(it.key()=="Directory\\shell\\open\\command|")QCOMPARE(actual,previousOpen);else QVERIFY(!actual.value("exists").toBool());}
        QCOMPARE(defaultCommand(),previousCommand);
        // Updating an already-enabled installation must migrate its old journal,
        // not require the user to disable and enable the setting again.
        auto legacy=plan;legacy.removeIf([](const auto &it){return it.key().startsWith("Folder\\");});
        legacy.remove("CLSID\\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\\shell|");
        for(const auto *type:{"Directory","Drive"}){
            const auto key=QString::fromLatin1(type)+"\\shell";
            legacy.remove(key+'|');
            legacy.remove(key+"\\opennewwindow\\command|");
            legacy.remove(key+"\\opennewwindow\\command|DelegateExecute");
        }
        QCOMPARE(legacy.size(),14);
        QVERIFY(FileManagerIntegration::apply(true,legacy,backend,journal,[](const auto &){return true;}));
        QCOMPARE(defaultCommand(),previousCommand);
        QVERIFY(FileManagerIntegration::reconcile(plan,backend,journal,[](const auto &){return true;}));
        QCOMPARE(journal.value("installed").toMap(),plan);
        QCOMPARE(defaultCommand(),explicitCommand);
        // Startup is idempotent, including preserving the pre-CRF default.
        const auto committed=journal;
        QVERIFY(FileManagerIntegration::reconcile(plan,backend,journal,[](const auto &){return true;}));
        QCOMPARE(journal,committed);
        QVERIFY(FileManagerIntegration::apply(false,plan,backend,journal,[](const auto &){return true;}));
        QCOMPARE(defaultCommand(),previousCommand);
        QVariantMap restoredDefault;QVERIFY(backend.read("Directory\\shell|",restoredDefault));
        QCOMPARE(restoredDefault,original);
#endif
    }
    void packagedFolderLauncherUsesRealEntryAndExistingWindow(){
#ifndef Q_OS_WIN
        QSKIP("Windows packaged Shell entry");
#else
        const auto package=qEnvironmentVariable("FRAME_INSTALLED_BROWSER_ROOT");
        if(package.isEmpty())QSKIP("Run against an extracted signed package through verify_installed_browser.py");
        wchar_t desktop[256]{};DWORD needed=0;QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&needed));
        QVERIFY(QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"));
        const auto launcher=QDir(package).filePath("CRoundedFrame.exe"),runtime=QDir(package).filePath("runtime/CRoundedFrame.exe");QVERIFY(QFileInfo::exists(launcher));QVERIFY(QFileInfo::exists(runtime));
        const auto restorePaths=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(package,false));
        auto settings=RuntimePaths::settings();QVERIFY(ProxySettings::save(settings,{"http","127.0.0.1",1081})!=ProxySettings::SaveResult::Failed);
        settings.setValue("migration/legacyStorageCompleted",true);settings.sync();QCOMPARE(settings.status(),QSettings::NoError);
        QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto shortcut=QDir(QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation)).filePath("CRoundedFrame.lnk");
        QFile link(shortcut);QVERIFY2(link.open(QIODevice::ReadOnly),"Existing installed shortcut is required to prevent clone registration from creating a global entry");const auto shortcutBefore=link.readAll();link.close();
        QTemporaryDir files;const auto folder=files.filePath("folder with spaces"),selected=QDir(folder).filePath("selected-entry.md");QVERIFY(QDir().mkpath(folder));QFile fixture(selected);QVERIFY(fixture.open(QIODevice::WriteOnly));fixture.write("selection acceptance\n");fixture.close();
        const auto prefix=QString("Software\\CRoundedFrameTests\\installed-entry-")+QUuid::createUuid().toString(QUuid::Id128);
        const auto cleanupRegistry=qScopeGuard([&]{RegDeleteTreeW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(prefix.utf16()));});
        const auto plan=FileManagerIntegration::registration(launcher);const auto backend=FileManagerIntegration::nativeBackend(prefix);QVariantMap journal;
        QVERIFY(FileManagerIntegration::apply(true,plan,backend,journal,[](const auto &){return true;}));
        const auto decode=[&](const QString &key,const QString &argument){
            QVariantMap row;if(!backend.read(key,row))return QStringList{};const auto bytes=row.value("data").toByteArray();
            auto text=QString::fromUtf16(reinterpret_cast<const char16_t *>(bytes.constData()),bytes.size()/2-1);text.replace("%1",QDir::toNativeSeparators(argument));
            int count=0;auto **words=CommandLineToArgvW(reinterpret_cast<LPCWSTR>(text.utf16()),&count);QStringList result;
            if(words){for(int i=0;i<count;++i)result.append(QString::fromWCharArray(words[i]));LocalFree(words);}return result;
        };
        const auto start=[&](QStringList command){
            if(command.isEmpty())return false;QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.remove("QT_PLUGIN_PATH");environment.remove("QT_QPA_PLATFORM_PLUGIN_PATH");environment.insert("PATH",qEnvironmentVariable("SystemRoot")+"/System32");child.setProcessEnvironment(environment);child.setWorkingDirectory(files.path());
            const auto program=command.takeFirst();child.start(program,command);return child.waitForStarted(5000)&&child.waitForFinished(15000)&&child.exitCode()==0;
        };
        struct Windows {QString runtime;QList<HWND> handles;DWORD pid=0,thread=0;};Windows windows{runtime};
        const auto enumerate=[](HWND window,LPARAM context)->BOOL{
            auto &state=*reinterpret_cast<Windows *>(context);if(!IsWindowVisible(window)||GetWindowTextLengthW(window)==0)return TRUE;
            if(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_NOACTIVATE)return TRUE;
            DWORD pid=0;const auto thread=GetWindowThreadProcessId(window,&pid);HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!process)return TRUE;
            wchar_t name[32768]{};DWORD size=32768;const bool matches=QueryFullProcessImageNameW(process,0,name,&size)&&QDir::cleanPath(QString::fromWCharArray(name).remove("\\\\?\\")).compare(QDir::cleanPath(state.runtime),Qt::CaseInsensitive)==0;CloseHandle(process);
            if(matches){state.handles.append(window);state.pid=pid;state.thread=thread;}return TRUE;
        };
        const auto refresh=[&]{windows.handles.clear();EnumWindows(enumerate,reinterpret_cast<LPARAM>(&windows));return windows.handles.size();};
        const QString computerKey="CLSID\\{20D04FE0-3AEA-1069-A2D8-08002B30309D}\\shell";
        QVariantMap computerDefault;QVERIFY(backend.read(computerKey+'|',computerDefault));
        const auto computerVerb=computerDefault.value("data").toByteArray();
        QCOMPARE(QString::fromUtf16(reinterpret_cast<const char16_t *>(computerVerb.constData()),computerVerb.size()/2-1),QString("open"));
        const auto computer=decode(computerKey+"\\open\\command|",{});
        QCOMPARE(computer,QStringList({QDir::toNativeSeparators(launcher),"--browse"}));QVERIFY(start(computer));
        QTRY_COMPARE_WITH_TIMEOUT(refresh(),1,15000);const auto pid=windows.pid;const auto thread=windows.thread;
        const auto stopRuntime=[&]{
            const bool requested=PostThreadMessageW(thread,WM_QUIT,0,0);
            HANDLE process=OpenProcess(SYNCHRONIZE,FALSE,pid);
            if(!process)return requested&&GetLastError()==ERROR_INVALID_PARAMETER;
            const auto result=WaitForSingleObject(process,5000);CloseHandle(process);
            return requested&&result==WAIT_OBJECT_0;
        };
        auto stop=qScopeGuard([&]{stopRuntime();});
        const auto winE=decode("CLSID\\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}\\shell\\opennewwindow\\command|",{});QCOMPARE(winE.size(),2);QCOMPARE(winE.last(),QString("--browse"));QVERIFY(start(winE));
        QTRY_COMPARE_WITH_TIMEOUT(refresh(),1,15000);QCOMPARE(windows.pid,pid);
        // A successful update deliberately leaves its committed journal until
        // the next launcher. Re-entry must preserve the live runtime and IPC.
        const auto journalPath=QDir(package).filePath("config/runtime/updates/transaction/journal");
        const auto committedReceipt=[&]{
            if(!QDir().mkpath(QFileInfo(journalPath).absolutePath()))return false;
            QFile journal(journalPath);const QByteArray receipt="1 1 1\n\"runtime/CRoundedFrame.exe\" 0 0 \"\"\n";
            return journal.open(QIODevice::WriteOnly|QIODevice::Truncate)&&journal.write(receipt)==receipt.size();
        };
        QVERIFY(committedReceipt());
        const auto folderCommand=decode("Directory\\shell\\open\\command|",folder);QVERIFY(start(folderCommand));
        QTRY_COMPARE_WITH_TIMEOUT(refresh(),2,15000);QCOMPARE(windows.pid,pid);
        HWND childWindow=nullptr;for(auto window:windows.handles){wchar_t title[32768]{};GetWindowTextW(window,title,32768);if(QString::fromWCharArray(title)==QDir::toNativeSeparators(folder))childWindow=window;}QVERIFY(childWindow);
        const auto shellFolder=decode("Folder\\shell\\open\\command|",folder);
        QCOMPARE(shellFolder.value(1),QString("--shell-folder"));
        QElapsedTimer verbLifetime;verbLifetime.start();
        QVERIFY(start(shellFolder));
        QVERIFY2(verbLifetime.elapsed()>=2800,"Packaged folder-verb launcher exited before its selection stand-in expired");
        QTRY_COMPARE_WITH_TIMEOUT(refresh(),2,15000);QCOMPARE(windows.pid,pid);QVERIFY(windows.handles.contains(childWindow));
        QTRY_VERIFY(!QFileInfo::exists(journalPath));QVERIFY(committedReceipt());
        QVERIFY(start({launcher,"--select",selected}));QTRY_COMPARE_WITH_TIMEOUT(refresh(),2,15000);QCOMPARE(windows.pid,pid);
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(initialized)||initialized==RPC_E_CHANGED_MODE);
        const auto uninitialize=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
        using Microsoft::WRL::ComPtr;ComPtr<IUIAutomation> automation;QVERIFY(SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(automation.GetAddressOf()))));
        ComPtr<IUIAutomationElement> element;QVERIFY(SUCCEEDED(automation->ElementFromHandle(childWindow,element.GetAddressOf())));
        ComPtr<IUIAutomationCondition> condition;QVERIFY(SUCCEEDED(automation->CreateTrueCondition(condition.GetAddressOf())));
        bool found=false;const auto selectedItem=[&]{
            ComPtr<IUIAutomationElementArray> entries;if(FAILED(element->FindAll(TreeScope_Descendants,condition.Get(),entries.GetAddressOf())))return false;
            int count=0;entries->get_Length(&count);if(count>2048)return false;
            for(int i=0;i<count;++i){ComPtr<IUIAutomationElement> item;entries->GetElement(i,item.GetAddressOf());BSTR name=nullptr;
                if(FAILED(item->get_CurrentName(&name)))continue;const auto title=QString::fromWCharArray(name);SysFreeString(name);if(!title.contains("selected-entry.md"))continue;
                ComPtr<IUIAutomationSelectionItemPattern> selection;BOOL selected=FALSE;
                if(SUCCEEDED(item->GetCurrentPatternAs(UIA_SelectionItemPatternId,IID_PPV_ARGS(selection.GetAddressOf())))&&SUCCEEDED(selection->get_CurrentIsSelected(&selected))&&selected)return true;
            }return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT((found=selectedItem()),15000);QVERIFY(found);
        QVERIFY(link.open(QIODevice::ReadOnly));QCOMPARE(link.readAll(),shortcutBefore);link.close();
        QVERIFY(FileManagerIntegration::apply(false,plan,backend,journal,[](const auto &){return true;}));
        const auto report=qEnvironmentVariable("FRAME_BROWSER_ENTRY_REPORT");QVERIFY(!report.isEmpty());QFile output(report);QVERIFY(output.open(QIODevice::WriteOnly));
        output.write(QJsonDocument(QJsonObject{{"this_pc_registered_default_command",true},{"win_e_registered_command",true},{"folder_registered_command",true},{"existing_runtime_reused",true},{"committed_update_live_reentry",true},{"external_selection_observed",true},{"installed_shortcut_unchanged",true},{"system_registration_changed",false},{"runtime_pid",int(pid)}}).toJson());
        output.close();QVERIFY(stopRuntime());stop.dismiss();
#endif
    }
    void hiddenHelpersPreserveCallerFlagsWithoutStartupFeedback(){
        QProcess process;process.setProgram("unchanged");process.setArguments({"argument"});
#ifdef Q_OS_WIN
        int calls=0;process.setCreateProcessArgumentsModifier([&](auto *arguments){++calls;arguments->flags|=CREATE_NEW_PROCESS_GROUP;});
#endif
        BackgroundProcess::prepare(process);BackgroundProcess::prepare(process);
        QCOMPARE(process.program(),QString("unchanged"));QCOMPARE(process.arguments(),QStringList{"argument"});
#ifdef Q_OS_WIN
        STARTUPINFOW startup{};startup.cb=sizeof(startup);QProcess::CreateProcessArguments arguments{};arguments.startupInfo=&startup;
        process.createProcessArgumentsModifier()(&arguments);QCOMPARE(calls,1);
        QVERIFY(arguments.flags&CREATE_NO_WINDOW);QVERIFY(arguments.flags&CREATE_NEW_PROCESS_GROUP);
        QVERIFY(startup.dwFlags&STARTF_USESHOWWINDOW);QVERIFY(startup.dwFlags&STARTF_FORCEOFFFEEDBACK);QCOMPARE(startup.wShowWindow,WORD(SW_HIDE));
#endif
    }
    void shellExtensionCompatibilityIsScopedToTheHelper(){
        QProcess ordinary,shell;BackgroundProcess::prepare(ordinary);
        QVERIFY(BackgroundProcess::prepareShellExtensions(shell));QVERIFY(BackgroundProcess::prepareShellExtensions(shell));
#ifdef Q_OS_WIN
        STARTUPINFOW first{},second{};first.cb=sizeof(first);second.cb=sizeof(second);
        QProcess::CreateProcessArguments plain{},legacy{};plain.startupInfo=&first;legacy.startupInfo=&second;
        ordinary.createProcessArgumentsModifier()(&plain);shell.createProcessArgumentsModifier()(&legacy);
        QVERIFY(!(plain.flags&EXTENDED_STARTUPINFO_PRESENT));QVERIFY(legacy.flags&EXTENDED_STARTUPINFO_PRESENT);
        QCOMPARE(legacy.startupInfo->cb,DWORD(sizeof(STARTUPINFOEXW)));QVERIFY(legacy.flags&CREATE_NO_WINDOW);
#endif
    }
    void registeredLegacyShellExtensionKeepsItsSubmenu(){
#ifndef Q_OS_WIN
        QSKIP("Windows legacy shell-extension fixture");
#else
        QSettings registration("HKEY_CLASSES_ROOT\\CLSID\\{736AF091-C361-49B4-A928-87C586130D33}\\InprocServer32",QSettings::NativeFormat);
        if(!registration.contains("."))QSKIP("Optional installed legacy shell-extension fixture is absent");
        QTemporaryDir directory;FileShellCommands commands;commands.setContext(directory.path(),{directory.path()});
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready()||commands.failed(),15000);QVERIFY(commands.ready());
        bool rootFound=false;for(const auto &value:commands.currentRows())if(value.toMap().value("groupPath").toStringList()==QStringList{"File Shredder"})rootFound=true;QVERIFY(rootFound);QVariantList rows;bool done=false;QObject owner;
        auto request=FileShellCommands::resolveSubmenu(commands.context(),{"File Shredder"},&owner,[&](QVariantList result){rows=result;done=true;});QVERIFY(request);QTRY_VERIFY_WITH_TIMEOUT(done,15000);int children=0;for(const auto &value:rows)if(value.toMap().value("parents").toStringList()==QStringList{"File Shredder"})++children;QCOMPARE(children,3);
#endif
    }
    void portableBinExchangeAcrossNativeBackends(){
        const auto path=qEnvironmentVariable("FRAME_PORTABLE_DATA_ROOT");if(path.isEmpty())QSKIP("No cross-platform exchange fixture");
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(path,false));
        const auto expected=qEnvironmentVariable("FRAME_PORTABLE_DATA_EXPECT");bool ok=false;
        if(!expected.isEmpty()){QCOMPARE(RuntimePaths::userData("fileBrowser/bookmarks",&ok).toString(),expected);QVERIFY(ok);}
        const auto write=qEnvironmentVariable("FRAME_PORTABLE_DATA_WRITE");if(!write.isEmpty())QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",write));
    }
    void nestedDraftStorageIsFlattenedWithoutLosingPrivateOrOrdinaryData(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QString("preserved")));
        const auto nested=data.filePath("config/secure/file-browser");QVERIFY(QDir().mkpath(nested+"/system-menu"));
        QVERIFY(QFile::rename(RuntimePaths::userDataFile("fileBrowser/bookmarks"),nested+"/bookmarks.bin"));
        const auto newKey=RuntimePaths::userDataKeyFile();QFile keyFile(newKey);QVERIFY(keyFile.open(QIODevice::ReadOnly));
        const auto key=QByteArray::fromBase64(QJsonDocument::fromJson(keyFile.readAll()).object().value("key").toString().toLatin1());keyFile.close();
        const auto name="fileBrowser/systemCommands/winnt";const QVariantMap choices{{"fixture",true}};
        const auto plain=QJsonDocument(QJsonObject{{"key",name},{"value",QJsonValue::fromVariant(choices)}}).toJson(QJsonDocument::Compact);
        QFile menu(nested+"/system-menu/winnt.bin");QVERIFY(menu.open(QIODevice::WriteOnly));const auto bytes=UserDataCrypto::seal(key,plain);QCOMPARE(menu.write(bytes),bytes.size());menu.close();
        QVERIFY(RuntimePaths::initialize(data.path(),false));bool ok=false;
        QCOMPARE(RuntimePaths::userData("fileBrowser/bookmarks",&ok).toString(),QString("preserved"));QVERIFY(ok);
        QCOMPARE(RuntimePaths::userData(name,&ok).toMap(),choices);QVERIFY(ok);QVERIFY(!RuntimePaths::settings().contains(name));
        QVERIFY(QFileInfo::exists(data.filePath("config/secure/browser/bookmarks.bin")));QVERIFY(QFileInfo::exists(newKey));
        QVERIFY(!QFileInfo::exists(nested));
    }
    void privateRecordsUseSeparateModuleBinsWithoutRewritingOtherModules(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QVariantList{QString("private-bookmark")}));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/location",QVariantMap{{"directory","/private/location"}}));
        const auto directory=data.filePath("config/secure/browser");
        QFile bookmarks(directory+"/bookmarks.bin");QVERIFY(bookmarks.open(QIODevice::ReadOnly));const auto before=bookmarks.readAll();
        QVERIFY(!before.contains("private-bookmark"));QVERIFY(QFileInfo::exists(directory+"/tabs.bin"));
        QVERIFY(!RuntimePaths::settings().contains("fileBrowser/bookmarks"));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/location",QVariantMap{{"directory","/changed/location"}}));
        bookmarks.seek(0);QCOMPARE(bookmarks.readAll(),before);
        QCOMPARE(QFileInfo(RuntimePaths::userDataKeyFile()).fileName(),QString("user-data-key.bin"));
    }
    void temporaryImageEnvelopesShareTheKeyWithoutSerializingUserRecords(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QString("preserved")));
        QThreadPool workers;workers.setMaxThreadCount(4);QSemaphore completed;
        std::atomic_int failures{0};
        for(int worker=0;worker<4;++worker)workers.start([&,worker]{
            const QByteArray plain(256*1024,char('a'+worker));
            for(int round=0;round<2;++round){
                const auto sealed=RuntimePaths::sealTemporaryCache(plain);
                if(sealed.isEmpty()||sealed.contains(plain)||RuntimePaths::openTemporaryCache(sealed)!=plain)++failures;
                auto damaged=sealed;if(!damaged.isEmpty())damaged[damaged.size()/2]^=1;
                if(!RuntimePaths::openTemporaryCache(damaged).isEmpty())++failures;
            }
            completed.release();
        });
        for(int round=0;round<8;++round){
            bool ok=false;QCOMPARE(RuntimePaths::userData("fileBrowser/bookmarks",&ok).toString(),QString("preserved"));QVERIFY(ok);
        }
        QVERIFY(workers.waitForDone(30000));QCOMPARE(completed.available(),4);QCOMPARE(failures.load(),0);
    }
    void pendingNativeContextAdmissionDoesNotOutliveItsOwner(){
        QTemporaryDir files;FileShellCommands commands;commands.setContext(files.path(),{});bool called=false;
        auto *owner=new QObject;commands.whenContextReady(owner,[&](bool){called=true;});delete owner;
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready()||commands.failed(),15000);QVERIFY(!called);
        QObject live;commands.whenContextReady(&live,[&](bool){called=true;});QVERIFY(called);
    }
    void bookmarkReplacementKeepsItsIdentityGroupOrderAndAlias(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        FileBookmarks store;QVERIFY(store.addToGroup({{data.filePath("lost"),"Original",true}}));
        QString id,parent;for(const auto &item:store.rows()){const auto row=item.toMap();if(row.value("name")=="Original"){id=row.value("id").toString();parent=row.value("parent").toString();}}
        QVERIFY(!id.isEmpty());QVERIFY(store.setAlias(id,"My alias"));
        const auto before=store.rows();int position=-1;for(int i=0;i<before.size();++i)if(before[i].toMap().value("id")==id)position=i;
        QVERIFY(store.replace(id,{data.filePath("new"),"Replacement",false}));const auto after=store.rows();QCOMPARE(after.size(),before.size());
        const auto changed=after[position].toMap();QCOMPARE(changed.value("id").toString(),id);QCOMPARE(changed.value("parent").toString(),parent);QCOMPARE(changed.value("name").toString(),QString("My alias"));
        QVERIFY(changed.value("path").toString().endsWith("/new"));QVERIFY(!changed.value("folder").toBool());
    }
    void nativeEntryProbeIsAsynchronousAndReportsMissingPaths(){
        QTemporaryDir directory;QObject owner;bool done=false,queued=false;QVariantMap result;
        FileShellCommands::inspectEntry(directory.filePath("missing"),&owner,[&](QVariantMap value){result=value;done=true;});
        QVERIFY(!done);QMetaObject::invokeMethod(&owner,[&]{queued=true;},Qt::QueuedConnection);
        QTRY_VERIFY_WITH_TIMEOUT(done,8000);QVERIFY(queued);QVERIFY(!result.value("ok").toBool());
        done=false;FileShellCommands::inspectEntry(directory.path(),&owner,[&](QVariantMap value){result=value;done=true;});
        QTRY_VERIFY_WITH_TIMEOUT(done,8000);QVERIFY(result.value("ok").toBool());QVERIFY(result.value("folder").toBool());
    }
    void failedNativeDiscoveryRetiresPendingRowsWithoutLosingChoices(){
#ifndef Q_OS_WIN
        QSKIP("Windows missing Shell item admission; GIO failure semantics differ");
#else
        QTemporaryDir data,preferences;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        const QStringList path{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};const auto id=FileShellCommands::commandId("@group",path,{});
        FileShellCommands commands;commands.setContext(data.path(),{data.filePath("missing/file.txt")});QVERIFY(commands.isChosen(id));
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready()||commands.failed(),15000);QVERIFY(commands.failed());
        QVERIFY(commands.chosenRows().isEmpty());QVERIFY(commands.isChosen(id));
#endif
    }
    void legacyOpenWithGroupKeepsItsCategoryWhileLoading(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QStringList path{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};const auto id=FileShellCommands::commandId("@group",path,{});
        const auto key="fileBrowser/systemCommands/"+QSysInfo::kernelType();
        QVERIFY(RuntimePaths::setUserData(key,QVariantMap{{id,QVariantMap{{"id",id},{"title",path.first()},{"groupPath",path}}}}));
        QVERIFY(RuntimePaths::setUserData(key+"/openWithInitialized",true));
        FileShellCommands commands;commands.setContext(data.path(),{data.path()});QVERIFY(!commands.ready());
        const auto rows=FileShellCommands::menuRows(commands.chosenRows());QCOMPARE(rows.size(),1);
        QCOMPARE(rows.first().toMap().value("id").toString(),id);
        QVERIFY2(rows.first().toMap().value("openWith").toBool(),"Legacy group metadata must not change its menu category during asynchronous discovery");
    }
    void legacySelectionsAwaitCurrentNativeGroupAdmission(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QStringList path{"Native tools"};const auto id=FileShellCommands::commandId("@group",path,{});
        const auto key="fileBrowser/systemCommands/"+QSysInfo::kernelType();QVariantMap saved;
        saved.insert(id,QVariantMap{{"id",id},{"title",path.first()},{"groupPath",path}});
        for(const auto &verb:QStringList{"fixture-one","fixture-two"}){const auto leaf=FileShellCommands::commandId(verb,path,verb);
            saved.insert(leaf,QVariantMap{{"id",leaf},{"title",verb},{"parents",path},{"verb",verb}});}
        QVERIFY(RuntimePaths::setUserData(key,saved));QVERIFY(RuntimePaths::setUserData(key+"/openWithInitialized",true));
        FileShellCommands commands;commands.setContext(data.path(),{});QVERIFY(!commands.ready());
        const auto rows=FileShellCommands::menuRows(commands.chosenRows());QCOMPARE(rows.size(),1);QVERIFY(rows.first().toMap().value("pending").toBool());QVERIFY(commands.isChosen(id));
    }
    void chosenNativeGroupWaitsForCurrentContextAdmission(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        FileShellCommands commands;const QString name="Native group";const QStringList path{name};
        const auto id=FileShellCommands::commandId("@group",path,{});
        QVERIFY(commands.setChosen(QVariantMap{{"id",id},{"title",name},{"groupPath",path}},true));
        commands.setContext(data.path(),{});const auto rows=FileShellCommands::menuRows(commands.chosenRows());
        QVariantMap pending;for(const auto &value:rows)if(value.toMap().value("id")==id)pending=value.toMap();
        QVERIFY(!pending.isEmpty());QVERIFY(pending.value("pending").toBool());QVERIFY(commands.isChosen(id));
        QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        QVERIFY(commands.isChosen(id));
        for(const auto &value:commands.chosenRows())QVERIFY(value.toMap().value("groupPath").toStringList()!=path);
    }
    void initTestCase(){QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));}
    void shellCommandsUseStableDescriptorsAndExcludeExistingCommands(){
        const auto first=FileShellCommands::commandId("git_gui",{},"Git GUI");
        QCOMPARE(first,FileShellCommands::commandId("git_gui",{},"Localized label"));
        QVERIFY(first!=FileShellCommands::commandId("git_bash",{},"Git GUI"));
        QVERIFY(first!=FileShellCommands::commandId("git_gui",{"Parent"},"Git GUI"));
        for(const auto &verb:QStringList{"copy","cut","paste","delete","rename","properties","new","open"})
            QVERIFY(FileShellCommands::builtIn({{"verb",verb}}));
        QVERIFY(FileShellCommands::builtIn({{"title","Extract here"},{"parents",QStringList{"7-Zip"}}}));
        QVERIFY(FileShellCommands::builtIn({{"title","Text"},{"parents",QStringList{QString::fromUtf16(u"\u65b0\u5efa(W)")}}}));
        QVERIFY(!FileShellCommands::builtIn({{"title","Git GUI"},{"verb","git_gui"}}));
    }
    void folderOpenWithResolvesAgainstItsOwnNativeContext(){
#ifndef Q_OS_WIN
        QSKIP("Windows folder shell association; Linux uses its GIO directory handlers");
#else
        QTemporaryDir directory,data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        FileShellCommands commands;commands.setContext(directory.path(),{directory.path()});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        QVariantMap offered;
        for(const auto &value:commands.choices()){
            const auto row=value.toMap();for(const auto &child:row.value("children").toList())if(child.toMap().value("verb")=="@explore-directory"){offered=row;QVERIFY2(!child.toMap().value("icon").toString().isEmpty(),"The native file-manager association must retain its system icon");}
        }
        QVERIFY2(!offered.isEmpty(),"Folder Open With must have an applicable native file-manager command, not file-only catalog choices");
        QVERIFY(commands.setChosen(offered,true));bool enabled=false;
        for(const auto &value:commands.chosenRows())if(value.toMap().value("verb")=="@explore-directory")enabled=value.toMap().value("enabled").toBool();
        QVERIFY(enabled);
#endif
    }
    void openWithDefaultsOnceAndRespectsAnExplicitUncheck(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QStringList path{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};const auto id=FileShellCommands::commandId("@group",path,{});
        FileShellCommands first;QVERIFY(first.isChosen(id));QVERIFY(first.setChosen(id,false));
        FileShellCommands reopened;QVERIFY(!reopened.isChosen(id));
    }
    void menuOrderRetainsUnavailableRowsAndPairedIdentity(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(FileShellCommands::saveMenuOrder({"copy+paste","optional","properties","star+bookmark"}));
        QVERIFY(FileShellCommands::saveMenuOrder({"properties","copy+paste","star+bookmark"}));
        QCOMPARE(FileShellCommands::menuOrder({}),QStringList({"properties","optional","copy+paste","star+bookmark"}));
        QVERIFY(!FileShellCommands::saveMenuOrder({"copy+paste","copy+paste"}));
        QCOMPARE(FileShellCommands::menuOrder({"new-command"}),QStringList({"properties","optional","copy+paste","star+bookmark","new-command"}));
    }
    void legacyMenuOrderRestoresDividerBoundariesWithoutLosingUserCommandOrder(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QString a="@separator:two:0",b="@separator:three:1";const QStringList offered{"one",a,"two",b,"three"};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/contextMenuOrder",QStringList{"one","two","three",a,b}));
        QCOMPARE(FileShellCommands::menuOrder(offered),offered);QVERIFY(FileShellCommands::saveMenuOrder(FileShellCommands::menuOrder(offered)));
        QCOMPARE(RuntimePaths::userData("fileBrowser/contextMenuOrder").toMap().value("schema").toInt(),2);
        const QStringList moved{"two","one",a,b,"three"};QVERIFY(FileShellCommands::saveMenuOrder(moved));QCOMPARE(FileShellCommands::menuOrder(offered),moved);
        auto extended=offered;extended.insert(extended.indexOf("three"),"added");auto expected=moved;expected.insert(expected.indexOf("three"),"added");QCOMPARE(FileShellCommands::menuOrder(extended),expected);
    }
    void commandScriptOpenWithUsesRegisteredNativeHandlers(){
#ifndef Q_OS_WIN
        QSKIP("Windows association inventory; GIO intersection is covered separately");
#else
        QTemporaryDir data;const auto path=data.filePath("command.cmd");QFile script(path);QVERIFY(script.open(QIODevice::WriteOnly));script.write("@exit /b 0\r\n");script.close();
        FileShellCommands commands;commands.setContext(data.path(),{path});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        bool found=false;for(const auto &value:commands.currentRows()){
            const auto row=value.toMap();if(!row.value("verb").toString().startsWith("assoc:"))continue;
            found=true;QVERIFY(row.value("enabled").toBool());QVERIFY(row.value("openWith").toBool());QVERIFY(!row.value("title").toString().isEmpty());
        }
        QVERIFY2(found,"CMD must expose system registered association handlers through the isolated helper");
#endif
    }
    void registeredCatalogFindsScriptCommandsBeforeSelectingTheirFiles(){
#ifndef Q_OS_WIN
        QSKIP("Windows registered Shell verbs; Linux uses its GIO application inventory");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto query=[&](const QStringList &paths){
            QProcess helper;helper.start(QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe"),{"--file-shell-host"});
            if(!helper.waitForStarted())return QVariantMap{};
            helper.write(QJsonDocument::fromVariant(QVariantMap{{"operation","list"},{"directory",directory.path()},{"paths",paths},{"includeCatalog",paths.isEmpty()}}).toJson(QJsonDocument::Compact));helper.closeWriteChannel();
            if(!helper.waitForFinished(15000))return QVariantMap{};
            return QJsonDocument::fromJson(helper.readAllStandardOutput()).object().toVariantMap();
        };
        const auto cold=query({});QVERIFY(cold.value("ok").toBool());QSet<QString> offered;
        for(const auto &value:cold.value("catalog").toList())offered.insert(value.toMap().value("id").toString());
        for(const auto &suffix:QStringList{"ps1","reg","cmd","bat","vbs","js","wsf","msi","exe"}){
            const auto path=directory.filePath("fixture."+suffix);QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
            const auto selected=query({path});QVERIFY(selected.value("ok").toBool());
            for(const auto &value:selected.value("rows").toList()){
                const auto row=value.toMap();const auto verb=row.value("verb").toString();
                const QSet<QString> registeredVerbs{"0","edit","print","runas","runasuser","open2"};
                if(!row.value("parents").toStringList().isEmpty()||!registeredVerbs.contains(verb.toLower()))continue;
                QVERIFY2(offered.contains(row.value("id").toString()),qPrintable(suffix+": "+row.value("title").toString()));
            }
        }
        QVERIFY(FileShellCommands::commandId("0",{},"First runner")!=FileShellCommands::commandId("0",{},"Other runner"));
#endif
    }
    void nativeAssociationsFollowTheSelectedTypeMatrix_data(){
        QTest::addColumn<QStringList>("formats");
        for(const auto &suffix:QStringList{".txt",".md",".cmd",".cpp",".json",".png",".mp4",".crf-unknown",".gitattributes",".gitignore","","folder"})QTest::newRow(qPrintable(suffix))<<QStringList{suffix};
        QTest::newRow("mixed-text")<<QStringList{".cmd",".md"};
        QTest::newRow("mixed-media-text")<<QStringList{".mp4",".txt"};
        QTest::newRow("mixed-folder-text")<<QStringList{"folder",".txt"};
    }
    void nativeAssociationsFollowTheSelectedTypeMatrix(){
#ifndef Q_OS_WIN
        QSKIP("Windows native association matrix; Linux keeps GIO's MIME intersection");
#else
        QFETCH(QStringList,formats);using Microsoft::WRL::ComPtr;
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(initialized)||initialized==RPC_E_CHANGED_MODE);
        const auto uninitialize=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
        QTemporaryDir data;QStringList paths;QList<PIDLIST_ABSOLUTE> ids;
        const auto cleanup=qScopeGuard([&]{for(auto *id:ids)CoTaskMemFree(id);});
        for(int i=0;i<formats.size();++i){const auto path=data.filePath(QString::number(i)+formats[i]);paths.append(path);
            if(formats[i]=="folder")QVERIFY(QDir().mkpath(path));else {QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("association fixture\n");}
            PIDLIST_ABSOLUTE id=nullptr;const auto native=QDir::toNativeSeparators(path);QVERIFY(SUCCEEDED(SHParseDisplayName(reinterpret_cast<LPCWSTR>(native.utf16()),nullptr,&id,0,nullptr)));ids.append(id);
        }
        std::vector<PCIDLIST_ABSOLUTE> absolute;for(auto *id:ids)absolute.push_back(id);ComPtr<IShellItemArray> items;ComPtr<IDataObject> selection;
        QVERIFY(SUCCEEDED(SHCreateShellItemArrayFromIDLists(UINT(absolute.size()),absolute.data(),items.GetAddressOf())));
        QVERIFY(SUCCEEDED(items->BindToHandler(nullptr,BHID_DataObject,IID_PPV_ARGS(selection.GetAddressOf()))));
        QSet<QString> expected;bool first=true;
        const QSet<QString> textFixtures{".txt",".md",".cmd",".cpp",".json",".crf-unknown",".gitattributes",".gitignore",""};
        for(const auto &format:formats){QSet<QString> supported;QStringList types;
            if(format!="folder"){types.append(format);if(format!=".txt"&&textFixtures.contains(format))types.append(".txt");}
            for(const auto &type:types){ComPtr<IEnumAssocHandlers> handlers;
                if(FAILED(SHAssocEnumHandlers(reinterpret_cast<LPCWSTR>(type.utf16()),ASSOC_FILTER_RECOMMENDED,handlers.GetAddressOf())))continue;
                for(int i=0;i<64;++i){ComPtr<IAssocHandler> handler;if(handlers->Next(1,handler.GetAddressOf(),nullptr)!=S_OK)break;
                    LPWSTR name=nullptr,title=nullptr;const auto release=qScopeGuard([&]{CoTaskMemFree(name);CoTaskMemFree(title);});
                    if(FAILED(handler->GetName(&name))||!name||FAILED(handler->GetUIName(&title))||!title)continue;
                    if(paths.size()>1){ComPtr<IAssocHandlerInvoker> invoker;if(FAILED(handler->CreateInvoker(selection.Get(),invoker.GetAddressOf()))||invoker->SupportsSelection()!=S_OK)continue;}
                    supported.insert(QString::fromWCharArray(name).toCaseFolded());
                }
            }
            if(first){expected=supported;first=false;}else expected.intersect(supported);
        }
        FileShellCommands commands;commands.setContext(data.path(),paths);QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        QSet<QString> actual;for(const auto &value:commands.currentRows()){const auto verb=value.toMap().value("verb").toString();if(verb.startsWith("assoc:"))actual.insert(verb.mid(6));}
        QCOMPARE(actual,expected);
        commands.setContext(data.path(),{data.path()});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        for(const auto &value:commands.currentRows())QVERIFY(!value.toMap().value("verb").toString().startsWith("assoc:"));
#endif
    }
    void registeredTextEditorReceivesMarkdownThroughTheNativeHandler(){
#ifndef Q_OS_WIN
        QSKIP("Windows native association execution");
#else
        wchar_t desktop[256]{};DWORD needed=0;
        QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&needed));
        if(!QString::fromWCharArray(desktop).startsWith("CRoundedFrame-test-"))QSKIP("Requires the owned non-input Windows desktop");
        QTemporaryDir data;const auto token="crf-association-"+QUuid::createUuid().toString(QUuid::Id128);const auto path=data.filePath(token+".md");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("CRoundedFrame native association acceptance\n");file.close();
        FileShellCommands commands;commands.setContext(data.path(),{path});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        QString id;for(const auto &value:commands.currentRows()){const auto row=value.toMap();const auto verb=row.value("verb").toString();if(verb.startsWith("assoc:")&&QFileInfo(verb.mid(6)).fileName().compare("notepad.exe",Qt::CaseInsensitive)==0)id=row.value("id").toString();}
        if(id.isEmpty())QSKIP("This user has no registered system Notepad text handler");
        bool done=false,ok=false;FileShellCommands::invoke(commands.context(),id,0,[&](const QVariantMap &result){ok=result.value("ok").toBool();done=true;});
        QTRY_VERIFY_WITH_TIMEOUT(done,15000);QVERIFY2(ok,"The exact listed Markdown association must be executable");
        struct Probe {QString token;HWND window=nullptr;};Probe probe{token};
        const auto locate=[](HWND window,LPARAM context)->BOOL{
            auto &probe=*reinterpret_cast<Probe *>(context);wchar_t title[1024]{};GetWindowTextW(window,title,1024);
            if(IsWindowVisible(window)&&QString::fromWCharArray(title).contains(probe.token)){probe.window=window;return FALSE;}return TRUE;
        };
        QTRY_VERIFY_WITH_TIMEOUT((EnumWindows(locate,reinterpret_cast<LPARAM>(&probe)),probe.window!=nullptr),10000);
        QVERIFY(PostMessageW(probe.window,WM_CLOSE,0,0));QTRY_VERIFY_WITH_TIMEOUT(!IsWindow(probe.window),5000);
#endif
    }
    void nativeCommandTreesKeepIconsAndOnlyOneRootChoice(){
        QVariantList rows{
            QVariantMap{{"id","one"},{"title","CRC-32"},{"parents",QStringList{"CRC SHA"}},{"parentIcons",QStringList{"parent-png"}},{"icon","first-png"}},
            QVariantMap{{"id","two"},{"title","SHA-256"},{"parents",QStringList{"CRC SHA","More"}},{"parentIcons",QStringList{"parent-png","nested-png"}}},
            QVariantMap{{"id","three"},{"title","Git GUI"},{"parents",QStringList{}}}};
        const auto tree=FileShellCommands::menuRows(rows);QCOMPARE(tree.size(),2);
        const auto group=tree.first().toMap();QCOMPARE(group.value("title").toString(),QString("CRC SHA"));
        QCOMPARE(group.value("icon").toString(),QString("parent-png"));QCOMPARE(group.value("groupPath").toStringList(),QStringList{"CRC SHA"});
        const auto children=group.value("children").toList();QCOMPARE(children.size(),2);
        QCOMPARE(children.first().toMap().value("icon").toString(),QString("first-png"));
        const auto nested=children.last().toMap();QCOMPARE(nested.value("title").toString(),QString("More"));
        QCOMPARE(nested.value("children").toList().first().toMap().value("id").toString(),QString("two"));
        QVERIFY(!children.first().toMap().contains("groupPath"));
    }
    void networkAddressVariantsUseOneIdentity_data(){
        QTest::addColumn<QString>("input");QTest::addColumn<QString>("expected");
        const QList<QPair<QString,QString>> cases{
            {"//server","//server"},{"\\\\server","//server"},{"//server/","//server"},{"\\\\server\\","//server"},
            {"//server/share/folder","//server/share/folder"},{"\\\\server\\share\\folder","//server/share/folder"},
            {"//server\\share/folder","//server/share/folder"},{"\\\\server/share\\folder","//server/share/folder"},
            {"smb://server/share/folder","//server/share/folder"},{"smb:\\\\server\\share\\folder","//server/share/folder"},
            {"file://server/share/with%20space","//server/share/with space"},
            {"//server/share/hash#tag","//server/share/hash#tag"},{"//server/share/with?mark","//server/share/with?mark"},
            {"  \"\\\\server\\share\"  ","//server/share"},{"//server//share/./folder/../next/","//server/share/next"},
            {"//server/share/..","//server"}};
        for(int row=0;row<cases.size();++row)QTest::newRow(qPrintable(QString::number(row)))<<cases[row].first<<cases[row].second;
    }
    void networkAddressVariantsUseOneIdentity(){
        QFETCH(QString,input);QFETCH(QString,expected);
        QCOMPARE(FileLocations::localAddress(input,"/unused"),expected);
        const auto location=FileLocations::browserLocation(input);QVERIFY(location.valid);QCOMPARE(location.directory,expected);
        QVERIFY(!FileLocations::networkAddress(input).isEmpty());
        QCOMPARE(FileLocations::networkServer(input),expected=="//server"?QString("server"):QString());
        QVERIFY(!FileLocations::browserLocation("//").valid);QVERIFY(FileLocations::localAddress("\\\\",{}).isEmpty());
    }
    void nativeAddressesAndTerminalArgumentsKeepUserPathsOutOfCommandText(){
        QTemporaryDir directory;const auto leaf=directory.filePath("child");
        QCOMPARE(FileLocations::localAddress("child",directory.path()),leaf);
        QCOMPARE(FileLocations::localAddress('"'+leaf+'"',directory.path()),leaf);
        QCOMPARE(FileLocations::localAddress('\''+leaf+'\'',directory.path()),leaf);
        QCOMPARE(FileLocations::localAddress(QUrl::fromLocalFile(leaf).toString(),directory.path()),leaf);
#ifdef Q_OS_WIN
        for(QChar drive='A';drive<='Z';drive=QChar(drive.unicode()+1)){
            const auto expected=QString(drive)+":/project/with space";
            for(const auto &input:QStringList{expected,'/'+expected,'/'+QString(drive)+":\\project\\with space","file:///"+QString(drive)+":/project/with%20space","  \"/"+expected+"\"  "})
                QCOMPARE(FileLocations::localAddress(input,directory.path()),expected);
        }
        QCOMPARE(FileLocations::localAddress("/C:",directory.path()),QString("C:/"));
#endif
        QVERIFY(FileLocations::localAddress("https://example.invalid",directory.path()).isEmpty());
        QVERIFY(FileLocations::terminalCommand(" CMD "));QVERIFY(!FileLocations::terminalCommand("cmd & other-command"));
        QCOMPARE(FileLocations::networkAddress("//server/share/folder"),QString("smb://server/share/folder"));
        QCOMPARE(FileLocations::networkAddress(QString::fromUtf16(u"\\\\server\\share")),QString("smb://server/share"));
        QVERIFY(FileLocations::networkAddress("smb://user:password@server/share").isEmpty());
        QVERIFY(FileLocations::networkAddress("https://example.invalid").isEmpty());
#ifndef Q_OS_WIN
        const auto savedPath=qgetenv("PATH");const auto restore=qScopeGuard([&]{qputenv("PATH",savedPath);});
        QFile executable(directory.filePath("x-terminal-emulator"));QVERIFY(executable.open(QIODevice::WriteOnly));QVERIFY(executable.write("#!/bin/sh\nexit 0\n")>0);executable.close();
        QVERIFY(executable.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));qputenv("PATH",directory.path().toUtf8());
#endif
        const auto plan=FileLocations::terminal("cmd",directory.path());QVERIFY(!plan.program.isEmpty());QCOMPARE(plan.directory,directory.path());
#ifdef Q_OS_WIN
        const auto unc=QString::fromUtf16(u"\\\\server\\share\\name & %PATH%");
        const auto network=FileLocations::terminal("cmd",unc);QVERIFY(!network.program.isEmpty());
        QVERIFY(!network.arguments.join(' ').contains(unc));QCOMPARE(network.environment.value("FRAME_BROWSER_DIRECTORY"),unc);
        QVERIFY(network.arguments.contains("/V:OFF"));QVERIFY(FileLocations::localAddress("//server/share",directory.path()).startsWith("//server/share"));
#endif
    }
    void interactiveTerminalDoesNotInheritSilentHelperFlags(){
        QProcess process;FileLocations::prepareTerminalProcess(process);FileLocations::prepareTerminalProcess(process);
#ifdef Q_OS_WIN
        STARTUPINFOW startup{};startup.dwFlags=STARTF_USESTDHANDLES|STARTF_FORCEOFFFEEDBACK;
        QProcess::CreateProcessArguments arguments{};arguments.flags=CREATE_NO_WINDOW|DETACHED_PROCESS;arguments.startupInfo=&startup;
        process.createProcessArgumentsModifier()(&arguments);
        QVERIFY(arguments.flags&CREATE_NEW_CONSOLE);QVERIFY(!(arguments.flags&(CREATE_NO_WINDOW|DETACHED_PROCESS)));
        QVERIFY(!(startup.dwFlags&STARTF_USESTDHANDLES));QCOMPARE(startup.wShowWindow,WORD(SW_SHOWNORMAL));
#endif
    }
    void nativeNetworkCommandsStayAvailableWithoutEnablingThirdPartyExtensions(){
        FileShellCommands commands;commands.setContext({},{});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        const auto rows=commands.chosenRows();
#ifdef Q_OS_WIN
        bool found=false;for(const auto &row:rows)if(row.toMap().value("verb")=="addnetworkplace")found=true;QVERIFY(found);
        const auto mapping=qEnvironmentVariable("FRAME_NATIVE_MAPPED_TRANSFER_ROOT").left(3);
        if(!mapping.isEmpty()){
            commands.setContext({},{mapping});
            const auto disconnects=[&]{
                int count=0;
                for(const auto &row:commands.chosenRows())if(row.toMap().value("verb")=="disconnect")++count;
                return count;
            };
            QCOMPARE(disconnects(),1);
            QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
            QCOMPARE(disconnects(),1);
        }
#else
        for(const auto &row:rows)QVERIFY(row.toMap().value("default").toBool()||row.toMap().value("openWith").toBool());
#endif
    }
    void shellChoicesUseEncryptedStorageAndNoOpRemovalDoesNotRewrite(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto key="fileBrowser/systemCommands/"+QSysInfo::kernelType();
        const auto id=FileShellCommands::commandId("fixture",{},"Private command");
        QVERIFY(RuntimePaths::setUserData(key,QVariantMap{{id,QVariantMap{{"id",id},{"title","Private command"},{"verb","fixture"}}}}));
        FileShellCommands commands;QVERIFY(commands.isChosen(id));
        QVERIFY(!RuntimePaths::settings().contains(key));QVERIFY(QFileInfo::exists(RuntimePaths::userDataKeyFile()));QVERIFY(!dataBytes(key).isEmpty());QVERIFY(!dataBytes(key).contains("Private command"));
        QVERIFY(commands.setChosen(id,false));QVERIFY(!commands.isChosen(id));
        const auto before=dataBytes(key);QVERIFY(commands.setChosen(id,false));
        QCOMPARE(dataBytes(key),before);QVERIFY(!commands.setChosen(id,true));
    }
    void firstMenuChoiceSurvivesAnInFlightContextChange(){
        QTemporaryDir data,directory;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));QVERIFY(QDir(directory.path()).mkdir("Other"));
        FileShellCommands commands;commands.setContext(directory.path(),{});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),15000);
        auto offered=commands.choices();offered.removeIf([](const QVariant &row){return row.toMap().value("applicationCommand").toBool();});if(offered.isEmpty())QSKIP("No public native commands on this desktop");
        const auto id=offered.first().toMap().value("id").toString();commands.setContext(directory.filePath("Other"),{});
        QVERIFY2(commands.setChosen(offered.first().toMap(),true),"A displayed native choice must stay saveable while the new context is loading");QVERIFY(commands.isChosen(id));
        FileShellCommands reopened;QVERIFY(reopened.isChosen(id));
    }
    void defaultActivationPreservesTheScriptsWorkingDirectory(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell default-verb activation; Linux retains GIO association semantics");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto path=directory.filePath("relative output.cmd");QFile script(path);
        QVERIFY(script.open(QIODevice::WriteOnly));script.write("@echo off\r\necho completed>activation-receipt.txt\r\n");script.close();
        bool done=false,ok=false;FileShellCommands::openDefault(path,this,[&](bool result){ok=result;done=true;});
        QTRY_VERIFY_WITH_TIMEOUT(done,15000);QVERIFY(ok);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(directory.filePath("activation-receipt.txt")),10000);
#endif
    }
    void shellInventoryRunsThroughTheNormalExecutableWithoutOpeningAWindow(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QString executable=QString::fromLatin1(ApplicationInfo::product);
#ifdef Q_OS_WIN
        executable+=".exe";
#endif
        QProcess helper;helper.start(QDir(QCoreApplication::applicationDirPath()).filePath(executable),{"--file-shell-host"});
        QVERIFY(helper.waitForStarted());
        helper.write(QJsonDocument::fromVariant(QVariantMap{{"operation","list"},{"directory",directory.path()},{"paths",QStringList{}}}).toJson(QJsonDocument::Compact));
        helper.closeWriteChannel();QVERIFY(helper.waitForFinished(15000));
        QCOMPARE(helper.exitStatus(),QProcess::NormalExit);
        const auto reply=QJsonDocument::fromJson(helper.readAllStandardOutput()).object();
        QVERIFY2(reply.value("ok").toBool(),helper.readAllStandardError().constData());
        QVERIFY(reply.value("rows").isArray());
        QVERIFY(reply.value("catalog").isArray());
#ifdef Q_OS_WIN
        QVERIFY2(!reply.value("catalog").toArray().isEmpty(),"Common file/folder/background extensions must be discoverable without a selected file");
        bool icons=false,transparent=false;
        for(const auto &value:reply.value("catalog").toArray()){
            const auto encoded=value.toObject().value("icon").toString();if(encoded.isEmpty())continue;
            const auto image=QImage::fromData(QByteArray::fromBase64(encoded.toLatin1()),"PNG");QVERIFY(!image.isNull());icons=true;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)transparent|=image.pixelColor(x,y).alpha()<255;
        }if(icons)QVERIFY2(transparent,"Native shell bitmap alpha must survive the helper boundary instead of acquiring a black rectangle");
#endif
        QProcess invalid;invalid.start(helper.program(),{"--file-shell-host"});QVERIFY(invalid.waitForStarted());
        invalid.write("{\"operation\":\"list\",\"directory\":\"relative/path\"}");invalid.closeWriteChannel();QVERIFY(invalid.waitForFinished(15000));
        QVERIFY(!QJsonDocument::fromJson(invalid.readAllStandardOutput()).object().value("ok").toBool());
    }
    void windowStateMigratesIntoTheSingleSettingsFile(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});
        QVERIFY(QDir(data.path()).mkdir("config"));const auto old=data.filePath("config/window-state.ini");
        {QSettings legacy(old,QSettings::IniFormat);legacy.setValue("main/geometry",QByteArray("geometry"));legacy.sync();}
        QVERIFY(RuntimePaths::initialize(data.path(),false));
        QCOMPARE(RuntimePaths::windowSettings().fileName(),RuntimePaths::settings().fileName());
        QCOMPARE(RuntimePaths::windowSettings().value("main/geometry").toByteArray(),QByteArray("geometry"));
        QVERIFY(!QFileInfo::exists(old));
    }
    void bookmarkRecordsMigrateFromPlaintextToAuthenticatedStorage(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));const auto path=data.filePath("private-bookmark");
        {auto settings=RuntimePaths::settings();settings.setValue("fileBrowser/bookmarks",QVariantList{QVariantMap{{"path",path},{"name","Private"},{"folder",true}}});settings.sync();}
        const auto entries=FileBookmarks::instance()->entries();QCOMPARE(entries.size(),1);QCOMPARE(entries.first().path.compare(QDir::cleanPath(path),Qt::CaseInsensitive),0);
        QVERIFY(!RuntimePaths::settings().contains("fileBrowser/bookmarks"));
        const auto stored=dataBytes("fileBrowser/bookmarks");QVERIFY(!stored.isEmpty());
        QVERIFY(!stored.contains("private-bookmark"));
    }
    void authenticatedRecordsRejectTamperingKeyLossAndRecordSwapping(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QVariantList{QString("private-value")}));
        const auto original=dataBytes("fileBrowser/bookmarks");
        QVERIFY(writeData("other/record",original));bool ok=true;
        RuntimePaths::userData("other/record",&ok);QVERIFY(!ok);
        QVERIFY(!RuntimePaths::setUserData("other/record",QVariantList{}));
        auto corrupted=original;corrupted[corrupted.size()-1]^=1;
        QVERIFY(writeData("fileBrowser/bookmarks",corrupted));
        RuntimePaths::userData("fileBrowser/bookmarks",&ok);QVERIFY(!ok);
        QVERIFY(!FileBookmarks::instance()->add({{data.filePath("new"),"new",true}}));
        QCOMPARE(dataBytes("fileBrowser/bookmarks"),corrupted);
        QVERIFY(writeData("fileBrowser/bookmarks",original));QVERIFY(QFile::remove(RuntimePaths::userDataFile("other/record")));
        QVERIFY(QFile::remove(RuntimePaths::userDataKeyFile()));
        RuntimePaths::userData("fileBrowser/bookmarks",&ok);QVERIFY(!ok);
        QVERIFY(!RuntimePaths::setUserData("new/record",QVariantList{}));
        QVERIFY(!QFileInfo::exists(RuntimePaths::userDataKeyFile()));
        QCOMPARE(dataBytes("fileBrowser/bookmarks"),original);
    }
    void authenticatedDataRemainsPortableWithItsOwnKey(){
        QTemporaryDir first,second;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});
        QVERIFY(RuntimePaths::initialize(first.path(),false));
        const QVariantList value{QVariantMap{{"path","/portable/private"},{"folder",true}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",value));
        const auto encrypted=dataBytes("fileBrowser/bookmarks");
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",value));
        QCOMPARE(dataBytes("fileBrowser/bookmarks"),encrypted);
        const auto record=RuntimePaths::userDataFile("fileBrowser/bookmarks"),key=RuntimePaths::userDataKeyFile();
        QVERIFY(QDir().mkpath(second.filePath("config/secure/browser")));
        QVERIFY(QFile::copy(record,second.filePath("config/secure/browser/bookmarks.bin")));
        QVERIFY(QFile::copy(key,second.filePath("config/secure/user-data-key.bin")));
        QVERIFY(RuntimePaths::initialize(second.path(),false));bool ok=false;
        QCOMPARE(RuntimePaths::userData("fileBrowser/bookmarks",&ok).toList(),value);QVERIFY(ok);
    }
    void legacyEncryptedStorageRoundTripsThroughAnOlderRuntime(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QString("original")));
        const auto original=dataBytes("fileBrowser/bookmarks");QVERIFY(RuntimePaths::prepareLegacyUserData());
        QCOMPARE(RuntimePaths::settings().value("fileBrowser/bookmarks").toByteArray(),original);
        QVERIFY(QFileInfo::exists(data.filePath("config/user-data.key")));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QString("last-shutdown-edit")));
        const auto edited=RuntimePaths::settings().value("fileBrowser/bookmarks").toByteArray();QVERIFY(edited!=original);
        QVERIFY(QFile::remove(RuntimePaths::userDataFile("fileBrowser/bookmarks")));
        QVERIFY(QFile::remove(RuntimePaths::userDataKeyFile()));
        QVERIFY(RuntimePaths::initialize(data.path(),false));bool ok=false;
        QCOMPARE(RuntimePaths::userData("fileBrowser/bookmarks",&ok).toString(),QString("last-shutdown-edit"));QVERIFY(ok);
        QCOMPARE(dataBytes("fileBrowser/bookmarks"),edited);
        QVERIFY(!RuntimePaths::settings().contains("fileBrowser/bookmarks"));
        QVERIFY(!QFileInfo::exists(data.filePath("config/user-data.key")));
    }
    void malformedUserDataLockCannotPermanentlyBlockUpdateHandoff(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QString("preserved")));
        const auto lockPath=RuntimePaths::userDataKeyFile()+".lock";QFile malformed(lockPath);QVERIFY(malformed.open(QIODevice::WriteOnly));malformed.close();
        QCOMPARE(QFileInfo(lockPath).size(),qint64(0));QVERIFY(RuntimePaths::prepareLegacyUserData());QVERIFY(!QFileInfo::exists(lockPath));
        bool ok=false;QCOMPARE(RuntimePaths::userData("fileBrowser/bookmarks",&ok).toString(),QString("preserved"));QVERIFY(ok);
    }
    void liveUserDataLockStillBlocksConcurrentUpdateHandoff(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QString("preserved")));
        const auto lockPath=RuntimePaths::userDataKeyFile()+".lock";QLockFile held(lockPath);held.setStaleLockTime(0);QVERIFY(held.tryLock(0));
        QVERIFY(!RuntimePaths::prepareLegacyUserData());QVERIFY(QFileInfo::exists(lockPath));held.unlock();QVERIFY(RuntimePaths::prepareLegacyUserData());
    }
    void failedLegacyMigrationRetainsAllInputsAndRejectsUnsafeNamespaces(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QString("original")));QVERIFY(RuntimePaths::prepareLegacyUserData());
        const auto original=dataBytes("fileBrowser/bookmarks");auto corrupted=original;corrupted[corrupted.size()-1]^=1;
        {auto preferences=RuntimePaths::settings();preferences.setValue("fileBrowser/location",corrupted);preferences.sync();}
        QVERIFY(!RuntimePaths::migrateUserData());
        QCOMPARE(RuntimePaths::settings().value("fileBrowser/bookmarks").toByteArray(),original);
        QCOMPARE(RuntimePaths::settings().value("fileBrowser/location").toByteArray(),corrupted);
        QCOMPARE(dataBytes("fileBrowser/bookmarks"),original);
        QVERIFY(QFileInfo::exists(data.filePath("config/user-data.key")));
        for(const auto &name:{QString("../escape"),QString("a/../../escape"),QString("a\\escape"),QString("/absolute")}){
            QVERIFY(RuntimePaths::userDataFile(name).isEmpty());QVERIFY(!RuntimePaths::setUserData(name,1));
        }
    }
    void bookmarkGroupsUseStableIdentitiesAndPersistNativeTreeState(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(root.path(),false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));FileBookmarks store;
        const auto defaults=store.property("rows").toList();
        QVERIFY2(defaults.size()>=2,"Bookmarks must expose native default groups");
        for(const auto &item:defaults){const auto group=item.toMap();if(group.value("kind")=="group"){
            QVERIFY(!group.value("expanded").toBool());QVERIFY(store.toggle(group.value("id").toString()));}}
        QVERIFY2(store.property("rows").toList().size()>=6,"Expanding native defaults exposes basic locations");
        bool saved=false;
        QVERIFY(QMetaObject::invokeMethod(&store,"addGroup",Q_RETURN_ARG(bool,saved),Q_ARG(QString,QString("Custom"))));QVERIFY(saved);
        auto rows=store.property("rows").toList();QString group;
        for(const auto &item:rows)if(item.toMap().value("name")=="Custom")group=item.toMap().value("id").toString();
        QVERIFY(!group.isEmpty());const auto path=data.filePath("Item");QVERIFY(store.add({{path,"Item",true}}));
        QString identity;for(const auto &item:store.property("rows").toList())if(item.toMap().value("name")=="Item")identity=item.toMap().value("id").toString();
        QVERIFY(!identity.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(&store,"move",Q_RETURN_ARG(bool,saved),Q_ARG(QString,identity),Q_ARG(QString,group)));QVERIFY(saved);
        QVERIFY(QMetaObject::invokeMethod(&store,"setAlias",Q_RETURN_ARG(bool,saved),Q_ARG(QString,identity),Q_ARG(QString,QString("Alias"))));QVERIFY(saved);
        QVERIFY(QMetaObject::invokeMethod(&store,"toggle",Q_RETURN_ARG(bool,saved),Q_ARG(QString,group)));QVERIFY(saved);
        for(const auto &item:store.property("rows").toList())QVERIFY(item.toMap().value("id")!=identity);
        QVERIFY(QMetaObject::invokeMethod(&store,"renameGroup",Q_RETURN_ARG(bool,saved),Q_ARG(QString,group),Q_ARG(QString,QString("Renamed"))));QVERIFY(saved);
        FileBookmarks reopened;bool found=false;
        for(const auto &item:reopened.property("rows").toList())if(item.toMap().value("id")==group){QCOMPARE(item.toMap().value("name").toString(),QString("Renamed"));QVERIFY(!item.toMap().value("expanded").toBool());found=true;}
        QVERIFY(found);QVERIFY(reopened.remove(group));
        found=false;for(const auto &item:reopened.property("rows").toList())if(item.toMap().value("id")==identity){QCOMPARE(item.toMap().value("name").toString(),QString("Alias"));QVERIFY(item.toMap().value("parent").toString().isEmpty());found=true;}
        QVERIFY(found);
    }
    void init(){
        hadPasswordOverride=qEnvironmentVariableIsSet("FRAMELESS_DEVELOPER_PASSWORD");
        savedPasswordOverride=qgetenv("FRAMELESS_DEVELOPER_PASSWORD");
        qunsetenv("FRAMELESS_DEVELOPER_PASSWORD");
        RuntimePaths::settings().remove("developer/password");
        RuntimePaths::settings().remove("performance");
        QFile::remove(RuntimePaths::developerKeyFile());
        samples=systems=releases=compactions=0;system.clear();
        memory={{"ws_private",40.0},{"private",40.0},{"uss",40.0},{"private_clean",0.0}};
    }
    void cleanup(){
        if(hadPasswordOverride)qputenv("FRAMELESS_DEVELOPER_PASSWORD",savedPasswordOverride);
        else qunsetenv("FRAMELESS_DEVELOPER_PASSWORD");
        RuntimePaths::settings().remove("developer/password");
        const auto key=RuntimePaths::developerKeyFile();
        QCOMPARE(key,QDir(root.path()).filePath("config/developer.key"));
        if(QFileInfo(key).isDir())QVERIFY(QDir().rmdir(key));
        else if(QFileInfo::exists(key))QVERIFY(QFile::remove(key));
    }
    void repeatedSuccessfulUnlockEmitsChangedOnlyOnce(){
        PerformancePolicy owner(nullptr,backend());QSignalSpy changed(&owner,&PerformancePolicy::changed);
        QVERIFY(owner.unlock("code"));QVERIFY(owner.unlocked());QCOMPARE(changed.count(),1);
        QVERIFY(owner.unlock("code"));QVERIFY(owner.unlocked());QCOMPARE(changed.count(),1);
        QCOMPARE(owner.unlockFailure(),PerformancePolicy::UnlockFailure::None);
        QVERIFY(!owner.unlock("incorrect"));QVERIFY(owner.unlocked());QCOMPARE(changed.count(),1);
        QCOMPARE(owner.unlockFailure(),PerformancePolicy::UnlockFailure::WrongPassword);
        QVERIFY(owner.unlock("code"));QCOMPARE(changed.count(),1);
        QCOMPARE(owner.unlockFailure(),PerformancePolicy::UnlockFailure::None);
    }
    void repeatedSuccessfulUnlockDoesNotRewriteValidKey(){
        PerformancePolicy owner(nullptr,backend());QVERIFY(owner.unlock("code"));
        auto key=QJsonDocument::fromJson(keyBytes()).object();QVERIFY(!key.isEmpty());
        key.insert("testSentinel","preserve valid container bytes");
        const auto fixture=QJsonDocument(key).toJson(QJsonDocument::Indented);
        QVERIFY(writeKey(fixture));QVERIFY(NativeLifecycle::developerKeyPresent(RuntimePaths::developerKeyFile()));
        QVERIFY(owner.unlock("code"));QCOMPARE(keyBytes(),fixture);
    }
    void developerPasswordPrecedence_data(){
        QTest::addColumn<QByteArray>("override");QTest::addColumn<QString>("configured");
        QTest::addColumn<QString>("accepted");QTest::addColumn<QStringList>("rejected");
        QTest::newRow("default-code")<<QByteArray()<<QString()<<QString("code")<<QStringList{"Code"," code",""};
        QTest::newRow("configured")<<QByteArray()<<QString("configured")<<QString("configured")<<QStringList{"code","environment"};
        QTest::newRow("environment-over-configured")<<QByteArray("environment")<<QString("configured")<<QString("environment")<<QStringList{"code","configured"};
        QTest::newRow("empty-environment-falls-back")<<QByteArray("")<<QString("configured")<<QString("configured")<<QStringList{"code","environment"};
    }
    void developerPasswordPrecedence(){
        QFETCH(QByteArray,override);QFETCH(QString,configured);QFETCH(QString,accepted);QFETCH(QStringList,rejected);
        if(!override.isNull())qputenv("FRAMELESS_DEVELOPER_PASSWORD",override);
        if(!configured.isNull())RuntimePaths::settings().setValue("developer/password",configured);
        PerformancePolicy owner(nullptr,backend());QSignalSpy changed(&owner,&PerformancePolicy::changed);
        for(const auto &password:rejected){
            QVERIFY(!owner.unlock(password));QVERIFY(!owner.unlocked());QCOMPARE(changed.count(),0);
            QCOMPARE(owner.unlockFailure(),PerformancePolicy::UnlockFailure::WrongPassword);
            QVERIFY(!QFileInfo::exists(RuntimePaths::developerKeyFile()));
        }
        QVERIFY(owner.unlock(accepted));QVERIFY(owner.unlocked());QCOMPARE(changed.count(),1);
        QCOMPARE(owner.unlockFailure(),PerformancePolicy::UnlockFailure::None);
        PerformancePolicy restored(nullptr,backend());QVERIFY(restored.unlocked());
    }
    void legacyVersionOneDeveloperProofRestoresUnlock(){
        QVERIFY(NativeLifecycle::persistDeveloperKey(RuntimePaths::developerKeyFile()));
        const auto versionTwo=QJsonDocument::fromJson(keyBytes()).object();
        const auto proof=versionTwo.value("grants").toObject().value("developerOptions");
        QVERIFY(proof.isString());QVERIFY(!proof.toString().isEmpty());
        const QJsonObject versionOne{{"version",1},{"machineHash",versionTwo.value("machineHash")},{"proof",proof}};
        const auto fixture=QJsonDocument(versionOne).toJson(QJsonDocument::Indented);
        QVERIFY(writeKey(fixture));
        PerformancePolicy restored(nullptr,backend());QVERIFY(restored.unlocked());
        QCOMPARE(keyBytes(),fixture);
    }
    void invalidDeveloperContainersAreRejected_data(){
        QTest::addColumn<QString>("kind");
        QTest::newRow("malformed-json")<<QString("malformed");
        QTest::newRow("wrong-machine")<<QString("machine");
        QTest::newRow("bad-v2-proof")<<QString("proof");
    }
    void invalidDeveloperContainersAreRejected(){
        QFETCH(QString,kind);
        QVERIFY(NativeLifecycle::persistDeveloperKey(RuntimePaths::developerKeyFile()));
        auto object=QJsonDocument::fromJson(keyBytes()).object();QVERIFY(!object.isEmpty());
        QByteArray fixture;
        if(kind=="malformed")fixture="{not-json";
        else{
            if(kind=="machine")object.insert("machineHash","not-this-machine");
            else object.insert("grants",QJsonObject{{"developerOptions","invalid-proof"}});
            fixture=QJsonDocument(object).toJson(QJsonDocument::Indented);
        }
        QVERIFY(writeKey(fixture));
        PerformancePolicy restored(nullptr,backend());QVERIFY(!restored.unlocked());
        QVERIFY(!NativeLifecycle::developerKeyPresent(RuntimePaths::developerKeyFile()));
        if(kind=="proof")QCOMPARE(keyBytes(),fixture);
        else QVERIFY(!QFileInfo::exists(RuntimePaths::developerKeyFile()));
    }
    void directoryKeyPathReportsPersistenceFailure(){
        const auto key=RuntimePaths::developerKeyFile();QVERIFY(QDir().mkdir(key));
        PerformancePolicy owner(nullptr,backend());QSignalSpy changed(&owner,&PerformancePolicy::changed);
        QVERIFY(!owner.unlock("code"));QVERIFY(!owner.unlocked());QCOMPARE(changed.count(),0);
        QCOMPARE(owner.unlockFailure(),PerformancePolicy::UnlockFailure::PersistenceFailed);
        QVERIFY(QFileInfo(key).isDir());
    }
    void failedLockPreservesUnlockedState(){
        PerformancePolicy owner(nullptr,backend());QVERIFY(owner.unlock("code"));
        const auto key=RuntimePaths::developerKeyFile();QVERIFY(QFile::remove(key));QVERIFY(QDir().mkdir(key));
        QSignalSpy changed(&owner,&PerformancePolicy::changed);
        QVERIFY(!owner.lock());QVERIFY(owner.unlocked());QCOMPARE(changed.count(),0);
        QVERIFY(QFileInfo(key).isDir());
    }
    void legacyFalseMeansNormal(){
        RuntimePaths::settings().setValue("performance/lowMemoryMode",false);
        PerformancePolicy owner(nullptr,backend());
        QCOMPARE(owner.profile(),QString("normal"));QCOMPARE(owner.thresholdMb(),50);
    }
    void slowPathProbeKeepsTheGuiResponsiveAndSucceedsAfterFourSeconds(){
        QThreadPool pool;pool.setMaxThreadCount(1);QObject owner;QTimer heartbeat;int beats=0,receipts=0;
        connect(&heartbeat,&QTimer::timeout,&owner,[&]{++beats;});heartbeat.start(20);
        QElapsedTimer elapsed;elapsed.start();std::atomic_bool finished{false};QVariantMap result;
        const auto cancel=FilePathRequest::start(&pool,&owner,[&](const auto &token){
            Q_UNUSED(token);QThread::msleep(4100);finished.store(true);return QVariantMap{{"ok",true}};
        },[&](QVariantMap value){++receipts;result=std::move(value);});
        QTRY_COMPARE_WITH_TIMEOUT(receipts,1,6000);QVERIFY(result.value("ok").toBool());
        QVERIFY(elapsed.elapsed()>=4000);QVERIFY(beats>20);QVERIFY(finished.load());
        QCoreApplication::processEvents();QCOMPARE(receipts,1);QVERIFY(pool.waitForDone(500));
        qInfo("Slow path success elapsed_ms=%lld gui_heartbeats=%d receipts=1",elapsed.elapsed(),beats);
    }
    void cancelledPathRequestRetiresWithoutPublishingFailure(){
        QThreadPool pool;QObject owner;int receipts=0;std::atomic_bool started{false},finished{false};
        const auto cancel=FilePathRequest::start(&pool,&owner,[&](const auto &token){
            started.store(true);while(!token->load())QThread::msleep(5);finished.store(true);return QVariantMap{{"ok",true}};
        },[&](QVariantMap){++receipts;});
        QTRY_VERIFY(started.load());cancel->store(true);QTRY_VERIFY(finished.load());
        // Work's last statement precedes the worker's queued GUI retirement.
        // Join the worker before observing that separate completion boundary.
        QVERIFY(pool.waitForDone(500));QTRY_COMPARE(owner.children().size(),0);QCOMPARE(receipts,0);
    }
    void isolatedDirectoryReceiptsDistinguishEmptyAndFailedPaths(){
        QTemporaryDir directory;QObject owner;QVariantMap receipt;int replies=0;
        FileShellCommands::readDirectory(directory.path(),&owner,[&](QVariantMap result){receipt=std::move(result);++replies;});
        QTRY_COMPARE_WITH_TIMEOUT(replies,1,4000);QVERIFY(receipt.value("ok").toBool());QVERIFY(receipt.value("entries").toList().isEmpty());
        FileShellCommands::readDirectory(directory.filePath("missing"),&owner,[&](QVariantMap result){receipt=std::move(result);++replies;});
        QTRY_COMPARE_WITH_TIMEOUT(replies,2,4000);QVERIFY(!receipt.value("ok").toBool());QVERIFY(!receipt.value("stage").toString().isEmpty());
    }
    void disabledAutomaticTrimKeepsOrdinaryAllocatorCleanup(){
        PerformancePolicy owner(nullptr,backend());QVERIFY(owner.unlock("code"));
        QVERIFY(owner.setAutoTrim(false));owner.request("page-settled");
        QCoreApplication::processEvents();QCOMPARE(compactions,1);QCOMPARE(samples,0);QCOMPARE(systems,0);QCOMPARE(releases,0);
    }
    void disabledAutomaticTrimKeepsLifecycleCleanupButBlocksActiveRelease(){
        PerformancePolicy owner(nullptr,backend());QVERIFY(owner.unlock("code"));QVERIFY(owner.setAutoTrim(false));
        for(const auto *reason:{"page-settled","resize-settled","child-window-settled","child-windows-closed",
            "startup-settled"}){
            FramelessWindow window;owner.attachWindow(&window);owner.request(reason);owner.afterFrame(&window,reason);
            window.resourceSettlementReady();QCoreApplication::processEvents();
            QVERIFY(compactions>0);QCOMPARE(releases,0);QCOMPARE(samples,0);QCOMPARE(systems,0);
        }
        QCoreApplication::processEvents();compactions=0;owner.request("idle-monitor");owner.request("system-memory-pressure",false);QCoreApplication::processEvents();QCOMPARE(compactions,1);QCOMPARE(releases,0);QCOMPARE(samples,0);QCOMPARE(systems,0);
    }
    void disablingCancelsPressureButPreservesScheduledLifecycleCleanup(){
        PerformancePolicy owner(nullptr,backend());QVERIFY(owner.unlock("code"));QObject busy;
        owner.setBusy(&busy,true);owner.request("system-memory-pressure",false);
        owner.request("page-settled");QVERIFY(owner.setAutoTrim(false));
        owner.setBusy(&busy,false);QCoreApplication::processEvents();QCOMPARE(compactions,1);
        QCOMPARE(releases,0);QCOMPARE(samples,0);
    }
    void disabledAutomaticTrimBlocksResizeReleaseButKeepsCompaction(){
        PerformancePolicy owner(nullptr,backend());QVERIFY(owner.unlock("code"));
        QVERIFY(owner.setAutoTrim(false));owner.request("resize-settled");
        QCoreApplication::processEvents();QCOMPARE(compactions,1);QCOMPARE(releases,0);
    }
    void pressureSurvivesOrdinaryRequestCoalescing(){
        PerformancePolicy owner(nullptr,backend());QObject busy;
        owner.evaluate(memory,{},"page-settled",100000);QCOMPARE(releases,1);
        owner.setBusy(&busy,true);owner.request("system-memory-pressure",false);
        owner.request("page-settled");QCoreApplication::processEvents();QCOMPARE(releases,1);
        owner.setBusy(&busy,false);QTRY_COMPARE(releases,2);
        QCOMPARE(owner.lastCheck().value("reason").toString(),QString("system-memory-pressure"));
    }
    void identicalMonitorSamplesStillComplete(){
        const QVariantMap fixed{{"memoryDetails",memory}};
        ResourceMonitor monitor(nullptr,[fixed](bool,bool,bool){return fixed;});QObject subscriber;
        QSignalSpy changed(&monitor,&ResourceMonitor::sampleChanged);
        QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        monitor.setBackgroundSampling(&subscriber,true);QTRY_COMPARE(completed.count(),1);
        monitor.refresh();QTRY_COMPARE(completed.count(),2);QCOMPARE(changed.count(),1);
        monitor.setBackgroundSampling(&subscriber,false);QCOMPARE(changed.count(),2);
        QCOMPARE(completed.count(),2);QVERIFY(monitor.sample().isEmpty());
    }
    void unchangedProcessSampleDetectsNewSystemPressure(){
        const QVariantMap fixed{{"memoryDetails",memory}};
        ResourceMonitor monitor(nullptr,[fixed](bool,bool,bool){return fixed;});
        PerformancePolicy owner(nullptr,backend());QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        owner.start(&monitor);QTRY_VERIFY(completed.count()>=1);QCoreApplication::processEvents();
        const int before=releases;
        system={{"totalMb",16384.0},{"availableMb",79.0}};
        monitor.refresh();QTRY_COMPARE(releases,before+1);
        QCOMPARE(owner.lastCheck().value("reason").toString(),QString("system-memory-pressure"));
        owner.stop();QVERIFY(!monitor.samplingActive());
    }
    void pressureReenableReconcilesCurrentState(){
        const QVariantMap fixed{{"memoryDetails",memory}};
        ResourceMonitor monitor(nullptr,[fixed](bool,bool,bool){return fixed;});
        QStringList releaseReasons;
        PerformancePolicy *active=nullptr;
        auto b=backend();
        const auto release=b.release;
        b.release=[&](bool privateDue,bool cleanDue){
            releaseReasons.append(active->lastCheck().value("reason").toString());
            return release(privateDue,cleanDue);
        };
        PerformancePolicy owner(nullptr,b);active=&owner;QVERIFY(owner.unlock("code"));
        QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        system={{"totalMb",16384.0},{"availableMb",79.0}};
        owner.start(&monitor);QTRY_COMPARE(releases,1);
        QObject busy;owner.setBusy(&busy,true);owner.request("system-memory-pressure",false);
        QVERIFY(owner.setAutoTrim(false));owner.setBusy(&busy,false);
        QCoreApplication::processEvents();QCOMPARE(releases,1);QVERIFY(monitor.sample().isEmpty());
        QVERIFY(owner.setAutoTrim(true));QTRY_COMPARE(releases,2);
        const QStringList expectedReasons{"system-memory-pressure","system-memory-pressure"};
        QCOMPARE(releaseReasons,expectedReasons);
        // A later idle sample may update lastCheck with Windows post-trim rearm.
        // Assert the release history rather than the mutable latest check.
        const int before=completed.count();monitor.refresh();
        QTRY_VERIFY(completed.count()>before);QCoreApplication::processEvents();
        QCOMPARE(releases,2);QCOMPARE(releaseReasons,expectedReasons);
        owner.stop();
    }
    void pressureDepartureCancelsDeferredOverride(){
        const QVariantMap fixed{{"memoryDetails",memory}};
        ResourceMonitor monitor(nullptr,[fixed](bool,bool,bool){return fixed;});
        PerformancePolicy owner(nullptr,backend());QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        owner.start(&monitor);QTRY_VERIFY(completed.count()>=1);QCoreApplication::processEvents();
        // Establish a recent attempt on both platforms before checking cancellation.
        owner.evaluate(memory,{},"system-memory-pressure",100000);
        const int before=releases;QObject busy;owner.setBusy(&busy,true);
        system={{"totalMb",16384.0},{"availableMb",79.0}};
        monitor.sampleCompleted(fixed);
        system={{"totalMb",16384.0},{"availableMb",5000.0}};
        monitor.sampleCompleted(fixed);owner.setBusy(&busy,false);
        QCoreApplication::processEvents();QCOMPARE(releases,before);
        owner.stop();
    }
    void stopCancelsQueuedWorkAndDoesNotRecreateMonitor(){
        auto *monitor=new ResourceMonitor(nullptr,[](bool,bool,bool){return QVariantMap{};});
        PerformancePolicy owner(nullptr,backend());owner.start(monitor);
        QObject busy;owner.setBusy(&busy,true);owner.request("page-settled");
        delete monitor;owner.stop();owner.setBusy(&busy,false);
        owner.request("resize-settled");QCoreApplication::processEvents();
        QCOMPARE(compactions,0);QCOMPARE(releases,0);QCOMPARE(samples,0);
    }
    void backgroundSamplingHasIndependentOwners(){
        ResourceMonitor monitor(nullptr,[](bool,bool,bool){return QVariantMap{};});QObject first,second;
        monitor.setBackgroundSampling(&first,true);monitor.setBackgroundSampling(&second,true);
        monitor.setBackgroundSampling(&first,false);QVERIFY(monitor.samplingActive());
        monitor.setBackgroundSampling(&second,false);QVERIFY(!monitor.samplingActive());
    }
    void titleMemoryMatchesKernelPrivateWorkingSetForTheSameProcess(){
#ifndef Q_OS_WIN
        QSKIP("Windows private working-set accounting");
#else
        const auto nativePrivateMiB=[] {
            PROCESS_MEMORY_COUNTERS_EX2 counters={};counters.cb=sizeof(counters);
            if(!GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),sizeof(counters)))return 0.0;
            return double(counters.PrivateWorkingSetSize)/1048576.0;
        };
        if(nativePrivateMiB()==0.0)QSKIP("Kernel does not expose the extended counter");
        ProcessStatsBackend backend;
        for(int sample=0;sample<3;++sample){
            const auto before=nativePrivateMiB();
            const auto measured=backend.sample(false,true,false).value("memory").toDouble();
            const auto after=nativePrivateMiB();
            qInfo()<<"title-private-working-set"<<GetCurrentProcessId()<<before<<measured<<after;
            QVERIFY(measured>=qMin(before,after)-0.25&&measured<=qMax(before,after)+0.25);
        }
#endif
    }
    void productHelpersAreCountedAndRetireWithTheirOwner(){
#ifndef Q_OS_WIN
        QSKIP("Windows product-helper accounting and job lifetime");
#else
        if(qEnvironmentVariableIsSet("FRAME_PRODUCT_HELPER_MEMORY_CHILD")){
            QByteArray resident(4*1024*1024,'x');for(qsizetype index=0;index<resident.size();index+=4096)resident[index]=char(index);
            QTest::qWait(10000);QVERIFY(!resident.isEmpty());return;
        }
        auto *child=new QProcess;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_PRODUCT_HELPER_MEMORY_CHILD","1");child->setProcessEnvironment(environment);
        QVERIFY(BackgroundProcess::prepareShellExtensions(*child));child->start(QCoreApplication::applicationFilePath(),{"productHelpersAreCountedAndRetireWithTheirOwner"});QVERIFY(child->waitForStarted(5000));
        const auto pid=child->processId();QTRY_VERIFY(BackgroundProcess::productHelperProcessIds().contains(pid));
        ProcessStatsBackend counters;QVariantMap sample;QTRY_VERIFY_WITH_TIMEOUT((sample=counters.sample(false,true,false)).value("memoryProxy").toDouble()>0.25,5000);
        const auto own=sample.value("memoryOwn").toDouble(),helper=sample.value("memoryProxy").toDouble();
        QVERIFY(qAbs(sample.value("memory").toDouble()-(own+helper))<0.01);
        BackgroundProcess::retire(*child,0);QVERIFY(!child->createProcessArgumentsModifier());QVERIFY(child->state()==QProcess::NotRunning||child->waitForFinished(1000));delete child;
        QTRY_VERIFY_WITH_TIMEOUT(!BackgroundProcess::productHelperProcessIds().contains(pid),5000);
        const auto process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,DWORD(pid));
        if(process){QVERIFY(WaitForSingleObject(process,5000)==WAIT_OBJECT_0);CloseHandle(process);}
#endif
    }
    void shellHelperRetirementOwnsOnlyIsolatedProcessGroups(){
#ifndef Q_OS_LINUX
        QSKIP("Linux process group lifecycle");
#else
        QProcess helper;
        QVERIFY(BackgroundProcess::prepareShellExtensions(helper));
        helper.start("/bin/sh",{"-c","sleep 60 & echo $!; wait"});
        QVERIFY(helper.waitForStarted(5000));
        QVERIFY(helper.waitForReadyRead(5000));
        bool parsed=false;const auto descendant=helper.readLine().trimmed().toLongLong(&parsed);
        QVERIFY(parsed);QVERIFY(descendant>0);
        const auto helperPid=helper.processId();
        QCOMPARE(::getpgid(pid_t(helperPid)),pid_t(helperPid));
        QCOMPARE(::getpgid(pid_t(descendant)),pid_t(helperPid));
        BackgroundProcess::retire(helper);
        QCOMPARE(helper.state(),QProcess::NotRunning);
        const auto terminated=[descendant]{
            QFile status(QString("/proc/%1/stat").arg(descendant));
            if(!status.open(QIODevice::ReadOnly))return true;
            const auto data=status.readAll();const auto end=data.lastIndexOf(')');
            return end>=0&&data.mid(end+2,1)=="Z";
        };
        QTRY_VERIFY_WITH_TIMEOUT(terminated(),5000);

        QProcess invocation;
        QVERIFY(BackgroundProcess::prepareShellExtensions(invocation,true));
        invocation.start("/bin/sh",{"-c","exec sleep 60"});
        QVERIFY(invocation.waitForStarted(5000));
        QVERIFY(::getpgid(pid_t(invocation.processId()))!=pid_t(invocation.processId()));
        BackgroundProcess::retire(invocation);
        QCOMPARE(invocation.state(),QProcess::NotRunning);
#endif
    }
    void shellHelperCanRetireDuringStartup(){
        for(int attempt=0;attempt<20;++attempt){
            QProcess helper;QVERIFY(BackgroundProcess::prepareShellExtensions(helper));
#ifdef Q_OS_WIN
            helper.start("cmd.exe",{"/d","/c","ping -n 60 127.0.0.1 >nul"});
#else
            helper.start("/bin/sleep",{"60"});
#endif
            BackgroundProcess::retire(helper,1000);
            QVERIFY2(helper.state()==QProcess::NotRunning,"A helper retired during startup must not survive its owner");
        }
    }
    void linuxReadSupervisorRetiresDescendants(){
#if !defined(Q_OS_LINUX) || !defined(SYS_pidfd_open) || !defined(SYS_pidfd_send_signal)
        QSKIP("Linux pidfd support is required for identity-safe test cleanup");
#else
        if(qEnvironmentVariableIsSet("FRAME_LINUX_SUPERVISOR_TEST")){
            char program[]="/bin/sh",option[]="-c",script[]="sleep 60 & echo $! > \"$FRAME_LINUX_SUPERVISOR_MARKER\"; read gate; exit";
            char *arguments[]{program,option,script,nullptr};
            _exit(LinuxShellSupervisor::run(program,arguments));
        }
        QTemporaryDir dir;QVERIFY(dir.isValid());
        for(bool cancel:{false,true}){
            const auto marker=dir.filePath(cancel?"cancel-pid":"finish-pid");
            QProcess helper;auto env=QProcessEnvironment::systemEnvironment();env.insert("FRAME_LINUX_SUPERVISOR_TEST","1");helper.setProcessEnvironment(env);
            env.insert("FRAME_LINUX_SUPERVISOR_MARKER",marker);helper.setProcessEnvironment(env);
            QVERIFY(BackgroundProcess::prepareShellExtensions(helper));helper.setProperty("linuxShellSupervisor",true);
            helper.start(QCoreApplication::applicationFilePath(),{"linuxReadSupervisorRetiresDescendants"});QVERIFY(helper.waitForStarted(5000));
            const auto cleanup=qScopeGuard([&]{if(helper.state()!=QProcess::NotRunning)BackgroundProcess::retire(helper,1000);});
            QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(marker).size()>0,5000);QFile markerFile(marker);QVERIFY(markerFile.open(QIODevice::ReadOnly));
            bool okay=false;const auto pid=markerFile.readAll().trimmed().toLongLong(&okay);QVERIFY(okay);QVERIFY(pid>0);
            QVERIFY(!BackgroundProcess::productHelperProcessIds().contains(pid));
            const int identity=int(::syscall(SYS_pidfd_open,pid_t(pid),0));QVERIFY(identity>=0);
            const auto close=qScopeGuard([&]{::syscall(SYS_pidfd_send_signal,identity,SIGKILL,nullptr,0);::close(identity);});
            if(cancel)BackgroundProcess::retire(helper,1000);
            else{QCOMPARE(helper.write("go\n"),qint64(3));QVERIFY(helper.waitForBytesWritten(5000));QVERIFY(helper.waitForFinished(5000));QCOMPARE(helper.exitCode(),0);}
            QCOMPARE(helper.state(),QProcess::NotRunning);
            pollfd observed{identity,POLLIN,0};QCOMPARE(::poll(&observed,1,5000),1);
        }
#endif
    }
    void linuxReadSupervisorRetiresAfterParentCrash(){
#if !defined(Q_OS_LINUX) || !defined(SYS_pidfd_open) || !defined(SYS_pidfd_send_signal)
        QSKIP("Linux pidfd support is required for identity-safe test cleanup");
#else
        if(qEnvironmentVariableIsSet("FRAME_LINUX_SUPERVISOR_CRASH_DRIVER")){
            const auto guardian=fork();if(guardian<0)_exit(125);
            if(guardian==0){char program[]="/bin/sh",option[]="-c",script[]="sleep 60 & echo $! > \"$FRAME_LINUX_SUPERVISOR_MARKER\"; read gate; exit";
                char *arguments[]{program,option,script,nullptr};_exit(LinuxShellSupervisor::run(program,arguments));}
            const auto ready=qEnvironmentVariable("FRAME_LINUX_SUPERVISOR_READY");
            for(int i=0;i<500 && !QFileInfo::exists(ready);++i)QThread::msleep(10);
            _exit(QFileInfo::exists(ready)?0:125);
        }
        QTemporaryDir dir;QVERIFY(dir.isValid());const auto marker=dir.filePath("child-pid"),ready=dir.filePath("ready");
        QProcess driver;auto env=QProcessEnvironment::systemEnvironment();env.insert("FRAME_LINUX_SUPERVISOR_CRASH_DRIVER","1");
        env.insert("FRAME_LINUX_SUPERVISOR_MARKER",marker);env.insert("FRAME_LINUX_SUPERVISOR_READY",ready);driver.setProcessEnvironment(env);
        driver.start(QCoreApplication::applicationFilePath(),{"linuxReadSupervisorRetiresAfterParentCrash"});QVERIFY(driver.waitForStarted(5000));
        const auto stopDriver=qScopeGuard([&]{if(driver.state()!=QProcess::NotRunning){driver.kill();driver.waitForFinished(1000);}});
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(marker).size()>0,5000);QFile file(marker);QVERIFY(file.open(QIODevice::ReadOnly));
        bool okay=false;const auto pid=file.readAll().trimmed().toLongLong(&okay);QVERIFY(okay);QVERIFY(pid>0);
        const int identity=int(::syscall(SYS_pidfd_open,pid_t(pid),0));QVERIFY(identity>=0);
        const auto close=qScopeGuard([&]{::syscall(SYS_pidfd_send_signal,identity,SIGKILL,nullptr,0);::close(identity);});
        QFile signal(ready);QVERIFY(signal.open(QIODevice::WriteOnly));signal.close();
        QVERIFY(driver.waitForFinished(5000));QCOMPARE(driver.exitCode(),0);
        pollfd observed{identity,POLLIN,0};QCOMPARE(::poll(&observed,1,5000),1);
#endif
    }
    void linuxReadSupervisorCanCancelDuringStartup(){
#ifndef Q_OS_LINUX
        QSKIP("Linux Shell supervisor lifecycle");
#else
        const auto executable=QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product));
        const QStringList arguments{QStringLiteral("--file-shell-read-supervisor"),QString::number(QCoreApplication::applicationPid())};
        for(int attempt=0;attempt<20;++attempt){
            QProcess helper;
            QVERIFY(BackgroundProcess::prepareShellExtensions(helper));helper.setProperty("linuxShellSupervisor",true);
            helper.start(executable,arguments);
            BackgroundProcess::retire(helper,1000);QCOMPARE(helper.state(),QProcess::NotRunning);
        }
        for(int attempt=0;attempt<20;++attempt){
            QProcess helper;
            QVERIFY(BackgroundProcess::prepareShellExtensions(helper));helper.setProperty("linuxShellSupervisor",true);
            helper.start(executable,arguments);
            BackgroundProcess::retire(helper,0);
            QTRY_COMPARE_WITH_TIMEOUT(helper.state(),QProcess::NotRunning,5000);
        }
        QProcess missing;QVERIFY(BackgroundProcess::prepareShellExtensions(missing));missing.setProperty("linuxShellSupervisor",true);
        missing.start("/nonexistent/crf-supervisor");QVERIFY(!missing.waitForStarted(1000));
        BackgroundProcess::retire(missing,0);QCOMPARE(missing.state(),QProcess::NotRunning);
#endif
    }
    void linuxSupervisorMemoryFixtureWorker(){if(qEnvironmentVariableIsSet("FRAME_LINUX_MEMORY_FIXTURE"))QTest::qWait(15000);}
    void linuxSupervisorWorkerMemoryIncludesOnlyProductProcesses(){
#ifndef Q_OS_LINUX
        QSKIP("Linux supervisor accounting");
#else
        if(qEnvironmentVariableIsSet("FRAME_LINUX_MEMORY_FIXTURE")){
            auto executable=QCoreApplication::applicationFilePath().toLocal8Bit();char selector[]="linuxSupervisorMemoryFixtureWorker";
            char *arguments[]{executable.data(),selector,nullptr};_exit(LinuxShellSupervisor::run(executable.constData(),arguments));
        }
        QProcess helper;QVERIFY(BackgroundProcess::prepareShellExtensions(helper));helper.setProperty("linuxShellSupervisor",true);
        auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_LINUX_MEMORY_FIXTURE","1");helper.setProcessEnvironment(environment);
        helper.start(QCoreApplication::applicationFilePath(),{"linuxSupervisorWorkerMemoryIncludesOnlyProductProcesses"});
        QVERIFY(helper.waitForStarted(5000));const auto cleanup=qScopeGuard([&]{BackgroundProcess::retire(helper,1000);});
        const auto supervisor=helper.processId();QList<qint64> ids;qint64 worker=0;
        const auto findWorker=[&]{
            ids=BackgroundProcess::productHelperProcessIds();if(!ids.contains(supervisor))return false;
            for(const auto pid:ids){if(pid==supervisor)continue;QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));if(!stat.open(QIODevice::ReadOnly))continue;
                const auto data=stat.readAll();const auto end=data.lastIndexOf(')');if(end<0)continue;const auto fields=data.mid(end+2).split(' ');
                if(fields.size()>1&&fields.at(1).toLongLong()==supervisor){worker=pid;return true;}}
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(findWorker(),5000);
        ProcessStatsBackend backend;
        const auto sampled=[&]{QSet<qint64> result;const auto details=backend.sample(false,true,false).value("memoryDetails").toMap().value("helpers").toMap().value("details").toList();
            for(const auto &item:details)result.insert(item.toMap().value("pid").toLongLong());return result.contains(supervisor)&&result.contains(worker);};
        QTRY_VERIFY_WITH_TIMEOUT(sampled(),5000);
#endif
    }
    void periodicSamplesReuseOneBoundedWorker(){
        std::atomic<int> generations{0};
        ResourceMonitor monitor(nullptr,[&](bool,bool,bool){
            thread_local const int generation=++generations;
            return QVariantMap{{"memory",42.},{"workerGeneration",generation}};
        });
        QObject consumer;QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        monitor.setConsumerActive(&consumer,true);QTRY_COMPARE(completed.count(),1);
        for(int sample=0;sample<12;++sample){
            QTest::qWait(10);const int previous=completed.count();monitor.refresh();QTRY_VERIFY(completed.count()>previous);
            QCOMPARE(monitor.sample().value("workerGeneration").toInt(),1);
        }
        QCOMPARE(generations.load(),1);monitor.setConsumerActive(&consumer,false);QVERIFY(!monitor.samplingActive());
    }
    void clearingInvalidatesInFlightResult(){
        QSemaphore entered,finish;
        ResourceMonitor monitor(nullptr,[&](bool,bool,bool){entered.release();finish.acquire();return QVariantMap{{"memory",42}};});
        // Always unblock the worker before monitor teardown, including assertion failure.
        struct Release {QSemaphore &gate;~Release(){gate.release();}} release{finish};
        QObject subscriber;QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        monitor.setBackgroundSampling(&subscriber,true);QVERIFY(entered.tryAcquire(1,3000));
        monitor.setBackgroundSampling(&subscriber,false);finish.release();
        QTest::qWait(30);QVERIFY(monitor.sample().isEmpty());QCOMPARE(completed.count(),0);
    }
    void emptyCompletionDoesNotTriggerSamplingLoop(){
        ResourceMonitor monitor(nullptr,[](bool,bool,bool){return QVariantMap{};});
        PerformancePolicy owner(nullptr,backend());QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        owner.start(&monitor);owner.request("page-settled");QTRY_VERIFY(completed.count()>=1);
        QTest::qWait(30);QVERIFY(completed.count()<=2);QCOMPARE(samples,0);QCOMPARE(releases,0);
        owner.stop();
    }
    void suppliedSystemStateOverridesCooldown(){
        PerformancePolicy owner(nullptr,backend());owner.evaluate(memory,{},"page-settled",100000);
        QCOMPARE(releases,1);
        owner.evaluate(memory,{{"totalCommitMb",16384.0},{"availableCommitMb",79.0}},"page-settled",100001);
        QCOMPARE(releases,2);
    }
    void pressurePoolsHaveIndependentEpisodes(){
        memory={{"ws_private",10.0},{"private",10.0},{"uss",10.0},{"private_clean",0.0}};
        const QVariantMap fixed{{"memoryDetails",memory}};
        ResourceMonitor monitor(nullptr,[fixed](bool,bool,bool){return fixed;});
        PerformancePolicy owner(nullptr,backend());QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        owner.start(&monitor);QTRY_VERIFY(completed.count()>=1);QCoreApplication::processEvents();
        QCOMPARE(releases,0);
        system={{"totalMb",16384.0},{"availableMb",79.0},{"totalCommitMb",16384.0},{"availableCommitMb",5000.0}};
        monitor.sampleCompleted(fixed);QTRY_COMPARE(releases,1);
        monitor.sampleCompleted(fixed);QCoreApplication::processEvents();QCOMPARE(releases,1);
        system["availableCommitMb"]=79.0;
        monitor.sampleCompleted(fixed);QTRY_COMPARE(releases,2);
        system["availableMb"]=5000.0;
        monitor.sampleCompleted(fixed);QCoreApplication::processEvents();QCOMPARE(releases,2);
        system["availableCommitMb"]=5000.0;monitor.sampleCompleted(fixed);
        system["availableMb"]=79.0;monitor.sampleCompleted(fixed);QTRY_COMPARE(releases,3);
        owner.stop();
    }
    void resizeCoalescesPressureIntoOneRelease(){
        PerformancePolicy owner(nullptr,backend());QObject busy;
        owner.setBusy(&busy,true);owner.request("system-memory-pressure",false);
        owner.request("resize-settled");owner.setBusy(&busy,false);
        QTRY_COMPARE(releases,1);QCoreApplication::processEvents();QCOMPARE(releases,1);
        QCOMPARE(compactions,1);
    }
    void repeatedProfileAssignmentDoesNotResetCooldown(){
        PerformancePolicy owner(nullptr,backend());QVERIFY(owner.unlock("code"));
        owner.evaluate(memory,{},"page-settled",100000);QCOMPARE(releases,1);
        QVERIFY(owner.setProfile("auto"));QCoreApplication::processEvents();QCOMPARE(releases,1);
    }
    void hiddenSettlementDoesNotStrandOrdinaryCleanup(){
        PerformancePolicy owner(nullptr,backend());QVERIFY(owner.unlock("code"));QVERIFY(owner.setAutoTrim(false));
        FramelessWindow window;owner.afterFrame(&window,"page-settled");
        QCoreApplication::processEvents();QCOMPARE(compactions,1);QCOMPARE(samples,0);QCOMPARE(releases,0);
    }
    void settlementBlocksAlreadyQueuedCleanup(){
        PerformancePolicy owner(nullptr,backend());QVERIFY(owner.unlock("code"));
        FramelessWindow window;
        // Mark logically visible without mapping a native window or producing a frame.
        window.setAttribute(Qt::WA_WState_Visible,true);
        owner.request("page-settled");owner.afterFrame(&window,"resize-settled");
        QCoreApplication::processEvents();QCOMPARE(compactions,0);QCOMPARE(releases,0);
        window.resourceSettlementReady();QTRY_COMPARE(compactions,1);QCOMPARE(releases,1);
        window.setAttribute(Qt::WA_WState_Visible,false);
    }
    void linuxBackendReportsNoopWithoutInventingRelease(){
#ifdef Q_OS_LINUX
        const auto result=NativeLifecycle::releaseHotMemory(false,false);
        QVERIFY(result.value("completed").toBool());QVERIFY(!result.value("released").toBool());
        QVERIFY(!result.value("failed").toBool());
#else
        QSKIP("Linux backend result semantics");
#endif
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(RuntimePolicyTest)
#include "runtime_policy_test.moc"
