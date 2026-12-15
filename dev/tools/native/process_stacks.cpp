#include <windows.h>
#include <tlhelp32.h>
#include <dbghelp.h>
#include <cstdio>
#include <string>
#include <vector>

// Offline diagnostic for an explicitly owned executable; never injects input.
int wmain(int argc,wchar_t **argv){
    if(argc!=3)return 2;
    const DWORD pid=wcstoul(argv[1],nullptr,10);
    HANDLE process=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,FALSE,pid);
    if(!process)return 3;
    std::vector<wchar_t> path(32768);DWORD length=DWORD(path.size());
    if(!QueryFullProcessImageNameW(process,0,path.data(),&length)||
       std::wstring(path.data(),length).find(argv[2])==std::wstring::npos){CloseHandle(process);return 4;}
    SymSetOptions(SYMOPT_UNDNAME|SYMOPT_DEFERRED_LOADS|SYMOPT_FAIL_CRITICAL_ERRORS);
    if(!SymInitialize(process,"C:\\Windows\\System32",TRUE)){CloseHandle(process);return 5;}
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    THREADENTRY32 entry{};entry.dwSize=sizeof(entry);
    if(Thread32First(snapshot,&entry))do{
        if(entry.th32OwnerProcessID!=pid)continue;
        HANDLE thread=OpenThread(THREAD_GET_CONTEXT|THREAD_SUSPEND_RESUME|THREAD_QUERY_INFORMATION,FALSE,entry.th32ThreadID);
        if(!thread)continue;
        if(SuspendThread(thread)==DWORD(-1)){CloseHandle(thread);continue;}
        CONTEXT context{};context.ContextFlags=CONTEXT_FULL;
        std::vector<DWORD64> addresses;
        if(GetThreadContext(thread,&context)){
            STACKFRAME64 frame{};frame.AddrPC={context.Rip,0,AddrModeFlat};
            frame.AddrStack={context.Rsp,0,AddrModeFlat};frame.AddrFrame={context.Rbp,0,AddrModeFlat};
            addresses.push_back(context.Rip);
            for(int i=0;i<96;++i){
                if(!StackWalk64(IMAGE_FILE_MACHINE_AMD64,process,thread,&frame,&context,nullptr,
                               SymFunctionTableAccess64,SymGetModuleBase64,nullptr)||!frame.AddrPC.Offset)break;
                addresses.push_back(frame.AddrPC.Offset);
            }
        }
        ResumeThread(thread);CloseHandle(thread);
        std::printf("thread %lu\n",entry.th32ThreadID);
        for(const auto address:addresses){
            char storage[sizeof(SYMBOL_INFO)+MAX_SYM_NAME]{};
            auto *symbol=reinterpret_cast<SYMBOL_INFO *>(storage);symbol->SizeOfStruct=sizeof(*symbol);symbol->MaxNameLen=MAX_SYM_NAME;
            IMAGEHLP_MODULE64 module{};module.SizeOfStruct=sizeof(module);SymGetModuleInfo64(process,address,&module);
            DWORD64 displacement=0;
            if(SymFromAddr(process,address,&displacement,symbol))
                std::printf("  %s!%s+%llx\n",module.ModuleName,symbol->Name,displacement);
            else std::printf("  %s+%llx\n",module.ModuleName,address-module.BaseOfImage);
        }
    }while(Thread32Next(snapshot,&entry));
    CloseHandle(snapshot);SymCleanup(process);CloseHandle(process);return 0;
}
