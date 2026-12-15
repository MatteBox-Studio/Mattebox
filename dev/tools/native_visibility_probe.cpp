// Records native pre-show/paint ordering on an owned NON-INPUT desktop.
// This is not a physical compositor/no-flash certificate or production hook.
#include <windows.h>
#include <shellapi.h>
#include <dbghelp.h>
#include <imm.h>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
struct Counts {unsigned created=0,shows=0,unguardedShows=0,paints=0,unguardedPaints=0,injectedWindows=0;} counts;
std::wstring desktop(){
    wchar_t name[256]{};DWORD needed=0;
    if(!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,name,sizeof(name),&needed))return {};
    return name;
}
bool transparent(HWND window){
    if(!(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_LAYERED))return false;
    BYTE alpha=255;DWORD flags=0;COLORREF key=0;
    return GetLayeredWindowAttributes(window,&key,&alpha,&flags)&&(flags&LWA_ALPHA)&&alpha==0;
}
LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam){
    if(message==WM_WINDOWPOSCHANGING&&(reinterpret_cast<WINDOWPOS *>(lparam)->flags&SWP_SHOWWINDOW)){
        ++counts.shows;if(!transparent(window))++counts.unguardedShows;
    }
    if(message==WM_PAINT){
        ++counts.paints;if(IsWindowVisible(window)&&!transparent(window))++counts.unguardedPaints;
        PAINTSTRUCT paint{};const auto dc=BeginPaint(window,&paint);FillRect(dc,&paint.rcPaint,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));EndPaint(window,&paint);return 0;
    }
    return DefWindowProcW(window,message,wparam,lparam);
}
int child(const std::filesystem::path &report){
    // This fixture has no text controls. Private desktops cannot initialize the
    // interactive user's TSF/IME session; do not involve that unrelated service.
    ImmDisableIME(0);
    WNDCLASSW cls{};cls.lpfnWndProc=procedure;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"CRF-Owned-Visibility-Probe";cls.hbrBackground=static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    if(!RegisterClassW(&cls))return 20;
    for(int index=0;index<24;++index){
        auto window=CreateWindowExW(WS_EX_NOACTIVATE,cls.lpszClassName,L"Owned native visibility fixture",WS_OVERLAPPEDWINDOW|WS_VISIBLE,100,100,300,120,nullptr,nullptr,cls.hInstance,nullptr);
        if(!window)return 21;++counts.created;UpdateWindow(window);
        ShowWindow(window,SW_SHOWNOACTIVATE);SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);UpdateWindow(window);
        if(ULONG_PTR(GetPropW(window,L"CRF-Probe-Hook-Pid"))==GetCurrentProcessId())++counts.injectedWindows;
        DestroyWindow(window);
    }
    std::ofstream output(report);output<<"{\n  \"created\": "<<counts.created<<",\n  \"show_requests\": "<<counts.shows
        <<",\n  \"unguarded_show_requests\": "<<counts.unguardedShows<<",\n  \"paints\": "<<counts.paints
        <<",\n  \"unguarded_visible_paints\": "<<counts.unguardedPaints<<",\n  \"injected_windows\": "<<counts.injectedWindows
        <<",\n  \"physical_compositor_verified\": false\n}\n";
    return output?0:22;
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    if(desktop().rfind(L"CRoundedFrame-test-",0)!=0)return 10;
    int argc=0;auto **argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(!argv)return 11;
    if(argc==3&&std::wstring(argv[1])==L"--child")return child(argv[2]);
    if(argc!=4)return 12;
    const bool inContext=std::wstring(argv[1])==L"--in-context";
    if(!inContext&&std::wstring(argv[1])!=L"--out-of-context")return 13;
    auto module=LoadLibraryW(argv[2]);if(!module)return 14;
    auto callback=reinterpret_cast<WINEVENTPROC>(GetProcAddress(module,"ProbeEvent"));if(!callback)return 15;
    wchar_t self[32768]{};GetModuleFileNameW(nullptr,self,32768);
    std::wstring command=L"\""+std::wstring(self)+L"\" --child \""+argv[3]+L"\"";
    STARTUPINFOW start{sizeof(start)};auto name=desktop();start.lpDesktop=name.data();PROCESS_INFORMATION process{};
    if(!CreateProcessW(self,command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,nullptr,nullptr,&start,&process))return 16;
    const auto hook=SetWinEventHook(EVENT_OBJECT_CREATE,EVENT_OBJECT_SHOW,inContext?module:nullptr,callback,process.dwProcessId,0,inContext?WINEVENT_INCONTEXT:WINEVENT_OUTOFCONTEXT);
    if(!hook){TerminateProcess(process.hProcess,17);WaitForSingleObject(process.hProcess,5000);CloseHandle(process.hThread);CloseHandle(process.hProcess);FreeLibrary(module);return 17;}
    ResumeThread(process.hThread);CloseHandle(process.hThread);bool finished=false;
    while(!finished){
        const auto wait=MsgWaitForMultipleObjects(1,&process.hProcess,FALSE,10000,QS_ALLINPUT);
        if(wait==WAIT_OBJECT_0)finished=true;
        else if(wait==WAIT_OBJECT_0+1){MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}}
        else {
            auto dumpPath=std::filesystem::path(argv[3]);dumpPath+=".dmp";
            const auto dump=CreateFileW(dumpPath.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(dump!=INVALID_HANDLE_VALUE){MiniDumpWriteDump(process.hProcess,process.dwProcessId,dump,MINIDUMP_TYPE(MiniDumpNormal|MiniDumpWithThreadInfo),nullptr,nullptr,nullptr);CloseHandle(dump);}
            TerminateProcess(process.hProcess,18);WaitForSingleObject(process.hProcess,5000);finished=true;}
    }
    DWORD result=19;GetExitCodeProcess(process.hProcess,&result);CloseHandle(process.hProcess);UnhookWinEvent(hook);FreeLibrary(module);LocalFree(argv);
    return int(result);
}
