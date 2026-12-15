#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace NativeUpdate {
struct File {
    std::filesystem::path path;
    std::uint64_t size = 0;
    std::string sha256;
    unsigned mode = 0644;
    bool apply = true, critical = false;
};
struct Package {
    std::string product, profile, version, kind, baseId, baseReleaseId, manifestId, releaseId;
    std::string snapshotIdFormat, snapshotIndexFormat, snapshotStorageFormat;
    std::vector<File> files;
    std::vector<std::uint8_t> verificationKey;
    std::vector<std::filesystem::path> removed;
};
bool loadPackage(const std::string &manifest, const std::vector<std::uint8_t> &signature,
                 const std::vector<std::uint8_t> &publicKey, const std::string &product,
                 const std::string &profile, Package *output, std::string *error);
bool validPackageVersion(const std::string &version);
bool loadInstalledPackage(const std::filesystem::path &root,const std::vector<std::uint8_t> &publicKey,
                          const std::string &product,const std::string &profile,Package *output,std::string *error);
// Both inputs are authenticated packages for the same product/profile.
bool matchesInstalledBase(const Package &current,const Package &incoming);
bool validatePayload(const std::filesystem::path &payload, const std::filesystem::path &active,
                     const Package &, std::string *error);
bool validateCompletePayload(const std::filesystem::path &payload,const std::filesystem::path &active,
                             Package *,std::string *error);
bool safeRelativePath(const std::string &value, std::filesystem::path *output);
bool regularFileWithin(const std::filesystem::path &root, const std::filesystem::path &relative);
bool installedFileMatches(const std::filesystem::path &,const File &,const Package &);
}
