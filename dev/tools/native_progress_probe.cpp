// Standalone isolated-desktop experiment. Never linked into the product.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <UIAutomation.h>
#include <dwmapi.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

using Microsoft::WRL::ComPtr;
static bool invokeReplacement(){
    HWND dialog=nullptr;EnumWindows([](HWND h,LPARAM value)->BOOL{char cls[96]{};DWORD pid=0;GetClassNameA(h,cls,96);GetWindowThreadProcessId(h,&pid);
        if(pid==GetCurrentProcessId()&&IsWindowVisible(h)&&strcmp(cls,"OperationStatusWindow")==0){*reinterpret_cast<HWND *>(value)=h;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&dialog));
    if(!dialog)return false;
    ComPtr<IUIAutomation> automation;ComPtr<IUIAutomationElement> root;ComPtr<IUIAutomationCondition> condition;ComPtr<IUIAutomationElementArray> children;
    auto hr=CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(automation.GetAddressOf()));
    if(SUCCEEDED(hr))hr=automation->ElementFromHandle(dialog,root.GetAddressOf());
    if(SUCCEEDED(hr))hr=automation->CreateTrueCondition(condition.GetAddressOf());
    if(SUCCEEDED(hr))hr=root->FindAll(TreeScope_Descendants,condition.Get(),children.GetAddressOf());
    if(FAILED(hr)){std::fprintf(stderr,"uia-search-failed=%08lx\n",hr);return false;}
    int count=0;children->get_Length(&count);
    for(int i=0;i<count;++i){ComPtr<IUIAutomationElement> element;if(FAILED(children->GetElement(i,element.GetAddressOf())))continue;
        BSTR name=nullptr;element->get_CurrentName(&name);if(!name)continue;
        std::fprintf(stderr,"uia-name-u16=");for(auto *ch=name;*ch;++ch)std::fprintf(stderr,"%04x,",unsigned(*ch));std::fprintf(stderr,"\n");
        const bool replacement=wcsstr(name,L"\u66ff\u6362")!=nullptr;SysFreeString(name);if(!replacement)continue;
        ComPtr<IUIAutomationInvokePattern> invoke;hr=element->GetCurrentPatternAs(UIA_InvokePatternId,IID_PPV_ARGS(invoke.GetAddressOf()));
        if(SUCCEEDED(hr)){hr=invoke->Invoke();std::fprintf(stderr,"uia-replace-invoke=%08lx\n",hr);return SUCCEEDED(hr);}
    }return false;
}
struct Probe {
    HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    HANDLE stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    IStream *stream=nullptr;
    HRESULT create=E_FAIL,start=E_FAIL,marshal=E_FAIL;
    std::atomic<bool> cancelled{false},clicked{false};
    std::atomic<int> visibleWindows{0},visibleButtons{0};
    std::atomic<bool> dumped{false};
    std::atomic<bool> requestCancel{false};
    bool drainAfterStop=false;
    bool disableTransitions=false;
    HWND owner=nullptr;
};
static BOOL CALLBACK clickCancel(HWND hwnd,LPARAM value){
    auto *probe=reinterpret_cast<Probe *>(value);
    DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);wchar_t windowClass[32]{};GetClassNameW(hwnd,windowClass,32);
    if(!IsWindowVisible(hwnd)||pid!=GetCurrentProcessId()||wcscmp(windowClass,L"#32770")!=0)return TRUE;
    ++probe->visibleWindows;
    if(!probe->dumped){char title[128]{},name[128]{};GetWindowTextA(hwnd,title,128);GetClassNameA(hwnd,name,128);std::fprintf(stderr,"visible-window class=%s title=%s\n",name,title);}
    EnumChildWindows(hwnd,[](HWND child,LPARAM ptr)->BOOL{
        auto *p=reinterpret_cast<Probe *>(ptr);wchar_t name[40]{};GetClassNameW(child,name,40);
        if(IsWindowVisible(child)&&_wcsicmp(name,L"Button")==0){++p->visibleButtons;if(!p->dumped){char text[128]{};GetWindowTextA(child,text,128);std::fprintf(stderr,"visible-button id=%d title=%s\n",GetDlgCtrlID(child),text);}}
        wchar_t label[128]{};GetWindowTextW(child,label,128);
        const bool cancel=GetDlgCtrlID(child)==IDCANCEL||wcsstr(label,L"\u53d6\u6d88")||wcsstr(label,L"Cancel");
        if(IsWindowVisible(child)&&cancel&&_wcsicmp(name,L"Button")==0){
            p->clicked=true;PostMessageW(child,BM_CLICK,0,0);return FALSE;
        }return TRUE;
    },reinterpret_cast<LPARAM>(probe));
    return !probe->clicked;
}
static void progressThread(Probe *p){
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))){SetEvent(p->ready);return;}
    ComPtr<IOperationsProgressDialog> dialog;
    p->create=CoCreateInstance(CLSID_ProgressDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(dialog.GetAddressOf()));
    if(SUCCEEDED(p->create)){
        dialog->SetOperation(SPACTION_COPYING);dialog->SetMode(PDM_PREFLIGHT|PDM_INDETERMINATE);
        p->start=dialog->StartProgressDialog(p->owner,OPPROGDLG_DEFAULT);
        if(SUCCEEDED(p->start))p->marshal=CoMarshalInterThreadInterfaceInStream(IID_IOperationsProgressDialog,dialog.Get(),&p->stream);
    }
    SetEvent(p->ready);const auto started=GetTickCount64();
    for(;;){
        if(MsgWaitForMultipleObjects(1,&p->stop,FALSE,50,QS_ALLINPUT)==WAIT_OBJECT_0)break;
        MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        if(p->requestCancel&&!p->clicked&&GetTickCount64()-started>500){EnumWindows(clickCancel,reinterpret_cast<LPARAM>(p));if(p->visibleWindows>0)p->dumped=true;}
        if(dialog){PDOPSTATUS status=PDOPS_RUNNING;if(SUCCEEDED(dialog->GetOperationStatus(&status))&&status==PDOPS_CANCELLED)p->cancelled=true;}
    }
    HWND before=nullptr;std::pair<HWND,HWND *> lookup{p->owner,&before};
    EnumWindows([](HWND h,LPARAM value)->BOOL{auto pair=reinterpret_cast<std::pair<HWND,HWND *> *>(value);wchar_t name[32]{};DWORD pid=0;
        GetClassNameW(h,name,32);GetWindowThreadProcessId(h,&pid);
        if(pid==GetCurrentProcessId()&&IsWindowVisible(h)&&wcscmp(name,L"#32770")==0&&GetWindow(h,GW_OWNER)==pair->first){*pair->second=h;return FALSE;}return TRUE;},
        reinterpret_cast<LPARAM>(&lookup));
    if(p->disableTransitions&&before){BOOL disabled=TRUE;const auto hr=DwmSetWindowAttribute(before,DWMWA_TRANSITIONS_FORCEDISABLED,&disabled,sizeof(disabled));std::fprintf(stderr,"disable-transitions hr=%08lx\n",hr);}
    const auto stopped=dialog?dialog->StopProgressDialog():E_FAIL;
    std::fprintf(stderr,"stop-window hwnd=%p hr=%08lx tick=%llu exists=%d visible=%d\n",before,stopped,GetTickCount64(),int(IsWindow(before)),int(IsWindowVisible(before)));std::fflush(stderr);
    if(p->drainAfterStop&&before){const auto until=GetTickCount64()+2000;
        while(IsWindow(before)&&IsWindowVisible(before)&&GetTickCount64()<until){MsgWaitForMultipleObjects(0,nullptr,FALSE,20,QS_ALLINPUT);MSG msg;
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
        std::fprintf(stderr,"stop-drain hwnd=%p tick=%llu exists=%d visible=%d\n",before,GetTickCount64(),int(IsWindow(before)),int(IsWindowVisible(before)));std::fflush(stderr);}
    dialog.Reset();CoUninitialize();
}
int wmain(int argc,wchar_t **argv){
    if(argc!=3)return 2;
    const std::filesystem::path directory(argv[1]);const std::wstring mode(argv[2]);const bool drain=mode==L"separate-drain-replace"||mode==L"separate-no-transition",replace=mode==L"separate-replace"||drain;
    const bool separate=mode==L"separate"||mode==L"separate-cancel"||mode==L"separate-conflict"||replace;
    const bool cancel=mode==L"cancel"||mode==L"separate-cancel",conflict=mode==L"conflict"||mode==L"conflict-default"||mode==L"conflict-owned"||mode==L"separate-conflict"||replace;
    const bool plain=mode==L"conflict-default",owned=mode==L"conflict-owned"||separate;
    if(!std::filesystem::is_directory(directory)||std::filesystem::is_symlink(directory)||!std::filesystem::is_empty(directory))return 3;
    auto src=directory/L"input.bin",dst=directory/L"destination";src.make_preferred();dst.make_preferred();
    if(!std::filesystem::create_directory(dst))return 4;{std::ofstream out(src,std::ios::binary);if(!out)return 4;out<<"isolated-fixture";}
    if(conflict){std::ofstream out(dst/L"input.bin",std::ios::binary);out<<"existing";}
    HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),unmarshal=E_FAIL,attach=E_FAIL,perform=E_FAIL,sourceHr=E_FAIL,targetHr=E_FAIL,copyHr=E_FAIL;
    HWND owner=owned?CreateWindowExW(0,L"STATIC",L"Owned probe window",WS_OVERLAPPEDWINDOW|WS_VISIBLE,100,100,500,350,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr):nullptr;
    Probe p;p.requestCancel=cancel;p.owner=owner;p.drainAfterStop=drain;p.disableTransitions=mode==L"separate-no-transition";std::thread thread;if(!plain){thread=std::thread(progressThread,&p);WaitForSingleObject(p.ready,5000);}
    std::atomic<bool> monitorStop{false};std::thread monitor;
    if(conflict)monitor=std::thread([&]{for(int sample=0;sample<140&&!monitorStop;++sample){
        std::fprintf(stderr,"window-sample %d\n",sample);EnumWindows([](HWND h,LPARAM value)->BOOL{if(IsWindowVisible(h)){char cls[96]{};wchar_t title[128]{};DWORD pid=0;GetClassNameA(h,cls,96);GetWindowTextW(h,title,128);GetWindowThreadProcessId(h,&pid);std::fprintf(stderr,"window tick=%llu hwnd=%p pid=%lu class=%s title-u16=",GetTickCount64(),h,pid,cls);for(auto *ch=title;*ch;++ch)std::fprintf(stderr,"%04x,",unsigned(*ch));std::fprintf(stderr," owner=%p enabled=%d\n",GetWindow(h,GW_OWNER),int(IsWindowEnabled(h)));if(value==70&&pid==GetCurrentProcessId())EnumChildWindows(h,[](HWND child,LPARAM)->BOOL{char name[96]{};wchar_t title[128]{};GetClassNameA(child,name,96);GetWindowTextW(child,title,128);if(IsWindowVisible(child)){std::fprintf(stderr," child class=%s id=%d title-u16=",name,GetDlgCtrlID(child));for(auto *ch=title;*ch;++ch)std::fprintf(stderr,"%04x,",unsigned(*ch));std::fprintf(stderr,"\n");}return TRUE;},0);}return TRUE;},sample);if(sample==90&&!plain&&!separate){EnumWindows(clickCancel,reinterpret_cast<LPARAM>(&p));std::fprintf(stderr,"conflict-cancel-clicked=%d\n",int(p.clicked.load()));}if(sample==90&&(plain||separate)&&!replace)EnumWindows([](HWND h,LPARAM)->BOOL{char cls[96]{};DWORD pid=0;GetClassNameA(h,cls,96);GetWindowThreadProcessId(h,&pid);if(pid==GetCurrentProcessId()&&strcmp(cls,"OperationStatusWindow")==0){PostMessageW(h,WM_CLOSE,0,0);std::fprintf(stderr,"conflict-close-posted=1\n");}return TRUE;},0);if(sample==90&&replace){const auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);const bool invoked=SUCCEEDED(init)&&invokeReplacement();std::fprintf(stderr,"uia-replace-attempt=%d\n",int(invoked));if(SUCCEEDED(init))CoUninitialize();}std::fflush(stderr);Sleep(50);}});
    ComPtr<IOperationsProgressDialog> progress;
    if(SUCCEEDED(init)&&p.stream){unmarshal=CoGetInterfaceAndReleaseStream(p.stream,IID_PPV_ARGS(progress.GetAddressOf()));p.stream=nullptr;}
    // Controlled preparation stall; the owning STA keeps dispatching messages.
    const auto preparationUntil=GetTickCount64()+2500;
    while(GetTickCount64()<preparationUntil){MsgWaitForMultipleObjects(0,nullptr,FALSE,50,QS_ALLINPUT);MSG msg;
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
    bool skipped=false;BOOL aborted=FALSE;
    if(separate){std::fprintf(stderr,"preparation-progress-stop-begin tick=%llu\n",GetTickCount64());std::fflush(stderr);
        progress.Reset();SetEvent(p.stop);if(thread.joinable())thread.join();
        std::fprintf(stderr,"preparation-progress-stop-end tick=%llu cancelled=%d\n",GetTickCount64(),int(p.cancelled.load()));std::fflush(stderr);}
    if((cancel||conflict)&&p.cancelled)skipped=true;
    else if(plain||separate||SUCCEEDED(unmarshal)){
        ComPtr<IFileOperation> operation;ComPtr<IShellItem> from,to;
        auto hr=CoCreateInstance(CLSID_FileOperation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(operation.GetAddressOf()));
        if(SUCCEEDED(hr))hr=operation->SetOperationFlags(FOF_NOCONFIRMMKDIR);
        if(SUCCEEDED(hr)&&owner)hr=operation->SetOwnerWindow(owner);
        if(SUCCEEDED(hr)&&!plain&&!separate){attach=operation->SetProgressDialog(progress.Get());hr=attach;}
        if(SUCCEEDED(hr)){sourceHr=SHCreateItemFromParsingName(src.c_str(),nullptr,IID_PPV_ARGS(from.GetAddressOf()));hr=sourceHr;}
        if(SUCCEEDED(hr)){targetHr=SHCreateItemFromParsingName(dst.c_str(),nullptr,IID_PPV_ARGS(to.GetAddressOf()));hr=targetHr;}
        if(SUCCEEDED(hr)){copyHr=operation->CopyItem(from.Get(),to.Get(),nullptr,nullptr);hr=copyHr;}
        if(SUCCEEDED(hr)){std::fprintf(stderr,"perform-begin\n");std::fflush(stderr);perform=operation->PerformOperations();std::fprintf(stderr,"perform-end\n");std::fflush(stderr);}else perform=hr;
        if(operation)operation->GetAnyOperationsAborted(&aborted);
    }
    progress.Reset();SetEvent(p.stop);if(thread.joinable())thread.join();monitorStop=true;if(monitor.joinable())monitor.join();if(owner)DestroyWindow(owner);if(SUCCEEDED(init))CoUninitialize();CloseHandle(p.stop);CloseHandle(p.ready);
    std::printf("create=%08lx start=%08lx marshal=%08lx unmarshal=%08lx attach=%08lx source=%08lx target=%08lx copy=%08lx perform=%08lx clicked=%d cancelled=%d skipped=%d aborted=%d copied=%d windows=%d buttons=%d\n",
        p.create,p.start,p.marshal,unmarshal,attach,sourceHr,targetHr,copyHr,perform,int(p.clicked.load()),int(p.cancelled.load()),int(skipped),int(aborted),int(std::filesystem::exists(dst/L"input.bin")),p.visibleWindows.load(),p.visibleButtons.load());
    return 0;
}
