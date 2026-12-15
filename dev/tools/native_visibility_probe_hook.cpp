// Feasibility fixture only. The hook is restricted to a directly owned child
// process and its private desktop; it never targets Explorer or user windows.
#include <windows.h>
#include <cwchar>

extern "C" __declspec(dllexport) void CALLBACK ProbeEvent(
    HWINEVENTHOOK,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD){
    if((event!=EVENT_OBJECT_CREATE&&event!=EVENT_OBJECT_SHOW)||object!=OBJID_WINDOW||child!=CHILDID_SELF)return;
    wchar_t name[80]{};
    if(!GetClassNameW(window,name,80)||std::wcscmp(name,L"CRF-Owned-Visibility-Probe"))return;
    // Native visibility changes can synchronously emit more accessibility events.
    static thread_local bool handling=false;
    if(handling)return;
    BYTE alpha=255;DWORD flags=0;COLORREF key=0;
    if(GetLayeredWindowAttributes(window,&key,&alpha,&flags)&&(flags&LWA_ALPHA)&&alpha==0)return;
    handling=true;
    SetPropW(window,L"CRF-Probe-Hook-Pid",reinterpret_cast<HANDLE>(ULONG_PTR(GetCurrentProcessId())));
    SetWindowLongPtrW(window,GWL_EXSTYLE,GetWindowLongPtrW(window,GWL_EXSTYLE)|WS_EX_LAYERED);
    SetLayeredWindowAttributes(window,0,0,LWA_ALPHA);
    handling=false;
}
BOOL WINAPI DllMain(HINSTANCE,DWORD,LPVOID){return TRUE;}
