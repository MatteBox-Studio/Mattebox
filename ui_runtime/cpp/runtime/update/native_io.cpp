#include "native_io.h"
#include <algorithm>
#include <fstream>
#include <limits>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace NativeUpdate {
namespace fs = std::filesystem;
namespace {
bool fail(std::string *error, const std::string &message) { if (error) *error = message; return false; }
#ifndef _WIN32
bool syncParent(const fs::path &path) {
    const int descriptor = open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0) return false;
    const bool okay = fsync(descriptor) == 0; close(descriptor); return okay;
}
#endif
}
fs::path accessPath(const fs::path &path) {
#ifdef _WIN32
    auto value = fs::absolute(path).lexically_normal().wstring();
    if (value.rfind(L"\\\\?\\", 0) == 0) return fs::path(value);
    if (value.rfind(L"\\\\", 0) == 0) return fs::path(L"\\\\?\\UNC\\" + value.substr(2));
    return fs::path(L"\\\\?\\" + value);
#else
    return path;
#endif
}
bool plainPath(const fs::path &path, bool allowMissing) {
    std::error_code error;
    const auto full = fs::absolute(path, error).lexically_normal();
    if (error) return false;
    auto checked = full.root_path();
    for (const auto &part : full.relative_path()) {
        checked /= part;
#ifdef _WIN32
        const auto attrs = GetFileAttributesW(accessPath(checked).c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            const auto code = GetLastError();
            return allowMissing && (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND);
        }
        if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) return false;
#else
        const auto status = fs::symlink_status(checked, error);
        if (error || status.type() == fs::file_type::not_found)
            return allowMissing && (!error || error == std::errc::no_such_file_or_directory);
        if (fs::is_symlink(status)) return false;
#endif
    }
    return true;
}
bool makeDirectory(const fs::path &path, std::string *error) {
    if (!plainPath(path, true)) return fail(error, "Unsafe directory path");
    std::error_code code;
    fs::create_directories(accessPath(path), code);
    return (!code && plainPath(path)) || fail(error, "Cannot create directory: " + code.message());
}
bool removeOwnedTree(const fs::path &path, std::string *error) {
    try {
        if (!fs::exists(accessPath(path))) return plainPath(path, true) || fail(error, "Unsafe absent tree");
        if (!plainPath(path) || !fs::is_directory(accessPath(path))) return fail(error, "Unsafe cleanup tree");
        size_t count = 0;
        for (const auto &entry : fs::recursive_directory_iterator(accessPath(path))) {
            if (++count > 200000 || !plainPath(entry.path()) || (!entry.is_directory() && !entry.is_regular_file()))
                return fail(error, "Unsafe cleanup descendant");
        }
        std::error_code code; fs::remove_all(accessPath(path), code);
        return !code || fail(error, "Cannot clean owned tree: " + code.message());
    } catch (const fs::filesystem_error &exception) {
        return fail(error, "Cannot inspect owned cleanup tree: " + std::string(exception.what()));
    }
}
bool removeOwnedFile(const fs::path &path, std::string *error) {
    if (!fs::exists(accessPath(path))) return plainPath(path, true) || fail(error, "Unsafe absent path");
    if (!plainPath(path) || !fs::is_regular_file(accessPath(path))) return fail(error, "Refusing to remove a nonregular file");
    std::error_code code; fs::remove(accessPath(path), code);
    return !code || fail(error, "Cannot remove file: " + code.message());
}
bool durableRename(const fs::path &from, const fs::path &to, std::string *error) {
    if (!plainPath(from) || !plainPath(to, true)) return fail(error, "Unsafe rename path");
#ifdef _WIN32
    if (!MoveFileExW(accessPath(from).c_str(), accessPath(to).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return fail(error, "Rename failed: " + std::to_string(GetLastError()));
#else
    std::error_code code; fs::rename(from, to, code);
    if (code) return fail(error, "Rename failed: " + code.message());
    if (!syncParent(to) || (from.parent_path() != to.parent_path() && !syncParent(from)))
        return fail(error, "Cannot synchronize renamed directory entries");
#endif
    return true;
}
bool durableWrite(const fs::path &path, std::string_view bytes, std::string *error) {
    if (!plainPath(path, true) || !plainPath(path.parent_path())) return fail(error, "Unsafe write path");
    const auto temporary = fs::path(path.native() + fs::path(".tmp").native());
    if (!plainPath(temporary, true)) return fail(error, "Unsafe temporary path");
#ifdef _WIN32
    HANDLE file = CreateFileW(accessPath(temporary).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return fail(error, "Cannot open durable file");
    size_t offset = 0; bool okay = true;
    while (offset < bytes.size()) {
        DWORD written = 0;
        const auto length = DWORD((std::min)(bytes.size() - offset, size_t(256 * 1024)));
        if (!WriteFile(file, bytes.data() + offset, length, &written, nullptr) || written == 0) { okay = false; break; }
        offset += written;
    }
    okay = okay && FlushFileBuffers(file); CloseHandle(file);
#else
    const int file = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (file < 0) return fail(error, "Cannot open durable file");
    size_t offset = 0; bool okay = true;
    while (offset < bytes.size()) {
        const auto written = write(file, bytes.data() + offset, bytes.size() - offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) { okay = false; break; }
        offset += size_t(written);
    }
    okay = okay && fsync(file) == 0; close(file);
#endif
    return okay ? durableRename(temporary, path, error) : fail(error, "Cannot synchronize durable file");
}
bool syncFile(const fs::path &path, std::string *error) {
    if (!plainPath(path)) return fail(error, "Unsafe synchronization path");
#ifdef _WIN32
    HANDLE handle = CreateFileW(accessPath(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return fail(error, "Cannot open file for synchronization");
    const bool okay = FlushFileBuffers(handle); CloseHandle(handle);
#else
    const int descriptor = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (descriptor < 0) return fail(error, "Cannot open file for synchronization");
    const bool okay = fsync(descriptor) == 0; close(descriptor);
#endif
    return okay || fail(error, "Cannot synchronize file");
}
bool readBounded(const fs::path &path, size_t bound, std::string *bytes, std::string *error) {
    if (!bytes || !plainPath(path)) return fail(error, "Unsafe read path");
    std::error_code code; const auto size = fs::file_size(accessPath(path), code);
    if (code || size > bound) return fail(error, "Invalid file size");
    std::ifstream stream(accessPath(path), std::ios::binary);
    std::string value(size_t(size), '\0');
    if (!stream || (size && !stream.read(value.data(), std::streamsize(size)))) return fail(error, "Cannot read file");
    char extra; if (stream.get(extra)) return fail(error, "File changed while reading");
    *bytes = std::move(value); return true;
}
InstallLock::InstallLock(const fs::path &directory):m_directory(directory.lexically_normal()) {
    if (!makeDirectory(directory, nullptr)) return;
    const auto path = directory / "install.lock";
    if (!plainPath(path, true)) return;
#ifdef _WIN32
    HANDLE handle = CreateFileW(accessPath(path).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle != INVALID_HANDLE_VALUE) m_handle = reinterpret_cast<std::intptr_t>(handle);
#else
    const int descriptor = open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (descriptor >= 0) {
        if (flock(descriptor, LOCK_EX | LOCK_NB) == 0) m_handle = descriptor;
        else close(descriptor);
    }
#endif
}
InstallLock::~InstallLock() {
    if (m_handle == -1) return;
#ifdef _WIN32
    CloseHandle(reinterpret_cast<HANDLE>(m_handle));
#else
    close(int(m_handle));
#endif
}
}
