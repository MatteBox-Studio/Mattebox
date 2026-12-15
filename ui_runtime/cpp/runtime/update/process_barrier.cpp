#include "process_barrier.h"
#include <chrono>
#include "native_io.h"
#include "signature.h"
#include <algorithm>
#include <fstream>
#include <limits>
#include <sstream>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#else
#include <cerrno>
#include <poll.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <cstring>
#endif

namespace NativeUpdate {
namespace fs = std::filesystem;
namespace {
bool fail(std::string *error, const std::string &value) { if (error) *error = value; return false; }
bool same(const fs::path &left, const fs::path &right) {
    std::error_code error;
    const auto a = fs::weakly_canonical(left, error); if (error) return false;
    const auto b = fs::weakly_canonical(right, error); if (error) return false;
#ifdef _WIN32
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
#else
    return a == b;
#endif
}
bool inside(const fs::path &executable, const fs::path &runtime) {
    auto parent = executable.parent_path();
    while (!parent.empty() && parent != parent.root_path()) {
        if (same(parent, runtime)) return true;
        parent = parent.parent_path();
    }
    return false;
}
#ifdef _WIN32
struct Handle { HANDLE value; ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); } };
std::string birthOf(HANDLE handle) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(handle, &created, &exited, &kernel, &user)) return {};
    return std::to_string((std::uint64_t(created.dwHighDateTime) << 32) | created.dwLowDateTime);
}
fs::path image(HANDLE handle) {
    std::wstring name(32768, L'\0'); DWORD size = DWORD(name.size());
    if (!QueryFullProcessImageNameW(handle, 0, name.data(), &size)) return {};
    name.resize(size); return fs::path(name);
}
bool hasInteractiveWindow(DWORD pid,std::string *windowClass=nullptr){
    struct Context {DWORD pid;bool found=false;std::string *windowClass=nullptr;} context{pid,false,windowClass};
    SetLastError(ERROR_SUCCESS);
    const auto enumerated=EnumWindows([](HWND window,LPARAM value)->BOOL{
        auto *context=reinterpret_cast<Context *>(value);DWORD owner=0;GetWindowThreadProcessId(window,&owner);
        if(owner!=context->pid||!IsWindowVisible(window))return TRUE;
        // CRoundedFrame's independently composed shadow may outlive the body
        // while process-lifetime objects are being destroyed.  It is not an
        // interactive window and must not veto retirement of the already
        // authorized, identity-pinned update parent.
        wchar_t className[128]{};
        if(GetClassNameW(window,className,DWORD(std::size(className)))>0){
            if(CompareStringOrdinal(className,-1,L"FramelessNativeShadowWindow",-1,FALSE)==CSTR_EQUAL)return TRUE;
            // Windows can inject this non-activating input-language indicator
            // into the application's thread/desktop. It presents no product
            // UI and cannot be used to cancel or complete an update.
            if(CompareStringOrdinal(className,-1,L"UAC_InputIndicatorOverlayWnd",-1,FALSE)==CSTR_EQUAL
                ||CompareStringOrdinal(className,-1,L"UAC Input Indicator",-1,FALSE)==CSTR_EQUAL)return TRUE;
        }
        context->found=true;
        if(context->windowClass){
            char converted[256]{};const auto length=WideCharToMultiByte(CP_UTF8,0,className,-1,converted,int(std::size(converted)),nullptr,nullptr);
            if(length>1)*context->windowClass=converted;
        }
        return FALSE;
    },reinterpret_cast<LPARAM>(&context));
    // Enumeration failure is a safety veto; callback termination is expected
    // only after an interactive window was positively identified.
    if(!enumerated&&!context.found&&GetLastError()!=ERROR_SUCCESS)return true;
    return context.found;
}
bool retireHeadlessRuntime(std::uint64_t pid,const std::string &birth,const fs::path &expected,std::string *error){
    if(pid>(std::numeric_limits<DWORD>::max)())return fail(error,"Invalid process ID");
    Handle handle{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE|PROCESS_TERMINATE,FALSE,DWORD(pid))};
    if(!handle.value)return GetLastError()==ERROR_INVALID_PARAMETER||fail(error,"Cannot pin update parent for retirement");
    if(WaitForSingleObject(handle.value,0)==WAIT_OBJECT_0)return true;
    if(birthOf(handle.value)!=birth)return fail(error,"Update parent creation identity changed");
    if(!same(image(handle.value),expected))return fail(error,"Update parent executable changed");
    std::string windowClass;
    if(hasInteractiveWindow(DWORD(pid),&windowClass))return fail(error,"Update parent still has an interactive window"+(windowClass.empty()?std::string():": "+windowClass));
    if(!TerminateProcess(handle.value,ERROR_CANCELLED))return fail(error,"Cannot retire authorized update parent");
    if(WaitForSingleObject(handle.value,5000)!=WAIT_OBJECT_0)return fail(error,"Authorized update parent did not retire");
    if(error)error->clear();return true;
}
#else
bool fullyExited(const fs::path &process) {
    std::error_code error;
    if (!fs::exists(process, error) && !error) return true;
    fs::directory_iterator tasks(process / "task", error); if (error) return false;
    bool found = false;
    for (const auto &task : tasks) {
        std::ifstream stream(task.path() / "stat"); std::string value;
        std::getline(stream, value); const auto end = value.rfind(") ");
        if (!stream || end == std::string::npos || end + 2 >= value.size() || (value[end + 2] != 'Z' && value[end + 2] != 'X')) return false;
        found = true;
    }
    std::ifstream maps(process / "maps");
    return found && maps.is_open() && maps.peek() == std::char_traits<char>::eof() && !maps.bad();
}
struct Descriptor { int value; ~Descriptor() { if (value >= 0) close(value); } };
fs::path image(std::uint64_t pid) {
    std::error_code error; auto value = fs::read_symlink(fs::path("/proc") / std::to_string(pid) / "exe", error).string();
    if (error) return {};
    const std::string suffix = " (deleted)";
    if (value.size() > suffix.size() && value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0) value.resize(value.size() - suffix.size());
    return fs::path(value);
}
#endif
}
std::uint64_t currentProcessId() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return std::uint64_t(getpid());
#endif
}
std::string processBirth(std::uint64_t pid, std::string *error) {
#ifdef _WIN32
    if (pid > (std::numeric_limits<DWORD>::max)()) { fail(error, "Invalid process ID"); return {}; }
    Handle handle{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid))};
    const auto result = handle.value ? birthOf(handle.value) : std::string();
