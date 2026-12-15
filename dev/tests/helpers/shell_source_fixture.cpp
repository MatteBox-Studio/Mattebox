#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <servprov.h>
#include <new>

namespace {
const CLSID ownerA={0x527b3441,0x4346,0x4cd7,{0x90,0x15,0x42,0x5b,0x90,0x45,0x17,0x61}};
const CLSID ownerB={0x527b3442,0x4346,0x4cd7,{0x90,0x15,0x42,0x5b,0x90,0x45,0x17,0x61}};
class Extension final:public IShellExtInit,public IContextMenu,public IObjectWithSite {
    LONG m_refs=1;bool m_first=false;IUnknown *m_site=nullptr;
public:
    explicit Extension(bool first):m_first(first){}
    ~Extension(){if(m_site)m_site->Release();}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void **out)override{
        if(!out)return E_POINTER;*out=nullptr;
        if(id==IID_IUnknown||id==IID_IShellExtInit)*out=static_cast<IShellExtInit *>(this);
        else if(id==IID_IContextMenu)*out=static_cast<IContextMenu *>(this);
        else if(id==IID_IObjectWithSite)*out=static_cast<IObjectWithSite *>(this);else return E_NOINTERFACE;
        AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return InterlockedIncrement(&m_refs);}
    ULONG STDMETHODCALLTYPE Release()override{const auto n=InterlockedDecrement(&m_refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE Initialize(PCIDLIST_ABSOLUTE,IDataObject *,HKEY)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown *site)override{if(site)site->AddRef();if(m_site)m_site->Release();m_site=site;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetSite(REFIID id,void **out)override{return m_site?m_site->QueryInterface(id,out):E_FAIL;}
    HRESULT STDMETHODCALLTYPE QueryContextMenu(HMENU menu,UINT index,UINT first,UINT,UINT)override{
        wchar_t required[4]{};if(GetEnvironmentVariableW(L"CRF_SOURCE_FIXTURE_SITE",required,4)){
            IServiceProvider *provider=nullptr;IFolderView *view=nullptr;IShellFolder *folder=nullptr;
            const bool okay=m_site&&SUCCEEDED(m_site->QueryInterface(IID_PPV_ARGS(&provider)))&&SUCCEEDED(provider->QueryService(SID_SFolderView,IID_PPV_ARGS(&view)))&&SUCCEEDED(view->GetFolder(IID_PPV_ARGS(&folder)));
            if(folder)folder->Release();if(view)view->Release();if(provider)provider->Release();if(!okay)return E_FAIL;
        }
        return InsertMenuW(menu,index,MF_BYPOSITION|MF_STRING,first,L"CRF provider collision")?MAKE_HRESULT(SEVERITY_SUCCESS,0,1):E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE InvokeCommand(LPCMINVOKECOMMANDINFO)override{
        wchar_t path[32768]{};const auto size=GetEnvironmentVariableW(m_first?L"CRF_SOURCE_FIXTURE_A":L"CRF_SOURCE_FIXTURE_B",path,32768);
        if(!size||size>=32768)return E_FAIL;const auto file=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return HRESULT_FROM_WIN32(GetLastError());DWORD written=0;const char marker=m_first?'A':'B';
        const bool okay=WriteFile(file,&marker,1,&written,nullptr)&&written==1;CloseHandle(file);return okay?S_OK:E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE GetCommandString(UINT_PTR,UINT type,UINT *,LPSTR name,UINT length)override{
        if(type==GCS_VERBW){wcsncpy_s(reinterpret_cast<wchar_t *>(name),length,L"crf_provider_collision",_TRUNCATE);return S_OK;}
        if(type==GCS_VERBA){strncpy_s(name,length,"crf_provider_collision",_TRUNCATE);return S_OK;}return E_NOTIMPL;
    }
};
class Factory final:public IClassFactory {
    LONG m_refs=1;bool m_first=false;
public:
    explicit Factory(bool first):m_first(first){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void **out)override{if(!out)return E_POINTER;*out=nullptr;if(id!=IID_IUnknown&&id!=IID_IClassFactory)return E_NOINTERFACE;*out=this;AddRef();return S_OK;}
    ULONG STDMETHODCALLTYPE AddRef()override{return InterlockedIncrement(&m_refs);}
    ULONG STDMETHODCALLTYPE Release()override{const auto n=InterlockedDecrement(&m_refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown *outer,REFIID id,void **out)override{if(outer)return CLASS_E_NOAGGREGATION;auto *object=new(std::nothrow) Extension(m_first);if(!object)return E_OUTOFMEMORY;const auto result=object->QueryInterface(id,out);object->Release();return result;}
    HRESULT STDMETHODCALLTYPE LockServer(BOOL)override{return S_OK;}
};
}
STDAPI DllGetClassObject(REFCLSID clsid,REFIID id,void **out){
    if(clsid!=ownerA&&clsid!=ownerB)return CLASS_E_CLASSNOTAVAILABLE;auto *factory=new(std::nothrow) Factory(clsid==ownerA);
    if(!factory)return E_OUTOFMEMORY;const auto result=factory->QueryInterface(id,out);factory->Release();return result;
}
STDAPI DllCanUnloadNow(){return S_FALSE;}
