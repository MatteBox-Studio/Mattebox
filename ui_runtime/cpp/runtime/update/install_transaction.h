#pragma once
#include "package_contract.h"
#include <functional>

namespace NativeUpdate {
struct InstallIdentity {
    std::string product, profile;
    std::vector<std::uint8_t> publicKey;
};
enum class InstallResult { Applied, Recovered, Nothing, Failed };
// The caller holds InstallLock. Applying an update requires a process-exit barrier.
// Recovery invokes its optional barrier only before an uncommitted rollback.
// A failpoint throws in tests to model abrupt process death without rollback.
using InstallCheckpoint = std::function<void(const std::string &)>;
struct HistoryProgress {
    std::string stage;
    std::uintmax_t files=0, bytes=0, totalFiles=0, totalBytes=0;
};
using HistoryProgressCallback = std::function<void(const HistoryProgress &)>;
std::filesystem::path updateDirectory(const std::filesystem::path &root);
bool collectRetiredInstallations(const std::filesystem::path &root,std::string *error,
                                const std::function<bool()> &cancelled = {});
InstallResult recoverInstall(const std::filesystem::path &root, const InstallIdentity &,
                            std::string *error, const InstallCheckpoint &checkpoint = {},
                            const std::function<bool()> &beforeRollback = {});
InstallResult applyInstall(const std::filesystem::path &root, const std::filesystem::path &payload,
                          const std::string &manifest, const std::vector<std::uint8_t> &signature,
                          const InstallIdentity &, std::string *error,
                          const InstallCheckpoint &checkpoint = {},
                          const HistoryProgressCallback &historyProgress = {},bool completePayload=false);
}
