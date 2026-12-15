#pragma once
#include "native_io.h"
#include <optional>

namespace NativeUpdate {
struct UpdateOutcome {
    std::string jobId, status, detail, noticeId;
};
bool validUpdateJobId(const std::string &id);
std::filesystem::path updateJobsDirectory(const std::filesystem::path &root);
std::optional<UpdateOutcome> latestUpdateOutcome(const std::filesystem::path &root, std::string *error);
// Caller owns the installation lock. Live preparers defer nonterminal collection.
bool collectFinishedUpdateJobs(const std::filesystem::path &root, const InstallLock &lock, std::string *error);
}
