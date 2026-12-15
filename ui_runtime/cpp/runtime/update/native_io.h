#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace NativeUpdate {
std::filesystem::path accessPath(const std::filesystem::path &path);
bool plainPath(const std::filesystem::path &path, bool allowMissing = false);
bool durableWrite(const std::filesystem::path &path, std::string_view bytes, std::string *error);
bool durableRename(const std::filesystem::path &from, const std::filesystem::path &to, std::string *error);
bool syncFile(const std::filesystem::path &path, std::string *error);
bool readBounded(const std::filesystem::path &path, size_t bound, std::string *bytes, std::string *error);
bool makeDirectory(const std::filesystem::path &path, std::string *error);
bool removeOwnedTree(const std::filesystem::path &path, std::string *error);
bool removeOwnedFile(const std::filesystem::path &path, std::string *error);
class InstallLock {
public:
    explicit InstallLock(const std::filesystem::path &directory);
    ~InstallLock();
    InstallLock(const InstallLock &) = delete;
    InstallLock &operator=(const InstallLock &) = delete;
    bool acquired() const { return m_handle != -1; }
    const std::filesystem::path &directory() const { return m_directory; }
private:
    std::intptr_t m_handle = -1;
    std::filesystem::path m_directory;
};
}
