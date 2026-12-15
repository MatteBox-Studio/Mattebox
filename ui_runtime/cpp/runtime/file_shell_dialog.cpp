#include <QVariantMap>
#include <QStringList>
#include <QFileInfo>
#include <QDir>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QElapsedTimer>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <vector>
#endif

// Runs only in the existing disposable Shell host, never the GUI process.
namespace {
QVariantMap selectPaths(const QVariantMap &request,QVariantMap &timing){
    QElapsedTimer clock;clock.start();
    QVariantMap result{{"ok",false},{"cancelled",false}};
#ifdef Q_OS_WIN
    const auto title=request.value("title").toString(),initial=request.value("initial").toString(),filter=request.value("filter").toString();
    const int mode=request.value("mode").toInt();
    const auto owner=reinterpret_cast<HWND>(quintptr(request.value("owner").toULongLong()));
    DWORD ownerPid=0;GetWindowThreadProcessId(owner,&ownerPid);
    if(!owner||!IsWindow(owner)||ownerPid!=request.value("parentPid").toUInt()||mode<0||mode>3||
       title.size()>4096||initial.size()>32768||filter.size()>8192||title.contains(QChar::Null)||initial.contains(QChar::Null)||filter.contains(QChar::Null))return result;
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(initialized))return result;
    const auto release=qScopeGuard([&]{
        const auto ready=timing.value("resultReadyMs",clock.elapsed()).toLongLong();
        CoUninitialize();timing.insert("teardownMs",clock.elapsed()-ready);
    });
    Microsoft::WRL::ComPtr<IFileDialog> dialog;
    HRESULT status=CoCreateInstance(mode==2?CLSID_FileSaveDialog:CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(dialog.GetAddressOf()));
    if(FAILED(status))return result;
    FILEOPENDIALOGOPTIONS options=0;status=dialog->GetOptions(&options);
    options|=FOS_FORCEFILESYSTEM|FOS_NOCHANGEDIR|FOS_PATHMUSTEXIST;
    if(mode==3)options|=FOS_PICKFOLDERS;
    if(mode==1)options|=FOS_ALLOWMULTISELECT;
    if(mode==0||mode==1)options|=FOS_FILEMUSTEXIST;
    if(mode==2&&!request.value("confirmOverwrite",true).toBool())options&=~FOS_OVERWRITEPROMPT;
    if(SUCCEEDED(status))status=dialog->SetOptions(options);
    const auto heading=title.toStdWString();if(SUCCEEDED(status))status=dialog->SetTitle(heading.c_str());
    std::vector<std::wstring> names,patterns;std::vector<COMDLG_FILTERSPEC> specs;
    const auto filters=filter.split(";;",Qt::SkipEmptyParts);if(filters.size()>16)return result;
    for(const auto &entry:filters){
        const int begin=entry.lastIndexOf('('),end=entry.lastIndexOf(')');
        auto pattern=begin>=0&&end>begin?entry.mid(begin+1,end-begin-1):entry;
        pattern.replace(QRegularExpression("\\s+"),";");
        names.push_back((begin>=0?entry.left(begin).trimmed():entry).toStdWString());patterns.push_back(pattern.toStdWString());
    }
    for(size_t i=0;i<names.size();++i)specs.push_back({names[i].c_str(),patterns[i].c_str()});
    if(SUCCEEDED(status)&&!specs.empty()&&mode!=3)status=dialog->SetFileTypes(UINT(specs.size()),specs.data());
    if(!initial.isEmpty()){
        const QFileInfo info(initial);const auto folder=(info.isDir()?initial:info.absolutePath());
        const auto native=QDir::toNativeSeparators(folder).toStdWString();Microsoft::WRL::ComPtr<IShellItem> item;
        if(SUCCEEDED(SHCreateItemFromParsingName(native.c_str(),nullptr,IID_PPV_ARGS(item.GetAddressOf()))))dialog->SetFolder(item.Get());
        if(mode==2&&!info.isDir()){const auto name=info.fileName().toStdWString();dialog->SetFileName(name.c_str());}
    }
    timing.insert("setupMs",clock.elapsed());
    if(SUCCEEDED(status))status=dialog->Show(owner);
    timing.insert("showMs",clock.elapsed()-timing.value("setupMs").toLongLong());
    if(status==HRESULT_FROM_WIN32(ERROR_CANCELLED)){result["cancelled"]=true;return result;}
    QStringList paths;qsizetype characters=0;
    const auto append=[&](IShellItem *item){
        PWSTR path=nullptr;if(!item||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))||!path)return false;
        const auto value=QDir::fromNativeSeparators(QString::fromWCharArray(path));CoTaskMemFree(path);
        characters+=value.size();if(!QDir::isAbsolutePath(value)||value.size()>32768||characters>1024*1024)return false;
        paths.append(value);return true;
    };
    if(SUCCEEDED(status)&&mode==1){
        Microsoft::WRL::ComPtr<IFileOpenDialog> open;Microsoft::WRL::ComPtr<IShellItemArray> items;
        status=dialog.As(&open);if(SUCCEEDED(status))status=open->GetResults(items.GetAddressOf());
        DWORD count=0;if(SUCCEEDED(status))status=items->GetCount(&count);if(count>10000)return result;
        for(DWORD i=0;SUCCEEDED(status)&&i<count;++i){Microsoft::WRL::ComPtr<IShellItem> item;status=items->GetItemAt(i,item.GetAddressOf());if(SUCCEEDED(status)&&!append(item.Get()))return result;}
    }else if(SUCCEEDED(status)){Microsoft::WRL::ComPtr<IShellItem> item;status=dialog->GetResult(item.GetAddressOf());if(SUCCEEDED(status)&&!append(item.Get()))return result;}
    if(SUCCEEDED(status)&&!paths.isEmpty())result={{"ok",true},{"paths",paths}};
    timing.insert("resultReadyMs",clock.elapsed());
#else
    Q_UNUSED(request);Q_UNUSED(timing);
#endif
    return result;
}

}
QVariantMap fileShellSelectPaths(const QVariantMap &request){
    QVariantMap timing;QElapsedTimer clock;clock.start();
    timing.insert("helperStartTickMs",clock.msecsSinceReference());
    auto result=selectPaths(request,timing);timing.insert("helperMs",clock.elapsed());
    QElapsedTimer completed;completed.start();timing.insert("helperEndTickMs",completed.msecsSinceReference());
    result.insert("selectionTiming",timing);return result;
}
