#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QAbstractButton>
#include <QScreen>
#include <QPointer>
#include <QLibrary>
#include <QTemporaryDir>
#include <QtCore/qscopeguard.h>
#include "runtime/desktop_shortcut_service.h"
#include "runtime/application_identity.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_share_properties.h"
#include "runtime/update/desktop_integration.h"
#include "ui/theme/application_branding.h"
#include "windowing/frameless_window.h"
#include "ui/controls/app_toast.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/text_input.h"
#include "ui/controls/check_box.h"
#include "ui/controls/option_select.h"
#include "ui/pages/file_properties_page.h"
#include "ui/controls/surface.h"
#include "ui/theme/theme.h"
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#include <propkey.h>
#include <propvarutil.h>
class NativeIdentityWrites final {
public:
    explicit NativeIdentityWrites(HWND window):m_window(window){
        SetPropW(window,L"FrameIdentityTestObserver",this);
        m_previous=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&dispatch)));
    }
    ~NativeIdentityWrites(){
        SetWindowLongPtrW(m_window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(m_previous));
        RemovePropW(m_window,L"FrameIdentityTestObserver");
    }
    int icons=0;
    bool observedFirstShow=false,identityBeforeFirstShow=false;
private:
    static LRESULT CALLBACK dispatch(HWND window,UINT message,WPARAM wparam,LPARAM lparam){
        auto *self=static_cast<NativeIdentityWrites *>(GetPropW(window,L"FrameIdentityTestObserver"));
        if(message==WM_SETICON)++self->icons;
        if(message==WM_WINDOWPOSCHANGING&&(reinterpret_cast<WINDOWPOS *>(lparam)->flags&SWP_SHOWWINDOW)&&!self->observedFirstShow){
            self->observedFirstShow=true;IPropertyStore *store=nullptr;
            if(SUCCEEDED(SHGetPropertyStoreForWindow(window,IID_PPV_ARGS(&store)))){
                PROPVARIANT identity{},icon{};store->GetValue(PKEY_AppUserModel_ID,&identity);store->GetValue(PKEY_AppUserModel_RelaunchIconResource,&icon);
                self->identityBeforeFirstShow=identity.vt==VT_LPWSTR&&identity.pwszVal&&ApplicationIdentity::taskbarId()==identity.pwszVal&&
                    icon.vt==VT_LPWSTR&&icon.pwszVal&&*icon.pwszVal&&SendMessageW(window,WM_GETICON,ICON_BIG,0)&&SendMessageW(window,WM_GETICON,ICON_SMALL,0);
                PropVariantClear(&identity);PropVariantClear(&icon);store->Release();
            }
        }
        return CallWindowProcW(self->m_previous,window,message,wparam,lparam);
    }
    HWND m_window;
    WNDPROC m_previous;
};
#elif defined(Q_OS_LINUX)
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#undef None
#endif

