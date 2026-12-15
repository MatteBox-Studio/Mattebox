#include "release_data.h"
#include "native_io.h"
#include "signature.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <algorithm>

namespace ReleaseData {
namespace {
constexpr qint64 limit=8*1024*1024;
const QString provenance=QStringLiteral("_releaseData");
QString name(const std::filesystem::path &path){return QString::fromUtf8(path.u8string().c_str());}
bool fail(QString *error,const QString &value){if(error)*error=value;return false;}
QByteArray fingerprint(QJsonObject value){
    value.remove(provenance);
    return QCryptographicHash::hash(QJsonDocument(value).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex();
}
bool read(const QString &path,QJsonObject *value,QString *error){
    QFile file(path);QJsonParseError parse;
    if(!file.open(QIODevice::ReadOnly)||file.size()>limit)return fail(error,"Cannot read bounded release data");
    const auto document=QJsonDocument::fromJson(file.readAll(),&parse);
    if(parse.error!=QJsonParseError::NoError||!document.isObject())return fail(error,"Invalid JSON release data; original retained");
    *value=document.object();return true;
}
bool plain(const QString &path,bool missing=true){return NativeUpdate::plainPath(std::filesystem::u8path(path.toUtf8().constData()),missing);}
bool commit(const QString &path,const QJsonObject &value,QString *error){
    const auto bytes=QJsonDocument(value).toJson(QJsonDocument::Indented);
    if(bytes.size()>limit)return fail(error,"Release data exceeds size bound");
    QSaveFile file(path);file.setDirectWriteFallback(false);
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())
        return fail(error,"Atomic release-data commit failed; original retained and revision remains retryable");
    return true;
}
}
bool saveJsonFile(const QString &path,const QJsonObject &value,QString *error){
    if(value.contains(provenance))return fail(error,"User edits cannot replace release provenance");
    if(!plain(path)||!QDir().mkpath(QFileInfo(path).absolutePath()))return fail(error,"Unsafe user-data target");
    QLockFile lock(path+".release-lock");lock.setStaleLockTime(0);
    if(!lock.tryLock(0))return fail(error,"User data is busy");
    auto document=value;QJsonObject old;
    if(QFileInfo::exists(path)){
        if(!read(path,&old,error))return false;
        if(old.contains(provenance)){
            if(!old.value(provenance).isObject())return fail(error,"Invalid release-data provenance");
            document.insert(provenance,old.value(provenance));
        }
    }
    return commit(path,document,error);
}
bool applyJsonFile(const QString &path,const QJsonObject &defaults,Policy policy,const QString &revision,QString *error){
    if(defaults.contains(provenance)||QJsonDocument(defaults).toJson(QJsonDocument::Compact).size()>limit)
        return fail(error,"Invalid packaged data or reserved provenance key");
    if(!plain(path)||!QDir().mkpath(QFileInfo(path).absolutePath()))return fail(error,"Unsafe release-data target");
    QLockFile lock(path+".release-lock");lock.setStaleLockTime(0);
    if(!lock.tryLock(0))return fail(error,"User data is busy; release change remains retryable");
    const bool exists=QFileInfo::exists(path);QJsonObject current;
    if(exists&&!read(path,&current,error))return false;
    const auto raw=current.value(provenance);
    if(!raw.isUndefined()&&!raw.isObject())return fail(error,"Invalid release-data provenance");
    auto metadata=raw.toObject();
    if(!metadata.isEmpty()&&metadata.value("schema").toInt()!=1)return fail(error,"Unknown release-data provenance format");
    auto applied=metadata.value("appliedRevisions").toObject();
    if(metadata.contains("appliedRevisions")&&!metadata.value("appliedRevisions").isObject())return fail(error,"Invalid applied release revisions");
    const auto digest=fingerprint(defaults);
    bool replace=!exists;
    if(policy==Policy::ReplaceOnce){
        static const QRegularExpression valid("^[A-Za-z0-9][A-Za-z0-9._-]{0,127}$");
        if(!valid.match(revision).hasMatch())return fail(error,"Explicit bounded release revision required");
        if(applied.contains(revision)){
            if(applied.value(revision).toString().toLatin1()!=digest)return fail(error,"Release revision reused for different defaults");
            return true;
        }
        if(applied.size()>=256)return fail(error,"Release revision history is full; no receipt was discarded");
        replace=true;applied.insert(revision,QString::fromLatin1(digest));
    }else if(exists&&policy==Policy::FollowDefaults){
        const auto baseline=metadata.value("defaultsFingerprint").toString().toLatin1();
        replace=!baseline.isEmpty()&&fingerprint(current)==baseline;
    }
    if(exists&&!replace)return true;
    auto result=defaults;metadata.insert("schema",1);
    metadata.insert("defaultsFingerprint",QString::fromLatin1(digest));
    if(!applied.isEmpty())metadata.insert("appliedRevisions",applied);
    result.insert(provenance,metadata);
    return commit(path,result,error);
}
bool applyInstalled(const std::filesystem::path &root,const NativeUpdate::InstallIdentity &id,QString *error){
    namespace fs=std::filesystem;
    const fs::path policyPath="runtime/defaults/release-data.json";
    std::error_code statusError;
    const auto status=fs::symlink_status(NativeUpdate::accessPath(root/policyPath),statusError);
    if(status.type()==fs::file_type::not_found)return true;
    if(statusError||!NativeUpdate::plainPath(root/policyPath))return fail(error,"Cannot safely inspect release-data policy");
    NativeUpdate::Package installed;std::string detail;
    if(!NativeUpdate::loadInstalledPackage(root,id.publicKey,id.product,id.profile,&installed,&detail))return fail(error,"Cannot authenticate release-data owner");
    qint64 admittedBytes=0;
    const auto trusted=[&](const fs::path &relative,QJsonObject *document){
        const auto it=std::find_if(installed.files.begin(),installed.files.end(),[&](const auto &file){return file.path==relative;});
        std::string bytes;
        if(it==installed.files.end()||!NativeUpdate::regularFileWithin(root,relative)
            ||!NativeUpdate::readBounded(root/relative,std::size_t(limit),&bytes,&detail)
            ||bytes.size()!=it->size||UpdateSignature::sha256Data(bytes)!=it->sha256)
            return fail(error,"Release data is outside signed inventory or changed");
        admittedBytes+=qint64(bytes.size());
        if(admittedBytes>2*limit)return fail(error,"Release-data batch exceeds memory bound");
        QJsonParseError parse;const auto parsed=QJsonDocument::fromJson(QByteArray::fromStdString(bytes),&parse);
        if(parse.error!=QJsonParseError::NoError||!parsed.isObject())return fail(error,"Invalid signed JSON release data");
        *document=parsed.object();return true;
    };
    QJsonObject policy;if(!trusted(policyPath,&policy))return false;
    if(policy.value("schema").toInt()!=1||policy.value("product").toString().toStdString()!=id.product
        ||!policy.value("entries").isArray()||policy.value("entries").toArray().size()>128)
        return fail(error,"Invalid release-data publication policy");
    struct Entry{QString target,revision;QJsonObject defaults;Policy mode;};
    QList<Entry> entries;QSet<QString> targets;
    // Authenticate every declared input before any user document is touched.
    for(const auto &raw:policy.value("entries").toArray()){
        if(!raw.isObject())return fail(error,"Invalid release-data entry");
        const auto entry=raw.toObject();fs::path target,source;
        if(!NativeUpdate::safeRelativePath(entry.value("target").toString().toStdString(),&target)
            ||!NativeUpdate::safeRelativePath(entry.value("source").toString().toStdString(),&source)
            ||*target.begin()!="config"||target.extension()!=".json"||target==fs::path("config")
            ||std::next(target.begin())==target.end()||QString::fromStdString(std::next(target.begin())->u8string()).compare("runtime",Qt::CaseInsensitive)==0
            ||source.generic_u8string().rfind("runtime/defaults/",0)!=0||source==policyPath)
            return fail(error,"Release-data paths escaped their signed defaults/user-data owners");
        const auto key=QString::fromStdString(target.generic_u8string()).toCaseFolded();
        if(targets.contains(key))return fail(error,"Duplicate release-data target");targets.insert(key);
        QJsonObject defaults;if(!trusted(source,&defaults))return false;
        const auto mode=entry.value("policy").toString();
        if(mode!="preserve"&&mode!="follow-defaults"&&mode!="replace-once")return fail(error,"Unknown release-data policy");
        entries.append({name(root/target),entry.value("revision").toString(),defaults,
            mode=="replace-once"?Policy::ReplaceOnce:mode=="follow-defaults"?Policy::FollowDefaults:Policy::Preserve});
    }
    for(const auto &entry:entries)if(!applyJsonFile(entry.target,entry.defaults,entry.mode,entry.revision,error))return false;
    return true;
}
}
