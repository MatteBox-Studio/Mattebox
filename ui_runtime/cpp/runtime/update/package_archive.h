#pragma once
#include "install_transaction.h"

namespace NativeUpdate {
struct ExtractedPackage {
    Package package;
    std::string manifest;
    std::vector<std::uint8_t> signature;
};
// Destination must be empty, private and outside the active runtime. Bounds and
// signed inventory are checked before writing the first extracted payload byte.
bool extractPackage(const std::filesystem::path &archive, const std::filesystem::path &destination,
                    const std::filesystem::path &active, const InstallIdentity &, ExtractedPackage *,
                    std::string *error, const std::function<bool()> &cancelled = {});
}