class DesktopShortcutTest final : public QObject {
    Q_OBJECT
    static bool write(const QString &path,const QByteArray &bytes){
        QFile file(path);return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size();
    }
    static QString target(QTemporaryDir &directory){
        const QString path=directory.filePath(QString::fromUtf16(u"application folder \u6d4b\u8bd5/CRoundedFrame"));
        QDir().mkpath(QFileInfo(path).absolutePath());
        if(!write(path,"native fixture"))return {};
        QFile::setPermissions(path,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner);
        return path;
    }
private slots:
    void sharingRejectsMalformedMutationsBeforeTouchingSystemState(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const QList<QVariantMap> invalid{{},{ {"shared",true},{"permission","full"} },
            { {"shared","false"},{"permission","read"},{"proof",QString(64,'0')} },
            { {"shared",true},{"permission","custom"},{"proof",QString(64,'0')} },
            { {"shared",false},{"permission","read"},{"proof","not-a-proof"} }};
        for(const auto &request:invalid){const auto result=FileShareProperties::update(directory.path(),request,false);QVERIFY(!result.value("ok").toBool());QCOMPARE(result.value("stage").toString(),QString("share-input"));}
#ifdef Q_OS_WIN
        const auto file=directory.filePath("ordinary.txt");QVERIFY(write(file,"text"));const auto result=FileShareProperties::inspect(file);QCOMPARE(result.value("stage").toString(),QString("share-not-folder"));
#endif
    }
    void folderPropertiesShowsActualShareStateOrExplicitUnavailable(){
#ifndef Q_OS_WIN
        QSKIP("Windows folder sharing properties");
#else
        QTemporaryDir directory;QWidget host;host.resize(900,650);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        FilePropertiesPage::open(&host,{directory.path()});QPointer<AppDialog> dialog=host.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
        QTRY_VERIFY_WITH_TIMEOUT(dialog->findChild<QWidget *>("propertiesShareControls"),15000);
        auto *enabled=qobject_cast<QCheckBox *>(dialog->findChild<QWidget *>("propertiesShareEnabled"));
        auto *permission=qobject_cast<QComboBox *>(dialog->findChild<QWidget *>("propertiesSharePermission"));QVERIFY(enabled&&permission);
        if(enabled->isEnabled()){QCOMPARE(permission->count(),2);QVERIFY(permission->findData("read")>=0);QVERIFY(permission->findData("full")>=0);QCOMPARE(permission->isVisible(),enabled->isChecked());}
        else QVERIFY(!enabled->toolTip().isEmpty());
        dialog->close();QTRY_VERIFY(dialog.isNull());
#endif
    }
    void cancellingShareServiceConfirmationLeavesSystemUnchanged(){
#ifndef Q_OS_WIN
        QSKIP("Windows service consent");
#else
        SC_HANDLE manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);QVERIFY(manager);const auto closeManager=qScopeGuard([&]{CloseServiceHandle(manager);});
        SC_HANDLE service=OpenServiceW(manager,L"LanmanServer",SERVICE_QUERY_STATUS);QVERIFY(service);const auto closeService=qScopeGuard([&]{CloseServiceHandle(service);});
        SERVICE_STATUS_PROCESS before{};DWORD bytes=0;QVERIFY(QueryServiceStatusEx(service,SC_STATUS_PROCESS_INFO,reinterpret_cast<BYTE *>(&before),sizeof(before),&bytes));
        if(before.dwCurrentState!=SERVICE_STOPPED)QSKIP("Requires an already stopped Server service");
        QTemporaryDir directory;QWidget host;host.resize(900,650);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        FilePropertiesPage::open(&host,{directory.path()});QPointer<AppDialog> dialog=host.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
        QTRY_VERIFY_WITH_TIMEOUT(dialog->findChild<QWidget *>("propertiesShareEnabled"),15000);
        auto *box=qobject_cast<QCheckBox *>(dialog->findChild<QWidget *>("propertiesShareEnabled"));QVERIFY(box);QVERIFY(box->isEnabled());QVERIFY(!box->isChecked());box->click();dialog->accept();
        QPointer<AppDialog> confirm;for(auto *candidate:host.findChildren<AppDialog *>("sharedDialogOverlay",Qt::FindDirectChildrenOnly))if(candidate!=dialog)confirm=candidate;
        QVERIFY(confirm);auto *cancel=confirm->findChild<QAbstractButton *>("dialogCancelButton");QVERIFY(cancel);cancel->click();
        QTRY_VERIFY(confirm.isNull());QVERIFY(dialog);QVERIFY(box->isEnabled());SERVICE_STATUS_PROCESS after{};
        QVERIFY(QueryServiceStatusEx(service,SC_STATUS_PROCESS_INFO,reinterpret_cast<BYTE *>(&after),sizeof(after),&bytes));QCOMPARE(after.dwCurrentState,before.dwCurrentState);
        dialog->close();QTRY_VERIFY(dialog.isNull());
#endif
    }
    void taskbarIdentityAndIconsExistBeforeTheFirstNativeShow(){
#ifndef Q_OS_WIN
        QSKIP("Windows first native taskbar publication");
#else
        for(bool systemChrome:{false,true}){
            const auto old=qgetenv("FRAMELESS_FORCE_SYSTEM_CHROME");qputenv("FRAMELESS_FORCE_SYSTEM_CHROME",systemChrome?"1":"0");
            const auto restore=qScopeGuard([&]{if(old.isNull())qunsetenv("FRAMELESS_FORCE_SYSTEM_CHROME");else qputenv("FRAMELESS_FORCE_SYSTEM_CHROME",old);});
            FramelessWindow host;host.resize(450,300);const auto handle=reinterpret_cast<HWND>(host.winId());
            QVERIFY(!IsWindowVisible(handle));NativeIdentityWrites writes(handle);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            QVERIFY(writes.observedFirstShow);QVERIFY(writes.identityBeforeFirstShow);
        }
#endif
    }
    void toastAvoidsScreenEdges(){
        QWidget host;
        host.setWindowFlags(Qt::FramelessWindowHint);
        const QRect screen=QGuiApplication::primaryScreen()->availableGeometry();
        host.resize(600,400);
        host.move(screen.center()-QPoint(300,200));
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppToast::show(&host,QStringLiteral("\u5171\u4eab\u63d0\u793a\u8fb9\u754c\u68c0\u67e5"));
        auto *surface=dynamic_cast<Surface *>(host.findChild<QWidget *>("sharedToastSurface"));
        QVERIFY(surface);
        const QList<QPoint> positions={QPoint(screen.left()-200,screen.top()),
            QPoint(screen.right()-200,screen.top()),
            QPoint(screen.left(),screen.bottom()-100),
            QPoint(screen.left(),screen.top()-300)};
        for(const auto &point:positions){
            host.move(point);
            QTRY_VERIFY(screen.contains(QRect(surface->mapToGlobal(QPoint()),surface->size())));
            QVERIFY(host.rect().contains(surface->geometry()));
            QVERIFY(!surface->isWindow());
        }
    }
    void windowRelaunchMetadataUsesPublicLauncher(){
#ifndef Q_OS_WIN
        QSKIP("Win32 taskbar relaunch metadata contract");
#else
        QTemporaryDir directory;const auto path=target(directory);
        const auto native=std::filesystem::u8path(path.toUtf8().constData()).make_preferred();
        ApplicationIdentity::setLauncher(native);
        const auto restore=qScopeGuard([]{ApplicationIdentity::setLauncher({});});
        for(int cycle=0;cycle<3;++cycle){
            FramelessWindow host;host.resize(400,260);host.show();
            QVERIFY(QTest::qWaitForWindowExposed(&host));
            const auto window=reinterpret_cast<HWND>(host.winId());
            QVERIFY(ApplicationIdentity::applyWindowsWindow(std::uintptr_t(window)));
            IPropertyStore *store=nullptr;QVERIFY(SUCCEEDED(SHGetPropertyStoreForWindow(window,IID_PPV_ARGS(&store))));
            const auto release=qScopeGuard([&]{store->Release();});
            const auto text=[&](REFPROPERTYKEY key){
                PROPVARIANT value{};const auto result=store->GetValue(key,&value);
                const std::wstring text=SUCCEEDED(result)&&value.vt==VT_LPWSTR&&value.pwszVal?value.pwszVal:L"";
                PropVariantClear(&value);return text;
            };
            QCOMPARE(text(PKEY_AppUserModel_RelaunchCommand),L"\""+native.wstring()+L"\"");
            QCOMPARE(text(PKEY_AppUserModel_RelaunchDisplayNameResource),std::wstring(L"CRoundedFrame"));
            QCOMPARE(text(PKEY_AppUserModel_ID),ApplicationIdentity::taskbarId());
            host.hide();host.show();
            QCOMPARE(text(PKEY_AppUserModel_RelaunchCommand),L"\""+native.wstring()+L"\"");
        }
#endif
    }
    void repeatedWindowIdentityDoesNotRewriteNativeIcons(){
#ifndef Q_OS_WIN
        QSKIP("Win32 identity mutation contract");
#else
        QVERIFY(LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101),IMAGE_ICON,16,16,LR_SHARED));
        FramelessWindow host;host.resize(400,260);host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto handle=reinterpret_cast<HWND>(host.winId());
        QVERIFY(ApplicationIdentity::applyWindowsWindow(std::uintptr_t(handle)));
        const auto big=SendMessageW(handle,WM_GETICON,ICON_BIG,0);
        const auto smallHandle=SendMessageW(handle,WM_GETICON,ICON_SMALL,0);
        QVERIFY(big);QVERIFY(smallHandle);NativeIdentityWrites writes(handle);
        for(int cycle=0;cycle<4;++cycle)
            QVERIFY(ApplicationIdentity::applyWindowsWindow(std::uintptr_t(handle)));
        QCOMPARE(writes.icons,0);
        // A genuinely lost native icon must still be repaired, not cached away.
        SendMessageW(handle,WM_SETICON,ICON_SMALL,0);writes.icons=0;
        QVERIFY(ApplicationIdentity::applyWindowsWindow(std::uintptr_t(handle)));
        QCOMPARE(writes.icons,1);
        QCOMPARE(SendMessageW(handle,WM_GETICON,ICON_BIG,0),big);
        QCOMPARE(SendMessageW(handle,WM_GETICON,ICON_SMALL,0),smallHandle);
        // A non-null system fallback is also wrong and must be replaced.
        SendMessageW(handle,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(LoadIconW(nullptr,IDI_APPLICATION)));writes.icons=0;
        QVERIFY(ApplicationIdentity::applyWindowsWindow(std::uintptr_t(handle)));
        QCOMPARE(writes.icons,1);QCOMPARE(SendMessageW(handle,WM_GETICON,ICON_BIG,0),big);
        ApplicationIdentity::clearWindowsWindow(std::uintptr_t(handle));writes.icons=0;
        QVERIFY(ApplicationIdentity::applyWindowsWindow(std::uintptr_t(handle)));
        QCOMPARE(writes.icons,2);
        const auto recreatedBig=SendMessageW(handle,WM_GETICON,ICON_BIG,0);
        const auto recreatedSmall=SendMessageW(handle,WM_GETICON,ICON_SMALL,0);
        QVERIFY(recreatedBig);QVERIFY(recreatedSmall);
        ICONINFO recreatedInfo{};
        QVERIFY(GetIconInfo(reinterpret_cast<HICON>(recreatedBig),&recreatedInfo));
        if(recreatedInfo.hbmColor)DeleteObject(recreatedInfo.hbmColor);
        if(recreatedInfo.hbmMask)DeleteObject(recreatedInfo.hbmMask);
        IPropertyStore *store=nullptr;
        QVERIFY(SUCCEEDED(SHGetPropertyStoreForWindow(handle,IID_PPV_ARGS(&store))));
        const auto release=qScopeGuard([&]{store->Release();});
        PROPVARIANT value{};QVERIFY(SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID,&value)));
        const auto clear=qScopeGuard([&]{PropVariantClear(&value);});
        QCOMPARE(value.vt,VARTYPE(VT_LPWSTR));QVERIFY(value.pwszVal);
        QCOMPARE(std::wstring(value.pwszVal),ApplicationIdentity::taskbarId());
