#include "package_contract.h"
#include "signature.h"
#include "native_io.h"
#include "stable_launcher.h"
#include <algorithm>
#include <charconv>
#include <map>
#include <set>
#include <regex>
#include <sstream>

namespace NativeUpdate {
namespace {
namespace fs = std::filesystem;
std::string identity(const fs::path &path) {
    auto value = path.generic_u8string();
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return ch >= 'A' && ch <= 'Z' ? char(ch + 'a' - 'A') : char(ch);
    });
    return value;
}
bool hash(const std::string &value) {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == std::string::npos;
}
bool number(const std::string &value, std::uint64_t *output) {
    if (value.empty()) return false;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), *output);
    return result.ec == std::errc() && result.ptr == value.data() + value.size();
}
bool decodedPath(const std::string &value, fs::path *output) {
    if (value.empty() || value.size() > 8192 || value.size() % 4) return false;
    for (size_t i = 0; i < value.size(); ++i) {
        const char ch = value[i];
        if (ch == '=') {
            if (i < value.size() - 2 || value.find_first_not_of('=', i) != std::string::npos) return false;
            break;
        }
        if (!(ch >= 'a' && ch <= 'z') && !(ch >= 'A' && ch <= 'Z') && !(ch >= '0' && ch <= '9') && ch != '+' && ch != '/') return false;
    }
    const auto decoded = UpdateSignature::decodeBase64(value);
    return safeRelativePath(std::string(decoded.begin(), decoded.end()), output);
}
bool ownsPath(const fs::path &path, const std::string &product, const std::string &profile) {
    const auto value = path.generic_u8string();
    const auto launcher = product + (profile.rfind("win-", 0) == 0 ? ".exe" : "");
    if (value == launcher) return true;
    if (value.rfind("runtime/", 0) != 0) return false;
    const auto folded = identity(path);
    return folded != "runtime/update.manifest" && folded != "runtime/update.signature";
}
bool matchesFile(const fs::path &root, const File &file) {
    if (!regularFileWithin(root, file.path)) return false;
    std::error_code error;
    return fs::file_size(accessPath(root / file.path), error) == file.size && !error
        && UpdateSignature::sha256File(accessPath(root / file.path)) == file.sha256;
}
}
bool safeRelativePath(const std::string &value, fs::path *output) {
    if (!output || value.empty() || value.size() > 4096 || value.front() == '/' || value.back() == '/') return false;
    for (unsigned char ch : value) if (ch < 32 || ch == 127 || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') return false;
    if (value.find("//") != std::string::npos) return false;
    try {
        const auto relative = fs::u8path(value);
        if (relative.is_absolute() || relative.has_root_name() || relative.lexically_normal() != relative) return false;
        for (const auto &part : relative) {
            const auto name = identity(part);
            if (name == "." || name == ".." || name.back() == '.' || name.back() == ' ') return false;
            const auto stem = name.substr(0, name.find('.'));
            if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul"
                || (stem.size() == 4 && (stem.rfind("com", 0) == 0 || stem.rfind("lpt", 0) == 0) && stem[3] >= '1' && stem[3] <= '9')) return false;
        }
        *output = relative; return true;
    } catch (const fs::filesystem_error &) { return false; }
}
bool regularFileWithin(const fs::path &root, const fs::path &relative) {
    fs::path checked;
    if (!safeRelativePath(relative.generic_u8string(), &checked)) return false;
    std::error_code error;
    return plainPath(root / relative) && fs::is_regular_file(accessPath(root / relative), error) && !error;
}
bool validPackageVersion(const std::string &value){
    static const std::regex grammar("[0-9]+(\\.[0-9]+){1,3}(-(alpha|beta)-[0-9]+(\\.[0-9]+)*|-release)?");
    return value.size()<=128&&std::regex_match(value,grammar);
}
bool loadPackage(const std::string &manifest, const std::vector<std::uint8_t> &signature,
                 const std::vector<std::uint8_t> &publicKey, const std::string &product,
                 const std::string &profile, Package *output, std::string *error) {
    const auto fail = [&](const char *message) { if (error) *error = message; return false; };
    if (error) error->clear();
    if (!output || product.empty() || profile.empty() || manifest.empty() || manifest.size() > 16 * 1024 * 1024 || publicKey.empty()
        || publicKey.size() > 16384 || signature.empty() || signature.size() > 16384) return fail("Invalid package metadata bounds");
    const std::vector<std::uint8_t> payload(manifest.begin(), manifest.end());
    if (!UpdateSignature::verifyRsaSha256(publicKey, payload, signature)) return fail("Invalid package signature");
    std::map<std::string, std::string> fields;
    size_t begin = 0;
    while (begin < manifest.size()) {
        const auto end = manifest.find('\n', begin);
        const auto line = manifest.substr(begin, end == std::string::npos ? end : end - begin);
        begin = end == std::string::npos ? manifest.size() : end + 1;
        if (line.empty()) continue;
        const auto separator = line.find('=');
        if (line.size() > 16384 || separator == 0 || separator == std::string::npos || line.find('\0') != std::string::npos
            || line.find('\r') != std::string::npos || !fields.emplace(line.substr(0, separator), line.substr(separator + 1)).second)
            return fail("Invalid or duplicate package field");
    }
    Package candidate;
    candidate.manifestId = UpdateSignature::sha256Data(manifest);
    candidate.product = fields["product"]; candidate.profile = fields["profile"];
    candidate.version = fields["version"]; candidate.kind = fields["kind"]; candidate.baseId = fields["base_id"];
    candidate.baseReleaseId=fields["base_release_id"];
    candidate.snapshotIdFormat=fields["snapshot_id_format"];
    candidate.snapshotIndexFormat=fields["snapshot_index_format"];
    candidate.snapshotStorageFormat=fields["snapshot_storage_format"];
    if((!candidate.snapshotIdFormat.empty()&&candidate.snapshotIdFormat!="readable-v1")
        ||(!candidate.snapshotIndexFormat.empty()&&candidate.snapshotIndexFormat!="short-v1")
        ||(!candidate.snapshotStorageFormat.empty()&&candidate.snapshotStorageFormat!="delta-v1"))
        return fail("Unsupported history capability");
    if (fields["format"] != "1" || candidate.product != product || candidate.profile != profile
        || !validPackageVersion(candidate.version)
        || (candidate.kind != "full" && candidate.kind != "patch")
        || (candidate.kind == "patch" && candidate.baseId != "*" && !hash(candidate.baseId))
        || (!candidate.baseReleaseId.empty()&&(!hash(candidate.baseReleaseId)||candidate.kind!="patch"))) return fail("Incompatible package identity");
    std::uint64_t count = 0, removed = 0;
    if (!number(fields["file_count"], &count) || count == 0 || count > 100000
        || !number(fields["delete_count"], &removed) || removed > 100000
        || (candidate.kind == "full" && removed != 0)) return fail("Invalid package inventory bounds");
    std::set<std::string> paths;
    for (std::uint64_t i = 0; i < count; ++i) {
        const auto prefix = "file." + std::to_string(i) + '.';
        File file; std::uint64_t mode = 0;
        if (!decodedPath(fields[prefix + "path"], &file.path) || !ownsPath(file.path, product, profile)
            || !number(fields[prefix + "size"], &file.size) || file.size > (std::uint64_t(1) << 50)
            || !hash(fields[prefix + "sha256"]) || !number(fields[prefix + "mode"], &mode) || (mode != 0644 && mode != 0755)
            || (fields[prefix + "apply"] != "0" && fields[prefix + "apply"] != "1")
            || (fields[prefix + "critical"] != "0" && fields[prefix + "critical"] != "1")
            || !paths.insert(identity(file.path)).second) return fail("Invalid or colliding package file");
        file.sha256 = fields[prefix + "sha256"]; file.mode = unsigned(mode);
        file.apply = fields[prefix + "apply"] == "1"; file.critical = fields[prefix + "critical"] == "1";
        if (candidate.kind == "full" && !file.apply) return fail("Full package cannot omit a target file");
        candidate.files.push_back(std::move(file));
    }
    for (std::uint64_t i = 0; i < removed; ++i) {
        fs::path path;
        if (!decodedPath(fields["delete." + std::to_string(i)], &path) || !ownsPath(path, product, profile)
            || !paths.insert(identity(path)).second) return fail("Invalid package deletion");
        candidate.removed.push_back(std::move(path));
    }
    // Deletion paths must not cover kept targets or shadow parent directories.
    for (const auto &path : paths) for (auto slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1))
        if (paths.count(path.substr(0, slash))) return fail("Package file or deletion shadows a directory");
    const auto executable = product + (profile.rfind("win-", 0) == 0 ? ".exe" : "");
    for (const auto &required : {executable, "runtime/" + executable}) {
        const auto entry = std::find_if(candidate.files.begin(), candidate.files.end(), [&](const auto &file) { return file.path.generic_u8string() == required; });
        if (entry == candidate.files.end() || !entry->critical || (profile.rfind("linux-", 0) == 0 && entry->mode != 0755))
            return fail("Missing critical launcher or application entry");
    }
    candidate.releaseId = fields["release_id"];
    if (!candidate.releaseId.empty() && !hash(candidate.releaseId)) return fail("Invalid package release identity");
    if (candidate.releaseId.empty()) {
        std::map<std::string, const File *> sorted;
        for (const auto &file : candidate.files) sorted.emplace(file.path.generic_u8string(), &file);
        std::ostringstream identity;
        identity << product << '\n' << profile << '\n' << candidate.version << '\n';
        for (const auto &[path, file] : sorted) identity << path << '\n' << file->size << '\n' << file->sha256 << '\n' << file->mode << '\n' << file->critical << '\n';
        candidate.releaseId = UpdateSignature::sha256Data(identity.str());
    }
    candidate.verificationKey=publicKey;
    *output = std::move(candidate); return true;
}
bool loadInstalledPackage(const fs::path &root,const std::vector<std::uint8_t> &publicKey,
                          const std::string &product,const std::string &profile,Package *output,std::string *error){
    std::string manifest,signature;
    return readBounded(root/"runtime/update.manifest",16*1024*1024,&manifest,error)
        &&readBounded(root/"runtime/update.signature",16384,&signature,error)
        &&loadPackage(manifest,{signature.begin(),signature.end()},publicKey,product,profile,output,error);
}
bool matchesInstalledBase(const Package &current,const Package &incoming){
    if(current.product!=incoming.product||current.profile!=incoming.profile)return false;
    if(incoming.kind=="full")return true;
    if(incoming.kind!="patch")return false;
    if(!incoming.baseReleaseId.empty())return !current.releaseId.empty()&&incoming.baseReleaseId==current.releaseId;
    return incoming.baseId=="*"||incoming.baseId==current.manifestId;
}
bool installedFileMatches(const fs::path &root,const File &file,const Package &package){
    if(matchesFile(root,file))return true;
    const auto launcher=package.product+(package.profile.rfind("win-",0)==0?".exe":"");
    return !file.apply&&file.critical&&file.path==fs::u8path(launcher)&&stableLauncherMatches(root,package);
}
bool validateCompletePayload(const fs::path &payload,const fs::path &active,Package *package,std::string *error){
    for(auto &file:package->files)file.apply=true;
    package->kind="full";package->baseId.clear();package->baseReleaseId.clear();
    return validatePayload(payload,active,*package,error);
}
bool validatePayload(const fs::path &payload, const fs::path &active, const Package &package, std::string *error) {
    const auto fail = [&](const std::string &message) { if (error) *error = message; return false; };
    std::map<std::string, const File *> expected;
    for (const auto &file : package.files) {
        if (file.apply) {
            if (!matchesFile(payload, file)) return fail("Payload file mismatch: " + file.path.generic_u8string());
            expected.emplace(identity(file.path), &file);
        } else if (file.critical && !installedFileMatches(active, file,package)) return fail("Installed critical file mismatch: " + file.path.generic_u8string());
    }
    std::error_code code;
    if (!plainPath(payload)) return fail("Unsafe payload root");
    fs::recursive_directory_iterator entries(accessPath(payload), fs::directory_options::none, code);
    if (code) return fail("Cannot inspect payload");
    size_t count = 0;
    const auto end = fs::recursive_directory_iterator();
    for (; entries != end; entries.increment(code)) {
        if (code || ++count > 200000) return fail("Payload traversal failed or exceeded bound");
        const auto status = entries->symlink_status(code);
        if (code || fs::is_symlink(status) || !plainPath(entries->path())) return fail("Payload links are prohibited");
        if (fs::is_directory(status)) continue;
        if (!fs::is_regular_file(status) || !expected.count(identity(entries->path().lexically_relative(accessPath(payload))))) return fail("Unlisted payload entry");
    }
    return !code || fail("Payload traversal failed");
}
}
