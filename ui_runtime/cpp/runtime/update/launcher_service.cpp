#include "launcher_service.h"
#include "native_io.h"
#include "process_barrier.h"
#include "job_lifecycle.h"
#include "generated_application_info.h"
#include "signature.h"
#include "launcher_progress.h"
#include "launcher_theme.h"
#include "version_history.h"
#include "runtime/application_identity.h"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <memory>
#include <atomic>
#include <limits>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace NativeUpdate {
namespace fs = std::filesystem;
namespace {
bool fail(std::string *error, const std::string &message) { if (error) *error = message; return false; }
InstallResult presentedOperation(LauncherProgressWindow *progress,const std::function<InstallResult()> &operation){
    if(!progress)return operation();
    InstallResult result=InstallResult::Failed;std::exception_ptr failure;std::atomic_bool completed{false};
    std::thread worker([&]{
        try {result=operation();}catch(...){failure=std::current_exception();}
        completed.store(true);
#ifdef _WIN32
        // The native move loop accepts Enter at its current position.
        // Cancelling the loop can restore its original rectangle.
        PostMessageW(progress->nativeHandle(),WM_KEYDOWN,VK_RETURN,1);
#endif
        progress->notifyActivity();
    });
    try {while(!completed.load())progress->waitForActivity((std::numeric_limits<int>::max)());}
    catch(...){worker.join();throw;}
    worker.join();if(failure)std::rethrow_exception(failure);return result;
}
std::string appName(const InstallIdentity &id) { return id.product + (id.profile.rfind("win-", 0) == 0 ? ".exe" : ""); }
void report(const fs::path &job, const std::string &value) {
    if (!plainPath(job / "result")) return;
    std::fstream stream(accessPath(job / "result"), std::ios::binary | std::ios::in | std::ios::out);
    const auto text = value.substr(0, 16383) + '\n';
    stream.write(text.data(), std::streamsize(text.size())); stream.flush(); stream.close(); syncFile(job / "result", nullptr);
}
#ifdef _WIN32
std::wstring quote(const std::wstring &value) {
    std::wstring result = L"\""; size_t slashes = 0;
    for (const auto ch : value) {
        if (ch == L'\\') { ++slashes; continue; }
        result.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\'); slashes = 0; result += ch;
    }
    result.append(slashes * 2, L'\\'); result += L'"'; return result;
}
bool spawn(const fs::path &program, const std::vector<std::string> &arguments, PROCESS_INFORMATION *process, std::string *error) {
    auto command = quote(program.wstring());
    for (const auto &argument : arguments) command += L" " + quote(fs::u8path(argument).wstring());
    STARTUPINFOW startup{}; startup.cb = sizeof(startup);
    return CreateProcessW(accessPath(program).c_str(), command.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, nullptr, &startup, process)
        || fail(error, "Cannot start native process: " + std::to_string(GetLastError()));
}
#else
bool spawn(const fs::path &program, const std::vector<std::string> &arguments, pid_t *pid, int output, std::string *error) {
    std::vector<std::string> values{program.string()}; values.insert(values.end(), arguments.begin(), arguments.end());
    std::vector<char *> argv; for (auto &value : values) argv.push_back(value.data()); argv.push_back(nullptr);
    posix_spawn_file_actions_t actions; posix_spawn_file_actions_init(&actions);
    if (output >= 0) posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    const int result = posix_spawn(pid, program.c_str(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    return result == 0 || fail(error, "Cannot start native process: " + std::to_string(result));
}
#endif
bool startRuntime(const fs::path &root, const InstallIdentity &identity, const std::vector<std::string> &arguments, std::string *error
#ifdef _WIN32
                  , HANDLE *child=nullptr
#endif
){
    const auto program = root / "runtime" / appName(identity);
    if (!plainPath(program)) return fail(error, "Runtime executable unavailable");
#ifdef _WIN32
    PROCESS_INFORMATION process{};
    if (!spawn(program, arguments, &process, error)) return false;
    CloseHandle(process.hThread);
    if(child){
        AllowSetForegroundWindow(process.dwProcessId);
        *child=process.hProcess;
    }else CloseHandle(process.hProcess);
    return true;
#else
    pid_t pid; return spawn(program, arguments, &pid, -1, error);
#endif
}
bool signalReady(const std::string &name) {
#ifdef _WIN32
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, fs::u8path(name).c_str());
    if (!event) return false;
    const bool signalled = SetEvent(event); CloseHandle(event); return signalled;
#else
    (void)name;
    return write(STDOUT_FILENO, "READY\n", 6) == 6;
#endif
}
int applyJob(const fs::path &self, const std::vector<std::string> &arguments, const InstallIdentity &identity) {
    const bool legacyHandoff=arguments.size()==6;
    if ((!legacyHandoff && arguments.size()!=7) || !validUpdateJobId(arguments[2])) return 20;
    const auto root = fs::u8path(arguments[1]); const auto job = updateJobsDirectory(root) / arguments[2];
    ApplicationIdentity::setLauncher(root/appName(identity));
    const auto expectedWorker = job / (identity.profile.rfind("win-", 0) == 0 ? "worker.exe" : "worker");
    if (!root.is_absolute() || !plainPath(root) || !plainPath(job)
        || fs::weakly_canonical(self) != fs::weakly_canonical(expectedWorker)) return 21;
    std::string error;
    std::unique_ptr<LauncherProgressWindow> progress;
    bool parentReleased=false;
    const auto reject = [&](const std::string &reason) {
        report(job,"failed\n"+reason);
        if(progress&&parentReleased){
            progress->setStatus(launcherFailureText(reason));
            progress->choose({L"\u5173\u95ed"});
        }
        return 22;
    };
    InstallLock lock(updateDirectory(root)); if (!lock.acquired()) return reject("Installation is busy");
    std::string manifest, signature;
    std::string historyTarget;
    const bool switching=arguments[0]=="--switch-job";
    std::string materialized;const bool completePayload=readBounded(job/"complete-payload",16,&materialized,nullptr)&&materialized=="1\n";
    Package package;
    if (!readBounded(job / "manifest", 16 * 1024 * 1024, &manifest, &error)
        || !readBounded(job / "signature", 16384, &signature, &error)
        || !loadPackage(manifest, {signature.begin(), signature.end()}, identity.publicKey, identity.product, identity.profile, &package, &error)
        ||(!switching&&!(completePayload?validateCompletePayload(job/"payload",root,&package,&error):validatePayload(job / "payload", root, package, &error)))) return reject(error);
    if(switching){
        if(!readBounded(job/"history-target",256,&historyTarget,&error))return reject(error);
        if(!historyTarget.empty()&&historyTarget.back()=='\n')historyTarget.pop_back();
        VersionHistory history(root,identity);
        const auto selected=history.target(historyTarget,&error);
        if(!selected||selected->manifestId!=package.manifestId||!history.validate(historyTarget,&error))return reject(error);
    }
    const auto installedParent=root/"runtime"/appName(identity);
    // Protocol v1 also shipped without an explicit parent path. That form
    // can only authorize the runtime belonging to this installation.
    const auto parentExecutable=legacyHandoff?installedParent:fs::u8path(arguments[6]);
    const auto payloadParent=job/"payload"/"runtime"/appName(identity);
    std::error_code pathError;
    const bool installedOwner=plainPath(parentExecutable)&&fs::equivalent(
        accessPath(parentExecutable),accessPath(installedParent),pathError)&&!pathError;
    const auto parentHash=!installedOwner&&package.kind=="full"&&plainPath(parentExecutable)
        ?UpdateSignature::sha256File(accessPath(parentExecutable)):std::string{};
    const auto payloadHash=!parentHash.empty()&&plainPath(payloadParent)
        ?UpdateSignature::sha256File(accessPath(payloadParent)):std::string{};
    const bool signedRepairOwner=!parentHash.empty()&&!payloadHash.empty()&&parentHash==payloadHash;
    if(!installedOwner&&!signedRepairOwner)return reject("Update parent executable is not the installed or signed repair runtime");
    if (!durableWrite(job / "result", std::string(16384, ' '), &error)) return reject("Cannot reserve installation result");
    std::string presentation;
    if(readBounded(job/"presentation",16,&presentation,nullptr)&&presentation=="1\n"){
        configureLauncherTheme(root);configureLauncherDpiAwareness();
        progress=std::make_unique<LauncherProgressWindow>(launcherText(identity.product)+(switching?L" \u7248\u672c\u5207\u6362":L" \u66f4\u65b0"));
        progress->setStatus(L"\u6b63\u5728\u7b49\u5f85\u8f6f\u4ef6\u5173\u95ed");
        progress->pumpMessages();
    }
    if (!signalReady(arguments[5])) return reject("Readiness channel unavailable; UI must remain open");
    std::uint64_t pid = 0;
    const auto parsed = std::from_chars(arguments[3].data(), arguments[3].data() + arguments[3].size(), pid);
    if (parsed.ec != std::errc() || parsed.ptr != arguments[3].data() + arguments[3].size())return reject("Invalid parent process identity");
    bool authorized=false;
    std::string historyStage;
    std::uintmax_t statusFiles=0;
    int historyPercent=3;
    const HistoryProgressCallback historyProgress=[&](const HistoryProgress &state){
        if(!progress)return;
        const bool changed=historyStage!=state.stage;
        if(changed){historyStage=state.stage;statusFiles=0;}
        if(state.stage.rfind("history-quarantined:",0)==0){
            progress->setStatus(L"\u65e7\u7248\u672c\u5907\u4efd\u5f02\u5e38\uff0c\u5df2\u9694\u79bb\u4fdd\u7559\uff0c\u7ee7\u7eed\u66f4\u65b0");return;
        }
        const bool migrating=state.stage=="migrate";
        const bool scanning=state.stage=="scan"||migrating;
        const bool copying=state.stage=="copy"||state.stage=="delta-copy"||state.stage=="preserve-copy";
        const long double ratio=state.totalBytes?static_cast<long double>(state.bytes)/state.totalBytes:
            state.totalFiles?static_cast<long double>(state.files)/state.totalFiles:1.0L;
        const int percent=scanning?3:std::min(14,(copying?3:10)+int(std::clamp(ratio,0.0L,1.0L)*(copying?7:4)));
        if(percent>historyPercent){historyPercent=percent;progress->setProgress(percent);}
        const auto step=std::max<std::uintmax_t>(1,state.totalFiles/100);
        if(changed||state.files==state.totalFiles||state.files>=statusFiles+step){
            statusFiles=state.files;
            const std::wstring label=migrating?L"\u6b63\u5728\u8f6c\u6362\u65e7\u5907\u4efd":scanning?L"\u6b63\u5728\u626b\u63cf\u65e7\u7248\u672c\u6587\u4ef6":
                copying?L"\u6b63\u5728\u4fdd\u5b58\u65e7\u7248\u672c":L"\u6b63\u5728\u6821\u9a8c\u65e7\u7248\u672c";
            progress->setStatus(label+L"\uff08"+std::to_wstring(state.files)+L"/"+std::to_wstring(state.totalFiles)+L"\uff09");
        }
    };
    const auto count=package.kind=="full"?size_t(2):package.removed.size()+size_t(std::count_if(
        package.files.begin(),package.files.end(),[](const File &file){return file.apply;}))+2;
    const auto checkpoint=[&](const std::string &point){
            if(!progress)return;
            if(point=="prepared"){
                progress->setProgress(15);progress->setStatus(L"\u6b63\u5728\u66ff\u6362\u7a0b\u5e8f\u6587\u4ef6");
            }else if(point.rfind("replace-",0)==0){
                size_t index=0;const auto parsed=std::from_chars(point.data()+8,point.data()+point.size(),index);
                if(parsed.ec==std::errc())progress->setProgress(15+int(std::min(count,index+1)*70/count));
            }else if(point=="verified"){progress->setStatus(L"\u6b63\u5728\u786e\u8ba4\u66f4\u65b0\u7ed3\u679c");progress->setProgress(95);}
            else if(point=="committed")progress->setProgress(100);
        };
    const auto result=presentedOperation(progress.get(),[&]{
        try {
            // The UI has already completed its durable exit barrier and issued
            // this signed handoff. Allow normal teardown first; if only the
            // non-interactive native shadow remains, the identity-pinned parent
            // is retired automatically so replacement cannot stall at 0%.
            std::string authorization;
            const auto verifyAuthorization=[&](std::string *authorizationError){
                std::string value,readError;
                if(!readBounded(job/"authorize",32768,&value,&readError)
                    ||value!=package.manifestId+"\n"+arguments[4]+"\n"+(legacyHandoff?std::string{}:arguments[6]+"\n")){
                    if(authorizationError)*authorizationError="No UI authorization; update cancelled";return false;
                }
                authorization=std::move(value);return true;
            };
            const auto verifyExitBarrier=[&](std::string *authorizationError){
                std::string value,readError;
                if(!readBounded(job/"exit-ready",32768,&value,&readError)
                    ||value!=package.manifestId+"\n"+arguments[2]+"\n"){
                    if(authorizationError)*authorizationError="Application exit state was not committed; update cancelled";return false;
                }
                return true;
            };
            if(progress){progress->setProgress(1);progress->setStatus(L"\u6b63\u5728\u4fdd\u5b58\u6807\u7b7e\u72b6\u6001\u5e76\u5173\u95ed\u8f6f\u4ef6");}
            const auto authorizeRetirement=[&](std::string *authorizationError){
                return verifyAuthorization(authorizationError)&&verifyExitBarrier(authorizationError);
            };
            // A remote-tab snapshot may still be completing after the window
            // has hidden. Never mistake that durable exit barrier for a hung
            // process and terminate it at the old five-second boundary.
            if(!waitForUpdateParentExit(pid,arguments[4],parentExecutable,30000,&error,{},authorizeRetirement))return InstallResult::Failed;
            parentReleased=true;
            if(authorization.empty()&&!verifyAuthorization(&error))return InstallResult::Failed;
            // Older installed runtimes predate exit-ready. A naturally exited,
            // identity-pinned parent is itself proof of process retirement;
            // only forced retirement requires the explicit durable barrier.
            // If a receipt is present, still reject a mismatched or corrupt one.
            std::error_code receiptError;
            const bool hasExitBarrier=fs::exists(accessPath(job/"exit-ready"),receiptError);
            if(receiptError){error="Cannot inspect application exit state";return InstallResult::Failed;}
            if(hasExitBarrier&&!verifyExitBarrier(&error))return InstallResult::Failed;
            if(progress){progress->setProgress(2);progress->setStatus(L"\u6b63\u5728\u5173\u95ed\u540e\u53f0\u7ec4\u4ef6");}
            if(!waitForRuntimeExit(root,30000,&error))return InstallResult::Failed;
            authorized=true;
            if(progress){progress->setProgress(3);progress->setStatus(L"\u6b63\u5728\u51c6\u5907\u65e7\u7248\u672c\u5907\u4efd");}
            if(switching){
                if(recoverInstall(root,identity,&error)==InstallResult::Failed)return InstallResult::Failed;
                return VersionHistory(root,identity).switchTo(historyTarget,&error)?InstallResult::Applied:InstallResult::Failed;
            }
            return applyInstall(root,job/"payload",manifest,{signature.begin(),signature.end()},identity,&error,checkpoint,historyProgress,completePayload);
        }
        catch(const std::exception &exception){
            error=exception.what();std::string ignored;
            if(authorized){if(switching)VersionHistory(root,identity).recover(&ignored);else recoverInstall(root,identity,&ignored);}
            return InstallResult::Failed;
        }
    });
    if(!authorized)return reject(error);
    if (result != InstallResult::Applied) {
        report(job, "failed\n" + error);
        if(switching){if(VersionHistory(root,identity).recover(nullptr))startRuntime(root,identity,{},nullptr);}
        else if (!fs::exists(accessPath(updateDirectory(root) / "transaction/journal"))) startRuntime(root, identity, {}, nullptr);
        if(progress){progress->setStatus(launcherFailureText(error));progress->choose({L"\u5173\u95ed"});}
        return 23;
    }
    std::string supersession;
    if(fs::exists(accessPath(job/"installed-supersession.json"))&&(
        !readBounded(job/"installed-supersession.json",8192,&supersession,&error)
        ||!durableWrite(updateDirectory(root)/"installed-supersession.json",supersession,&error))){
        report(job,"applied-start-failed\n"+error);
        if(progress){progress->setStatus(L"\u66f4\u65b0\u5df2\u5b89\u88c5\uff0c\u4f46\u65e0\u6cd5\u63d0\u4ea4\u53d1\u5e03\u8eab\u4efd");progress->choose({L"\u5173\u95ed"});}
        return 24;
    }
    report(job, "applied\n" + package.version);
    // Recovery owns committed backup cleanup. Keep the durable committed journal
    // intact until the next normal launcher pass rather than deleting it here.
    if(progress)progress->setStatus(L"\u6b63\u5728\u542f\u52a8\u66f4\u65b0\u540e\u7684\u8f6f\u4ef6");
    if (!startRuntime(root, identity, {}, &error)) {
        report(job,"applied-start-failed\n"+error);
        if(progress){progress->setStatus(L"\u66f4\u65b0\u5df2\u5b89\u88c5\uff0c\u8bf7\u91cd\u65b0\u542f\u52a8\u8f6f\u4ef6");progress->choose({L"\u5173\u95ed"});}
        return 24;
    }
    return 0;
}
}
std::string applicationMetadata() {
    const auto key = UpdateSignature::decodeBase64(ApplicationInfo::publicKeyBase64);
    const std::string fingerprint = key.empty() ? "" : UpdateSignature::sha256Data({reinterpret_cast<const char *>(key.data()), key.size()});
    return "{\"product\":\"" + std::string(ApplicationInfo::product) + "\",\"version\":\"" + ApplicationInfo::version
        + "\",\"public_key_sha256\":\"" + fingerprint + "\",\"update_protocol\":1}";
}
InstallIdentity applicationInstallIdentity(){
#ifdef _WIN32
    const std::string profile="win-x64";
#else
    const std::string profile="linux-x64";
#endif
    return {ApplicationInfo::product,profile,UpdateSignature::decodeBase64(ApplicationInfo::publicKeyBase64)};
}
bool startUpdateWorker(const fs::path &worker, const fs::path &root, const std::string &jobId, const std::string &manifestId, std::string *error,WorkerOperation operation,const fs::path &parentExecutable) {
    if (!validUpdateJobId(jobId) || manifestId.size() != 64 || !plainPath(worker)) return fail(error, "Invalid update job");
    const auto birth = processBirth(currentProcessId(), error); if (birth.empty()) return false;
    const auto job = updateJobsDirectory(root) / jobId;
    const auto parent=parentExecutable.empty()?root/"runtime"/appName(applicationInstallIdentity()):parentExecutable;
    if(!parent.is_absolute()||!plainPath(parent))return fail(error,"Invalid update parent executable");
    std::vector<std::string> arguments{"--apply-job", root.generic_u8string(), jobId, std::to_string(currentProcessId()), birth, "pipe",parent.generic_u8string()};
    if(operation==WorkerOperation::History)arguments[0]="--switch-job";
    bool ready = false;
#ifdef _WIN32
    arguments[5] = "Local\\Frame-update-" + jobId;
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, fs::u8path(arguments[5]).c_str());
    if (!event) return fail(error, "Cannot create update readiness event");
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(event); return fail(error, "Update readiness identity collision"); }
    PROCESS_INFORMATION process{};
    if (!spawn(worker, arguments, &process, error)) { CloseHandle(event); return false; }
    HANDLE handles[]{event, process.hProcess};
    ready = WaitForMultipleObjects(2, handles, FALSE, 15000) == WAIT_OBJECT_0;
    const bool authorized=ready&&durableWrite(job / "authorize", manifestId + "\n" + birth + "\n"+arguments[6]+"\n", error);
    if(!authorized&&WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT){
        TerminateProcess(process.hProcess,29);WaitForSingleObject(process.hProcess,5000);
    }
    CloseHandle(process.hThread); CloseHandle(process.hProcess); CloseHandle(event);
