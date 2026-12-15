#include "retail_archive.h"
#include "native_io.h"
#include "signature.h"
#include "generated_archive_contract.h"
#include "full_package_secret.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QScopeGuard>
#include <algorithm>

namespace UpdateProtocol {
namespace fs = std::filesystem;
namespace {
QString string(const fs::path &path) { return QString::fromUtf8(path.generic_u8string().c_str()); }
fs::path path(const QString &value) { return fs::u8path(value.toUtf8().constData()); }
struct Entry { QString name, attributes; quint64 size = 0; bool directory = false; };
const ArchiveContract::Tool *toolInfo(const std::string &profile) {
    for (const auto &tool : ArchiveContract::tools) if (profile == tool.profile) return &tool;
    return nullptr;
}
RetailResult run(const QString &tool, QStringList arguments, const QByteArray &password,
                 QByteArray *output, QString *error, const std::function<bool()> &cancelled) {
    ArchiveProcess::Options options;options.outputLimit=ArchiveContract::listing_limit;
    return ArchiveProcess::run(tool,std::move(arguments),password,output,error,cancelled,options);
}
bool listing(const QByteArray &bytes, QList<Entry> *entries, quint64 *total, QString *error) {
    const auto fail = [&] { *error = "Unsafe or malformed archive listing"; return false; };
    QMap<QString, QString> fields; QSet<QString> seen, files;
    auto finish = [&]() {
        if (fields.isEmpty()) return true;
        Entry entry; entry.name = fields.value("Path"); entry.name.replace('\\', '/');
        entry.attributes = fields.value("Attributes"); entry.directory = fields.value("Folder") == "+" || entry.attributes.startsWith('D');
        fs::path relative; bool number = false;
        entry.size = fields.value("Size").toULongLong(&number);
        if (!number || fields.value("Size").isEmpty() || fields.value("Size").startsWith('-')
            || !NativeUpdate::safeRelativePath(entry.name.toUtf8().toStdString(), &relative)
            || seen.contains(entry.name.toCaseFolded()) || fields.contains("Symbolic Link") || fields.contains("Hard Link")
            || entry.attributes.split(' ').filter(QRegularExpression("^[lbcps]" )).size()
            || (entry.directory && entry.size) || entry.size > ArchiveContract::expanded_limit - *total) return fail();
        seen.insert(entry.name.toCaseFolded()); if (!entry.directory) files.insert(entry.name.toCaseFolded());
        *total += entry.size; entries->append(entry); fields.clear();
        return quint64(entries->size()) <= ArchiveContract::file_limit || fail();
    };
    if(!ArchiveProcess::readRecords(bytes,[&](const auto &record){fields=record;return finish();}))return fail();
    if (entries->isEmpty()) return fail();
    for (const auto &entry : *entries) {
        const auto name = entry.name.toCaseFolded();
        for (auto slash = name.indexOf('/'); slash >= 0; slash = name.indexOf('/', slash + 1))
            if (files.contains(name.left(slash))) return fail();
    }
    return true;
}
RetailResult unpack(const fs::path &archive, const fs::path &destination, const QString &tool,
                    const QByteArray &password, QList<Entry> *entries, QString *error, const std::function<bool()> &cancelled) {
    QByteArray output;
    auto result = run(tool, {"l", "-slt", "-ba", string(archive)}, password, &output, error, cancelled);
    if (result != RetailResult::Success) return result;
    quint64 total = 0;
    if (!listing(output, entries, &total, error)) return RetailResult::Failed;
    const auto space = fs::space(NativeUpdate::accessPath(destination));
    if (space.available < total || space.available - total < ArchiveContract::space_reserve) {
        *error = "Insufficient staging space"; return RetailResult::Failed;
    }
    output.clear();
    result = run(tool, {"x", string(archive), "-o" + string(destination), "-y"}, password, &output, error, cancelled);
    if (result != RetailResult::Success) return result;
    QSet<QString> actual, expected;
    for (const auto &entry : *entries) expected.insert(entry.name);
    for (const auto &entry : fs::recursive_directory_iterator(NativeUpdate::accessPath(destination))) {
        const auto status = entry.symlink_status();
        if (!NativeUpdate::plainPath(entry.path()) || (!fs::is_directory(status) && !fs::is_regular_file(status))) {
            *error = "Extracted links and special files are prohibited"; return RetailResult::Failed;
        }
        const auto name = string(entry.path().lexically_relative(NativeUpdate::accessPath(destination)));
        if (fs::is_regular_file(status) && !expected.contains(name)) { *error = "Unexpected extracted file"; return RetailResult::Failed; }
        actual.insert(name);
    }
    for (const auto &entry : *entries) if (!actual.contains(entry.name)) { *error = "Missing extracted entry"; return RetailResult::Failed; }
    return RetailResult::Success;
}
}
bool isRetailArchive(const fs::path &archive) {
    QFile file(string(archive));
    return file.open(QIODevice::ReadOnly) && file.read(6) == QByteArray::fromHex("377abcaf271c");
}
QString retailToolPath(const QString &root, const QString &profile) {
    const auto *info = toolInfo(profile.toStdString());
    return info ? QDir(root).filePath("runtime/tools/7zip/" + QString::fromLatin1(info->file)) : QString();
}
QString embeddedPasswordRevision() { return QString::fromLatin1(FullPackageSecret::revision); }
QByteArray embeddedFullPassword() {
    QByteArray result(int(FullPackageSecret::size), Qt::Uninitialized);
    for (qsizetype i = 0; i < result.size(); ++i) result[i] = char(FullPackageSecret::encrypted[i] ^ FullPackageSecret::mask[i % sizeof(FullPackageSecret::mask)]);
    return result;
}
RetailResult extractRetailArchive(const fs::path &archive, const fs::path &destination, const fs::path &active,
    const NativeUpdate::InstallIdentity &identity, const QString &tool, const QByteArray &password,
    NativeUpdate::ExtractedPackage *output, QString *error, const std::function<bool()> &cancelled, bool allowPortableProgram) {
    const auto fail = [&](const QString &message) { *error = message; return RetailResult::Failed; };
    try {
        const auto *info = toolInfo(identity.profile);
        if (!output || !info || !ArchiveProcess::verifyTool(tool,info->sha256,info->companion,info->companionSha256,cancelled)) {
            if(cancelled&&cancelled())return fail("Retail extraction cancelled");
            return fail("Bundled archive tool integrity mismatch");
        }
        if (password.size() > 1024 || password.contains('\0') || password.contains('\r') || password.contains('\n')) return fail("Invalid archive password input");
        if (!NativeUpdate::plainPath(archive) || !isRetailArchive(archive) || !NativeUpdate::plainPath(destination, true)) return fail("Unsafe retail archive or destination");
        std::string detail;
        if (!NativeUpdate::makeDirectory(destination, &detail) || !fs::is_empty(NativeUpdate::accessPath(destination))) return fail("Retail destination must be empty");
        const auto staging = destination.parent_path() / (destination.filename().u8string() + "-retail");
        if (fs::exists(staging) || !NativeUpdate::makeDirectory(staging, &detail)) return fail("Retail staging already exists or is unsafe");
        auto cleanup = qScopeGuard([&] { NativeUpdate::removeOwnedTree(staging, nullptr); });
        QList<Entry> entries;
        auto result = unpack(archive, staging, tool, password, &entries, error, cancelled);
        if (result != RetailResult::Success) return result;
        const auto product=QString::fromStdString(identity.product),profile=QString::fromStdString(identity.profile);
        const QSet<QString> rootNames{product+'-'+profile,product.toLower()+'-'+profile};
        auto base = staging;
        QString innerName;
        for(const auto &entry:entries)for(const auto &name:rootNames)
            if(entry.name==name+QString::fromLatin1(ArchiveContract::inner_suffix)){
                if(!innerName.isEmpty())return fail("Duplicate retail inner archive");
                innerName=entry.name;
            }
        if (!innerName.isEmpty()) {
            const auto inner=staging/path(innerName);
            QSet<QString> names; for (const auto &entry : entries) if (!entry.directory) names.insert(entry.name);
            if (entries.size() != 2 || names != QSet<QString>{string(inner.filename()), QString::fromUtf8(ArchiveContract::note_name)}) return fail("Invalid retail wrapper entries");
            base = staging / "payload";
            if (!NativeUpdate::makeDirectory(base, &detail)) return fail(QString::fromStdString(detail));
            entries.clear(); result = unpack(inner, base, tool, {}, &entries, error, cancelled);
            if (result != RetailResult::Success) return fail("Inner retail archive must be unencrypted and valid");
        }
        QString rootName;
        const auto launcher=identity.product+(identity.profile.rfind("win-",0)==0?".exe":"");
        const bool flat=allowPortableProgram&&innerName.isEmpty()&&fs::is_regular_file(base/launcher)&&fs::is_directory(base/"runtime");
        if(flat){
            for(const auto &entry:fs::directory_iterator(NativeUpdate::accessPath(base))){
                const auto name=entry.path().filename().u8string();
                if(name!=launcher&&name!="runtime"&&name!="config")return fail("Unexpected portable package entry");
            }
            if(fs::exists(base/"config")&&!NativeUpdate::removeOwnedTree(base/"config",&detail))
                return fail("Cannot isolate portable user data from the program update");
        }
        if(!flat)for (const auto &entry : fs::directory_iterator(NativeUpdate::accessPath(base))){
            const auto name=string(entry.path().filename());
            if(!rootName.isEmpty()||!rootNames.contains(name))return fail("Unexpected retail root entry");
            rootName=name;
        }
        if(!flat&&rootName.isEmpty())return fail("Missing retail root entry");
        const auto root = flat?base:base/path(rootName); NativeUpdate::ExtractedPackage extracted; std::string signature;
        if (!NativeUpdate::readBounded(root / "runtime/update.manifest", 16 * 1024 * 1024, &extracted.manifest, &detail)
            || !NativeUpdate::readBounded(root / "runtime/update.signature", 16384, &signature, &detail)) return fail("Missing signed retail inventory");
        extracted.signature.assign(signature.begin(), signature.end());
        if (!NativeUpdate::loadPackage(extracted.manifest, extracted.signature, identity.publicKey, identity.product, identity.profile, &extracted.package, &detail)
            || (!allowPortableProgram&&extracted.package.kind != "full")) return fail("Invalid signed full-package identity");
        // Metadata is kept in the durable job, not in the replacement payload.
        if (!NativeUpdate::removeOwnedFile(root / "runtime/update.manifest", &detail)
            || !NativeUpdate::removeOwnedFile(root / "runtime/update.signature", &detail)
            || !(allowPortableProgram?NativeUpdate::validateCompletePayload(root,active,&extracted.package,&detail)
                                   :NativeUpdate::validatePayload(root, active, extracted.package, &detail))) return fail(QString::fromStdString(detail));
        for(const auto &file:extracted.package.files){
            if(cancelled&&cancelled())return fail("Retail extraction cancelled");
            if(!NativeUpdate::syncFile(root/file.path,&detail))return fail("Cannot synchronize retail payload");
        }
        if (cancelled && cancelled()) return fail("Retail extraction cancelled");
        fs::remove(destination); fs::rename(NativeUpdate::accessPath(root), NativeUpdate::accessPath(destination));
        *output = std::move(extracted); return RetailResult::Success;
    } catch (const fs::filesystem_error &) { return fail("Retail staging filesystem operation failed"); }
}
}
