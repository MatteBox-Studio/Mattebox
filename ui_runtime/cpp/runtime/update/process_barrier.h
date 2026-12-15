#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace NativeUpdate {
std::uint64_t currentProcessId();
std::string processBirth(std::uint64_t pid, std::string *error);
bool waitForOwnedProcess(std::uint64_t pid, const std::string &birth,
                         const std::filesystem::path &expectedExecutable, unsigned timeoutMs, std::string *error,
                         const std::function<void(int,int)> &activity = {});
// Update handoff owns an exact process identity. A verified, already-hidden
// parent that does not finish its shutdown may be retired after the graceful
// interval so background cleanup cannot deadlock file replacement.
bool waitForUpdateParentExit(std::uint64_t pid, const std::string &birth,
                             const std::filesystem::path &expectedExecutable, unsigned gracefulMs,
                             std::string *error, const std::function<void(int,int)> &activity = {},
                             const std::function<bool(std::string *)> &authorizeRetirement = {});
bool runtimeQuiescent(const std::filesystem::path &root, std::string *error);
std::string runtimeExitEndpoint(const std::filesystem::path &root,std::uint64_t pid,const std::string &birth);
bool waitForRuntimeExit(const std::filesystem::path &root,unsigned timeoutMs,std::string *error);
}
