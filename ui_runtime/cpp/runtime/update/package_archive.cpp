#include "package_archive.h"
#include "native_io.h"
#include "miniz.h"
#include <algorithm>
#include <cstdlib>
#include <cstddef>
#include <fstream>
#include <limits>
#include <map>
#include <set>

namespace NativeUpdate {
namespace fs = std::filesystem;
namespace {
constexpr size_t allocationLimit = 64 * 1024 * 1024;
struct alignas(std::max_align_t) Allocation { size_t size; };
struct Reader {
    mz_zip_archive zip{};
    size_t allocated = 0;
    std::ifstream file;
    ~Reader() { mz_zip_reader_end(&zip); }
};
void *allocate(void *opaque, size_t count, size_t size) {
    auto *reader = static_cast<Reader *>(opaque);
    if (size && count > allocationLimit / size) return nullptr;
    const auto bytes = size * count;
    if (bytes > allocationLimit - reader->allocated) return nullptr;
    auto *allocation = static_cast<Allocation *>(std::malloc(sizeof(Allocation) + bytes));
    if (!allocation) return nullptr;
    allocation->size = bytes; reader->allocated += bytes; return allocation + 1;
}
void release(void *opaque, void *address) {
    if (!address) return;
    auto *reader = static_cast<Reader *>(opaque);
    auto *allocation = static_cast<Allocation *>(address) - 1;
    reader->allocated -= allocation->size; std::free(allocation);
}
void *resize(void *opaque, void *address, size_t count, size_t size) {
    if (!address) return allocate(opaque, count, size);
    auto *reader = static_cast<Reader *>(opaque);
    auto *allocation = static_cast<Allocation *>(address) - 1;
    if (size && count > allocationLimit / size) return nullptr;
    const auto bytes = size * count, previous = allocation->size;
    if (bytes > allocationLimit - (reader->allocated - previous)) return nullptr;
    auto *next = static_cast<Allocation *>(std::realloc(allocation, sizeof(Allocation) + bytes));
    if (!next) return nullptr;
    next->size = bytes; reader->allocated = reader->allocated - previous + bytes; return next + 1;
}
size_t read(void *opaque, mz_uint64 offset, void *buffer, size_t bytes) {
    auto &file = static_cast<Reader *>(opaque)->file;
    if (offset > std::uint64_t((std::numeric_limits<std::streamoff>::max)())) return 0;
    file.clear(); file.seekg(std::streamoff(offset)); file.read(static_cast<char *>(buffer), std::streamsize(bytes));
    return size_t(file.gcount());
}
struct Output {
    std::ofstream stream;
    std::uint64_t written = 0, expected = 0;
    const std::function<bool()> *cancelled = nullptr;
};
size_t append(void *opaque, mz_uint64 offset, const void *buffer, size_t count) {
    auto &out = *static_cast<Output *>(opaque);
    if ((out.cancelled && *out.cancelled && (*out.cancelled)()) || offset != out.written || count > out.expected - out.written) return 0;
    out.stream.write(static_cast<const char *>(buffer), std::streamsize(count));
    if (!out.stream) return 0;
    out.written += count; return count;
}
std::string fold(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return ch >= 'A' && ch <= 'Z' ? char(ch + 32) : char(ch); }); return name;
}
}
bool extractPackage(const fs::path &archive, const fs::path &destination, const fs::path &active,
                    const InstallIdentity &identity, ExtractedPackage *output, std::string *error,
                    const std::function<bool()> &cancelled) {
    const auto fail = [&](const std::string &message) { if (error) *error = message; return false; };
    try {
        if (!output || !plainPath(archive) || !fs::is_regular_file(accessPath(archive))
            || !plainPath(destination, true)) return fail("Unsafe archive or destination");
        if (!makeDirectory(destination, error) || !fs::is_empty(accessPath(destination))) return fail("Extraction destination must be empty");
        if (cancelled && cancelled()) return fail("Extraction cancelled");
        Reader reader; reader.file.open(accessPath(archive), std::ios::binary);
        reader.zip.m_pRead = read; reader.zip.m_pIO_opaque = &reader;
        reader.zip.m_pAlloc = allocate; reader.zip.m_pFree = release; reader.zip.m_pRealloc = resize; reader.zip.m_pAlloc_opaque = &reader;
        if (!reader.file || !mz_zip_reader_init(&reader.zip, fs::file_size(accessPath(archive)), 0)) return fail("Invalid or over-budget ZIP archive");
        const auto count = mz_zip_reader_get_num_files(&reader.zip);
        if (count < 2 || count > 200004) return fail("Archive entry limit exceeded");
        struct Entry { mz_uint index; std::uint64_t size; bool directory; };
        std::map<std::string, Entry> entries; std::set<std::string> identities;
        for (mz_uint i = 0; i < count; ++i) {
            mz_zip_archive_file_stat stat{};
            if (!mz_zip_reader_file_stat(&reader.zip, i, &stat) || stat.m_is_encrypted || !stat.m_is_supported)
                return fail("Unsupported or encrypted ZIP entry");
            const auto length = mz_zip_reader_get_filename(&reader.zip, i, nullptr, 0);
            if (length < 2 || length > 4097) return fail("Invalid archive filename length");
            std::string name(length, '\0');
            if (mz_zip_reader_get_filename(&reader.zip, i, name.data(), length) != length || name.back() != '\0') return fail("Invalid archive filename");
            name.pop_back(); if (name.find('\0') != std::string::npos) return fail("Embedded archive filename terminator");
            if (stat.m_is_directory && name.back() == '/') name.pop_back();
            fs::path relative;
            const unsigned type = (stat.m_external_attr >> 16) & 0170000;
            if (!safeRelativePath(name, &relative) || !identities.insert(fold(name)).second
                || (type && type != (stat.m_is_directory ? 0040000u : 0100000u))) return fail("Unsafe or colliding archive entry");
            entries.emplace(name, Entry{i, stat.m_uncomp_size, bool(stat.m_is_directory)});
        }
        const auto bytes = [&](const std::string &name, size_t limit, std::string *value) {
            const auto found = entries.find(name);
            if (found == entries.end() || found->second.directory || found->second.size > limit) return false;
            value->resize(size_t(found->second.size));
            return bool(mz_zip_reader_extract_to_mem(&reader.zip, found->second.index, value->data(), value->size(), 0));
        };
        ExtractedPackage result; std::string signature;
        if (!bytes("runtime/update.manifest", 16 * 1024 * 1024, &result.manifest)
            || !bytes("runtime/update.signature", 16384, &signature)) return fail("Missing signed package metadata");
        result.signature.assign(signature.begin(), signature.end());
        if (!loadPackage(result.manifest, result.signature, identity.publicKey, identity.product, identity.profile, &result.package, error)) return false;
        std::map<std::string, const File *> expected; std::set<std::string> directories;
        std::uint64_t total = 0;
        for (const auto &file : result.package.files) if (file.apply) {
            const auto name = file.path.generic_u8string(); expected.emplace(name, &file);
            if (file.size > (std::uint64_t(1) << 40) - total) return fail("Expanded package exceeds 1 TiB bound");
            total += file.size;
            for (auto slash = name.find('/'); slash != std::string::npos; slash = name.find('/', slash + 1)) directories.insert(name.substr(0, slash));
        }
        directories.insert("runtime");
        for (const auto &[name, entry] : entries) {
            if (entry.directory) { if (!directories.count(name)) return fail("Unlisted archive directory"); continue; }
            if (name == "runtime/update.manifest" || name == "runtime/update.signature") continue;
            const auto file = expected.find(name);
            if (file == expected.end() || entry.size != file->second->size) return fail("Archive differs from signed inventory");
        }
        for (const auto &[name, file] : expected) if (!entries.count(name) || entries.at(name).directory) return fail("Missing signed payload file");
        const auto space = fs::space(accessPath(destination));
        if (space.available < total || space.available - total < 16 * 1024 * 1024) return fail("Insufficient staging space");
        for (const auto &[name, file] : expected) {
            if (cancelled && cancelled()) return fail("Extraction cancelled");
            const auto target = destination / file->path;
            if (!makeDirectory(target.parent_path(), error) || !plainPath(target, true)) return false;
            Output out; out.expected = file->size; out.cancelled = &cancelled;
            out.stream.open(accessPath(target), std::ios::binary | std::ios::trunc);
            if (!out.stream || !mz_zip_reader_extract_to_callback(&reader.zip, entries.at(name).index, append, &out, 0)
                || out.written != file->size) return fail("Payload extraction failed or cancelled");
            out.stream.close();
            if (!out.stream || !syncFile(target, error)) return false;
            fs::permissions(accessPath(target), fs::perms(file->mode), fs::perm_options::replace);
        }
        if (!validatePayload(destination, active, result.package, error)) return false;
        *output = std::move(result); return true;
    } catch (const fs::filesystem_error &exception) { return fail(exception.what()); }
}
}