#endif
    }
    void repeatedShellRestoreKeepsIdentityStable(){
#ifndef Q_OS_WIN
        QSKIP("Win32 shell restore identity contract");
#else
        for(bool maximized:{false,true}){
            FramelessWindow host;host.resize(400,260);host.show();
            QVERIFY(QTest::qWaitForWindowExposed(&host));
            if(maximized){host.showMaximized();QTRY_VERIFY(host.isMaximized());}
            const auto handle=reinterpret_cast<HWND>(host.winId());
            NativeIdentityWrites writes(handle);
            for(int cycle=0;cycle<4;++cycle){
                SendMessageW(handle,WM_SYSCOMMAND,SC_MINIMIZE,0);
                QTRY_VERIFY(IsIconic(handle));
                writes.icons=0;
                SendMessageW(handle,WM_SYSCOMMAND,SC_RESTORE,0);
                QTRY_VERIFY(!IsIconic(handle));
                QVERIFY(host.isVisible());QCOMPARE(bool(IsZoomed(handle)),maximized);
                QCOMPARE(writes.icons,0);
                QVERIFY(SendMessageW(handle,WM_GETICON,ICON_BIG,0));
                QVERIFY(SendMessageW(handle,WM_GETICON,ICON_SMALL,0));
            }
        }
#endif
    }
    void sharedWindowsKeepTheChosenApplicationIcon(){
        ApplicationBranding::initialize();
        QVERIFY(!QApplication::windowIcon().isNull());
        QCOMPARE(QGuiApplication::desktopFileName(),QString::fromStdString(ApplicationIdentity::desktopId()));
        FramelessWindow host;host.resize(400,260);host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        QVERIFY(!host.windowIcon().isNull());
        for(int size:{16,24,32,48,64,128,256,512})
            QVERIFY(!host.windowIcon().pixmap(size,size).isNull());
#ifdef Q_OS_WIN
        const auto handle=reinterpret_cast<HWND>(host.winId());
        QVERIFY(SendMessageW(handle,WM_GETICON,ICON_BIG,0)!=0);
        QVERIFY(SendMessageW(handle,WM_GETICON,ICON_SMALL,0)!=0);
#elif defined(Q_OS_LINUX)
        auto *display=XOpenDisplay(nullptr);QVERIFY(display);
        const auto close=qScopeGuard([&]{XCloseDisplay(display);});
        Atom type=0;int format=0;unsigned long count=0,remaining=0;unsigned char *bytes=nullptr;
        QCOMPARE(XGetWindowProperty(display,Window(host.winId()),XInternAtom(display,"_NET_WM_ICON",False),
            0,1024*1024,False,XA_CARDINAL,&type,&format,&count,&remaining,&bytes),Success);
        const auto free=qScopeGuard([&]{if(bytes)XFree(bytes);});
        QCOMPARE(type,Atom(XA_CARDINAL));QCOMPARE(format,32);QVERIFY(count>258);QCOMPARE(remaining,0UL);
        const auto *pixels=reinterpret_cast<const unsigned long *>(bytes);
        QVERIFY(pixels[0]>0&&pixels[1]>0);bool transparent=false,opaque=false;
        const auto end=std::min(count,2+pixels[0]*pixels[1]);
        for(unsigned long index=2;index<end;++index){
            transparent|=((pixels[index]>>24)&255)==0;opaque|=((pixels[index]>>24)&255)==255;
        }
        QVERIFY(transparent);QVERIFY(opaque);
#endif
        host.hide();host.show();QVERIFY(!host.windowIcon().isNull());
    }
    void linuxPackagedShortcutUsesItsOwnIcon(){
#ifndef Q_OS_LINUX
        QSKIP("Linux packaged desktop-entry icon path");
#else
        QTemporaryDir directory;const auto executable=target(directory);
        const auto icon=QFileInfo(executable).absolutePath()+"/runtime/branding/application.png";
        QVERIFY(QDir().mkpath(QFileInfo(icon).absolutePath()));QVERIFY(write(icon,"packaged icon"));
        const auto created=createApplicationDesktopShortcut(executable,directory.filePath("desktop"));
        QVERIFY(created.value("ok").toBool());QFile file(created.value("path").toString());
        QVERIFY(file.open(QIODevice::ReadOnly));QVERIFY(file.readAll().contains("Icon="+icon.toUtf8()+"\n"));
#endif
    }
    void linuxApplicationRegistrationSharesTheDesktopIdentity(){
#ifndef Q_OS_LINUX
        QSKIP("Linux application registry");
#else
        QTemporaryDir directory;const auto executable=target(directory);
        const auto location=directory.filePath("applications");
        const auto registered=registerApplicationDesktopIdentity(executable,location);
        QVERIFY(registered.value("ok").toBool());
        {QFile entry(registered.value("path").toString());QVERIFY(entry.open(QIODevice::ReadOnly));const auto bytes=entry.readAll();QVERIFY(bytes.contains(" %U\n"));QVERIFY(!bytes.contains("--browse"));QVERIFY(bytes.contains("MimeType=inode/directory;\n"));}
        QCOMPARE(QFileInfo(registered.value("path").toString()).fileName(),
            QString::fromStdString(ApplicationIdentity::desktopId())+".desktop");
        const auto repeated=registerApplicationDesktopIdentity(executable,location);
        QCOMPARE(repeated.value("status").toString(),QString("existing"));
        QVERIFY(write(registered.value("path").toString(),"[Desktop Entry]\nName=Foreign\n"));
        QVERIFY(!registerApplicationDesktopIdentity(executable,location).value("ok").toBool());
#endif
    }
    void linuxReferenceRepairPreservesForeignEntriesAndPermissions(){
#ifndef Q_OS_LINUX
        QSKIP("Imported Linux desktop repair contract");
#else
        QTemporaryDir directory;const auto root=directory.filePath("installed application");
        const auto home=directory.filePath("home"),config=home+"/.config",data=home+"/.local/share";
        const auto desktop=home+"/Localized Desktop",menu=data+"/applications";
        const auto icon=root+"/runtime/branding/application.png";
        for(const auto &folder:{QFileInfo(icon).absolutePath(),config,desktop,menu})QVERIFY(QDir().mkpath(folder));
        QVERIFY(write(icon,"icon"));QVERIFY(write(config+"/user-dirs.dirs","XDG_DESKTOP_DIR=\"$HOME/Localized Desktop\"\n"));
        const auto entry=QString("[Desktop Entry]\nName=CRoundedFrame\nExec=\"%1/CRoundedFrame\"\nIcon=old-icon\nTerminal=false\n").arg(root).toUtf8();
        const auto path=desktop+"/renamed.desktop";QVERIFY(write(path,entry));
        QVERIFY(write(menu+"/croundedframe.desktop",entry));
        const QByteArray foreign="[Desktop Entry]\nName=CRoundedFrame\nExec=/other/program\nIcon=foreign\n";
        QVERIFY(write(desktop+"/foreign.desktop",foreign));
        QVERIFY(QFile::setPermissions(path,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
        const auto permissions=QFileInfo(path).permissions();
        const auto native=[](const QString &value){return std::filesystem::u8path(value.toUtf8().constData());};
        const auto repaired=repairExistingLinuxDesktopEntries(native(root),native(home),native(config),native(data));
        QCOMPARE(repaired.matched,2);QCOMPARE(repaired.updated,2);QCOMPARE(repaired.failed,0);
        QFile own(path);QVERIFY(own.open(QIODevice::ReadOnly));const auto bytes=own.readAll();
        QVERIFY(bytes.contains("Icon="+icon.toUtf8()));QVERIFY(bytes.contains("Terminal=false"));
        QCOMPARE(QFileInfo(path).permissions(),permissions);
        QFile other(desktop+"/foreign.desktop");QVERIFY(other.open(QIODevice::ReadOnly));QCOMPARE(other.readAll(),foreign);
        const auto repeated=repairExistingLinuxDesktopEntries(native(root),native(home),native(config),native(data));
        QCOMPARE(repeated.updated,0);
#endif
    }
    void linuxSourceIdentityIsHiddenAndDoesNotReplaceTheInstalledEntry(){
#ifndef Q_OS_LINUX
        QSKIP("Linux source desktop identity");
#else
        QTemporaryDir directory;const auto executable=target(directory),location=directory.filePath("applications");
        const auto installed=registerApplicationDesktopIdentity(executable,location);
        QVERIFY(installed.value("ok").toBool());QFile original(installed.value("path").toString());
        QVERIFY(original.open(QIODevice::ReadOnly));const auto before=original.readAll();original.close();
        const auto previous=QGuiApplication::desktopFileName();
        const auto restore=qScopeGuard([&]{QGuiApplication::setDesktopFileName(previous);});
        ApplicationBranding::setDesktopIdentity(true);
        const auto source=registerApplicationDesktopIdentity(executable,location,true);
        QVERIFY2(source.value("ok").toBool(),qPrintable(source.value("error").toString()));
        QCOMPARE(QFileInfo(source.value("path").toString()).fileName(),QGuiApplication::desktopFileName()+".desktop");
        QVERIFY(source.value("path")!=installed.value("path"));
        QFile file(source.value("path").toString());QVERIFY(file.open(QIODevice::ReadOnly));
        const auto contents=file.readAll();QVERIFY(contents.contains("NoDisplay=true\n"));
        QVERIFY(contents.contains("application-256.png\n"));
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),before);
        QCOMPARE(registerApplicationDesktopIdentity(executable,location,true).value("status").toString(),QString("existing"));
        QLibrary gio("libgio-2.0.so.0");QVERIFY(gio.load());
        const auto load=reinterpret_cast<void *(*)(const char *)>(gio.resolve("g_desktop_app_info_new_from_filename"));
        const auto shown=reinterpret_cast<int (*)(void *)>(gio.resolve("g_app_info_should_show"));
        const auto icon=reinterpret_cast<void *(*)(void *)>(gio.resolve("g_app_info_get_icon"));
        const auto unref=reinterpret_cast<void (*)(void *)>(gio.resolve("g_object_unref"));
        QVERIFY(load&&shown&&icon&&unref);
        auto *entry=load(QFile::encodeName(source.value("path").toString()).constData());QVERIFY(entry);
        const auto release=qScopeGuard([&]{unref(entry);});
        QCOMPARE(shown(entry),0);QVERIFY(icon(entry));
#endif
    }
    void nativeApplicationRegistrationCreatesAnOwnedResolvableShortcut(){
        QTemporaryDir directory;const auto executable=target(directory);const auto applications=directory.filePath("applications");
        const auto first=registerApplicationDesktopIdentity(executable,applications,false);QVERIFY(first.value("ok").toBool());
        const auto path=first.value("path").toString();QVERIFY(!path.isEmpty());QVERIFY(QFileInfo::exists(path));
        const auto again=registerApplicationDesktopIdentity(executable,applications,false);QVERIFY(again.value("ok").toBool());QCOMPARE(again.value("path"),first.value("path"));
    }
    void createsAndRepeatsWithoutDuplicates(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto executable=target(directory);
        const auto desktop=directory.filePath("localized desktop");
        const auto first=createApplicationDesktopShortcut(executable,desktop);
        QVERIFY2(first.value("ok").toBool(),qPrintable(first.value("error").toString()));
        QCOMPARE(first.value("status").toString(),QString("created"));
        const auto path=first.value("path").toString();QVERIFY(QFileInfo::exists(path));
#ifdef Q_OS_WIN
        QVERIFY(QFileInfo(path).isShortcut());QVERIFY(!QFileInfo(path).isSymbolicLink());
#endif
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto before=file.readAll();file.close();
        const auto second=createApplicationDesktopShortcut(executable,desktop);
        QVERIFY(second.value("ok").toBool());QCOMPARE(second.value("status").toString(),QString("existing"));
        QCOMPARE(second.value("path"),first.value("path"));
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),before);
        QCOMPARE(QDir(desktop).entryList(QDir::Files|QDir::Hidden|QDir::NoDotAndDotDot).size(),1);
