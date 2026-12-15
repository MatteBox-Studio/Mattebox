#include "file_manager_takeover.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QDir>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QTimer>
#include <algorithm>
#include <thread>
#include <atomic>
#include <utility>
#include <QFileInfo>
#include <QThread>
#include <QSemaphore>
#include <QUrl>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <exdisp.h>
#include <exdispid.h>
#include <servprov.h>
#include <ocidl.h>
#include <wrl/client.h>

namespace {
using Microsoft::WRL::ComPtr;
constexpr qsizetype frameLimit=1024*1024;
constexpr int maxCandidates=8;
class Events final:public IDispatch {
    std::atomic<ULONG> refs{1};
public:
    std::function<void()> registered;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void **out)override{
        if(!out)return E_POINTER;*out=nullptr;
        if(iid!=IID_IUnknown&&iid!=IID_IDispatch&&iid!=DIID_DShellWindowsEvents)return E_NOINTERFACE;
        *out=static_cast<IDispatch *>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release()override{auto n=--refs;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT *out)override{if(!out)return E_POINTER;*out=0;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT,LCID,ITypeInfo **)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID,LPOLESTR *,UINT,LCID,DISPID *)override{return DISP_E_UNKNOWNNAME;}
    HRESULT STDMETHODCALLTYPE Invoke(DISPID id,REFIID,LCID,WORD,DISPPARAMS *,VARIANT *,EXCEPINFO *,UINT *)override{
        if(id==DISPID_WINDOWREGISTERED&&registered)registered();return S_OK;
    }
};
bool cabinet(HWND window){wchar_t name[64]{};return GetClassNameW(window,name,64)&&wcscmp(name,L"CabinetWClass")==0;}
bool protectedWindow(HWND window){
    DWORD pid=0;GetWindowThreadProcessId(window,&pid);
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!process)return true;
    const auto close=qScopeGuard([&]{CloseHandle(process);});
    wchar_t image[32768]{};DWORD length=DWORD(std::size(image));
    if(!QueryFullProcessImageNameW(process,0,image,&length)||QFileInfo(QString::fromWCharArray(image,int(length))).fileName().compare("explorer.exe",Qt::CaseInsensitive)!=0)return true;
    HANDLE token=nullptr;if(!OpenProcessToken(process,TOKEN_QUERY,&token))return true;
    const auto closeToken=qScopeGuard([&]{CloseHandle(token);});TOKEN_ELEVATION elevation{};DWORD size=0;
    return !GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&size)||elevation.TokenIsElevated;
}
struct Location {QString path;QStringList selection;bool ready=false,valid=false;};
Location readLocation(IWebBrowser2 *browser,bool includeSelection){
    Location result;ComPtr<IServiceProvider> provider;if(!browser||FAILED(browser->QueryInterface(IID_PPV_ARGS(&provider)))||!provider)return result;
    ComPtr<IShellBrowser> shell;if(FAILED(provider->QueryService(SID_STopLevelBrowser,IID_PPV_ARGS(&shell)))||!shell)return result;
    ComPtr<IShellView> view;if(FAILED(shell->QueryActiveShellView(&view))||!view)return result;
    ComPtr<IFolderView2> folderView;if(FAILED(view.As(&folderView))||!folderView)return result;
    ComPtr<IPersistFolder2> folder;if(FAILED(folderView->GetFolder(IID_PPV_ARGS(&folder)))||!folder)return result;
    PIDLIST_ABSOLUTE pidl=nullptr;if(FAILED(folder->GetCurFolder(&pidl))||!pidl)return result;
    const auto freePidl=qScopeGuard([&]{CoTaskMemFree(pidl);});ComPtr<IShellItem> item;
    if(FAILED(SHCreateItemFromIDList(pidl,IID_PPV_ARGS(&item)))||!item)return result;
    SFGAOF flags=0;if(FAILED(item->GetAttributes(SFGAO_FILESYSTEM|SFGAO_FOLDER|SFGAO_STREAM,&flags)))return result;
    if((flags&(SFGAO_FILESYSTEM|SFGAO_FOLDER))!=(SFGAO_FILESYSTEM|SFGAO_FOLDER)||(flags&SFGAO_STREAM)){result.ready=true;return result;}
    PWSTR name=nullptr;if(FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&name)))return result;
    result.path=QString::fromWCharArray(name);CoTaskMemFree(name);
    if(!FileManagerTakeover::admitLocation(result.path,flags&SFGAO_FILESYSTEM,flags&SFGAO_FOLDER,flags&SFGAO_STREAM)){result.ready=true;return result;}
    if(!includeSelection){result.valid=true;return result;}
    ComPtr<IShellItemArray> selected;const auto status=folderView->GetSelection(FALSE,&selected);
    if(FAILED(status))return result;
    if(selected){DWORD count=0;if(FAILED(selected->GetCount(&count))||count>256)return result;
        for(DWORD i=0;i<count;++i){ComPtr<IShellItem> entry;if(FAILED(selected->GetItemAt(i,&entry))||!entry)return result;
            PWSTR path=nullptr;if(FAILED(entry->GetDisplayName(SIGDN_FILESYSPATH,&path)))return result;
            result.selection.append(QString::fromWCharArray(path));CoTaskMemFree(path);
        }
    }
    result.selection=FileManagerTakeover::selectionFor(result.path,result.selection,&result.valid);return result;
}
bool sameSelection(QStringList a,QStringList b){
    if(a.size()!=b.size())return false;
    for(const auto &path:a)if(std::none_of(b.cbegin(),b.cend(),[&](const QString &other){return FileManagerIntegration::sameDirectory(path,other);}))return false;
    return true;
}
QString navigationPath(IWebBrowser2 *browser){
    BSTR value=nullptr;if(FAILED(browser->get_LocationURL(&value)))return {};
    const auto release=qScopeGuard([&]{SysFreeString(value);});if(!value||SysStringLen(value)>32768)return {};
    const QUrl url(QString::fromWCharArray(value,SysStringLen(value)));
    if(!url.isLocalFile())return {};const auto path=url.toLocalFile();
    return FileManagerTakeover::admitLocation(path,true,true,false)?path:QString();
}
class KeyboardLane;
thread_local KeyboardLane *keyboardOwner=nullptr;
class KeyboardLane final:public QThread {
    std::atomic<DWORD> thread{0};std::atomic_bool stopping{false};bool taken=false;
public:
    std::function<void()> opened;
    std::function<void(bool,DWORD)> installed;
    void stop(){stopping=true;const auto id=thread.load();if(id)PostThreadMessageW(id,WM_QUIT,0,0);wait();}
    ~KeyboardLane()override{stop();}
    static LRESULT CALLBACK key(int code,WPARAM message,LPARAM data){
        auto *owner=keyboardOwner;
        if(code==HC_ACTION&&owner){const auto *event=reinterpret_cast<KBDLLHOOKSTRUCT *>(data);
            if(event->vkCode=='E'&&!(event->flags&LLKHF_INJECTED)){
                const bool down=message==WM_KEYDOWN||message==WM_SYSKEYDOWN;
                const auto verdict=FileManagerTakeover::keyDecision(event->vkCode,down,GetAsyncKeyState(VK_LWIN)<0||GetAsyncKeyState(VK_RWIN)<0,
                    GetAsyncKeyState(VK_SHIFT)<0,GetAsyncKeyState(VK_CONTROL)<0,GetAsyncKeyState(VK_MENU)<0,owner->taken);
                if(verdict==FileManagerTakeover::KeyDecision::Swallow)return 1;
                if(verdict==FileManagerTakeover::KeyDecision::Open){
                    INPUT mask[2]{};for(auto &input:mask){input.type=INPUT_KEYBOARD;input.ki.wVk=0xE8;}mask[1].ki.dwFlags=KEYEVENTF_KEYUP;SendInput(2,mask,sizeof(INPUT));
                    if(owner->opened)owner->opened();return 1;
                }
            }
        }
        return CallNextHookEx(nullptr,code,message,data);
    }
    void run()override{
        MSG message{};PeekMessageW(&message,nullptr,WM_USER,WM_USER,PM_NOREMOVE);thread=GetCurrentThreadId();
        if(stopping.load()){thread=0;return;}keyboardOwner=this;
        const auto hook=SetWindowsHookExW(WH_KEYBOARD_LL,key,GetModuleHandleW(nullptr),0);
        if(installed)installed(hook!=nullptr,hook?ERROR_SUCCESS:GetLastError());
        if(hook)while(!stopping.load()&&GetMessageW(&message,nullptr,0,0)>0){}
        if(hook)UnhookWindowsHookEx(hook);keyboardOwner=nullptr;taken=false;thread=0;
    }
};
class Watch final:public QObject {
public:
    enum class TabState { Pending, Single, Multiple };
    struct Candidate {
        ComPtr<IWebBrowser2> browser;
        HWND window=nullptr;
        quintptr visibilityToken=0;
        QString id;
        Location location;
        qint64 first=0,ready=-1,sent=-1;
        quint64 discoveryRevision=0;
        // First location probe overlaps the primary's recovery-lease setup.
        QString preparedPath;
        bool preparedFromView=false;
        quint64 preparedRevision=0;
        qint64 preparedAt=-1;
        unsigned matchingTabs=0;
        bool shift=false,hidden=false;
    };
    struct Bypass {QString directory;qint64 expires=0;};
    ComPtr<IShellWindows> windows;ComPtr<IConnectionPoint> point;ComPtr<Events> sink;DWORD cookie=0;
    QSet<quintptr> seen;QList<Candidate> candidates;QList<Bypass> bypasses;
    QHash<QString,qint64> hotkeys;
    QTimer fast,slow,capability;QElapsedTimer clock;QFile output;std::unique_ptr<KeyboardLane> keyboard;
    quint64 next=0;qint64 lookingUntil=0;bool queued=false,advancing=false,scanning=false,committing=false;QString testRoot;
    QList<QVariantMap> deferredCommands;
    quint64 shellRevision=0;
    std::atomic_uint queuedHotkeys{0};
    Watch(){clock.start();output.open(stdout,QIODevice::WriteOnly);testRoot=qEnvironmentVariable("CRF_TAKEOVER_TEST_ROOT");
        fast.setInterval(10);slow.setInterval(2000);capability.setInterval(30000);
        connect(&fast,&QTimer::timeout,this,[this]{if(clock.elapsed()<lookingUntil)scan(false);advance();if(candidates.isEmpty()&&clock.elapsed()>=lookingUntil)fast.stop();});
        connect(&slow,&QTimer::timeout,this,[this]{if(!scan(false)){disconnectShell();if(connectShell())scan(true);}advance();});
        connect(&capability,&QTimer::timeout,this,[this]{updateHook();});
    }
    ~Watch(){for(const auto &c:candidates)restore(c);keyboard.reset();disconnectShell();}
    void restore(const Candidate &c){
        if(c.hidden&&c.visibilityToken&&IsWindow(c.window)&&quintptr(GetPropW(c.window,L"CRoundedFrame.Takeover.VisibilityLease"))==c.visibilityToken){
            RemovePropW(c.window,L"CRoundedFrame.Takeover.VisibilityLease");RemovePropW(c.window,L"CRoundedFrame.Takeover.HideRequested");ShowWindowAsync(c.window,SW_SHOWNA);
        }
        send({{"operation","visibility-release"},{"id",c.id},{"closed",false}});
    }
    void send(const QVariantMap &row){auto bytes=QJsonDocument::fromVariant(row).toJson(QJsonDocument::Compact)+'\n';if(bytes.size()<=frameLimit){output.write(bytes);output.flush();}}
    void diagnostic(const Candidate &c,const char *stage,const char *result,HRESULT status=S_OK){
        send({{"operation","diagnostic"},{"id",c.id},{"stage",stage},{"result",result},{"source","explorer"},
            {"selection",c.location.selection.size()},{"elapsed",clock.elapsed()-c.first},{"native",qlonglong(status)}});
    }
    void disconnectShell(){if(point&&cookie)point->Unadvise(cookie);cookie=0;point.Reset();sink.Reset();windows.Reset();}
    bool connectShell(){
        if(FAILED(CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&windows))))return false;
        ComPtr<IConnectionPointContainer> container;
        if(SUCCEEDED(windows.As(&container))&&SUCCEEDED(container->FindConnectionPoint(DIID_DShellWindowsEvents,&point))){
            sink.Attach(new Events);sink->registered=[this]{++shellRevision;if(queued)return;queued=true;QMetaObject::invokeMethod(this,[this]{queued=false;lookingUntil=clock.elapsed()+2000;scan(false);advance();fast.start();},Qt::QueuedConnection);};
            if(FAILED(point->Advise(sink.Get(),&cookie)))cookie=0;
        }
        send({{"operation","diagnostic"},{"stage","shell-connect"},{"result",cookie?"events":"recovery-scan"}});return true;
    }
    bool scan(bool seed){
        if(scanning||advancing||committing)return true;scanning=true;const auto scanningDone=qScopeGuard([this]{scanning=false;drainCommands();});
        const auto revision=++shellRevision;
        if(!windows)return false;long count=0;if(FAILED(windows->get_Count(&count)))return false;
        // Observe every pre-existing cabinet HWND, even if its tab has not yet
        // appeared in IShellWindows. A later tab never makes that HWND eligible.
        if(seed)EnumWindows([](HWND hwnd,LPARAM data)->BOOL{if(cabinet(hwnd))reinterpret_cast<Watch *>(data)->seen.insert(quintptr(hwnd));return TRUE;},reinterpret_cast<LPARAM>(this));
        for(auto it=seen.begin();it!=seen.end();)if(!IsWindow(reinterpret_cast<HWND>(*it)))it=seen.erase(it);else ++it;
        if(count>4096||seen.size()>4096)return true;
        bool complete=true;
        for(auto &candidate:candidates)candidate.matchingTabs=0;
        for(long i=0;i<count;++i){VARIANT index{};index.vt=VT_I4;index.lVal=i;ComPtr<IDispatch> dispatch;
            if(FAILED(windows->Item(index,&dispatch))){complete=false;continue;}
            if(!dispatch)continue;
            ComPtr<IWebBrowser2> browser;if(FAILED(dispatch.As(&browser))||!browser)continue;
            SHANDLE_PTR raw=0;
            if(FAILED(browser->get_HWND(&raw))){complete=false;continue;}
            const auto hwnd=reinterpret_cast<HWND>(raw);
            for(auto &candidate:candidates)if(candidate.window==hwnd)++candidate.matchingTabs;
            if(!cabinet(hwnd)||seen.contains(quintptr(hwnd)))continue;seen.insert(quintptr(hwnd));if(seed)continue;
            lookingUntil=0; // the registration is now enumerable; finish this scan only
            Candidate c;c.browser=browser;c.window=hwnd;c.id=QString::number(++next);c.first=clock.elapsed();c.shift=GetAsyncKeyState(VK_SHIFT)<0;
            c.matchingTabs=1;
            if(candidates.size()+hotkeys.size()>=maxCandidates){diagnostic(c,"admission","busy");continue;}
            if(c.shift||protectedWindow(hwnd)){diagnostic(c,"admission",c.shift?"shift-bypass":"protected-window");continue;}
            DWORD pid=0;const auto thread=GetWindowThreadProcessId(hwnd,&pid);
            send({{"operation","prepare-visibility"},{"id",c.id},{"window",QString::number(quintptr(hwnd))},{"pid",quint32(pid)},{"thread",quint32(thread)}});
            diagnostic(c,"admission","new-window");candidates.append(std::move(c));fast.start();
        }
        long finalCount=0;
        if(complete&&SUCCEEDED(windows->get_Count(&finalCount))&&finalCount==count&&revision==shellRevision){
            for(auto &candidate:candidates)candidate.discoveryRevision=revision;
        }
        return true;
    }
    bool allowed(const QString &path)const{
        if(testRoot.isEmpty())return true;const auto root=QDir::cleanPath(QDir::fromNativeSeparators(testRoot)),item=QDir::cleanPath(QDir::fromNativeSeparators(path));
        return item.compare(root,Qt::CaseInsensitive)==0||item.startsWith(root.endsWith('/')?root:root+'/',Qt::CaseInsensitive);
    }
    bool takeBypass(const QString &path){
        const auto now=clock.elapsed();bypasses.removeIf([now](const Bypass &b){return now>=b.expires;});
        for(auto it=bypasses.begin();it!=bypasses.end();++it)if(FileManagerIntegration::sameDirectory(it->directory,path)){bypasses.erase(it);return true;}return false;
    }
    TabState tabState(HWND window)const{
        if(!windows)return TabState::Pending;
        long count=0;if(FAILED(windows->get_Count(&count))||count>4096)return TabState::Pending;
        int matches=0;
        for(long i=0;i<count;++i){VARIANT index{};index.vt=VT_I4;index.lVal=i;ComPtr<IDispatch> dispatch;
            const HRESULT itemStatus=windows->Item(index,&dispatch);
            if(FAILED(itemStatus))return TabState::Pending;
            // Count includes vacant registration slots on the live desktop.
            // A successful lookup with no dispatch is not an unknown tab.
            if(!dispatch)continue;
            ComPtr<IWebBrowser2> browser;if(FAILED(dispatch.As(&browser))||!browser)continue;
            SHANDLE_PTR handle=0;if(FAILED(browser->get_HWND(&handle)))return TabState::Pending;
            if(reinterpret_cast<HWND>(handle)==window&&++matches>1)return TabState::Multiple;
        }
        return matches==1?TabState::Single:TabState::Pending;
    }
    void retire(qsizetype index,const char *reason){const auto c=candidates.takeAt(index);restore(c);diagnostic(c,"retire",reason);send({{"operation","retire"},{"id",c.id}});}
    void advance(){
        if(scanning||advancing||committing)return;advancing=true;const auto release=qScopeGuard([this]{advancing=false;drainCommands();});
        const auto now=clock.elapsed();for(auto it=hotkeys.begin();it!=hotkeys.end();)if(now-it.value()>2500){send({{"operation","retire"},{"id",it.key()}});it=hotkeys.erase(it);}else ++it;
        for(qsizetype i=candidates.size();i-->0;){auto &c=candidates[i];const auto now=clock.elapsed();
            if(!IsWindow(c.window)){retire(i,"window-gone");continue;}
            if(GetAsyncKeyState(VK_SHIFT)<0){retire(i,"shift-bypass");continue;}
            if(c.sent>=0){if(now-c.sent>2500)retire(i,"gui-timeout");continue;}
            if(now-c.first>3000){retire(i,"view-timeout");continue;}
            if(!c.visibilityToken&&c.preparedAt>=0)continue;
            if(c.hidden&&!FileManagerTakeover::sourceConcealed(quintptr(c.window),c.visibilityToken)){
                if(quintptr(GetPropW(c.window,L"CRoundedFrame.Takeover.VisibilityLease"))!=c.visibilityToken){retire(i,"visibility-lease-lost");continue;}
                ShowWindowAsync(c.window,SW_HIDE);continue;
            }
            const auto revision=shellRevision;
            // Use an overlapping probe only on the same Shell revision and
            // within one normal Windows timer interval of its completion.
            const bool reuse=c.visibilityToken&&c.preparedAt>=0&&now-c.preparedAt<=16&&c.preparedRevision==revision;
            Location location;
            if(reuse){
                location.path=std::move(c.preparedPath);
                location.valid=c.preparedFromView;
            }else location=readLocation(c.browser.Get(),c.hidden);
            c.preparedPath.clear();c.preparedAt=-1;
            if(!location.valid){
                if(location.ready){retire(i,"unsupported-or-incomplete-view");continue;}
                if(!c.location.path.isEmpty())continue;
                if(location.path.isEmpty()||!reuse)location.path=navigationPath(c.browser.Get());
                if(location.path.isEmpty())continue;
            }
            if(!allowed(location.path)){retire(i,"test-scope");continue;}
            if(c.location.path.isEmpty()){
                if(!c.visibilityToken){
                    c.preparedPath=std::move(location.path);
                    c.preparedFromView=location.valid;
                    c.preparedRevision=revision;
                    c.preparedAt=clock.elapsed();
                    continue;
                }
                if(clock.elapsed()-c.first>3000||GetAsyncKeyState(VK_SHIFT)<0){retire(i,"admission-expired-or-bypassed");continue;}
                if(protectedWindow(c.window)){retire(i,"protected-window");continue;}
                const auto tabs=c.discoveryRevision==shellRevision&&c.matchingTabs>0
                    ? (c.matchingTabs==1?TabState::Single:TabState::Multiple)
                    : tabState(c.window);
                if(tabs==TabState::Multiple){retire(i,"multiple-tabs");continue;}
                if(tabs==TabState::Pending)continue; // existing view deadline bounds the retry
                if(reuse&&shellRevision!=revision)continue;
                if(clock.elapsed()-c.first>3000||GetAsyncKeyState(VK_SHIFT)<0){retire(i,"admission-expired-or-bypassed");continue;}
                if(takeBypass(location.path)){retire(i,"explicit-bypass");continue;}
                if(!FileManagerTakeover::hidePreparedSource(quintptr(c.window),c.visibilityToken)){retire(i,"hide-not-admitted");continue;}
                c.location=location;
                c.hidden=true;
                diagnostic(c,"location-probe",reuse?"overlapped-lease":"current-view");
                diagnostic(c,"conceal-request",location.valid?"view":"navigation-url");
                diagnostic(c,"observer-hide","posted");
                continue;
            }
            if(!FileManagerIntegration::sameDirectory(location.path,c.location.path)){retire(i,"navigation-changed");continue;}
            if(!location.valid||!c.hidden)continue;
            // A queued SW_HIDE is not a visibility barrier. Explorer can also
            // show itself again while navigation initializes. Never dispatch a
            // CRF window while the source HWND is still actually visible.
            if(!FileManagerTakeover::sourceConcealed(quintptr(c.window),c.visibilityToken)){
                if(quintptr(GetPropW(c.window,L"CRoundedFrame.Takeover.VisibilityLease"))!=c.visibilityToken){retire(i,"visibility-lease-lost");continue;}
                ShowWindowAsync(c.window,SW_HIDE);continue;
            }
            if(c.ready<0){c.ready=now;diagnostic(c,"source-visibility","observed-hidden");diagnostic(c,"view-ready","confirmed-physical-folder");}
            c.location=location;
            // A Shell caller selects after navigation; empty selection is not a
            // completed reveal until the bounded readiness interval has elapsed.
            if(c.location.selection.isEmpty()&&now-c.ready<300)continue;c.sent=now;
            send({{"operation","open"},{"id",c.id},{"source","explorer"},{"directory",c.location.path},{"selection",c.location.selection}});
            diagnostic(c,"dispatch","awaiting-gui");
        }
    }
    void command(const QVariantMap &row){
        if(scanning||advancing||committing){if(deferredCommands.size()<16)deferredCommands.append(row);else QCoreApplication::quit();return;}
        const auto op=row.value("operation").toString(),id=row.value("id").toString();
        if(op=="quit"){QCoreApplication::quit();return;}
        if(op=="visibility-prepared"){
            for(qsizetype i=0;i<candidates.size();++i)if(candidates[i].id==id){
                if(!row.value("ok").toBool()){retire(i,"conceal-failed");return;}
                candidates[i].visibilityToken=quintptr(row.value("token").toString().toULongLong());
                if(!candidates[i].visibilityToken){retire(i,"invalid-visibility-lease");return;}
                advance();return;
            }
            send({{"operation","visibility-release"},{"id",id},{"closed",false}});return;
        }
        if(op=="bypass"){
            bypasses.removeIf([this](const Bypass &b){return clock.elapsed()>=b.expires;});const auto path=row.value("directory").toString();
            const bool okay=bypasses.size()<32&&FileManagerTakeover::admitLocation(path,true,true,false);
            if(okay)bypasses.append({path,clock.elapsed()+10000});send({{"operation","bypass-ready"},{"id",id},{"ok",okay}});return;
        }
        if(op!="answer")return;
        if(hotkeys.remove(id)){send({{"operation","diagnostic"},{"id",id},{"stage","gui-result"},{"result",row.value("ok").toBool()?"presented":"failed"},{"source","win-e"}});return;}
        for(qsizetype i=0;i<candidates.size();++i)if(candidates[i].id==id){
            committing=true;const auto commitDone=qScopeGuard([this]{committing=false;drainCommands();});
            const auto c=candidates.takeAt(i);bool okay=row.value("ok").toBool()&&c.hidden&&c.sent>=0&&clock.elapsed()-c.sent<=2500&&IsWindow(c.window)&&!protectedWindow(c.window)&&GetAsyncKeyState(VK_SHIFT)>=0&&tabState(c.window)==TabState::Single&&quintptr(GetPropW(c.window,L"CRoundedFrame.Takeover.VisibilityLease"))==c.visibilityToken;
            auto latest=okay?readLocation(c.browser.Get(),true):Location{};
            okay=okay&&latest.valid&&FileManagerIntegration::sameDirectory(c.location.path,latest.path)&&sameSelection(c.location.selection,latest.selection);
            // COM calls can pump messages. Revalidate the lease after the last
            // native read, not just before potentially blocking automation.
            okay=okay&&clock.elapsed()-c.sent<=2500&&GetAsyncKeyState(VK_SHIFT)>=0&&
                quintptr(GetPropW(c.window,L"CRoundedFrame.Takeover.VisibilityLease"))==c.visibilityToken;
            const auto status=okay?c.browser->Quit():E_ABORT;const bool closed=okay&&SUCCEEDED(status);
            if(!closed)restore(c);else send({{"operation","visibility-release"},{"id",c.id},{"closed",true}});
            diagnostic(c,"native-commit",okay?(closed?"closed":"quit-failed"):"preserved",status);
            diagnostic(c,"retire","complete");send({{"operation","retire"},{"id",c.id}});return;
        }
    }
    void drainCommands(){
        if(deferredCommands.isEmpty())return;const auto pending=std::exchange(deferredCommands,{});
        QMetaObject::invokeMethod(this,[this,pending]{for(const auto &row:pending)command(row);},Qt::QueuedConnection);
    }
    void updateHook(){
        if(!testRoot.isEmpty())return;DWORD session=0;ProcessIdToSessionId(GetCurrentProcessId(),&session);
        const auto path=QString("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SessionInfo\\%1\\DirectLaunchHandlers").arg(session);
        const bool direct=RegGetValueW(HKEY_CURRENT_USER,reinterpret_cast<LPCWSTR>(path.utf16()),L"microsoft.windows.explorer",RRF_RT_ANY,nullptr,nullptr,nullptr)==ERROR_SUCCESS;
        if(keyboard&&!keyboard->isRunning())keyboard.reset();
        if(direct&&!keyboard){keyboard=std::make_unique<KeyboardLane>();keyboard->opened=[this]{
            if(queuedHotkeys.fetch_add(1)>=4){--queuedHotkeys;return;}
            QMetaObject::invokeMethod(this,[this]{--queuedHotkeys;
        if(candidates.size()+hotkeys.size()>=maxCandidates){send({{"operation","diagnostic"},{"stage","win-e-admission"},{"result","busy"},{"source","win-e"}});return;}const auto id=QString("w%1").arg(++next);hotkeys.insert(id,clock.elapsed());
            send({{"operation","open"},{"id",id},{"source","win-e"},{"directory",QString()},{"selection",QStringList{}}});
        },Qt::QueuedConnection);};keyboard->installed=[this](bool okay,DWORD status){QMetaObject::invokeMethod(this,[this,okay,status]{
            send({{"operation","diagnostic"},{"stage","win-e-install"},{"result",okay?"active":"failed"},{"native",qlonglong(status)}});
        },Qt::QueuedConnection);};keyboard->start();}
        else if(!direct&&keyboard)keyboard.reset();
        send({{"operation","diagnostic"},{"stage","win-e-capability"},{"result",direct?"hook-requested":"registration"}});
    }
};
}
int runFileManagerTakeoverHost(int argc,char **argv){
    QCoreApplication app(argc,argv);const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    if(FAILED(initialized))return 2;const auto com=qScopeGuard([]{CoUninitialize();});Watch watch;
    const bool protocolProbe=app.arguments().contains("--file-manager-takeover-protocol-probe");
    if(!protocolProbe){
        if(!watch.connectShell()){watch.send({{"operation","ready"},{"ok",false}});return 2;}
        if(!watch.scan(true)){watch.send({{"operation","ready"},{"ok",false}});return 2;}
        watch.updateHook();watch.slow.start();watch.capability.start();
    }
    watch.send({{"operation","ready"},{"ok",true}});
    QSemaphore frames(16);std::atomic_bool reading{true};
    std::thread reader([&]{QByteArray pending;char buffer[4096];DWORD count=0;
        while(ReadFile(GetStdHandle(STD_INPUT_HANDLE),buffer,sizeof(buffer),&count,nullptr)&&count){pending.append(buffer,int(count));if(pending.size()>frameLimit)break;
            while(pending.contains('\n')){const auto end=pending.indexOf('\n');const auto bytes=pending.left(end);pending.remove(0,end+1);
                while(reading.load()&&!frames.tryAcquire(1,100)){}
                if(!reading.load())return;
                QMetaObject::invokeMethod(&watch,[&watch,&frames,bytes]{const auto release=qScopeGuard([&frames]{frames.release();});const auto document=QJsonDocument::fromJson(bytes);if(!document.isObject()){QCoreApplication::quit();return;}watch.command(document.object().toVariantMap());},Qt::QueuedConnection);
            }
        }QMetaObject::invokeMethod(&app,&QCoreApplication::quit,Qt::QueuedConnection);
    });
    const auto result=app.exec();reading=false;CancelSynchronousIo(reader.native_handle());reader.join();return result;
}
#else
int runFileManagerTakeoverHost(int,char **){return 2;}
#endif
