#include "file_reveal.h"
#include "file_shell_commands.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QUrl>
#include <memory>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#include <exdisp.h>
#include <shldisp.h>
#endif

namespace {
#ifdef Q_OS_WIN
bool selectWindowsFile(const QFileInfo &file){
    const HRESULT initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    const bool uninitialize=SUCCEEDED(initialized);
    const auto done=[&](bool value){if(uninitialize)CoUninitialize();return value;};
    const QString directory=QFileInfo(file.absolutePath()).canonicalFilePath();
    IShellWindows *windows=nullptr;
    if(SUCCEEDED(CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&windows)))){
        long count=0;windows->get_Count(&count);
        for(long index=0;index<count;++index){
            VARIANT item;VariantInit(&item);item.vt=VT_I4;item.lVal=index;
            IDispatch *dispatch=nullptr;
            if(FAILED(windows->Item(item,&dispatch))||!dispatch)continue;
            IWebBrowser2 *browser=nullptr;dispatch->QueryInterface(IID_PPV_ARGS(&browser));dispatch->Release();
            if(!browser)continue;
            BSTR location=nullptr;browser->get_LocationURL(&location);
            const QString existing=location?QFileInfo(QUrl(QString::fromWCharArray(location)).toLocalFile()).canonicalFilePath():QString();
            SysFreeString(location);bool selected=false;
            if(!directory.isEmpty()&&existing.compare(directory,Qt::CaseInsensitive)==0){
                IDispatch *document=nullptr;IShellFolderViewDual *view=nullptr;
                if(SUCCEEDED(browser->get_Document(&document))&&document){
                    document->QueryInterface(IID_PPV_ARGS(&view));document->Release();
                }
                if(view){
                    VARIANT name;VariantInit(&name);name.vt=VT_BSTR;
                    name.bstrVal=SysAllocString(reinterpret_cast<const wchar_t *>(file.fileName().utf16()));
                    selected=SUCCEEDED(view->SelectItem(&name,SVSI_SELECT|SVSI_DESELECTOTHERS|SVSI_ENSUREVISIBLE|SVSI_FOCUSED));
                    VariantClear(&name);view->Release();
                }
                if(selected){
                    SHANDLE_PTR handle=0;browser->get_HWND(&handle);const HWND window=reinterpret_cast<HWND>(handle);
                    if(IsIconic(window))ShowWindow(window,SW_RESTORE);SetForegroundWindow(window);
                }
            }
            browser->Release();if(selected){windows->Release();return done(true);}
        }
        windows->Release();
    }
    PIDLIST_ABSOLUTE item=nullptr;bool selected=false;
    const auto native=QDir::toNativeSeparators(file.absoluteFilePath());
    if(SUCCEEDED(SHParseDisplayName(reinterpret_cast<const wchar_t *>(native.utf16()),nullptr,&item,0,nullptr))){
        selected=SUCCEEDED(SHOpenFolderAndSelectItems(item,0,nullptr,0));CoTaskMemFree(item);
    }
    if(selected)return done(true);
    QProcess explorer;explorer.setProgram("explorer.exe");explorer.setArguments({"/select,",native});
    return done(explorer.startDetached());
}
#endif
}

FileReveal::FileReveal(QObject *parent,SelectionHandler handler,DirectoryHandler directoryHandler,InspectHandler inspectHandler)
    :QObject(parent),m_handler(std::move(handler)),m_directoryHandler(std::move(directoryHandler)),m_inspectHandler(std::move(inspectHandler)){}
bool FileReveal::selectInHelper(const QString &path){
#ifdef Q_OS_WIN
    if(!qApp||!qApp->arguments().contains("--file-shell-host"))return false;
    return selectWindowsFile(QFileInfo(path));
#else
    Q_UNUSED(path);return false;
#endif
}
void FileReveal::openDirectory(const QString &path,std::function<void(bool)> complete){
    if(m_directoryHandler){const auto handler=m_directoryHandler;complete(handler(path));return;}
    FileShellCommands::revealOperation("openDefault",path,this,[complete=std::move(complete)](QVariantMap receipt){complete(receipt.value("ok").toBool());});
}
void FileReveal::deliver(const QString &path,bool selected,bool opened){if(m_pending>0)--m_pending;emit completed(path,selected,opened);}
void FileReveal::finish(const QString &path,bool selected){
    if(selected){deliver(path,true,true);return;}
    const QPointer<FileReveal> owner=this;
    openDirectory(QFileInfo(path).absolutePath(),[owner,path](bool opened){if(owner)owner->deliver(path,false,opened);});
}
bool FileReveal::reveal(const QString &path){
    const QFileInfo file(path);
    if(path.isEmpty()||path.size()>32768||path.contains(QChar::Null)||m_pending>=8){emit completed(path,false,false);return false;}
    ++m_pending;
    const auto absolute=file.absoluteFilePath();
    const QPointer<FileReveal> owner=this;
    const auto inspected=[owner,absolute](QVariantMap receipt){
        if(!owner)return;
        if(!receipt.value("exists").toBool()){owner->deliver(absolute,false,false);return;}
        if(receipt.value("folder").toBool()){
            owner->openDirectory(absolute,[owner,absolute](bool opened){if(owner)owner->deliver(absolute,false,opened);});return;
        }
        if(owner->m_handler){const auto handler=owner->m_handler;const bool selected=handler(absolute);if(owner)owner->finish(absolute,selected);return;}
#ifdef Q_OS_WIN
        FileShellCommands::revealOperation("revealSelection",absolute,owner,[owner,absolute](QVariantMap receipt){if(owner)owner->finish(absolute,receipt.value("ok").toBool());});
#elif defined(Q_OS_LINUX)
        auto *process=new QProcess(owner);auto completed=std::make_shared<bool>(false);
        process->setUnixProcessParameters(QProcess::UnixProcessFlag::ResetSignalHandlers|
            QProcess::UnixProcessFlag::CreateNewSession|QProcess::UnixProcessFlag::DisconnectControllingTerminal);
        const auto finishOnce=[owner,process,absolute,completed](bool selected){
            if(*completed)return;*completed=true;if(owner)owner->finish(absolute,selected);process->deleteLater();
        };
        connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),owner,
            [finishOnce](int code,QProcess::ExitStatus status){finishOnce(code==0&&status==QProcess::NormalExit);});
        connect(process,&QProcess::errorOccurred,owner,[finishOnce](QProcess::ProcessError){finishOnce(false);});
        process->start("dbus-send",{"--session","--print-reply","--reply-timeout=3000",
            "--dest=org.freedesktop.FileManager1","/org/freedesktop/FileManager1",
            "org.freedesktop.FileManager1.ShowItems","array:string:"+QUrl::fromLocalFile(absolute).toString(QUrl::FullyEncoded),"string:"});
#else
        owner->finish(absolute,false);
#endif
    };
    if(m_inspectHandler)m_inspectHandler(absolute,this,inspected);
    else FileShellCommands::revealOperation("inspectEntry",absolute,this,inspected);
    return true;
}