#else
    int descriptors[2]; if (pipe2(descriptors, O_CLOEXEC) != 0) return fail(error, "Cannot create update readiness pipe");
    pid_t pid;
    if (!spawn(worker, arguments, &pid, descriptors[1], error)) { close(descriptors[0]); close(descriptors[1]); return false; }
    close(descriptors[1]); pollfd item{descriptors[0], POLLIN, 0};
    if (poll(&item, 1, 15000) > 0 && (item.revents & POLLIN)) {
        char buffer[6]; ready = read(descriptors[0], buffer, sizeof(buffer)) == 6 && std::string(buffer, 6) == "READY\n";
    }
    close(descriptors[0]);
    const bool authorized=ready&&durableWrite(job / "authorize", manifestId + "\n" + birth + "\n"+arguments[6]+"\n", error);
    if(!authorized){
        // This unreaped PID is our direct posix_spawn child, not a discovered
        // process. It cannot be recycled before waitpid completes.
        kill(pid,SIGKILL);int status=0;
        while(waitpid(pid,&status,0)<0&&errno==EINTR){}
    }
#endif
    if (!ready) return fail(error, "Updater did not acknowledge readiness; application remains open");
    return authorized;
}
void showLauncherFailure(const fs::path &root,const InstallIdentity &identity){
    configureLauncherTheme(root);configureLauncherDpiAwareness();
    LauncherProgressWindow failure(launcherText(identity.product)+L"\uff1a\u542f\u52a8\u672a\u5b8c\u6210");
    failure.setStatus(L"\u8bf7\u4fdd\u7559\u5f53\u524d\u76ee\u5f55\u548c\u914d\u7f6e\uff0c\u91cd\u8bd5\u6216\u4f7f\u7528\u5b8c\u6574\u5305\u4fee\u590d");
    failure.choose({L"\u77e5\u9053\u4e86"});
}
int runNativeLauncher(const fs::path &self, const std::vector<std::string> &arguments, const InstallIdentity &identity,bool interactive) {
    ApplicationIdentity::initializeProcess();ApplicationIdentity::setLauncher(self);
    try {
        if (arguments.size() == 1 && arguments[0] == "--application-info") {
            std::puts(applicationMetadata().c_str()); return 0;
        }
        if (arguments.size() == 1 && arguments[0] == "--update-protocol") {
            std::printf("%s:update/1\n", identity.product.c_str()); return 0;
        }
        if(arguments.size()==1&&arguments[0]=="--history-protocol"){
            std::printf("%s:history/1\n",identity.product.c_str());return 0;
        }
        if (!arguments.empty() && arguments[0] == "--apply-job") return applyJob(self, arguments, identity);
        if (!arguments.empty() && arguments[0] == "--switch-job") return applyJob(self,arguments,identity);
        const auto root = fs::weakly_canonical(self).parent_path(); std::string error;
#ifdef _WIN32
        const bool folderVerb=arguments.size()==2&&arguments.front()=="--shell-folder";
        HANDLE shellReady=nullptr,child=nullptr;
        const auto closeHandle=[](void *handle){if(handle)CloseHandle(handle);};
        std::unique_ptr<void,decltype(closeHandle)> shellEvent(nullptr,closeHandle);
        auto runtimeArguments=arguments;
        if(folderVerb){
            const auto name="Local\\CRF-folder-ready-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64());
            shellReady=CreateEventW(nullptr,TRUE,FALSE,fs::u8path(name).c_str());
            shellEvent.reset(shellReady);
            if(shellReady&&GetLastError()!=ERROR_ALREADY_EXISTS){
                runtimeArguments.push_back(name);
            }else shellReady=nullptr;
        }
#endif
        {
            InstallLock lock(updateDirectory(root));
            if (!lock.acquired()) { std::fputs("Update in progress; launch refused.\n", stderr); return 25; }
            if(fs::exists(accessPath(root/".frame-version-switch"))){
                if(!VersionHistory(root,identity).recover(&error,[&]{return runtimeQuiescent(root,&error);})){
                    std::fprintf(stderr,"Version switch recovery blocked: %s\n",error.c_str());return 26;
                }
            }
            if (fs::exists(accessPath(updateDirectory(root) / "transaction/journal"))) {
                std::unique_ptr<LauncherProgressWindow> recovery;
                if(interactive){
                    configureLauncherTheme(root);configureLauncherDpiAwareness();
                    recovery=std::make_unique<LauncherProgressWindow>(L"\u6b63\u5728\u5904\u7406 "+launcherText(identity.product)+L" \u66f4\u65b0");
                    recovery->setStatus(L"\u6b63\u5728\u786e\u8ba4\u4e0a\u6b21\u66f4\u65b0");recovery->pumpMessages();
                }
                if (presentedOperation(recovery.get(),[&]{
                    return recoverInstall(root,identity,&error,{},[&]{return runtimeQuiescent(root,&error);});
                }) == InstallResult::Failed) {
                    std::fprintf(stderr, "Installation recovery blocked: %s\n", error.c_str()); return 26;
                }
            }
            std::string collectionError;
            if(!collectFinishedUpdateJobs(root,lock,&collectionError))
                std::fprintf(stderr,"Update job collection deferred: %s\n",collectionError.c_str());
#ifdef _WIN32
            const auto started=startRuntime(root,identity,runtimeArguments,&error,folderVerb?&child:nullptr);
#else
            const auto started=startRuntime(root,identity,arguments,&error);
#endif
            if(!started){std::fprintf(stderr,"%s\n",error.c_str());return 27;}
        }
#ifdef _WIN32
        if(child){
            if(shellReady){HANDLE waitFor[]{shellReady,child};WaitForMultipleObjects(2,waitFor,FALSE,8000);}
            else WaitForSingleObject(child,8000);
            CloseHandle(child);
        }
#endif
        return 0;
    } catch (const std::exception &exception) { std::fprintf(stderr, "%s\n", exception.what()); return 28; }
}
}
