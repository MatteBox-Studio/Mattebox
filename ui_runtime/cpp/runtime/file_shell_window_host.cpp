#include "file_shell_window_host.h"
#include "file_shell_window_adapter.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QScopeGuard>
#include <QProcess>
#include <QTimer>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QDir>
#include "generated_application_info.h"
#include <algorithm>
#include <cstdio>
#include "background_process.h"
#include "file_manager_channel.h"
#include "file_manager_takeover.h"
#include "file_manager_integration.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <thread>

int runFileShellWindowHost(int argc,char **argv){
    QCoreApplication app(argc,argv);const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(initialized))return 2;const auto uninitialize=qScopeGuard([]{CoUninitialize();});
    QFile output;if(!output.open(stdout,QIODevice::WriteOnly))return 2;
    quint64 generation=0;QString directory;quintptr window=0;std::unique_ptr<FileShellWindowAdapter> adapter;
    const auto send=[&](QVariantMap row){row.insert("generation",QVariant::fromValue(generation));row.insert("directory",directory);auto bytes=QJsonDocument::fromVariant(row).toJson(QJsonDocument::Compact);bytes+='\n';output.write(bytes);output.flush();};
    const auto process=[&](QByteArray bytes){
        QJsonParseError error;const auto json=QJsonDocument::fromJson(bytes,&error);if(error.error!=QJsonParseError::NoError||!json.isObject()){app.quit();return;}
        const auto request=json.object().toVariantMap();if(request.value("operation")=="quit"){if(adapter)adapter->revoke();app.quit();return;}
        const auto target=request.value("window").toString().toULongLong();
        const auto path=request.value("directory").toString();if(!target||path.isEmpty()||path.size()>32768||path.contains(QChar::Null)){app.quit();return;}
        generation=request.value("generation").toULongLong();
        if(!adapter||window!=target){
            window=quintptr(target);adapter=std::make_unique<FileShellWindowAdapter>(window,[&](const QStringList &paths,unsigned flags){send({{"operation","selection"},{"paths",paths},{"flags",flags}});},[&]{send({{"operation","activate"}});});
        }
        const bool okay=adapter->registerDirectory(path);if(okay)directory=path;
        QVariantList cookies;for(auto cookie:adapter->cookies())cookies.append(int(cookie));
        send({{"operation","ready"},{"ok",okay},{"error",adapter->error()},{"cookie",int(adapter->cookie())},{"cookies",cookies}});
    };
    std::thread reader([&]{
        QByteArray pending;char buffer[4096];DWORD count=0;
        while(ReadFile(GetStdHandle(STD_INPUT_HANDLE),buffer,sizeof(buffer),&count,nullptr)&&count){
            pending.append(buffer,int(count));if(pending.size()>1024*1024)break;
            qsizetype end=0;while((end=pending.indexOf('\n'))>=0){auto line=pending.left(end);pending.remove(0,end+1);QMetaObject::invokeMethod(&app,[&,line]{process(line);},Qt::QueuedConnection);}
        }
        QMetaObject::invokeMethod(&app,&QCoreApplication::quit,Qt::QueuedConnection);
    });
    const int result=app.exec();CancelSynchronousIo(reader.native_handle());reader.join();adapter.reset();return result;
}
int runFileShellBootstrapHost(int argc,char **argv){
    QCoreApplication app(argc,argv);const auto args=app.arguments();if(args.size()!=4)return 2;
    const auto directory=args[2],root=args[3];if(!FileManagerTakeover::admitLocation(directory,true,true,false))return 2;
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);if(FAILED(initialized))return 2;
    const auto com=qScopeGuard([]{CoUninitialize();});
    WNDCLASSW type{};type.lpfnWndProc=DefWindowProcW;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"CRoundedFrameShellBootstrap";
    if(!RegisterClassW(&type))return 2;
    const auto unregister=qScopeGuard([&]{UnregisterClassW(type.lpszClassName,type.hInstance);});
    const auto create=[&]{
        const auto window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",0,0,0,0,0,nullptr,nullptr,type.hInstance,nullptr);
        const BOOL cloak=TRUE;
        if(window)DwmSetWindowAttribute(window,DWMWA_CLOAK,&cloak,sizeof(cloak));
        return window;
    };
    const auto window=create();if(!window)return 2;
    const auto alias=create();if(!alias){DestroyWindow(window);return 2;}
    auto destroy=qScopeGuard([&]{DestroyWindow(alias);DestroyWindow(window);});
    FileManagerIntegration::BrowseIntent intent;intent.requested=true;intent.directory=directory;
    intent.route=FileManagerIntegration::BrowseIntent::Route::BootstrapSelection;
    intent.bootstrap=FileManagerIntegration::BrowseIntent::Bootstrap::Ready;
    FileManagerChannel channel(root);bool failed=false;
    QElapsedTimer lastSelection;
    QTimer settle;settle.setInterval(50);settle.setTimerType(Qt::PreciseTimer);
    QObject::connect(&settle,&QTimer::timeout,&app,[&]{
        if(lastSelection.isValid()&&lastSelection.elapsed()>=200)app.quit();
    });
    FileShellWindowAdapter adapter(quintptr(window),[&](const QStringList &paths,unsigned flags){
        constexpr unsigned wanted=SVSI_SELECT|SVSI_FOCUSED|SVSI_ENSUREVISIBLE|SVSI_EDIT;
        if(paths.isEmpty()||!(flags&wanted))return;
        for(const auto &path:paths){const auto same=[&](const QString &item){return FileManagerIntegration::sameDirectory(item,path);};
            if(std::none_of(intent.selection.cbegin(),intent.selection.cend(),same))intent.selection.append(path);
        }
        bool valid=false;intent.selection=FileManagerTakeover::selectionFor(directory,intent.selection,&valid);
        if(!valid){failed=true;app.quit();return;}
        lastSelection.start();
    },[]{},quintptr(alias));
    if(!adapter.registerDirectory(directory))return 2;
    QElapsedTimer collection;collection.start();
    std::fputs("READY\n",stdout);std::fflush(stdout);
    settle.start();
    QTimer::singleShot(3000,Qt::PreciseTimer,&app,&QCoreApplication::quit);
    app.exec();settle.stop();adapter.revoke();
    DestroyWindow(alias);DestroyWindow(window);destroy.dismiss();
    intent.bootstrapElapsedMs=int(qMin<qint64>(collection.elapsed(),10000));
    if(!failed&&!intent.selection.isEmpty())failed=channel.forward(intent,1000)!=FileManagerChannel::Delivery::Accepted;
    return failed?2:0;
}
#else
int runFileShellWindowHost(int,char **){return 2;}
int runFileShellBootstrapHost(int,char **){return 2;}
#endif
QProcess *startFileShellBootstrap(const QString &directory,const QString &root,QObject *owner){
#ifdef Q_OS_WIN
    if(!owner||!FileManagerTakeover::admitLocation(directory,true,true,false))return nullptr;
    auto *process=new QProcess(owner);BackgroundProcess::prepare(*process);
    QObject::connect(qApp,&QCoreApplication::aboutToQuit,process,[process]{BackgroundProcess::retire(*process,1000);});
    const auto program=QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe");
    process->start(program,{"--file-shell-bootstrap-host",directory,root});
    const bool started=process->waitForStarted(1500);
    QDeadlineTimer deadline(1500);
    while(started&&!process->canReadLine()&&process->bytesAvailable()<32&&!deadline.hasExpired()){
        if(!process->waitForReadyRead(int(deadline.remainingTime())))break;
    }
    const auto frame=process->readLine(32);
    if(!started||(frame!="READY\r\n"&&frame!="READY\n")){
        BackgroundProcess::retire(*process,1000);delete process;qWarning("shell-bootstrap stage=registration result=failed");return nullptr;
    }
    QObject::connect(process,&QProcess::finished,process,&QObject::deleteLater);
    qInfo("shell-bootstrap stage=registration result=ready");return process;
#else
    Q_UNUSED(directory);Q_UNUSED(root);Q_UNUSED(owner);return nullptr;
#endif
}
