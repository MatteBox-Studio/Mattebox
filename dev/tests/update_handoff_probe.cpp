// Test-only host. Production launchers use a compiled trust anchor, never this
// fixture key file. All handoff/replacement behavior is the production backend.
#include "runtime/update/launcher_service.h"
#include "runtime/update/package_archive.h"
#include "runtime/update/native_io.h"
#include "runtime/update/version_history.h"
#include "runtime/update/job_lifecycle.h"
#include <cstdio>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;
namespace {
constexpr char staleWorkerMarker[]="CRF_TEST_STALE_INSTALLED_UPDATER_V1";
bool staleInstalledWorker(const fs::path &self){
    std::ifstream stream(self,std::ios::binary);if(!stream)return false;
    stream.seekg(0,std::ios::end);const auto size=stream.tellg();
    if(size<std::streamoff(sizeof(staleWorkerMarker)-1))return false;
    stream.seekg(size-std::streamoff(sizeof(staleWorkerMarker)-1));
    std::string value(sizeof(staleWorkerMarker)-1,'\0');stream.read(value.data(),std::streamsize(value.size()));
    return stream&&value==staleWorkerMarker;
}
}
int probe(const std::vector<std::string> &argv) {
    if (argv.empty()) return 2;
    const auto self = fs::absolute(fs::u8path(argv[0]));
    const std::vector<std::string> arguments(argv.begin() + 1, argv.end());
    if(!arguments.empty()&&arguments[0]=="--apply-job"&&staleInstalledWorker(self))return 91;
    if(arguments.size()==2&&arguments[0]=="--collect-finished-jobs"){
        const auto root=fs::absolute(fs::u8path(arguments[1]));std::string error;
        NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root));
        if(!lock.acquired()||!NativeUpdate::collectFinishedUpdateJobs(root,lock,&error)){
            std::fprintf(stderr,"%s\n",error.c_str());return 31;
        }
        std::puts("Finished update jobs collected");return 0;
    }
    if(arguments.size()==1&&(arguments[0]=="--update-protocol"||arguments[0]=="--history-protocol"))
        return NativeUpdate::runNativeLauncher(self,arguments,{"CRoundedFrame",{}, {}});
    fs::path root;
    if (arguments.size() >= 2 && (arguments[0] == "--apply-job" || arguments[0]=="--switch-job" ||arguments[0].rfind("--history-",0)==0
        ||arguments[0] == "--prepare" || arguments[0] == "--handoff" || arguments[0] == "--handoff-hold" || arguments[0] == "--handoff-rejection")) root = fs::u8path(arguments[1]);
    else root = self.parent_path().filename() == "runtime" ? self.parent_path().parent_path() : self.parent_path();
    std::string key, error;
    if (!NativeUpdate::readBounded(root / "config/probe-public-key.der", 16384, &key, &error)) return 3;
    NativeUpdate::InstallIdentity identity{"CRoundedFrame",
#ifdef _WIN32
        "win-x64",
#else
        "linux-x64",
#endif
        {key.begin(), key.end()}};
    if(arguments.size()==2&&arguments[0].rfind("--history-",0)==0){
        if(arguments[0]!="--history-list"&&arguments[0]!="--history-mark"&&arguments[0]!="--history-save")return 2;
        NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root));if(!lock.acquired())return 10;
        NativeUpdate::VersionHistory history(root,identity);
        if(arguments[0]=="--history-list"){
            for(const auto &entry:history.entries())std::puts(entry.id.c_str());return 0;
        }
        NativeUpdate::Package current;
        if(!NativeUpdate::loadInstalledPackage(root,identity.publicKey,identity.product,identity.profile,&current,&error))return 11;
        if(!history.markPublic(current.releaseId,&error))return 12;
        if(arguments[0]=="--history-save"&&!history.save(&error))return 13;
        return 0;
    }
    if (arguments.size() == 4 && arguments[0] == "--prepare") {
        const auto job = NativeUpdate::updateDirectory(root) / "jobs" / arguments[2];
        NativeUpdate::ExtractedPackage extracted;
        if (!NativeUpdate::extractPackage(fs::u8path(arguments[3]), job / "payload", root, identity, &extracted, &error)) {
            std::fprintf(stderr, "%s\n", error.c_str()); return 4;
        }
        const auto executable = std::string("CRoundedFrame") + (identity.profile == "win-x64" ? ".exe" : "");
        const auto candidate = fs::exists(job / "payload" / executable) ? job / "payload" / executable : root / executable;
        const auto worker = job / (identity.profile == "win-x64" ? "worker.exe" : "worker");
        fs::copy_file(candidate, worker);
        if (!NativeUpdate::syncFile(worker, &error) || !NativeUpdate::durableWrite(job / "manifest", extracted.manifest, &error)
            || !NativeUpdate::durableWrite(job / "signature", {reinterpret_cast<const char *>(extracted.signature.data()), extracted.signature.size()}, &error)) return 5;
        return 0;
    }
    if (arguments.size() == 4 && (arguments[0] == "--handoff" || arguments[0] == "--handoff-hold" || arguments[0] == "--handoff-rejection")) {
        const auto worker = NativeUpdate::updateDirectory(root) / "jobs" / arguments[2] / (identity.profile == "win-x64" ? "worker.exe" : "worker");
#ifdef _WIN32
        DWORD stable=0;
#endif
        const int attempts=arguments[0]=="--handoff-rejection"?3:1;
        for(int attempt=0;attempt<attempts;++attempt){
        if (!NativeUpdate::startUpdateWorker(worker, root, arguments[2], arguments[3], &error)) {
            if(arguments[0]=="--handoff-rejection"){
#ifdef _WIN32
                DWORD after=0;GetProcessHandleCount(GetCurrentProcess(),&after);
                // First process creation may initialize cached Windows handles;
                // subsequent rejected retries must not grow the live handle set.
                if(attempt&&after>stable){std::fprintf(stderr,"handles grew: %lu -> %lu\n",stable,after);return 8;}
                stable=after;
#else
                int status=0;errno=0;
                if(waitpid(-1,&status,WNOHANG)!=-1||errno!=ECHILD)return 8;
#endif
                continue;
            }
            std::fprintf(stderr, "%s\n", error.c_str()); return 6;
        }
        // Production writes this only after the UI/tab persistence barrier has
        // completed. This test host has no UI state, so its equivalent barrier
        // is the successful handoff return itself.
        if(!std::getenv("FRAME_TEST_LEGACY_EXIT")&&!NativeUpdate::durableWrite(NativeUpdate::updateJobsDirectory(root)/arguments[2]/"exit-ready",
                arguments[3]+"\n"+arguments[2]+"\n",&error))return 15;
        if(arguments[0]=="--handoff-rejection")return 9;
        }
        if(arguments[0]=="--handoff-hold"){std::puts("READY");std::fflush(stdout);if(std::getchar()==EOF)return 14;}
        return 0;
    }
    if(arguments.size()==1&&arguments[0]=="--normal-launch")return NativeUpdate::runNativeLauncher(self,{},identity);
    if (arguments.empty()) return NativeUpdate::durableWrite(root / "config/restarted.txt", "restarted\n", &error) ? 0 : 7;
    return NativeUpdate::runNativeLauncher(self, arguments, identity);
}
#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
    std::vector<std::string> arguments;
    for (int i = 0; i < argc; ++i) arguments.push_back(fs::path(argv[i]).u8string());
    return probe(arguments);
}
#else
int main(int argc, char **argv) { return probe({argv, argv + argc}); }
#endif