#ifdef Q_OS_LINUX
        QVERIFY(before.contains("Name=CRoundedFrame\n"));QVERIFY(before.contains("Terminal=false\n"));
        QVERIFY(!before.contains("Icon=application-x-executable\n"));
        QVERIFY(before.contains("application-256.png\n"));
        QVERIFY(before.contains("StartupWMClass=CRoundedFrame\n"));QVERIFY(QFileInfo(path).isExecutable());
#endif
    }
    void preservesForeignFilesAndDestinationDirectories(){
        QTemporaryDir directory;const auto executable=target(directory);const auto desktop=directory.filePath("desktop");
        QVERIFY(QDir().mkpath(desktop));
#ifdef Q_OS_WIN
        const auto path=QDir(desktop).filePath("CRoundedFrame.lnk");
#else
        const auto path=QDir(desktop).filePath("croundedframe.desktop");
#endif
        const QByteArray foreign="[Desktop Entry]\nName=Another application\nExec=/another/program\n";
        QVERIFY(write(path,foreign));
        auto result=createApplicationDesktopShortcut(executable,desktop);
        QVERIFY(!result.value("ok").toBool());QCOMPARE(result.value("status").toString(),QString("conflict"));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),foreign);file.close();
        QVERIFY(QFile::remove(path));QVERIFY(QDir().mkpath(path));
        result=createApplicationDesktopShortcut(executable,desktop);
        QVERIFY(!result.value("ok").toBool());QVERIFY(QFileInfo(path).isDir());
    }
    void windowsMigratesOwnedInnerRuntimeShortcut(){
#ifndef Q_OS_WIN
        QSKIP("Windows packaged shortcut migration");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto desktop=directory.filePath("desktop");
        const auto launcher=directory.filePath("CRoundedFrame.exe");const auto inner=directory.filePath("runtime/CRoundedFrame.exe");
        QVERIFY(QDir().mkpath(QFileInfo(inner).absolutePath()));QVERIFY(write(launcher,"launcher"));QVERIFY(write(inner,"runtime"));
        const auto old=createApplicationDesktopShortcut(inner,desktop);QVERIFY(old.value("ok").toBool());
        const auto migrated=createApplicationDesktopShortcut(launcher,desktop);QVERIFY(migrated.value("ok").toBool());
        QCOMPARE(migrated.value("status").toString(),QString("updated"));
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);IShellLinkW *link=nullptr;IPersistFile *persist=nullptr;
        QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
        QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));
        QVERIFY(SUCCEEDED(persist->Load(reinterpret_cast<LPCOLESTR>(migrated.value("path").toString().utf16()),STGM_READ)));
        wchar_t stored[32768]={};QVERIFY(SUCCEEDED(link->GetPath(stored,32768,nullptr,SLGP_RAWPATH)));
        QCOMPARE(QDir::cleanPath(QString::fromWCharArray(stored)).toLower(),QDir::cleanPath(launcher).toLower());
        persist->Release();link->Release();if(SUCCEEDED(initialized))CoUninitialize();
