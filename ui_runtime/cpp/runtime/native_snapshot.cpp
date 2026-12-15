#include "imported/crash_diagnostics.h"
#include <array>
#include <vector>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/syscall.h>
#include <unistd.h>
#include <csignal>
#endif

std::uintptr_t NativeDiagnostics::currentThreadId()noexcept{
#ifdef _WIN32
    return GetCurrentThreadId();
#else
    return std::uintptr_t(syscall(SYS_gettid));
#endif
}
bool NativeDiagnostics::nativeThreadResponsive(std::uintptr_t thread)noexcept{
#ifdef _WIN32
    bool responsive=false;
    EnumThreadWindows(DWORD(thread),[](HWND window,LPARAM value)->BOOL{
        if(IsWindowVisible(window)&&!IsHungAppWindow(window))*reinterpret_cast<bool *>(value)=true;
        return TRUE;
    },reinterpret_cast<LPARAM>(&responsive));
    return responsive;
#else
    (void)thread;return false;
#endif
}
bool NativeDiagnostics::captureSnapshot(std::uintptr_t guiThread)noexcept{
#ifdef _WIN32
    HANDLE target=nullptr;
    if(!DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),&target,
        SYNCHRONIZE|PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,TRUE,0))return false;
    struct Handle {HANDLE value;~Handle(){if(value)CloseHandle(value);}} guard{target};
    try{
        std::array<wchar_t,32768> path{};const auto length=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
        if(!length||length>=path.size())return false;
        const auto program=std::filesystem::path(path.data()).parent_path()/L"FrameDiagnostics.exe";
        // The installed native owner has the authoritative log directory. The
        // request is recorded there and the helper inherits only this process.
        const auto directory=NativeDiagnostics::diagnosticDirectory();if(directory.empty())return false;
        std::wstring command=L"\""+program.wstring()+L"\" --frame-capture-snapshot "+std::to_wstring(reinterpret_cast<std::uintptr_t>(target))+
            L" "+std::to_wstring(GetCurrentProcessId())+L" \""+directory.wstring()+L"\"";
        SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,1,0,&size);std::vector<unsigned char> storage(size);
        auto *attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if(!InitializeProcThreadAttributeList(attributes,1,0,&size))return false;
        struct Attributes {LPPROC_THREAD_ATTRIBUTE_LIST value;~Attributes(){DeleteProcThreadAttributeList(value);}} cleanup{attributes};
        if(!UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,&target,sizeof(target),nullptr,nullptr))return false;
        STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.StartupInfo.dwFlags=STARTF_USESHOWWINDOW;startup.StartupInfo.wShowWindow=SW_HIDE;startup.lpAttributeList=attributes;
        PROCESS_INFORMATION child{};
        if(!CreateProcessW(program.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&startup.StartupInfo,&child))return false;
        Handle process{child.hProcess},mainThread{child.hThread};
        if(WaitForSingleObject(child.hProcess,5000)!=WAIT_OBJECT_0){TerminateProcess(child.hProcess,124);WaitForSingleObject(child.hProcess,1000);return false;}
        DWORD code=1;return GetExitCodeProcess(child.hProcess,&code)&&code==0;
    }catch(...){return false;}
#else
    return syscall(SYS_tgkill,getpid(),pid_t(guiThread),SIGUSR2)==0;
#endif
}
