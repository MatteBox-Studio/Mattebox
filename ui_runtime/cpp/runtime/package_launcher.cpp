// Native startup/update owner: never loads Qt or executes development tools.
#include "update/launcher_service.h"
#include "update/signature.h"
#include "generated_application_info.h"
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    std::vector<wchar_t> path(32768);
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    if (!length || length >= path.size()) return ERROR_BAD_PATHNAME;
    int count = 0; auto **argv = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!argv) return ERROR_BAD_ARGUMENTS;
    std::vector<std::string> arguments;
    for (int i = 1; i < count; ++i) arguments.push_back(std::filesystem::path(argv[i]).u8string());
    LocalFree(argv);
    const auto identity=NativeUpdate::applicationInstallIdentity();
    const auto self=std::filesystem::path(std::wstring(path.data(),length));
    const auto result = NativeUpdate::runNativeLauncher(self, arguments, identity,true);
    if (result && (arguments.empty() || arguments.front() != "--apply-job"))
        NativeUpdate::showLauncherFailure(self.parent_path(),identity);
    return result;
}
#else
#include <cerrno>
#include <cstdio>
#include <unistd.h>

int main(int argc, char **argv) {
    std::vector<char> path(1024);
    ssize_t length;
    while (true) {
        length = readlink("/proc/self/exe", path.data(), path.size());
        if (length < 0) { std::perror("Application executable path"); return 127; }
        if (size_t(length) < path.size()) break;
        if (path.size() >= 65536) return 127;
        path.resize(path.size() * 2);
    }
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i) arguments.emplace_back(argv[i]);
    const auto identity=NativeUpdate::applicationInstallIdentity();
    const auto self=std::filesystem::path(std::string(path.data(),size_t(length)));
    const auto result=NativeUpdate::runNativeLauncher(self,arguments,identity,true);
    if(result&&(arguments.empty()||arguments.front()!="--apply-job"))NativeUpdate::showLauncherFailure(self.parent_path(),identity);
    return result;
}
#endif
