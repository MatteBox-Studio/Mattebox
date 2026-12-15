#pragma once
#include "install_transaction.h"
#include <memory>

namespace NativeHistoryImpl::HistoryAdapter {
struct Metadata {
    std::string version,identity,idFormat,indexFormat,storageFormat;
};
// Parameter adaptation for the pinned backend, scoped to one facade operation.
// No history state, package inventory or page object survives this context.
class Context final {
public:
    Context(const std::filesystem::path &root,const NativeUpdate::InstallIdentity &);
    ~Context();
    Context(const Context &)=delete;
    Context &operator=(const Context &)=delete;
    bool valid() const;
private:
    struct Data;
    std::unique_ptr<Data> m_data;
};
Metadata metadata(const std::filesystem::path &runtime);
bool isIdentityFile(const std::filesystem::path &relative);
std::string launcherName();
bool retireTransaction(const std::filesystem::path &root,const std::filesystem::path &transaction,std::string *error);
}