#endif
    }
    void windowsMigratesIdentityOwnedRelocatedLauncher(){
#ifndef Q_OS_WIN
        QSKIP("Windows packaged shortcut relocation");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto desktop=directory.filePath("desktop");
        const auto previous=directory.filePath("old-package/CRoundedFrame.exe");
        const auto current=directory.filePath("new-package/CRoundedFrame.exe");
        QVERIFY(QDir().mkpath(QFileInfo(previous).absolutePath()));QVERIFY(QDir().mkpath(QFileInfo(current).absolutePath()));
        QVERIFY(write(previous,"old launcher"));QVERIFY(write(current,"current launcher"));
        const auto old=createApplicationDesktopShortcut(previous,desktop);QVERIFY(old.value("ok").toBool());
        const auto retained=createApplicationDesktopShortcut(current,desktop);QVERIFY(!retained.value("ok").toBool());
        QCOMPARE(retained.value("status").toString(),QString("conflict"));
        QVERIFY(QFile::remove(previous));
        const auto migrated=createApplicationDesktopShortcut(current,desktop);QVERIFY2(migrated.value("ok").toBool(),qPrintable(migrated.value("error").toString()));
        QCOMPARE(migrated.value("status").toString(),QString("updated"));
        IShellLinkW *link=nullptr;IPersistFile *persist=nullptr;
        QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
        QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));
        QVERIFY(SUCCEEDED(persist->Load(reinterpret_cast<LPCOLESTR>(migrated.value("path").toString().utf16()),STGM_READ)));
        wchar_t stored[32768]={};QVERIFY(SUCCEEDED(link->GetPath(stored,32768,nullptr,SLGP_RAWPATH)));
        QCOMPARE(QDir::cleanPath(QString::fromWCharArray(stored)).toCaseFolded(),QDir::cleanPath(current).toCaseFolded());
        persist->Release();link->Release();