#else
    std::ifstream stream(fs::path("/proc") / std::to_string(pid) / "stat"); std::string line;
    std::getline(stream, line); const auto end = line.rfind(") ");
    std::string result;
    if (stream && end != std::string::npos && line.size() <= 16384) {
        std::istringstream fields(line.substr(end + 2));
        for (int field = 3; field <= 22; ++field) if (!(fields >> result)) { result.clear(); break; }
    }
#endif
    if (result.empty()) fail(error, "Cannot read process creation identity");
    return result;
}
bool waitForOwnedProcess(std::uint64_t pid, const std::string &birth, const fs::path &expected, unsigned timeoutMs, std::string *error,
                         const std::function<void(int,int)> &activity) {
    if (pid == 0 || pid == currentProcessId() || birth.empty() || !plainPath(expected)) return fail(error, "Invalid update parent identity");
#ifdef _WIN32
    if (pid > (std::numeric_limits<DWORD>::max)()) return fail(error, "Invalid process ID");
    Handle handle{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, DWORD(pid))};
    if (!handle.value) return GetLastError() == ERROR_INVALID_PARAMETER || fail(error, "Cannot pin update parent");
    const auto created = birthOf(handle.value);
    const auto exited=[&](unsigned timeout){
        if(!activity||!timeout){
            if(WaitForSingleObject(handle.value,timeout)!=WAIT_OBJECT_0)return false;
        }else{
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(timeout);
            while(true){
                const auto remaining=std::max<std::int64_t>(0,std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline-std::chrono::steady_clock::now()).count());
                const auto result=MsgWaitForMultipleObjectsEx(1,&handle.value,DWORD(remaining),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
                if(result==WAIT_OBJECT_0)break;
                if(result!=WAIT_OBJECT_0+1)return false;
                activity(0,-1);
                if(std::chrono::steady_clock::now()>=deadline&&WaitForSingleObject(handle.value,0)!=WAIT_OBJECT_0)return false;
            }
        }
        if(error)error->clear();return true;
    };
    if (created.empty()) return exited(timeoutMs) || fail(error, "Cannot verify update parent creation");
    if (created != birth) return true;
    const auto executable=image(handle.value);
    // Image metadata can disappear before the pinned process signals exit.
    // Only that OS exit proof permits missing identity; a live mismatch fails.
    if(executable.empty())return exited(timeoutMs)||fail(error,"Update parent identity unavailable");
    if (!same(executable, expected)) return exited(0) || fail(error, "Update parent executable mismatch");
    return exited(timeoutMs) || fail(error, "Update parent did not exit");
