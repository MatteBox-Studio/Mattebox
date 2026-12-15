#include <QtTest>
#include <QFile>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QRegularExpression>
#include <QProcess>
#include <QScreen>
#include "runtime/update/launcher_progress.h"
#include "runtime/update/launcher_theme.h"
#include "runtime/update/process_barrier.h"
#include <thread>
#include <cstdio>
#ifndef Q_OS_WIN
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/Xatom.h>
#ifdef None
#undef None
#endif
#endif

namespace fs=std::filesystem;
class LauncherUiTest final : public QObject {
    Q_OBJECT
    fs::path native(const QString &value){return fs::u8path(value.toUtf8().constData());}
private slots:
    void nativeFailureMessagesAreChineseAndDescribeFailure(){
        for(const auto &error:{"Another process still maps this runtime","Update parent did not exit","Installation is busy","Invalid signature","Unknown native failure"}){
            const auto message=QString::fromStdWString(NativeUpdate::launcherFailureText(error));
            QVERIFY(message.startsWith(QString::fromUtf16(u"\u66f4\u65b0\u672a\u5b8c\u6210")));
            QVERIFY(!message.contains(QRegularExpression("[A-Za-z]")));
        }
    }
    void parentExitBarrierKeepsTheNativeEventQueueResponsive(){
        QProcess child;child.start(QCoreApplication::applicationFilePath(),{"--launcher-ui-child"});
        QVERIFY(child.waitForStarted(5000));
        while(!child.canReadLine())QVERIFY(child.waitForReadyRead(5000));
        QCOMPARE(child.readLine().trimmed(),QByteArray("READY"));std::string error;
        const auto birth=NativeUpdate::processBirth(std::uint64_t(child.processId()),&error);
        QVERIFY2(!birth.empty(),error.c_str());LauncherProgressWindow window(L"Owned barrier test");
        QVERIFY(window.nativeWindowId());window.pumpMessages();window.notifyActivity();
        int dispatched=0;
        QVERIFY2(NativeUpdate::waitForOwnedProcess(std::uint64_t(child.processId()),birth,
            native(QCoreApplication::applicationFilePath()),5000,&error,[&](int timeout,int descriptor){
                if(!dispatched++){child.write("exit\n");child.waitForBytesWritten(5000);}
                window.waitForActivity(timeout,descriptor);
            }),error.c_str());
        QVERIFY(dispatched>0);QVERIFY(dispatched<10);
        QVERIFY(child.state()==QProcess::NotRunning||child.waitForFinished(5000));
        QCOMPARE(child.exitCode(),0);
    }
    void committedThemeRoundTripsAndMalformedDataFallsBack(){
        QTemporaryDir root;NativeUpdate::LauncherTheme chosen;chosen.background={24,28,31};chosen.accent={32,155,199};
        std::string error;QVERIFY2(NativeUpdate::saveLauncherTheme(native(root.path()),chosen,&error),error.c_str());
        NativeUpdate::configureLauncherTheme(native(root.path()));
        QCOMPARE(int(NativeUpdate::launcherTheme().background.red),24);
        QCOMPARE(int(NativeUpdate::launcherTheme().accent.green),155);
        QFile file(root.filePath("config/runtime/updates/launcher-theme"));QVERIFY(file.open(QIODevice::ReadOnly));
        const auto original=file.readAll();file.close();const auto modified=QFileInfo(file).lastModified();
        QVERIFY(NativeUpdate::saveLauncherTheme(native(root.path()),chosen,&error));
        QCOMPARE(QFileInfo(file).lastModified(),modified);
        QVERIFY(file.open(QIODevice::WriteOnly));file.write("1\n999 0 0\n");file.close();
        NativeUpdate::configureLauncherTheme(native(root.path()));
        QCOMPARE(int(NativeUpdate::launcherTheme().background.red),252);
        chosen.font="bad:injected=value";QVERIFY(!NativeUpdate::saveLauncherTheme(native(root.path()),chosen,&error));
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),QByteArray("1\n999 0 0\n"));
        QVERIFY(!original.isEmpty());
    }
    void progressRepaintRetainsTheNativeWindowPosition(){
#ifdef Q_OS_WIN
        LauncherProgressWindow window(L"Owned move completion");
        const auto hwnd=window.nativeHandle();QVERIFY(hwnd);
        RECT initial{};QVERIFY(GetWindowRect(hwnd,&initial));
        const auto move=[&](int x,int y){return SetWindowPos(hwnd,nullptr,x,y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);};
        QVERIFY(move(initial.left+90,initial.top+70));
        window.setProgress(100);
        window.setStatus(L"Owned move completion");
        RECT final{};QVERIFY(GetWindowRect(hwnd,&final));
        QCOMPARE(final.left,initial.left+90);QCOMPARE(final.top,initial.top+70);
        QVERIFY(IsWindowVisible(hwnd));
#else
        QSKIP("Windows native modal completion");
#endif
    }
    void nativeWindowHandlesChoicesWakeupsAndReleasesResources_data(){
        QTest::addColumn<bool>("night");QTest::newRow("day")<<false;QTest::newRow("night")<<true;
    }
    void nativeWindowHandlesChoicesWakeupsAndReleasesResources(){
        QFETCH(bool,night);QTemporaryDir root;NativeUpdate::LauncherTheme style;
        if(night){style.background={24,28,31};style.text={238,238,238};style.muted={190,195,200};}
        QVERIFY(NativeUpdate::saveLauncherTheme(native(root.path()),style));
        NativeUpdate::configureLauncherTheme(native(root.path()));configureLauncherDpiAwareness();
#ifdef Q_OS_WIN
        const auto cold=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        DWORD before=0;
        constexpr int repetitions=40;
#else
        constexpr int repetitions=8;
#endif
        for(int iteration=0;iteration<repetitions;++iteration){
#ifdef Q_OS_WIN
            // Embedded icon/Shell initialization settles in the cold batch.
            // Keep its measured cost separate from repeat-window retention.
            if(iteration==24)before=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
#endif
            LauncherProgressWindow window(L"[Test] CRoundedFrame launcher");const auto handle=window.nativeWindowId();QVERIFY(handle);
            window.setStatus(L"\u6b63\u5728\u66f4\u65b0");window.setProgress(50);window.pumpMessages();
            QElapsedTimer clock;clock.start();
            std::thread worker([&]{window.setProgress(75);window.notifyActivity();});
            window.waitForActivity(1000);worker.join();window.pumpMessages();QVERIFY(clock.elapsed()<1000);
#ifdef Q_OS_WIN
            RECT rect{};QVERIFY(GetWindowRect(reinterpret_cast<HWND>(handle),&rect));
            QVERIFY(rect.right-rect.left>=360);QVERIFY(rect.bottom-rect.top>=104);
            QVERIFY(PostMessageW(reinterpret_cast<HWND>(handle),WM_KEYDOWN,'1',0));
#else
            auto *display=XOpenDisplay(nullptr);QVERIFY(display);
            const auto close=qScopeGuard([&]{XCloseDisplay(display);});
            XWindowAttributes attributes{};QVERIFY(XGetWindowAttributes(display,Window(handle),&attributes));
            QVERIFY(attributes.width>=360);QVERIFY(attributes.height>=104);
            if(iteration==0){
                Atom type=0;int format=0;unsigned long count=0,remaining=0;unsigned char *bytes=nullptr;
                QCOMPARE(XGetWindowProperty(display,Window(handle),XInternAtom(display,"_NET_WM_ICON",False),
                    0,1024*1024,False,XA_CARDINAL,&type,&format,&count,&remaining,&bytes),Success);
                const auto free=qScopeGuard([&]{if(bytes)XFree(bytes);});
                QCOMPARE(type,Atom(XA_CARDINAL));QCOMPARE(format,32);QVERIFY(count>258);QCOMPARE(remaining,0UL);
                const auto *pixels=reinterpret_cast<const unsigned long *>(bytes);
                QCOMPARE(pixels[0],16UL);QCOMPARE(pixels[1],16UL);
            }
            if(iteration==0){
                const auto image=QGuiApplication::primaryScreen()->grabWindow(WId(handle)).toImage();
                QVERIFY(!image.isNull());
                const auto color=[&](qreal x,qreal y){return image.pixelColor(qRound(x*image.width()),qRound(y*image.height()));};
                const auto rgb=[](NativeUpdate::LauncherRgb value){return QColor(value.red,value.green,value.blue);};
                QCOMPARE(color(.20,51.5/104),rgb(style.accent));
                QCOMPARE(color(.76,51.5/104),rgb(style.track));
                const auto directory=QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../artifacts");
                QVERIFY(QDir().mkpath(directory));
                QVERIFY(image.save(QDir(directory).filePath(night?"launcher-progress-night.png":"launcher-progress-day.png")));
            }
            XEvent event{};event.xkey.type=KeyPress;event.xkey.display=display;event.xkey.window=Window(handle);
            event.xkey.root=DefaultRootWindow(display);event.xkey.same_screen=True;
            event.xkey.keycode=XKeysymToKeycode(display,XK_1);
            QVERIFY(XSendEvent(display,Window(handle),False,KeyPressMask,&event));XSync(display,False);
            window.notifyActivity();
#endif
            QCOMPARE(window.choose({L"\u77e5\u9053\u4e86"}),0);
        }
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=before+4,5000);
        const auto after=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        qInfo("Launcher GDI objects cold=%lu settled=%lu after-repeat=%lu",cold,before,after);
        QVERIFY2(before<=cold+64,"Cold launcher icon/Shell resources exceed their bounded budget");
        QVERIFY2(after<=before+4,qPrintable(QString("GDI objects before=%1 after=%2").arg(before).arg(after)));
#endif
    }
};
int main(int argc,char **argv){
    for(int index=1;index<argc;++index)if(std::string(argv[index])=="--launcher-ui-child"){
        std::puts("READY");std::fflush(stdout);return std::getchar()==EOF?1:0;
    }
    QApplication app(argc,argv);LauncherUiTest test;return QTest::qExec(&test,argc,argv);
}
#include "launcher_ui_test.moc"
