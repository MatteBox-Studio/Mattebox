#include "install_transaction.h"
#include "version_history.h"
#include <cstdio>
#include "native_io.h"
#include "signature.h"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>

namespace NativeUpdate {
namespace fs = std::filesystem;
namespace {
struct Entry { fs::path path; bool existed = false, directory = false; std::string originalHash; };
struct Journal { bool committed = false; std::vector<Entry> entries; };
bool fail(std::string *error, const std::string &message) { if (error) *error = message; return false; }
void reached(const InstallCheckpoint &point, const std::string &name) { if (point) point(name); }
fs::path transaction(const fs::path &root) { return updateDirectory(root) / "transaction"; }
std::string executable(const InstallIdentity &id) { return id.product + (id.profile.rfind("win-", 0) == 0 ? ".exe" : ""); }
bool allowed(const fs::path &path, bool directory, const InstallIdentity &id) {
    fs::path checked;
    if (!safeRelativePath(path.generic_u8string(), &checked)) return false;
    if (directory) return path == "runtime";
    const auto value = path.generic_u8string();
    return value == executable(id) || value.rfind("runtime/", 0) == 0;
}
bool present(const fs::path &path) { return fs::exists(accessPath(path)); }
bool save(const fs::path &root, const Journal &journal, std::string *error) {
    std::ostringstream data;
    data << "1 " << journal.committed << ' ' << journal.entries.size() << '\n';
    for (const auto &entry : journal.entries)
        data << std::quoted(entry.path.generic_u8string()) << ' ' << entry.existed << ' ' << entry.directory
             << ' ' << std::quoted(entry.originalHash) << '\n';
    return durableWrite(transaction(root) / "journal", data.str(), error);
}
bool load(const fs::path &root, const InstallIdentity &id, Journal *journal, std::string *error) {
    std::string bytes; if (!readBounded(transaction(root) / "journal", 32 * 1024 * 1024, &bytes, error)) return false;
    std::istringstream data(bytes); size_t count = 0; int format = 0, committed = 0;
    if (!(data >> format >> committed >> count) || format != 1 || (committed != 0 && committed != 1) || count == 0 || count > 100002)
        return fail(error, "Invalid transaction journal header");
    Journal result; result.committed = committed != 0; std::set<std::string> paths;
    for (size_t i = 0; i < count; ++i) {
        std::string path; int existed = 0, directory = 0; Entry entry;
        if (!(data >> std::quoted(path) >> existed >> directory >> std::quoted(entry.originalHash))
            || (existed != 0 && existed != 1) || (directory != 0 && directory != 1)) return fail(error, "Invalid transaction journal entry");
        entry.path = fs::u8path(path); entry.existed = existed != 0; entry.directory = directory != 0;
        if (!allowed(entry.path, entry.directory, id) || !paths.insert(path).second
            || (entry.existed && !entry.directory && (entry.originalHash.size() != 64
                || entry.originalHash.find_first_not_of("0123456789abcdef") != std::string::npos)))
            return fail(error, "Unsafe transaction journal entry");
        result.entries.push_back(std::move(entry));
    }
    for (const auto &path : paths) for (auto slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1))
        if (paths.count(path.substr(0, slash))) return fail(error, "Overlapping transaction journal entries");
    std::string extra; if (data >> extra) return fail(error, "Trailing transaction journal data");
    *journal = std::move(result); return true;
}
bool finalFiles(const fs::path &root, const Package &package, std::string *error) {
    for (const auto &file : package.files)
        if ((file.apply || file.critical) && !installedFileMatches(root,file,package)) return fail(error, "Installed target mismatch: " + file.path.generic_u8string());
    for (const auto &path : package.removed) if (present(root / path)) return fail(error, "Deleted target still exists");
    return true;
}
bool rollback(const fs::path &root, const Journal &journal, std::string *error, const InstallCheckpoint &checkpoint) {
    for (size_t i = journal.entries.size(); i-- > 0;) {
        const auto &entry = journal.entries[i]; const auto target = root / entry.path;
        const auto backup = transaction(root) / "backup" / std::to_string(i);
        if (!plainPath(target, true) || !plainPath(backup, true)) return fail(error, "Unsafe rollback path");
        if (entry.existed && !present(backup)) {
            if (!present(target) || (entry.directory ? !fs::is_directory(accessPath(target))
                : UpdateSignature::sha256File(accessPath(target)) != entry.originalHash))
                return fail(error, "Missing rollback original");
            continue;
        }
        if (entry.directory ? !removeOwnedTree(target, error) : !removeOwnedFile(target, error)) return false;
        if (entry.existed) {
            if (!entry.directory && UpdateSignature::sha256File(accessPath(backup)) != entry.originalHash)
                return fail(error, "Corrupt rollback original");
            if (!makeDirectory(target.parent_path(), error) || !durableRename(backup, target, error)) return false;
        }
        reached(checkpoint, "rollback-" + std::to_string(i));
    }
    return true;
}
}
fs::path updateDirectory(const fs::path &root) { return root / "config/runtime/updates"; }
bool collectRetiredInstallations(const fs::path &root,std::string *error,const std::function<bool()> &cancelled){
    try{
        const auto directory=updateDirectory(root);
        if(!plainPath(directory,true))return fail(error,"Unsafe cleanup root");
        if(!present(directory))return true;
        InstallLock cleanup(directory/"cleanup-lock");if(!cleanup.acquired())return true;
        size_t count=0;bool complete=true;
        for(const auto &entry:fs::directory_iterator(accessPath(directory))){
            if(cancelled&&cancelled())return true;
            if(++count>4096)return fail(error,"Retired transaction inventory exceeds bound");
            const auto name=entry.path().filename().u8string();
            const bool generation=name.size()>=26&&name.rfind("retired-",0)==0&&name[24]=='-'
                &&name.substr(8,16).find_first_not_of("0123456789abcdef")==std::string::npos
                &&name.substr(25).find_first_not_of("0123456789")==std::string::npos;
            if(name!="retired-transaction"&&!generation)continue;
            // Failed/unsafe generations remain queued; never touch the active
            // transaction, program history, arbitrary siblings or user config.
            std::string detail;
            if(!removeOwnedTree(entry.path(),&detail)){complete=false;if(error)*error=detail;}
        }
        return complete;
    }catch(const fs::filesystem_error &exception){return fail(error,exception.what());}
}
InstallResult recoverInstall(const fs::path &root, const InstallIdentity &id, std::string *error, const InstallCheckpoint &checkpoint, const std::function<bool()> &beforeRollback) {
    try {
        if (!plainPath(root) || !plainPath(transaction(root), true)) { fail(error, "Unsafe install root"); return InstallResult::Failed; }
        if (!present(transaction(root) / "journal")) return InstallResult::Nothing;
        Journal journal;
        if (!load(root, id, &journal, error)) return InstallResult::Failed;
        if (!journal.committed) {
            if (beforeRollback && !beforeRollback()) return InstallResult::Failed;
            if (!rollback(root, journal, error, checkpoint)) return InstallResult::Failed;
        }
        reached(checkpoint, journal.committed ? "recover-committed" : "recover-rolled-back");
        // Move the journal out atomically before any cleanup; interrupted cleanup
        // can never make the next recovery interpret a partial backup as active.
        std::string raw;
        if(!readBounded(transaction(root)/"journal",32*1024*1024,&raw,error))return InstallResult::Failed;
        const auto prefix="retired-"+UpdateSignature::sha256Data(raw).substr(0,16)+"-";
        fs::path retired;
        for(size_t index=0;index<4096;++index){
            const auto candidate=updateDirectory(root)/(prefix+std::to_string(index));
            if(plainPath(candidate,true)&&!present(candidate)){retired=candidate;break;}
        }
        if(retired.empty()||!durableRename(transaction(root),retired,error)){
            // A committed installation is already usable. A later installation
            // still requires retirement before it may create its own journal.
            return journal.committed?InstallResult::Nothing:InstallResult::Failed;
        }
        return journal.committed ? InstallResult::Nothing : InstallResult::Recovered;
    } catch (const fs::filesystem_error &exception) { fail(error, exception.what()); return InstallResult::Failed; }
}
InstallResult applyInstall(const fs::path &root, const fs::path &payload, const std::string &manifest,
                          const std::vector<std::uint8_t> &signature, const InstallIdentity &id,
                          std::string *error, const InstallCheckpoint &checkpoint,
                          const HistoryProgressCallback &historyProgress,bool completePayload) {
    try {
        if (!plainPath(root) || !plainPath(payload) || !fs::is_directory(accessPath(root))) {
            fail(error, "Unsafe installation root or payload"); return InstallResult::Failed;
        }
        const auto recovered = recoverInstall(root, id, error, checkpoint);
        if (recovered == InstallResult::Failed) return recovered;
        if(present(transaction(root)/"journal")){
            fail(error,"Cannot retire the previous committed transaction; installed program remains usable");
            return InstallResult::Failed;
        }
        Package package;
        if (!loadPackage(manifest, signature, id.publicKey, id.product, id.profile, &package, error)
            || !(completePayload?validateCompletePayload(payload,root,&package,error):validatePayload(payload, root, package, error))) return InstallResult::Failed;
        if (package.kind == "patch") {
            Package current;
            if (!loadInstalledPackage(root,id.publicKey,id.product,id.profile,&current,error)||!matchesInstalledBase(current,package)) {
                fail(error, "Patch base identity mismatch"); return InstallResult::Failed;
            }
            // An explicit deletion is the only way to remove a formerly managed file.
            std::set<fs::path> target, removed(package.removed.begin(), package.removed.end());
            for (const auto &file : package.files) target.insert(file.path);
            for (const auto &file : current.files) if (!target.count(file.path) && !removed.count(file.path)) {
                fail(error, "Patch omitted a managed deletion"); return InstallResult::Failed;
            }
        }
        if (!makeDirectory(updateDirectory(root), error)) return InstallResult::Failed;
        // A detached payload must share the target filesystem. Available-space
        // probes are advisory; the actual rename remains the authoritative check.
        const auto probe = payload / ".volume-probe";
        const auto moved = updateDirectory(root) / ".volume-probe";
        if (present(probe) || present(moved) || !durableWrite(probe, "volume", error)
            || !durableRename(probe, moved, error) || !durableRename(moved, probe, error)
            || !removeOwnedFile(probe, error)) return InstallResult::Failed;
        if (!makeDirectory(payload / "runtime", error)
            || !durableWrite(payload / "runtime/update.manifest", manifest, error)
            || !durableWrite(payload / "runtime/update.signature", {reinterpret_cast<const char *>(signature.data()), signature.size()}, error)) return InstallResult::Failed;
        if(!VersionHistory(root,id).protect(payload,package,error,historyProgress))return InstallResult::Failed;
        Journal journal;
        const auto add = [&](const fs::path &path, bool directory) {
            Entry entry; entry.path = path; entry.directory = directory; entry.existed = present(root / path);
            if (!allowed(path, directory, id) || !plainPath(root / path, true)) return false;
            if (entry.existed && (directory ? !fs::is_directory(accessPath(root / path)) : !fs::is_regular_file(accessPath(root / path)))) return false;
            if (entry.existed && !directory) entry.originalHash = UpdateSignature::sha256File(accessPath(root / path));
            journal.entries.push_back(std::move(entry)); return true;
        };
        bool okay = true;
        if (package.kind == "full") okay = add("runtime", true) && add(executable(id), false);
        else {
            for (const auto &path : package.removed) okay = okay && add(path, false);
            for (const auto &file : package.files) if (file.apply) okay = okay && add(file.path, false);
            okay = okay && add("runtime/update.manifest", false) && add("runtime/update.signature", false);
        }
        if (!okay || !makeDirectory(transaction(root) / "backup", error) || !save(root, journal, error)) {
            fail(error, "Cannot prepare installation journal"); return InstallResult::Failed;
        }
        reached(checkpoint, "prepared");
        const auto abort = [&] {
            const std::string original = error ? *error : "Installation failed";
            std::string recoveryError;
            const auto result = recoverInstall(root, id, &recoveryError);
            fail(error, original + (result == InstallResult::Failed ? "; rollback failed: " + recoveryError : "; rolled back"));
            return InstallResult::Failed;
        };
        for (size_t i = 0; i < journal.entries.size(); ++i) {
            const auto &entry = journal.entries[i]; const auto target = root / entry.path;
            if (entry.existed && !durableRename(target, transaction(root) / "backup" / std::to_string(i), error)) return abort();
            reached(checkpoint, "backup-" + std::to_string(i));
            const auto staged = payload / entry.path;
            if (present(staged)) {
                if (!makeDirectory(target.parent_path(), error) || !durableRename(staged, target, error)) return abort();
            }
            reached(checkpoint, "replace-" + std::to_string(i));
        }
        if (!finalFiles(root, package, error)) return abort();
        reached(checkpoint, "verified");
        journal.committed = true;
        if (!save(root, journal, error)) return abort();
        reached(checkpoint, "committed");
        std::string historyError;
        // Optional history compaction cannot roll back a committed program.
        if(!VersionHistory(root,id).compact(package.kind=="patch",&historyError))
            std::fprintf(stderr,"Version history compaction deferred: %s\n",historyError.c_str());
        return InstallResult::Applied;
    } catch (const fs::filesystem_error &exception) {
        fail(error, exception.what()); std::string recovery;
        if (recoverInstall(root, id, &recovery) == InstallResult::Failed && error) *error += "; recovery failed: " + recovery;
        return InstallResult::Failed;
    }
}
}