#else
    if (pid > std::uint64_t((std::numeric_limits<pid_t>::max)())) return fail(error, "Invalid process ID");
    Descriptor process{int(syscall(SYS_pidfd_open, pid_t(pid), 0))};
    const auto proc = fs::path("/proc") / std::to_string(pid);
    if (process.value < 0) return errno == ESRCH || (errno == EINVAL && fullyExited(proc)) || fail(error, "Cannot pin update parent");
    pollfd item{process.value, POLLIN, 0};
    const auto exited=[&](unsigned timeout){
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(timeout);
        int result;
        do {
            const auto remaining=std::max<std::int64_t>(0,std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline-std::chrono::steady_clock::now()).count());
            const int wait=int(std::min<std::int64_t>(remaining,(std::numeric_limits<int>::max)()));
            if(activity&&timeout)activity(wait,process.value);
            result=poll(&item,1,activity?0:wait);
            if(result<0&&errno!=EINTR)return false;
            if(result>0)break;
            if(result==0&&wait==0)return false;
        }while(timeout&&std::chrono::steady_clock::now()<deadline);
        if(result<=0||!(item.revents&(POLLIN|POLLHUP)))return false;
        if(error)error->clear();return true;
    };
    if (exited(0)) return true;
    const auto created = processBirth(pid, error);
    if (created.empty()) return exited(timeoutMs)||fail(error,"Cannot verify update parent creation");
    if (created != birth) return true;
    const auto executable=image(pid);
    if(executable.empty())return exited(timeoutMs)||fail(error,"Update parent identity unavailable");
    if (!same(executable, expected)) return exited(0)||fail(error, "Update parent executable mismatch");
    return exited(timeoutMs)||fail(error, "Update parent did not exit");
#endif
}
bool waitForUpdateParentExit(std::uint64_t pid,const std::string &birth,const fs::path &expected,unsigned gracefulMs,
                             std::string *error,const std::function<void(int,int)> &activity,
                             const std::function<bool(std::string *)> &authorizeRetirement){
    std::string waitError;
    if(waitForOwnedProcess(pid,birth,expected,gracefulMs,&waitError,activity))return true;
#ifdef _WIN32
    // The identity, executable and absence of a visible window are all checked
    // again by the native owner immediately before termination. Never use a
    // name-only lookup and never retire a still-presented application window.
    if(waitError=="Update parent did not exit"&&authorizeRetirement){
        std::string authorizationError;
        std::string retirementError;
        if(authorizeRetirement(&authorizationError)&&retireHeadlessRuntime(pid,birth,expected,&retirementError))return true;
        if(!authorizationError.empty()){if(error)*error=authorizationError;return false;}
        if(!retirementError.empty()){if(error)*error=retirementError;return false;}
    }
#endif
    if(error)*error=waitError;return false;
}
namespace {
struct RuntimeProcess {std::uint64_t pid;std::string birth;fs::path executable;};
bool runtimeProcesses(const fs::path &root,std::vector<RuntimeProcess> *processes,std::string *error) {
    const auto runtime = root / "runtime";
    if (!plainPath(runtime, true)) return fail(error, "Unsafe runtime process root");
#ifdef _WIN32
    Handle snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    if (snapshot.value == INVALID_HANDLE_VALUE) return fail(error, "Cannot enumerate runtime processes");
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot.value, &entry)) return fail(error, "Cannot begin runtime process scan");
    do {
        if (entry.th32ProcessID == 0 || entry.th32ProcessID == GetCurrentProcessId()) continue;
        Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, entry.th32ProcessID)};
        if (!process.value) continue;
        const auto executable = image(process.value);
        if (!executable.empty() && inside(executable, runtime) && WaitForSingleObject(process.value, 0) != WAIT_OBJECT_0){
            const auto birth=birthOf(process.value);if(birth.empty())return fail(error,"Runtime identity unavailable");
            if(processes->size()>=256)return fail(error,"Runtime process inventory exceeds bound");
            processes->push_back({entry.th32ProcessID,birth,executable});
        }
    } while (Process32NextW(snapshot.value, &entry));
    return GetLastError() == ERROR_NO_MORE_FILES || fail(error, "Incomplete runtime process scan");
