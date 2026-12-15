// Read-only native association inventory; never invokes a registered application.
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <cstdio>
#include <cwchar>
#include <initializer_list>
using Microsoft::WRL::ComPtr;
int wmain(int argc,wchar_t **argv){
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 1;
    for(int arg=1;arg<argc;++arg)for(auto filter:{ASSOC_FILTER_NONE,ASSOC_FILTER_RECOMMENDED}){
        ComPtr<IEnumAssocHandlers> entries;const auto status=SHAssocEnumHandlers(argv[arg],filter,entries.GetAddressOf());
        std::wprintf(L"EXT %ls FILTER %d STATUS %08lx\n",argv[arg],int(filter),status);
        if(FAILED(status))continue;
        for(int i=0;i<64;++i){ComPtr<IAssocHandler> handler;if(entries->Next(1,handler.GetAddressOf(),nullptr)!=S_OK)break;
            LPWSTR name=nullptr,title=nullptr;handler->GetName(&name);handler->GetUIName(&title);
            std::wprintf(L"  recommended=%d name=%ls title=%ls\n",handler->IsRecommended()==S_OK,name?name:L"",title?title:L"");
            CoTaskMemFree(name);CoTaskMemFree(title);
        }
    }
    CoUninitialize();return 0;
}