#endif
    }
    void rejectsInvalidLaunchersAndUnwritableLocations(){
        QTemporaryDir directory;const auto desktop=directory.filePath("desktop");
        QVERIFY(!createApplicationDesktopShortcut(directory.filePath("missing"),desktop).value("ok").toBool());
        QVERIFY(!QFileInfo::exists(desktop));
        const auto executable=target(directory);const auto blocked=directory.filePath("not-a-directory");
        QVERIFY(write(blocked,"preserve"));
        QVERIFY(!createApplicationDesktopShortcut(executable,blocked+"/desktop").value("ok").toBool());
        QVERIFY(!createApplicationDesktopShortcut(executable+"\n",desktop).value("ok").toBool());
    }
    void linuxRepairsOwnedEntriesAndPreservesLinks(){
#ifndef Q_OS_LINUX
        QSKIP("Linux desktop-entry ownership and permissions");
#else
        QTemporaryDir directory;const auto executable=target(directory);const auto desktop=directory.filePath("desktop");
        const auto first=createApplicationDesktopShortcut(executable,desktop);QVERIFY(first.value("ok").toBool());
        const auto path=first.value("path").toString();
        QVERIFY(QFile::setPermissions(path,QFile::ReadOwner|QFile::WriteOwner));
        auto result=createApplicationDesktopShortcut(executable,desktop);
        QCOMPARE(result.value("status").toString(),QString("updated"));QVERIFY(QFileInfo(path).isExecutable());
        QVERIFY(write(path,"[Desktop Entry]\nName=CRoundedFrame\nExec=/old/location\n"));
        result=createApplicationDesktopShortcut(executable,desktop);QVERIFY(result.value("ok").toBool());
        QCOMPARE(result.value("status").toString(),QString("updated"));
        QVERIFY(QFile::remove(path));const auto victim=directory.filePath("foreign");QVERIFY(write(victim,"preserve"));
        QVERIFY(QFile::link(victim,path));
        QVERIFY(!createApplicationDesktopShortcut(executable,desktop).value("ok").toBool());
        QFile file(victim);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),QByteArray("preserve"));
#endif
    }
    void linuxLaunchesNativeTargetWithQuotedPaths_data(){
        QTest::addColumn<QString>("name");
        QTest::newRow("spaces-unicode")<<QString::fromUtf16(u"native application \u6d4b\u8bd5");
        QTest::newRow("field-codes")<<QString("native %f");
        QTest::newRow("dollar")<<QString("native $HOME");
        QTest::newRow("backticks")<<QString("native `value`");
        QTest::newRow("backslashes-quotes")<<QString("native \\ folder \"quoted\"");
    }
    void linuxLaunchesNativeTargetWithQuotedPaths(){
#ifndef Q_OS_LINUX
        QSKIP("Linux desktop-entry Exec parsing");
#else
        QFETCH(QString,name);QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto executable=directory.filePath(name);
        QVERIFY(QFile::copy(QDir(QCoreApplication::applicationDirPath()).filePath("DesktopLaunchProbe"),executable));
        QVERIFY(QFile::setPermissions(executable,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
        const auto result=createApplicationDesktopShortcut(executable,directory.filePath("desktop"));
        QVERIFY2(result.value("ok").toBool(),qPrintable(result.value("error").toString()));
        const auto marker=directory.filePath("launched.txt");
        const auto previous=qgetenv("FRAME_SHORTCUT_PROBE_OUTPUT");
        qputenv("FRAME_SHORTCUT_PROBE_OUTPUT",marker.toUtf8());
        const auto restore=qScopeGuard([&]{
            if(previous.isNull())qunsetenv("FRAME_SHORTCUT_PROBE_OUTPUT");else qputenv("FRAME_SHORTCUT_PROBE_OUTPUT",previous);
        });
        // The desktop's GIO library is installed, but its optional CLI is not.
        QLibrary gio("libgio-2.0.so.0");QVERIFY2(gio.load(),qPrintable(gio.errorString()));
        struct Error {unsigned int domain;int code;char *message;};
        const auto create=reinterpret_cast<void *(*)(const char *)>(gio.resolve("g_desktop_app_info_new_from_filename"));
        const auto launch=reinterpret_cast<int (*)(void *,void *,void *,Error **)>(gio.resolve("g_app_info_launch"));
        const auto unref=reinterpret_cast<void (*)(void *)>(gio.resolve("g_object_unref"));
        const auto freeError=reinterpret_cast<void (*)(Error *)>(gio.resolve("g_error_free"));
        QVERIFY(create&&launch&&unref&&freeError);
        void *entry=create(QFile::encodeName(result.value("path").toString()).constData());QVERIFY(entry);
        Error *error=nullptr;const bool launched=launch(entry,nullptr,nullptr,&error);
        const QByteArray message=error?QByteArray(error->message):QByteArray();
        if(error)freeError(error);unref(entry);
        QVERIFY2(launched,message.constData());
        const auto receipt=[&]{QFile file(marker);return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();};
        QTRY_COMPARE(receipt(),executable.toUtf8());
#endif
    }
    void windowsLinkUsesNativeExecutableWithoutArguments(){
#ifndef Q_OS_WIN
        QSKIP("Windows native shell-link properties");
#else
        QTemporaryDir directory;const auto executable=target(directory);
        const auto first=createApplicationDesktopShortcut(executable,directory.filePath("desktop"));QVERIFY(first.value("ok").toBool());
        const HRESULT initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        QVERIFY(SUCCEEDED(initialized)||initialized==RPC_E_CHANGED_MODE);
        IShellLinkW *link=nullptr;QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
        IPersistFile *persist=nullptr;QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));
        const auto path=first.value("path").toString();
        QVERIFY(SUCCEEDED(persist->Load(reinterpret_cast<LPCOLESTR>(path.utf16()),STGM_READ)));
        wchar_t stored[32768]={},arguments[32768]={},working[32768]={};
        QVERIFY(SUCCEEDED(link->GetPath(stored,32768,nullptr,SLGP_RAWPATH)));
        QVERIFY(SUCCEEDED(link->GetArguments(arguments,32768)));
        QVERIFY(SUCCEEDED(link->GetWorkingDirectory(working,32768)));
        QCOMPARE(QDir::cleanPath(QString::fromWCharArray(stored)).toLower(),executable.toLower());
        QVERIFY(QString::fromWCharArray(arguments).isEmpty());
        QCOMPARE(QDir::cleanPath(QString::fromWCharArray(working)).toLower(),QFileInfo(executable).absolutePath().toLower());
        QVERIFY(ApplicationIdentity::matchesWindowsShortcut(link,std::filesystem::path(executable.toStdWString())));
        persist->Release();link->Release();if(SUCCEEDED(initialized))CoUninitialize();
#endif
    }
    void windowsShellReadsRealShortcutIconAndLaunchesItsTarget(){
#ifndef Q_OS_WIN
        QSKIP("Windows shell link execution and icon extraction");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto app=QDir(QCoreApplication::applicationDirPath()).filePath("CRoundedFrame.exe");QVERIFY(QFileInfo::exists(app));
        const auto branded=createApplicationDesktopShortcut(app,directory.filePath("branded"));QVERIFY(branded.value("ok").toBool());
        SHFILEINFOW fileIcon{},linkIcon{};
        QVERIFY(SHGetFileInfoW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(app).utf16()),0,&fileIcon,sizeof(fileIcon),SHGFI_ICON|SHGFI_LARGEICON));
        const auto iconGuard=qScopeGuard([&]{if(fileIcon.hIcon)DestroyIcon(fileIcon.hIcon);if(linkIcon.hIcon)DestroyIcon(linkIcon.hIcon);});
        const auto linkPath=QDir::toNativeSeparators(branded.value("path").toString());
        QVERIFY(SHGetFileInfoW(reinterpret_cast<LPCWSTR>(linkPath.utf16()),0,&linkIcon,sizeof(linkIcon),SHGFI_ICON|SHGFI_LARGEICON));
        QVERIFY(fileIcon.hIcon&&linkIcon.hIcon);const auto expected=QImage::fromHICON(fileIcon.hIcon);const auto actual=QImage::fromHICON(linkIcon.hIcon);
        QVERIFY(!expected.isNull());QCOMPARE(actual.size(),expected.size());
        // Explorer adds its shortcut arrow in the lower-left corner.
        const QRect artwork(expected.width()/2,0,expected.width()-expected.width()/2,expected.height());
        QCOMPARE(actual.copy(artwork),expected.copy(artwork));
        const auto probe=QDir(QCoreApplication::applicationDirPath()).filePath("DesktopLaunchProbe.exe");QVERIFY(QFileInfo::exists(probe));
        const auto launch=createApplicationDesktopShortcut(probe,directory.filePath("launch"));QVERIFY(launch.value("ok").toBool());
        const auto marker=directory.filePath("launched.txt");const auto old=qgetenv("FRAME_SHORTCUT_PROBE_OUTPUT");qputenv("FRAME_SHORTCUT_PROBE_OUTPUT",marker.toUtf8());
        const auto restore=qScopeGuard([&]{if(old.isNull())qunsetenv("FRAME_SHORTCUT_PROBE_OUTPUT");else qputenv("FRAME_SHORTCUT_PROBE_OUTPUT",old);});
        const auto launchPath=QDir::toNativeSeparators(launch.value("path").toString());SHELLEXECUTEINFOW execute{};execute.cbSize=sizeof(execute);
        execute.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;execute.lpFile=reinterpret_cast<LPCWSTR>(launchPath.utf16());execute.nShow=SW_HIDE;
        QVERIFY(ShellExecuteExW(&execute));if(execute.hProcess)CloseHandle(execute.hProcess);
        const auto receipt=[&]{QFile file(marker);return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();};
        QTRY_COMPARE(receipt(),probe.toUtf8());
