#pragma once
namespace SystemPropertiesUiProbe {
inline void run(){
#ifndef Q_OS_WIN
    QSKIP("Windows native properties contract");
#else
    if(!qEnvironmentVariableIsSet("FRAME_ISOLATED_PROPERTIES_TEST"))QSKIP("Requires an explicitly isolated desktop");
    const auto desktopName=[](HDESK desktop){wchar_t name[256]{};DWORD size=0;if(!desktop||!GetUserObjectInformationW(desktop,UOI_NAME,name,sizeof(name),&size))return QString();return QString::fromWCharArray(name);};
    const auto current=desktopName(GetThreadDesktop(GetCurrentThreadId()));const auto input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);const auto inputName=desktopName(input);if(input)CloseDesktop(input);
    QVERIFY(!current.isEmpty());QVERIFY(!inputName.isEmpty());QVERIFY(current!=inputName);
    QTemporaryDir directory;QVERIFY(directory.isValid());const auto folder=directory.filePath("crf-properties-folder");QVERIFY(QDir().mkpath(folder));
    const auto first=directory.filePath("crf-properties-probe.txt"),second=directory.filePath("crf-properties-other.txt");
    for(const auto &path:{first,second}){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();}
    QWidget host;host.resize(900,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
    const QList<QStringList> selections{{first},{folder},{first,second}};
    for(const auto &selection:selections){
        FilePropertiesPage::open(&host,selection);auto *dialog=host.findChild<AppDialog *>();QVERIFY(dialog);
        auto *button=dialog->findChild<QAbstractButton *>("propertiesSystemButton");QVERIFY(button);button->click();
        HWND found=nullptr;const auto find=[&]{HWND result=nullptr;EnumWindows([](HWND window,LPARAM value)->BOOL{DWORD process=0;GetWindowThreadProcessId(window,&process);wchar_t cls[32]{};if(process!=GetCurrentProcessId()&&IsWindowVisible(window)&&GetClassNameW(window,cls,32)&&wcscmp(cls,L"#32770")==0){*reinterpret_cast<HWND *>(value)=window;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&result));return result;};
        QTRY_VERIFY_WITH_TIMEOUT((found=find())!=nullptr,10000);QVERIFY(PostMessageW(found,WM_CLOSE,0,0));QTRY_VERIFY_WITH_TIMEOUT(!IsWindow(found),5000);
        dialog->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QTRY_VERIFY(!host.findChild<AppDialog *>());
    }
#endif
}
}
