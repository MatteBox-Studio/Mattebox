#pragma once
#ifdef Q_OS_WIN
#include <shlobj.h>
#include <shobjidl.h>
#include <servprov.h>
#include <wrl.h>

class BackgroundViewSite final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IFolderView, IServiceProvider> {
    Microsoft::WRL::ComPtr<IShellItem> m_folder;
    HRESULT folderAs(REFIID riid, void **out, bool ui) {
        if (!out) return E_POINTER;
        *out=nullptr;
        auto hr=m_folder.CopyTo(riid,out);
        if (SUCCEEDED(hr)) return hr;
        if (riid==IID_IShellItemArray) {
            Microsoft::WRL::ComPtr<IShellItemArray> items;
            hr=SHCreateShellItemArrayFromShellItem(m_folder.Get(),IID_PPV_ARGS(items.GetAddressOf()));
            return SUCCEEDED(hr)?items.CopyTo(riid,out):hr;
        }
        return m_folder->BindToHandler(nullptr,ui?BHID_SFUIObject:BHID_SFObject,riid,out);
    }
public:
    explicit BackgroundViewSite(IShellItem *folder):m_folder(folder){}
    IFACEMETHODIMP QueryService(REFGUID service,REFIID riid,void **out) override {
        if(!out)return E_POINTER;*out=nullptr;
        return service==SID_SFolderView?QueryInterface(riid,out):E_NOINTERFACE;
    }
    IFACEMETHODIMP GetCurrentViewMode(UINT *mode) override {if(!mode)return E_POINTER;*mode=FVM_DETAILS;return S_OK;}
    IFACEMETHODIMP SetCurrentViewMode(UINT) override{return S_OK;}
    IFACEMETHODIMP GetFolder(REFIID riid,void **out) override{return folderAs(riid,out,false);}
    IFACEMETHODIMP Item(int,PITEMID_CHILD *out) override {if(out)*out=nullptr;return E_INVALIDARG;}
    IFACEMETHODIMP ItemCount(UINT,int *count) override {if(!count)return E_POINTER;*count=0;return S_OK;}
    IFACEMETHODIMP Items(UINT flags,REFIID riid,void **out) override {
        const auto kind=flags&SVGIO_TYPE_MASK;
        if(kind==SVGIO_BACKGROUND)return folderAs(riid,out,true);
        if(out)*out=nullptr;return E_FAIL;
    }
    IFACEMETHODIMP GetSelectionMarkedItem(int *out) override {if(out)*out=-1;return E_FAIL;}
    IFACEMETHODIMP GetFocusedItem(int *out) override {if(out)*out=-1;return E_FAIL;}
    IFACEMETHODIMP GetItemPosition(PCUITEMID_CHILD,POINT *) override{return E_NOTIMPL;}
    IFACEMETHODIMP GetSpacing(POINT *) override{return E_NOTIMPL;}
    IFACEMETHODIMP GetDefaultSpacing(POINT *) override{return E_NOTIMPL;}
    IFACEMETHODIMP GetAutoArrange() override{return S_FALSE;}
    IFACEMETHODIMP SelectItem(int,DWORD) override{return S_OK;}
    IFACEMETHODIMP SelectAndPositionItems(UINT,PCUITEMID_CHILD_ARRAY,POINT *,DWORD) override{return S_OK;}
};
#endif
