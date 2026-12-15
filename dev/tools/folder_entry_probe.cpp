// Read the default Shell verb of an owned empty directory; never invoke it.
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>

int main(){
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 2;
    wchar_t root[MAX_PATH]{},guid[64]{};GUID id{};
    if(!GetTempPathW(MAX_PATH,root)||FAILED(CoCreateGuid(&id))||!StringFromGUID2(id,guid,64))return 3;
    const auto directory=std::wstring(root)+L"CRF-entry-probe-"+guid;
    if(!CreateDirectoryW(directory.c_str(),nullptr))return 4;
    HRESULT status=E_FAIL;std::string verb;
    {
        Microsoft::WRL::ComPtr<IShellFolder> desktop,parent;
        Microsoft::WRL::ComPtr<IContextMenu> context;
        PIDLIST_ABSOLUTE item=nullptr;PCUITEMID_CHILD child=nullptr;
        status=SHParseDisplayName(directory.c_str(),nullptr,&item,0,nullptr);
        if(SUCCEEDED(status)){
            Microsoft::WRL::ComPtr<IShellItem> shellItem;Microsoft::WRL::ComPtr<IQueryAssociations> association;
            auto query=SHCreateItemFromIDList(item,IID_PPV_ARGS(&shellItem));
            if(SUCCEEDED(query))query=shellItem->BindToHandler(nullptr,BHID_AssociationArray,IID_PPV_ARGS(&association));
            std::printf("item-association-status=0x%08lx\n",unsigned long(query));
            if(SUCCEEDED(query))for(const auto *extra:{static_cast<const wchar_t *>(nullptr),L"open",L"opennewwindow"}){
                wchar_t command[32768]{};DWORD length=32768;
                query=association->GetString(ASSOCF_NONE,ASSOCSTR_COMMAND,extra,command,&length);
                std::printf("association-command verb=%ls status=0x%08lx value=%ls\n",extra?extra:L"(default)",unsigned long(query),SUCCEEDED(query)?command:L"");
            }
        }
        if(SUCCEEDED(status))status=SHBindToParent(item,IID_PPV_ARGS(&parent),&child);
        if(SUCCEEDED(status))status=parent->GetUIObjectOf(nullptr,1,&child,IID_IContextMenu,nullptr,reinterpret_cast<void **>(context.GetAddressOf()));
        auto menu=CreatePopupMenu();
        if(SUCCEEDED(status)&&menu)status=context->QueryContextMenu(menu,0,1,0x7fff,CMF_NORMAL);
        if(SUCCEEDED(status)){
            const auto command=GetMenuDefaultItem(menu,FALSE,0);
            wchar_t text[512]{};
            status=command==UINT(-1)?E_FAIL:context->GetCommandString(command-1,GCS_VERBW,nullptr,reinterpret_cast<LPSTR>(text),512);
            if(SUCCEEDED(status)){for(const auto *p=text;*p;++p)verb+=*p<128?char(*p):'?';}
        }
        if(menu)DestroyMenu(menu);CoTaskMemFree(item);
    }
    RemoveDirectoryW(directory.c_str());CoUninitialize();
    std::printf("{\"status\":\"0x%08lx\",\"default_verb\":\"%s\",\"invoked\":false}\n",unsigned long(status),verb.c_str());
    return FAILED(status)?5:0;
}