#endif
    }
    void windowsShortcutPropertiesPreserveFieldsAndRejectStaleEdits(){
#ifndef Q_OS_WIN
        QSKIP("Windows ShellLink property editing");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto executable=QDir(QCoreApplication::applicationDirPath()).filePath("DesktopLaunchProbe.exe");
        const auto created=createApplicationDesktopShortcut(executable,directory.path());QVERIFY(created.value("ok").toBool());
        const auto path=created.value("path").toString();QVariantMap value;bool done=false;
        FileShellCommands::shortcutProperties(path,{},this,[&](QVariantMap result){value=result;done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);
        QVERIFY2(value.value("ok").toBool(),qPrintable(value.value("stage").toString()));QCOMPARE(QDir::cleanPath(value.value("target").toString()).toCaseFolded(),QDir::cleanPath(executable).toCaseFolded());
        const auto proof=value.value("proof");QVariantMap change{{"proof",proof},{"target",executable},
            {"working",directory.path()},{"arguments",QStringLiteral("--example \"two words\"")}};
        done=false;FileShellCommands::shortcutProperties(path,change,this,[&](QVariantMap result){value=result;done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);
        QVERIFY2(value.value("ok").toBool(),qPrintable(value.value("stage").toString()+":"+value.value("code").toString()));
        done=false;FileShellCommands::shortcutProperties(path,{},this,[&](QVariantMap result){value=result;done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);
        QVERIFY(value.value("ok").toBool());QCOMPARE(QDir::cleanPath(value.value("working").toString()).toCaseFolded(),QDir::cleanPath(directory.path()).toCaseFolded());
        QCOMPARE(value.value("arguments").toString(),QStringLiteral("--example \"two words\""));
        done=false;FileShellCommands::shortcutProperties(path,change,this,[&](QVariantMap result){value=result;done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);
        QVERIFY(!value.value("ok").toBool());QCOMPARE(value.value("stage").toString(),QString("shortcut-changed"));
#endif
    }
    void windowsShortcutEditPreservesVirtualTarget(){
#ifndef Q_OS_WIN
        QSKIP("Windows ShellLink virtual target");
#else
        const auto init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(init)||init==RPC_E_CHANGED_MODE);
        const auto uninitialize=qScopeGuard([&]{if(SUCCEEDED(init))CoUninitialize();});
        PIDLIST_ABSOLUTE target=nullptr;QVERIFY(SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_ComputerFolder,0,nullptr,&target)));QVERIFY(target);
        const auto releaseTarget=qScopeGuard([&]{CoTaskMemFree(target);});QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto path=directory.filePath("virtual.lnk");const auto native=QDir::toNativeSeparators(path);
        IShellLinkW *link=nullptr;QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
        QVERIFY(SUCCEEDED(link->SetIDList(target)));IPersistFile *persist=nullptr;QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));
        QVERIFY(SUCCEEDED(persist->Save(reinterpret_cast<LPCOLESTR>(native.utf16()),TRUE)));persist->Release();link->Release();
        QVariantMap result;bool done=false;FileShellCommands::shortcutProperties(path,{},this,[&](QVariantMap value){result=value;done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);
        QVERIFY2(result.value("ok").toBool(),qPrintable(result.value("stage").toString()+":"+result.value("code").toString()));QVERIFY(result.value("target").toString().isEmpty());
        QVariantMap change{{"proof",result.value("proof")},{"target",result.value("target")},{"working",directory.path()},{"arguments","--test"}};
        done=false;FileShellCommands::shortcutProperties(path,change,this,[&](QVariantMap value){result=value;done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);
        QVERIFY2(result.value("ok").toBool(),qPrintable(result.value("stage").toString()));
        QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
        QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));QVERIFY(SUCCEEDED(persist->Load(reinterpret_cast<LPCOLESTR>(native.utf16()),STGM_READ)));
        PIDLIST_ABSOLUTE restored=nullptr;QVERIFY(SUCCEEDED(link->GetIDList(&restored)));QVERIFY(restored&&ILIsEqual(target,restored));
        CoTaskMemFree(restored);persist->Release();link->Release();
