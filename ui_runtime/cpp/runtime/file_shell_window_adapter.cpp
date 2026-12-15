#include "file_shell_window_adapter.h"
#include "generated_application_info.h"
#include <QDir>
#include <QCoreApplication>
#include <QUrl>
#include <QDebug>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <exdisp.h>
#include <shlobj.h>
#include <shldisp.h>
#include <servprov.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <atomic>
#include <array>
#include <utility>
#include <QScopeGuard>

namespace {
// The standard marshalled Shell interfaces keep all native calls in the host
// apartment. Callbacks carry only copied paths and flags back to the UI.
class WindowObject final:public IWebBrowser2,public IServiceProvider,public IShellBrowser,public IShellView,public IShellFolderViewDual,public IFolderView {
    std::atomic<ULONG> m_refs{1};
public:
    HWND visible=nullptr;
    bool bootstrap=false;
    QString directory;
    PIDLIST_ABSOLUTE folder=nullptr;
    FileShellWindowAdapter::Selection selection;
    std::function<void()> activate;
    ~WindowObject(){CoTaskMemFree(folder);}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void **out)override{
        if(!out)return E_POINTER;*out=nullptr;
        if(iid==IID_IUnknown||iid==IID_IDispatch)*out=static_cast<IWebBrowser2 *>(this);
        else if(iid==IID_IWebBrowser||iid==IID_IWebBrowserApp||iid==IID_IWebBrowser2)*out=static_cast<IWebBrowser2 *>(this);
        else if(iid==IID_IServiceProvider)*out=static_cast<IServiceProvider *>(this);
        else if(iid==IID_IShellBrowser)*out=static_cast<IShellBrowser *>(this);
        else if(iid==IID_IShellView||iid==IID_IOleWindow)*out=static_cast<IShellView *>(this);
        else if(iid==IID_IShellFolderViewDual)*out=static_cast<IShellFolderViewDual *>(this);
        else if(iid==IID_IFolderView)*out=static_cast<IFolderView *>(this);
        else return E_NOINTERFACE;
        AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++m_refs;}
    ULONG STDMETHODCALLTYPE Release()override{const auto value=--m_refs;if(!value)delete this;return value;}
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT *count)override{if(!count)return E_POINTER;*count=0;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT,LCID,ITypeInfo **out)override{if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID,LPOLESTR *,UINT,LCID,DISPID *)override{return DISP_E_UNKNOWNNAME;}
    HRESULT STDMETHODCALLTYPE Invoke(DISPID,REFIID,LCID,WORD,DISPPARAMS *,VARIANT *,EXCEPINFO *,UINT *)override{return DISP_E_MEMBERNOTFOUND;}
    HRESULT STDMETHODCALLTYPE GoBack()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GoForward()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GoHome()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GoSearch()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Navigate(BSTR,VARIANT *,VARIANT *,VARIANT *,VARIANT *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Refresh2(VARIANT *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Stop()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE get_Application(IDispatch **out)override{return QueryInterface(IID_IDispatch,reinterpret_cast<void **>(out));}
    HRESULT STDMETHODCALLTYPE get_Parent(IDispatch **out)override{return get_Application(out);}
    HRESULT STDMETHODCALLTYPE get_Container(IDispatch **out)override{return get_Application(out);}
    HRESULT STDMETHODCALLTYPE get_Document(IDispatch **out)override{return get_Application(out);}
    HRESULT STDMETHODCALLTYPE get_TopLevelContainer(VARIANT_BOOL *out)override{if(!out)return E_POINTER;*out=VARIANT_TRUE;return S_OK;}
    static HRESULT string(const QString &value,BSTR *out){if(!out)return E_POINTER;*out=SysAllocString(reinterpret_cast<LPCWSTR>(value.utf16()));return *out?S_OK:E_OUTOFMEMORY;}
    HRESULT STDMETHODCALLTYPE get_Type(BSTR *out)override{return string(QString::fromLatin1(ApplicationInfo::product)+" file browser",out);}
    HRESULT STDMETHODCALLTYPE get_Left(long *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_Left(long)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_Top(long *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_Top(long)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_Width(long *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_Width(long)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_Height(long *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_Height(long)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_LocationName(BSTR *out)override{return string(directory,out);}
    HRESULT STDMETHODCALLTYPE get_LocationURL(BSTR *out)override{return string(QUrl::fromLocalFile(directory).toString(QUrl::FullyEncoded),out);}
    HRESULT STDMETHODCALLTYPE get_Busy(VARIANT_BOOL *out)override{if(!out)return E_POINTER;*out=VARIANT_FALSE;return S_OK;}
    HRESULT STDMETHODCALLTYPE Quit()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE ClientToWindow(int *,int *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE PutProperty(BSTR,VARIANT)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetProperty(BSTR,VARIANT *out)override{if(!out)return E_POINTER;VariantInit(out);return S_OK;}
    HRESULT STDMETHODCALLTYPE get_Name(BSTR *out)override{return string(QString::fromLatin1(ApplicationInfo::product),out);}
    HRESULT STDMETHODCALLTYPE get_HWND(SHANDLE_PTR *out)override{if(!out)return E_POINTER;*out=reinterpret_cast<SHANDLE_PTR>(visible);return S_OK;}
    HRESULT STDMETHODCALLTYPE get_FullName(BSTR *out)override{return string(bootstrap?QDir::toNativeSeparators(QCoreApplication::applicationFilePath()):QString::fromLatin1(ApplicationInfo::product),out);}
    HRESULT STDMETHODCALLTYPE get_Path(BSTR *out)override{return bootstrap?get_FullName(out):string(directory,out);}
    HRESULT STDMETHODCALLTYPE get_Visible(VARIANT_BOOL *out)override{if(!out)return E_POINTER;*out=!bootstrap&&IsWindowVisible(visible)?VARIANT_TRUE:VARIANT_FALSE;return S_OK;}
    HRESULT STDMETHODCALLTYPE put_Visible(VARIANT_BOOL value)override{if(bootstrap)return E_NOTIMPL;if(value&&activate)activate();return S_OK;}
    HRESULT STDMETHODCALLTYPE get_StatusBar(VARIANT_BOOL *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_StatusBar(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_StatusText(BSTR *out)override{return string({},out);}
    HRESULT STDMETHODCALLTYPE put_StatusText(BSTR)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_ToolBar(int *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_ToolBar(int)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_MenuBar(VARIANT_BOOL *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_MenuBar(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_FullScreen(VARIANT_BOOL *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_FullScreen(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Navigate2(VARIANT *,VARIANT *,VARIANT *,VARIANT *,VARIANT *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE QueryStatusWB(OLECMDID,OLECMDF *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE ExecWB(OLECMDID,OLECMDEXECOPT,VARIANT *,VARIANT *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE ShowBrowserBar(VARIANT *,VARIANT *,VARIANT *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_ReadyState(READYSTATE *out)override{if(!out)return E_POINTER;*out=READYSTATE_COMPLETE;return S_OK;}
    HRESULT STDMETHODCALLTYPE get_Offline(VARIANT_BOOL *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_Offline(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_Silent(VARIANT_BOOL *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_Silent(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_RegisterAsBrowser(VARIANT_BOOL *out)override{if(!out)return E_POINTER;*out=VARIANT_TRUE;return S_OK;}
    HRESULT STDMETHODCALLTYPE put_RegisterAsBrowser(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_RegisterAsDropTarget(VARIANT_BOOL *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_RegisterAsDropTarget(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_TheaterMode(VARIANT_BOOL *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_TheaterMode(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_AddressBar(VARIANT_BOOL *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_AddressBar(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_Resizable(VARIANT_BOOL *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE put_Resizable(VARIANT_BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE QueryService(REFGUID service,REFIID iid,void **out)override{
        if(!bootstrap&&service!=SID_STopLevelBrowser&&service!=SID_SShellBrowser&&service!=SID_SFolderView&&service!=IID_IShellView){if(out)*out=nullptr;return E_NOINTERFACE;}
        return QueryInterface(iid,out);
    }
    HRESULT STDMETHODCALLTYPE GetWindow(HWND *out)override{if(!out)return E_POINTER;*out=visible;return IsWindow(visible)?S_OK:E_FAIL;}
    HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE InsertMenusSB(HMENU,LPOLEMENUGROUPWIDTHS)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetMenuSB(HMENU,HOLEMENU,HWND)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE RemoveMenusSB(HMENU)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE SetStatusTextSB(LPCWSTR)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE EnableModelessSB(BOOL)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE TranslateAcceleratorSB(MSG *,WORD)override{return S_FALSE;}
    HRESULT STDMETHODCALLTYPE BrowseObject(PCUIDLIST_RELATIVE,UINT)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetViewStateStream(DWORD,IStream **out)override{if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetControlWindow(UINT,HWND *out)override{if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SendControlMsg(UINT,UINT,WPARAM,LPARAM,LRESULT *out)override{if(out)*out=0;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE QueryActiveShellView(IShellView **out)override{return QueryInterface(IID_IShellView,reinterpret_cast<void **>(out));}
    HRESULT STDMETHODCALLTYPE OnViewWindowActive(IShellView *)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE SetToolbarItems(LPTBBUTTONSB,UINT,UINT)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE TranslateAccelerator(MSG *)override{return S_FALSE;}
    HRESULT STDMETHODCALLTYPE EnableModeless(BOOL)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE UIActivate(UINT state)override{if(state!=SVUIA_DEACTIVATE&&activate)activate();return S_OK;}
    HRESULT STDMETHODCALLTYPE Refresh()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE CreateViewWindow(IShellView *,LPCFOLDERSETTINGS,IShellBrowser *,RECT *,HWND *out)override{if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE DestroyViewWindow()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetCurrentInfo(LPFOLDERSETTINGS out)override{if(!out)return E_POINTER;*out={FVM_DETAILS,FWF_SHOWSELALWAYS};return S_OK;}
    HRESULT STDMETHODCALLTYPE AddPropertySheetPages(DWORD,LPFNSVADDPROPSHEETPAGE,LPARAM)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SaveViewState()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE SelectItem(PCUITEMID_CHILD item,SVSIF flags)override{
        QStringList paths;
        if(item){
            // IShellView receives a child PIDL, not a desktop-absolute PIDL.
            // Resolving a child directly may succeed against the desktop and
            // silently return the wrong parent instead of reporting failure.
            if(!folder)return E_UNEXPECTED;
            auto *absolute=ILCombine(folder,item);if(!absolute)return E_OUTOFMEMORY;
            PWSTR text=nullptr;const auto status=SHGetNameFromIDList(absolute,SIGDN_FILESYSPATH,&text);CoTaskMemFree(absolute);
            if(FAILED(status)||!text)return E_INVALIDARG;
            const auto path=QDir::fromNativeSeparators(QString::fromWCharArray(text));CoTaskMemFree(text);
            if(path.isEmpty()||path.size()>32768)return E_INVALIDARG;paths.append(path);
        }
        if(selection)selection(paths,flags);return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetItemObject(UINT item,REFIID iid,void **out)override{
        if(bootstrap||(item&SVGIO_TYPE_MASK)==SVGIO_BACKGROUND)return QueryInterface(iid,out);
        if(out)*out=nullptr;return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentViewMode(UINT *out)override{if(!out)return E_POINTER;*out=FVM_DETAILS;return S_OK;}
    HRESULT STDMETHODCALLTYPE SetCurrentViewMode(UINT)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetFolder(REFIID,void **out)override{if(out)*out=nullptr;return E_NOINTERFACE;}
    HRESULT STDMETHODCALLTYPE Item(int,PITEMID_CHILD *out)override{if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE ItemCount(UINT,int *out)override{if(!out)return E_POINTER;*out=0;return S_OK;}
    HRESULT STDMETHODCALLTYPE Items(UINT,REFIID,void **out)override{if(out)*out=nullptr;return E_NOINTERFACE;}
    HRESULT STDMETHODCALLTYPE GetSelectionMarkedItem(int *out)override{if(!out)return E_POINTER;*out=-1;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetFocusedItem(int *out)override{if(!out)return E_POINTER;*out=-1;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetItemPosition(PCUITEMID_CHILD,POINT *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetSpacing(POINT *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetDefaultSpacing(POINT *)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetAutoArrange()override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SelectItem(int,DWORD)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SelectAndPositionItems(UINT count,PCUITEMID_CHILD_ARRAY items,POINT *,DWORD flags)override{
        if(count>256||(!items&&count))return E_INVALIDARG;
        QStringList paths;qsizetype bytes=0;
        for(UINT i=0;i<count;++i){if(!items[i]||!folder)return E_INVALIDARG;
            auto *absolute=ILCombine(folder,items[i]);if(!absolute)return E_OUTOFMEMORY;
            PWSTR name=nullptr;const auto status=SHGetNameFromIDList(absolute,SIGDN_FILESYSPATH,&name);CoTaskMemFree(absolute);
            if(FAILED(status)||!name)return E_INVALIDARG;
            const auto path=QDir::fromNativeSeparators(QString::fromWCharArray(name));CoTaskMemFree(name);bytes+=path.size()*2;
            if(path.isEmpty()||path.size()>32768||bytes>256*1024)return E_INVALIDARG;paths.append(path);
        }
        if(selection)selection(paths,flags);return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_Folder(Folder **out)override{if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SelectedItems(FolderItems **out)override{if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_FocusedItem(FolderItem **out)override{if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE PopupItemMenu(FolderItem *,VARIANT,VARIANT,BSTR *out)override{if(out)*out=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE get_Script(IDispatch **out)override{return get_Application(out);}
    HRESULT STDMETHODCALLTYPE get_ViewOptions(long *out)override{if(!out)return E_POINTER;*out=FWF_SHOWSELALWAYS;return S_OK;}
    HRESULT STDMETHODCALLTYPE SelectItem(VARIANT *item,int flags)override{
        if(!item)return E_POINTER;VARIANT value{};const auto copied=VariantCopyInd(&value,item);if(FAILED(copied))return copied;
        QString path;
        if(value.vt==VT_BSTR&&value.bstrVal)path=QString::fromWCharArray(value.bstrVal,SysStringLen(value.bstrVal));
        else if(value.vt==VT_DISPATCH&&value.pdispVal){
            Microsoft::WRL::ComPtr<FolderItem> entry;
            if(SUCCEEDED(value.pdispVal->QueryInterface(IID_PPV_ARGS(entry.GetAddressOf())))){
                BSTR name=nullptr;if(SUCCEEDED(entry->get_Path(&name))&&name){path=QString::fromWCharArray(name,SysStringLen(name));SysFreeString(name);}
            }
        }
        VariantClear(&value);if(path.isEmpty()||path.size()>32768||path.contains(QChar::Null))return E_INVALIDARG;
        path=QDir::fromNativeSeparators(path);if(QDir::isRelativePath(path))path=QDir(directory).filePath(path);
        path=QDir::cleanPath(path);if(selection)selection({path},unsigned(flags));return S_OK;
    }
};
}
class FileShellWindowAdapter::State {
public:
    Microsoft::WRL::ComPtr<IShellWindows> windows;
    WindowObject *object=new WindowObject;
    WindowObject *alternate=nullptr;
    HWND alternateWindow=nullptr;
    long cookie=0;std::array<long,2> cookies{},pending{};QString error;
    void revoke(){
        const auto registered=std::exchange(cookies,{}),prepared=std::exchange(pending,{});
        cookie=0;
        if(windows){
            for(auto value:registered)if(value)windows->Revoke(value);
            for(auto value:prepared)if(value)windows->Revoke(value);
        }
    }
    ~State(){
        object->selection={};object->activate={};
        if(alternate){alternate->selection={};alternate->activate={};}
        revoke();object->Release();if(alternate)alternate->Release();
    }
};
FileShellWindowAdapter::FileShellWindowAdapter(quintptr window,Selection select,std::function<void()> activate,quintptr alternateWindow):m_state(std::make_unique<State>()){
    m_state->object->visible=reinterpret_cast<HWND>(window);m_state->object->selection=std::move(select);m_state->object->activate=std::move(activate);
    m_state->alternateWindow=reinterpret_cast<HWND>(alternateWindow);
    m_state->object->bootstrap=alternateWindow!=0;
}
FileShellWindowAdapter::~FileShellWindowAdapter()=default;
void FileShellWindowAdapter::revoke(){m_state->revoke();}
long FileShellWindowAdapter::cookie()const{return m_state->cookie;}
QList<long> FileShellWindowAdapter::cookies()const{QList<long> result;for(auto value:m_state->cookies)if(value)result.append(value);return result;}
QString FileShellWindowAdapter::error()const{return m_state->error;}
bool FileShellWindowAdapter::revokeCookie(long cookie){
    if(cookie<=0)return false;Microsoft::WRL::ComPtr<IShellWindows> windows;
    return SUCCEEDED(CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(windows.GetAddressOf())))&&SUCCEEDED(windows->Revoke(cookie));
}
bool FileShellWindowAdapter::registerDirectory(const QString &directory){
    auto &s=*m_state;s.error.clear();const auto failed=[&](const char *stage,HRESULT status){s.error=QString("%1: 0x%2").arg(stage).arg(quint32(status),8,16,QChar('0'));return false;};
    if(!IsWindow(s.object->visible)||directory.isEmpty()||directory.size()>32768||directory.contains(QChar::Null))return failed("window-admission",E_INVALIDARG);
    if(!s.windows){const auto status=CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(s.windows.GetAddressOf()));if(FAILED(status))return failed("shell-windows",status);}
    PIDLIST_ABSOLUTE folder=nullptr;
    const auto native=QDir::toNativeSeparators(directory);
    if(FAILED(SHParseDisplayName(reinterpret_cast<LPCWSTR>(native.utf16()),nullptr,&folder,0,nullptr)))return false;
    VARIANT location{},root{};
    const auto itemStatus=InitVariantFromBuffer(folder,ILGetSize(folder),&location);
    if(FAILED(itemStatus)){CoTaskMemFree(folder);return failed("location",itemStatus);}
    revoke();long pending=0;
    const auto windowThread=GetWindowThreadProcessId(s.object->visible,nullptr);
    const auto status=s.windows->RegisterPending(windowThread,&location,&root,SWC_BROWSER,&pending);
    if(FAILED(status)){VariantClear(&location);CoTaskMemFree(folder);return failed("pending",status);}
    long cookie=0;const auto registered=s.windows->Register(static_cast<IWebBrowser2 *>(s.object),HandleToLong(s.object->visible),SWC_BROWSER,&cookie);
    if(FAILED(registered)){VariantClear(&location);s.windows->Revoke(pending);CoTaskMemFree(folder);return failed("register",registered);}
    // Publish the folder before OnNavigate can expose this COM object to a
    // reentrant SelectItem call. Previously that call could see the old folder.
    CoTaskMemFree(s.object->folder);s.object->folder=folder;s.object->directory=directory;folder=nullptr;
    const auto navigated=s.windows->OnNavigate(cookie,&location);VariantClear(&location);
    if(cookie!=pending){
        if(SUCCEEDED(navigated)&&s.alternateWindow)s.pending[0]=pending;
        else s.windows->Revoke(pending);
    }
    if(FAILED(navigated)){s.windows->Revoke(cookie);return failed("navigate",navigated);}
    s.cookie=cookie;s.cookies[0]=cookie;
    // Desktop ParseDisplayName can produce a different absolute PIDL for a
    // profile folder (notably Downloads). Shell lookup compares PIDL identity,
    // not the filesystem path. The bootstrap owns a distinct native identity
    // for the alias so its view resolves child PIDLs against the matching root.
    Microsoft::WRL::ComPtr<IShellFolder> desktop;PIDLIST_ABSOLUTE alternate=nullptr;
    auto editable=native;const auto freeAlternate=qScopeGuard([&]{CoTaskMemFree(alternate);});
    if(SUCCEEDED(SHGetDesktopFolder(&desktop))&&SUCCEEDED(desktop->ParseDisplayName(nullptr,nullptr,reinterpret_cast<LPWSTR>(editable.data()),nullptr,&alternate,nullptr))&&alternate&&!ILIsEqual(s.object->folder,alternate)){
        VARIANT alias{},empty{};const auto encoded=InitVariantFromBuffer(alternate,ILGetSize(alternate),&alias);
        if(SUCCEEDED(encoded)){
            auto *object=s.object;
            if(s.alternateWindow){
                if(!s.alternate)s.alternate=new WindowObject;
                object=s.alternate;object->visible=s.alternateWindow;object->directory=directory;object->bootstrap=true;
                object->selection=s.object->selection;object->activate=s.object->activate;
                CoTaskMemFree(object->folder);object->folder=std::exchange(alternate,nullptr);
            }
            long pendingAlias=0,aliasCookie=0;
            const auto aliasThread=GetWindowThreadProcessId(object->visible,nullptr);
            auto aliasStatus=s.windows->RegisterPending(aliasThread,&alias,&empty,SWC_BROWSER,&pendingAlias);
            if(SUCCEEDED(aliasStatus))aliasStatus=s.windows->Register(static_cast<IWebBrowser2 *>(object),HandleToLong(object->visible),SWC_BROWSER,&aliasCookie);
            if(SUCCEEDED(aliasStatus))aliasStatus=s.windows->OnNavigate(aliasCookie,&alias);
            VariantClear(&alias);
            if(pendingAlias&&pendingAlias!=aliasCookie){
                if(SUCCEEDED(aliasStatus)&&s.alternateWindow)s.pending[1]=pendingAlias;
                else s.windows->Revoke(pendingAlias);
            }
            if(SUCCEEDED(aliasStatus))s.cookies[1]=aliasCookie;
            else {
                if(aliasCookie)s.windows->Revoke(aliasCookie);
                failed("alternate-location",aliasStatus);
                if(!s.alternateWindow){revoke();return false;}
            }
        }else {
            failed("alternate-encoding",encoded);
            if(!s.alternateWindow){revoke();return false;}
        }
    }
    return true;
}
#else
class FileShellWindowAdapter::State {};
FileShellWindowAdapter::FileShellWindowAdapter(quintptr,Selection,std::function<void()>,quintptr):m_state(std::make_unique<State>()){}
FileShellWindowAdapter::~FileShellWindowAdapter()=default;
bool FileShellWindowAdapter::registerDirectory(const QString &){return false;}
void FileShellWindowAdapter::revoke(){}
long FileShellWindowAdapter::cookie()const{return 0;}
QList<long> FileShellWindowAdapter::cookies()const{return {};}
QString FileShellWindowAdapter::error()const{return "platform";}
bool FileShellWindowAdapter::revokeCookie(long){return false;}
#endif
