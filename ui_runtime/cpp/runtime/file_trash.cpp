#include "file_trash.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include "runtime_paths.h"
#include "file_mutation.h"
#include "native_file_operations.h"
#include <QDebug>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <functional>
#endif

namespace {
QString failed(){return QString::fromUtf16(u"\u65e0\u6cd5\u6062\u590d\u6587\u4ef6\uff1a\u539f\u4f4d\u7f6e\u5df2\u88ab\u5360\u7528\u3001\u6587\u4ef6\u5df2\u53d8\u5316\u6216\u6ca1\u6709\u6743\u9650");}
#ifdef Q_OS_WIN
using Microsoft::WRL::ComPtr;
struct Apartment {
    HRESULT status=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ~Apartment(){if(SUCCEEDED(status))CoUninitialize();}
};
class Sink final:public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,IFileOperationProgressSink> {
public:
    HRESULT result=S_OK;
    std::function<void(IShellItem *)> deleted;
    IFACEMETHODIMP StartOperations()override{return S_OK;}
    IFACEMETHODIMP FinishOperations(HRESULT status)override{if(FAILED(status))result=status;return S_OK;}
    IFACEMETHODIMP PreRenameItem(DWORD,IShellItem *,LPCWSTR)override{return S_OK;}
    IFACEMETHODIMP PostRenameItem(DWORD,IShellItem *,LPCWSTR,HRESULT status,IShellItem *)override{if(FAILED(status))result=status;return S_OK;}
    IFACEMETHODIMP PreMoveItem(DWORD,IShellItem *,IShellItem *,LPCWSTR)override{return S_OK;}
    IFACEMETHODIMP PostMoveItem(DWORD,IShellItem *,IShellItem *,LPCWSTR,HRESULT status,IShellItem *)override{if(FAILED(status))result=status;return S_OK;}
    IFACEMETHODIMP PreCopyItem(DWORD,IShellItem *,IShellItem *,LPCWSTR)override{return S_OK;}
    IFACEMETHODIMP PostCopyItem(DWORD,IShellItem *,IShellItem *,LPCWSTR,HRESULT status,IShellItem *)override{if(FAILED(status))result=status;return S_OK;}
    IFACEMETHODIMP PreDeleteItem(DWORD,IShellItem *)override{return S_OK;}
    IFACEMETHODIMP PostDeleteItem(DWORD,IShellItem *,HRESULT status,IShellItem *created)override{
        if(FAILED(status))result=status;else if(deleted)deleted(created);return S_OK;
    }
    IFACEMETHODIMP PreNewItem(DWORD,IShellItem *,LPCWSTR)override{return S_OK;}
    IFACEMETHODIMP PostNewItem(DWORD,IShellItem *,LPCWSTR,LPCWSTR,DWORD,HRESULT status,IShellItem *)override{if(FAILED(status))result=status;return S_OK;}
    IFACEMETHODIMP UpdateProgress(UINT,UINT)override{return S_OK;}
    IFACEMETHODIMP ResetTimer()override{return S_OK;}
    IFACEMETHODIMP PauseTimer()override{return S_OK;}
    IFACEMETHODIMP ResumeTimer()override{return S_OK;}
};
bool complete(IFileOperation *operation,Sink *sink){
    BOOL aborted=FALSE;
    return SUCCEEDED(operation->PerformOperations())&&SUCCEEDED(sink->result)&&
        SUCCEEDED(operation->GetAnyOperationsAborted(&aborted))&&!aborted;
}
bool operation(ComPtr<IFileOperation> &value){
    if(FAILED(CoCreateInstance(CLSID_FileOperation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&value))))return false;
    const DWORD flags=FOF_NOCONFIRMMKDIR;
    return SUCCEEDED(value->SetOperationFlags(flags));
}
#endif
}
QString FileTrash::move(const QString &source,Receipt &receipt){
    receipt={};receipt.original=source;
#ifdef Q_OS_WIN
    NativeFileOperations::Request request{{source},{},false,true,false,0};
    request.action=NativeFileOperations::Action::Recycle;
    request.recycled=[&receipt](const QString &,const QByteArray &item){receipt.nativeItem=item;};
    const auto result=NativeFileOperations::transfer(request);
    if(result.cancelled)return failed();
    return result.error?FileMutation::describe(FileMutation::Action::Trash,source,result.error):QString();
#else
    // Qt creates Trash itself, but requires its standard data parent to exist.
    const auto data=RuntimePaths::systemDataDirectory();
    if(data.isEmpty()||!QDir().mkpath(data))return failed();
    QFile file(source);if(!file.moveToTrash()){
        qWarning().noquote()<<"moveToTrash:"<<file.errorString();
        return FileMutation::describe(FileMutation::Action::Trash,source,std::make_error_code(file.error()==QFileDevice::PermissionsError?std::errc::permission_denied:std::errc::io_error));
    }receipt.path=file.fileName();return {};
#endif
}
QString FileTrash::restore(const Receipt &receipt){
    const QFileInfo original(receipt.original);
    if(!receipt.restorable()||!original.isAbsolute()||original.exists()||original.isSymLink()||!QFileInfo(original.absolutePath()).isDir())return failed();
#ifdef Q_OS_WIN
    if(receipt.nativeItem.size()<2)return failed();Apartment apartment;if(FAILED(apartment.status))return failed();
    ComPtr<IShellItem> item,directory;ComPtr<IFileOperation> job;
    const auto nativeParent=QDir::toNativeSeparators(original.absolutePath());
    if(FAILED(SHCreateItemFromIDList(reinterpret_cast<PCIDLIST_ABSOLUTE>(receipt.nativeItem.constData()),IID_PPV_ARGS(&item)))||
       FAILED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(nativeParent.utf16()),nullptr,IID_PPV_ARGS(&directory)))||!operation(job))return failed();
    auto sink=Microsoft::WRL::Make<Sink>();const auto name=original.fileName();
    if(FAILED(job->MoveItem(item.Get(),directory.Get(),reinterpret_cast<LPCWSTR>(name.utf16()),sink.Get()))||!complete(job.Get(),sink.Get()))return failed();
    return {};
#else
    if(!QDir().rename(receipt.path,receipt.original))return failed();
    const QFileInfo item(receipt.path);QDir files=item.absoluteDir();
    if(files.dirName()=="files"){
        files.cdUp();QFile::remove(files.filePath("info/"+item.fileName()+".trashinfo"));
    }
    return {};
#endif
}