#endif
    }
    void windowsShortcutPropertyDialogEditsItsRealLink(){
#ifndef Q_OS_WIN
        QSKIP("Windows ShellLink property editing");
#else
        QTemporaryDir directory;QVERIFY(QDir().mkpath(directory.filePath("path with spaces")));
        const auto executable=directory.filePath("path with spaces/DesktopLaunchProbe.exe");
        QVERIFY(QFile::copy(QDir(QCoreApplication::applicationDirPath()).filePath("DesktopLaunchProbe.exe"),executable));
        const auto created=createApplicationDesktopShortcut(executable,directory.path());QVERIFY(created.value("ok").toBool());
        QVariantMap original;bool initialReady=false;FileShellCommands::shortcutProperties(created.value("path").toString(),{},this,[&](QVariantMap value){original=value;initialReady=true;});QTRY_VERIFY_WITH_TIMEOUT(initialReady,15000);QVERIFY(original.value("ok").toBool());
        QVariantMap initialChange{{"target",executable},{"working",directory.path()},{"arguments","--existing \"two words\""},{"proof",original.value("proof")}};
        initialReady=false;FileShellCommands::shortcutProperties(created.value("path").toString(),initialChange,this,[&](QVariantMap value){original=value;initialReady=true;});QTRY_VERIFY_WITH_TIMEOUT(initialReady,15000);QVERIFY(original.value("ok").toBool());
        QWidget host;host.resize(900,650);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        FilePropertiesPage::open(&host,{created.value("path").toString()});QPointer<AppDialog> dialog=host.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
        auto *target=dynamic_cast<TextInput *>(dialog->findChild<QWidget *>("propertiesShortcutTarget"));auto *working=dynamic_cast<TextInput *>(dialog->findChild<QWidget *>("propertiesShortcutWorking"));
        auto *location=dialog->findChild<QAbstractButton *>("propertiesOpenTargetLocation");
        auto *accept=dialog->findChild<QAbstractButton *>("dialogAcceptButton");QVERIFY(target&&working&&location&&accept);QVERIFY(!dialog->findChild<QWidget *>("propertiesShortcutArguments"));
        QTRY_VERIFY_WITH_TIMEOUT(target->isEnabled()&&location->isEnabled(),15000);QCOMPARE(target->text(),QString('"'+QDir::toNativeSeparators(executable)+'"'+" --existing \"two words\""));
        QVERIFY(location->geometry().right()<accept->geometry().left());target->setText(target->text()+" --from-properties");working->setText(directory.path());dialog->accept();
        QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(),15000);QVariantMap result;bool ready=false;
        FileShellCommands::shortcutProperties(created.value("path").toString(),{},this,[&](QVariantMap value){result=value;ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        QVERIFY(result.value("ok").toBool());QCOMPARE(QDir::fromNativeSeparators(result.value("target").toString()),QDir::fromNativeSeparators(executable));QCOMPARE(result.value("arguments").toString(),QString("--existing \"two words\" --from-properties"));
#endif
    }
    void toastReusesSurfaceAndHasBoundedLifetime(){
        QWidget host;host.resize(520,300);host.show();
        const bool dark=Theme::dark;
        for(bool night:{false,true}){
            Theme::setDark(night);AppToast::show(&host,"\u64cd\u4f5c\u5b8c\u6210");
            auto *surface=dynamic_cast<Surface *>(host.findChild<QWidget *>("sharedToastSurface"));QVERIFY(surface);
            QVERIFY(!surface->isWindow());
            QVERIFY(host.findChild<QLabel *>("sharedToastText")->textInteractionFlags()&Qt::TextSelectableByMouse);
            QVERIFY(host.rect().contains(surface->geometry()));
            QPointer<QWidget> previous=surface;
            AppToast::show(&host,"\u91cd\u590d\u64cd\u4f5c");QVERIFY(previous);
            QCOMPARE(host.findChildren<QObject *>("sharedCommandToast").size(),2);
            for(auto *first:host.findChildren<QWidget *>("sharedToastSurface"))
                for(auto *second:host.findChildren<QWidget *>("sharedToastSurface"))
                    if(first!=second)QVERIFY(!first->geometry().intersects(second->geometry()));
        }
        Theme::setDark(dark);
        QPointer<QWidget> surface=host.findChild<QWidget *>("sharedToastSurface");
        QTRY_VERIFY_WITH_TIMEOUT(surface.isNull(),Theme::toastDurationMs+1500);
        QTRY_VERIFY(host.findChildren<QObject *>("sharedCommandToast").isEmpty());
        auto *shortLived=new QWidget;shortLived->resize(400,200);AppToast::show(shortLived,"\u4e34\u65f6\u7a97\u53e3");
        QPointer<QWidget> child=shortLived->findChild<QWidget *>("sharedToastSurface");
        delete shortLived;QVERIFY(child.isNull());
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(DesktopShortcutTest)
#include "desktop_shortcut_test.moc"