#else
    std::error_code code; fs::directory_iterator entries("/proc", code);
    if (code) return fail(error, "Cannot enumerate runtime processes");
    for (const auto &entry : entries) {
        const auto name = entry.path().filename().string();
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos) continue;
        const auto pid = std::stoull(name); if (pid == currentProcessId()) continue;
        Descriptor process{int(syscall(SYS_pidfd_open, pid_t(pid), 0))};
        if (process.value < 0) {
            if (errno == ESRCH || (errno == EINVAL && fullyExited(entry.path()))) continue;
            return fail(error, "Cannot pin runtime process scan identity");
        }
        pollfd item{process.value, POLLIN, 0};
        if (poll(&item, 1, 0) > 0 && (item.revents & (POLLIN | POLLHUP))) continue;
        const auto executable = image(pid);
        if (!executable.empty()) { if (inside(executable, runtime)) {
            const auto birth=processBirth(pid,error);if(birth.empty())return false;
            if(processes->size()>=256)return fail(error,"Runtime process inventory exceeds bound");
            processes->push_back({pid,birth,executable});
        } }
        else {
            // Command text cannot authorize termination. It can only make an
            // unreadable, apparently relevant process block replacement.
            std::ifstream command(entry.path() / "cmdline", std::ios::binary); std::string first;
            std::getline(command, first, '\0');
            if (first.size() <= 4096 && inside(fs::u8path(first), runtime)) return fail(error, "Runtime identity unavailable");
        }
    }
    return true;
#endif
}
}
std::string runtimeExitEndpoint(const fs::path &root,std::uint64_t pid,const std::string &birth){
    auto key=root.lexically_normal().generic_u8string();
#ifdef _WIN32
    for(auto &ch:key)if(ch>='A'&&ch<='Z')ch=char(ch-'A'+'a');
#endif
    return "crf-exit-"+UpdateSignature::sha256Data(key+'\n'+std::to_string(pid)+'\n'+birth).substr(0,24);
}
bool runtimeQuiescent(const fs::path &root,std::string *error){
    std::vector<RuntimeProcess> processes;
    return runtimeProcesses(root,&processes,error) && (processes.empty()||fail(error,"Another process still maps this runtime"));
}
bool waitForRuntimeExit(const fs::path &root,unsigned timeoutMs,std::string *error){
    std::vector<RuntimeProcess> processes;if(!runtimeProcesses(root,&processes,error))return false;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(timeoutMs);
    for(const auto &process:processes){
        const auto name=runtimeExitEndpoint(root,process.pid,process.birth);
#ifdef _WIN32
        const auto pipe=fs::u8path("\\\\.\\pipe\\"+name);
        Handle peer{CreateFileW(pipe.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr)};
        if(peer.value!=INVALID_HANDLE_VALUE){DWORD written=0;WriteFile(peer.value,"quit\n",5,&written,nullptr);}
#else
        Descriptor peer{socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0)};
        const auto path=(fs::temp_directory_path()/name).string();sockaddr_un address{};address.sun_family=AF_UNIX;
        if(peer.value>=0 && path.size()<sizeof(address.sun_path)){
            std::memcpy(address.sun_path,path.c_str(),path.size()+1);
            if(connect(peer.value,reinterpret_cast<sockaddr *>(&address),sizeof(address))==0)
                send(peer.value,"quit\n",5,MSG_NOSIGNAL);
        }
#endif
    }
    for(const auto &process:processes){
        const auto remaining=std::max<std::int64_t>(0,std::chrono::duration_cast<std::chrono::milliseconds>(deadline-std::chrono::steady_clock::now()).count());
        const auto graceful=unsigned(std::min<std::int64_t>(remaining,5000));
        std::string waitError;
        if(!waitForOwnedProcess(process.pid,process.birth,process.executable,graceful,&waitError)){
#ifdef _WIN32
            if(waitError=="Update parent did not exit"&&retireHeadlessRuntime(process.pid,process.birth,process.executable,error))continue;
#endif
            const auto retry=std::max<std::int64_t>(0,std::chrono::duration_cast<std::chrono::milliseconds>(deadline-std::chrono::steady_clock::now()).count());
            if(waitError=="Update parent did not exit"&&retry>0&&
               waitForOwnedProcess(process.pid,process.birth,process.executable,unsigned(retry),&waitError))continue;
            if(error)*error=waitError;return false;
        }
    }
    return runtimeQuiescent(root,error);
}
}
