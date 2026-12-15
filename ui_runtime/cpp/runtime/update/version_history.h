#pragma once
#include "install_transaction.h"
#include <optional>

namespace NativeUpdate {
struct HistoryVersion {
    std::string id,name,releaseId;
    std::int64_t savedAt=0;
    bool pinned=false;
};
// Sole public owner. Mutations run under the installation lock; callers must
// finish their owned-process exit barrier before applying a switch/recovery.
class VersionHistory final {
public:
    VersionHistory(std::filesystem::path root,InstallIdentity identity);
    std::vector<HistoryVersion> entries(std::string *error=nullptr) const;
    bool markPublic(const std::string &releaseId,std::string *error=nullptr) const;
    int retention() const;
    bool setRetention(int limit,std::string *error=nullptr) const;
    bool pin(const std::string &id,bool pinned,std::string *error=nullptr) const;
    bool remove(const std::string &id,std::string *error=nullptr) const;
    std::optional<std::size_t> pinnedCount() const;
    bool protect(const std::filesystem::path &payload,const Package &incoming,
                 std::string *error=nullptr,const HistoryProgressCallback &progress={}) const;
    bool save(std::string *error=nullptr,const HistoryProgressCallback &progress={}) const;
    bool compact(bool incremental,std::string *error=nullptr) const;
    bool recover(std::string *error=nullptr,const std::function<bool()> &beforeRollback={}) const;
    bool switchTo(const std::string &id,std::string *error=nullptr) const;
    bool validate(const std::string &id,std::string *error=nullptr) const;
    std::optional<Package> target(const std::string &id,std::string *error=nullptr) const;
    void collect() const;
private:
    std::filesystem::path m_root;
    InstallIdentity m_identity;
};
}
