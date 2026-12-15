#include "update_installation.h"
#include "update_transfer.h"
#include "signature.h"
#include "package_archive.h"
#include "launcher_service.h"
#include "native_io.h"
#include "job_lifecycle.h"
#include "versions.h"
#include "update_presentation.h"
#include "retail_archive.h"
#include "runtime/runtime_paths.h"
#include "runtime/background_process.h"
#include <QFileInfo>
#include <QFile>
#include <QElapsedTimer>
#include <QDebug>
#include <QDir>
#include <QProcess>
#include <QUuid>
#include <QUrlQuery>
#include <QScopeGuard>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace UpdateProtocol {
namespace fs = std::filesystem;
bool prepareUserDataHandoff(const QString &installRoot){
    if(QDir::cleanPath(installRoot)!=QDir::cleanPath(RuntimePaths::applicationRoot()))return true;
    return RuntimePaths::prepareLegacyUserData();
}
namespace {
fs::path native(const QString &value) { return fs::u8path(value.toUtf8().constData()); }
NativeUpdate::InstallIdentity identity(const UpdateOptions &options) {
    return {options.product.toStdString(), options.installed.profile.toStdString(), {options.publicKeyDer.begin(), options.publicKeyDer.end()}};
}
QDir installedUpdateDirectory(const UpdateOptions &options){
    const auto path=NativeUpdate::updateDirectory(native(options.installRoot)).u8string();
    return QDir(QString::fromUtf8(path.data(),qsizetype(path.size())));
}
QString supersessionPath(const UpdateOptions &options){return installedUpdateDirectory(options).filePath("installed-supersession.json");}
QStringList inheritedSupersessions(const UpdateOptions &options,const QString &releaseId){
    QFile file(supersessionPath(options));
    if(!file.open(QIODevice::ReadOnly)||file.size()>8192)return {};
    const auto value=QJsonDocument::fromJson(file.readAll()).object();
    if(value.value("format").toInt()!=1||value.value("installedReleaseId").toString()!=releaseId)return {};
    QStringList result;
    for(const auto &entry:value.value("supersededReleaseIds").toArray()){
        const auto id=entry.toString();
        if(QRegularExpression("^[a-f0-9]{64}$").match(id).hasMatch()&&!result.contains(id))result.append(id);
        if(result.size()>=32)break;
    }
    return result;
}
QStringList cachedSameVersionReleases(const UpdateOptions &options,const QString &version,const QString &installedReleaseId){
    QStringList result;
    const QDir directory=installedUpdateDirectory(options);
    auto names=directory.entryList({"candidate-*.json"},QDir::Files,QDir::Name);
    if(QFileInfo::exists(directory.filePath("last-signed-manifest.json")))names.prepend("last-signed-manifest.json");
    for(const auto &name:names){
        QFile file(directory.filePath(name));
        if(!file.open(QIODevice::ReadOnly)||file.size()>257*1024)continue;
        const auto bytes=file.readAll();const auto record=QJsonDocument::fromJson(bytes).object();
        QByteArray envelope=bytes;Context source=options.installed;
        if(record.value("format").toInt()==2){
            source.currentVersion=record.value("sourceVersion").toString();
            source.currentReleaseId=record.value("sourceReleaseId").toString();
            source.supersededReleaseIds.clear();
            envelope=QJsonDocument(record.value("envelope").toObject()).toJson(QJsonDocument::Compact);
        }
        Release release;QString error;
        if(!verifyManifest(envelope,options.publicKeyDer,source,&release,&error)
            ||UpdateVersions::compareApplicationVersions(release.latestVersion,version)!=0
            ||release.releaseId==installedReleaseId
            ||!QRegularExpression("^[a-f0-9]{64}$").match(release.releaseId).hasMatch())continue;
        if(!result.contains(release.releaseId))result.append(release.releaseId);
    }
    return result;
}
QByteArray supersessionRecord(const UpdateOptions &options,const QString &installedReleaseId,const QStringList &supersededReleaseIds){
    if(!QRegularExpression("^[a-f0-9]{64}$").match(installedReleaseId).hasMatch())return {};
    auto ids=inheritedSupersessions(options,options.installed.currentReleaseId);
    for(const auto &id:supersededReleaseIds)
        if(id!=installedReleaseId&&QRegularExpression("^[a-f0-9]{64}$").match(id).hasMatch())ids.append(id);
    ids.removeDuplicates();while(ids.size()>32)ids.removeLast();
    if(ids.isEmpty())return {};
    QJsonArray values;for(const auto &id:ids)values.append(id);
    return QJsonDocument(QJsonObject{{"format",1},{"installedReleaseId",installedReleaseId},
        {"supersededReleaseIds",values}}).toJson(QJsonDocument::Compact);
}
}
bool preservesLocalReleaseOrdering(const UpdateSnapshot &snapshot){
    return snapshot.portableOffline||snapshot.selfContainedOffline;
}
void readInstalledIdentity(UpdateOptions *options) {
    if (!options || options->installRoot.isEmpty()) return;
    const auto root = native(options->installRoot); std::string error;
    NativeUpdate::Package package; const auto id = identity(*options);
    if (NativeUpdate::loadInstalledPackage(root,id.publicKey,id.product,id.profile,&package,&error)){
        options->installed.currentReleaseId = QString::fromStdString(package.releaseId);
        options->installed.supersededReleaseIds=inheritedSupersessions(*options,options->installed.currentReleaseId);
    }
}
QString previousInstallationFailure(const UpdateOptions &options,bool retainedArchive){
    if(options.installRoot.isEmpty())return {};
    std::string error;const auto outcome=NativeUpdate::latestUpdateOutcome(native(options.installRoot),&error);
    if(!outcome)return error.empty()?QString():QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u4e0a\u6b21\u66f4\u65b0\u7684\u7ed3\u679c\uff1a")+QString::fromStdString(error).left(400);
    if(outcome->status=="applied")return {};
    const auto detail=QString::fromStdString(outcome->detail).left(400);
    QString message;
    if(outcome->status=="interrupted")message=QString::fromUtf16(u"\u4e0a\u6b21\u66f4\u65b0\u5b89\u88c5\u88ab\u4e2d\u65ad\uff0c\u5c1a\u672a\u786e\u8ba4\u5b8c\u6210\u3002");
    else if(outcome->status=="applied-start-failed")message=QString::fromUtf16(u"\u4e0a\u6b21\u66f4\u65b0\u5df2\u5b89\u88c5\uff0c\u4f46\u5f53\u65f6\u6ca1\u6709\u6b63\u5e38\u542f\u52a8\u3002")+detail;
    else{
        message=QString::fromUtf16(u"\u4e0a\u6b21\u66f4\u65b0\u6ca1\u6709\u5b8c\u6210\u3002");
        const bool diskFull=detail.contains("no space left",Qt::CaseInsensitive)||detail.contains("not enough space",Qt::CaseInsensitive)
            ||detail.contains("disk full",Qt::CaseInsensitive)||detail.contains(QString::fromUtf16(u"\u7a7a\u95f4\u4e0d\u8db3"))||detail.contains(QString::fromUtf16(u"\u78c1\u76d8\u5df2\u6ee1"));
        message+=diskFull?QString::fromUtf16(u"\u78c1\u76d8\u7a7a\u95f4\u4e0d\u8db3\uff0c\u8bf7\u91ca\u653e\u7a7a\u95f4\u540e\u91cd\u8bd5\u3002"):detail;
    }
    message+=QString::fromUtf16(retainedArchive?u"\n\u5df2\u4fdd\u7559\u66f4\u65b0\u5305\uff0c\u53ef\u4ee5\u91cd\u8bd5\u3002":u"\n\u8bf7\u68c0\u67e5\u78c1\u76d8\u7a7a\u95f4\u540e\u91cd\u65b0\u68c0\u67e5\u66f4\u65b0\u3002");
    return message;
}
UpdateSnapshot prepareInstallation(const UpdateOptions &sourceOptions, const UpdateSnapshot &downloaded,
                                    const std::shared_ptr<std::atomic_bool> &cancelled, UpdateController *owner,
                                    bool explicitlyUseLocal, const QByteArray &passwordOverride) {
    QElapsedTimer preparation;preparation.start();
    auto options = sourceOptions;
    readInstalledIdentity(&options);
    if(downloaded.portableOffline)qInfo()<<"offline-prepare identity-ms"<<preparation.elapsed();
    auto result = downloaded; result.state = UpdateSnapshot::State::Ready; result.error.clear();
    result.passwordRequired=false;result.passwordIncorrect=false;result.replacement.reset();
    result.maintenancePaused=false;
    const auto fail = [&](const QString &error) { result.error = error; return result; };
    const auto cancel = [&] { return cancelled->load(); };
    if (options.installRoot.isEmpty()) return fail("Installation is disabled for this runtime");
    const auto root = native(options.installRoot); const auto id = identity(options);
    if(!root.is_absolute()||!NativeUpdate::plainPath(root))return fail("Unsafe installation root");
    QString error; Release release;
    const bool portable=downloaded.portableOffline;
    if (!portable&&!verifyManifest(downloaded.release.signedEnvelope, options.publicKeyDer, options.installed, &release, &error)) return fail(error);
    if (!portable&&!explicitlyUseLocal) {
        QUrl url = options.manifestUrl; QUrlQuery query(url); query.addQueryItem("profile", options.installed.profile); url.setQuery(query);
        const auto response = fetch(options, url, cancelled, owner);
        if (response.maintenance) {result.maintenancePaused=true;return fail(maintenanceMessage(true));}
        if (response.failure != TransferResult::Failure::Transport) {
            if (response.failure != TransferResult::Failure::None) return fail(response.error);
            Release current;
            if (!verifyManifest(response.bytes, options.publicKeyDer, options.installed, &current, &error)) return fail(error);
            recordPublicIdentity(options,current,response.publicReleaseId,response.publicIdentityHeaderPresent);
            if (!current.updateAvailable)
                return fail(QString::fromUtf16(u"\u7ebf\u4e0a\u6e05\u5355\u5df2\u4e0d\u518d\u63d0\u4f9b\u8fd9\u4e2a\u66f4\u65b0\uff0c\u672c\u5730\u66f4\u65b0\u5305\u5df2\u4fdd\u7559"));
            if (current.latestVersion != release.latestVersion || current.asset.fileName != release.asset.fileName
                || current.asset.sha256 != release.asset.sha256 || current.asset.size != release.asset.size || current.releaseId != release.releaseId) {
                result.replacement = current;
                return result;
            }
        }
    }
    if (cancel()) return fail("Installation cancelled");
    std::error_code code;
    auto archive = native(downloaded.verifiedArchive);
    NativeUpdate::VersionHistory history(root,id);
    const auto pinned=history.pinnedCount();
    if(portable)qInfo()<<"offline-prepare history-ms"<<preparation.elapsed();
    if(!pinned)return fail(QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u56fa\u5b9a\u7248\u672c\u8bb0\u5f55\uff0c\u4e3a\u907f\u514d\u8bef\u5220\u5386\u53f2\u7248\u672c\uff0c\u5df2\u6682\u505c\u5b89\u88c5\u66f4\u65b0\u3002\u8bf7\u68c0\u67e5\u76ee\u5f55\u6743\u9650\u540e\u91cd\u8bd5"));
    if(*pinned>std::size_t(history.retention()))return fail(QString::fromUtf16(
        u"\u56fa\u5b9a\u7684\u5386\u53f2\u7248\u672c\u8d85\u8fc7\u4fdd\u7559\u4e0a\u9650\uff0c\u8bf7\u5148\u8c03\u9ad8\u4e0a\u9650\u6216\u53d6\u6d88\u90e8\u5206\u56fa\u5b9a\uff0c\u518d\u5b89\u88c5\u66f4\u65b0"));
    if (portable&&(!NativeUpdate::plainPath(archive)||!isRetailArchive(archive)))return fail("Invalid offline 7z archive");
    if (!portable&&(!NativeUpdate::plainPath(archive) || fs::file_size(NativeUpdate::accessPath(archive), code) != std::uint64_t(release.asset.size) || code
        || UpdateSignature::sha256File(NativeUpdate::accessPath(archive), {}, cancel) != release.asset.sha256.toStdString()))
        return fail("Downloaded archive changed before installation");
    if(portable)qInfo()<<"offline-prepare source-validation-ms"<<preparation.elapsed();
    const auto jobId = QUuid::createUuid().toString(QUuid::Id128).toStdString();
    const auto job = NativeUpdate::updateJobsDirectory(root) / jobId;
    // The generated job is wholly below this verified installation's update
    // directory. It transfers ownership only after native readiness/authorization.
    auto cleanup=qScopeGuard([&]{NativeUpdate::removeOwnedTree(job,nullptr);});
    const auto sourcePath=QDir::fromNativeSeparators(downloaded.verifiedArchive);
    const bool remoteArchive=portable&&(sourcePath.startsWith("//")
#ifdef Q_OS_WIN
        || (sourcePath.size()>2&&sourcePath[1]==':'&&GetDriveTypeW(
            reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(sourcePath.left(3)).utf16()))==DRIVE_REMOTE)
#endif
    );
    const auto stagedArchive=job/"offline-source.7z";
    if(remoteArchive){
        QElapsedTimer stageTime;stageTime.start();
        if(!NativeUpdate::makeDirectory(job,nullptr))return fail("Cannot prepare offline staging");
        QFile source(QString::fromStdString(NativeUpdate::accessPath(archive).u8string()));
        QFile staged(QString::fromStdString(NativeUpdate::accessPath(stagedArchive).u8string()));
        if(!source.open(QIODevice::ReadOnly)||!staged.open(QIODevice::WriteOnly|QIODevice::NewOnly))
            return fail("Cannot open the offline archive");
        const auto bytesTotal=source.size();
        if(bytesTotal<=0)return fail("Invalid offline 7z archive");
        for(qint64 remaining=bytesTotal;remaining>0;){
            if(cancel())return fail("Installation cancelled");
            const auto bytes=source.read(qMin<qint64>(remaining,256*1024));
            if(bytes.isEmpty()||staged.write(bytes)!=bytes.size())return fail("Cannot read offline archive");
            remaining-=bytes.size();
        }
        if(!staged.flush())return fail("Cannot prepare offline staging");
        qInfo()<<"offline-archive-staged bytes"<<bytesTotal<<"elapsed-ms"<<stageTime.elapsed();
        archive=stagedArchive;
    }
    NativeUpdate::ExtractedPackage extracted; std::string detail;
    if (isRetailArchive(archive)) {
        if(!portable&&release.asset.kind!=AssetKind::Full)return fail("Retail archive is only valid for a full-package asset");
        auto password=passwordOverride;
        if(!portable&&password.isEmpty()&&release.asset.passwordRevision==options.fullPasswordRevision)password=options.fullPassword;
        auto clearPassword=qScopeGuard([&]{password.detach();password.fill('\0');});
        const auto tool=options.archiveTool.isEmpty()?retailToolPath(options.installRoot,options.installed.profile):options.archiveTool;
        const auto status=extractRetailArchive(archive,job/"payload",root,id,tool,password,&extracted,&error,cancel,portable);
        if(status==RetailResult::PasswordRequired||status==RetailResult::WrongPassword){
            result.passwordRequired=true;result.passwordIncorrect=status==RetailResult::WrongPassword;
            result.error=QString::fromUtf16(result.passwordIncorrect?u"\u5bc6\u7801\u9519\u8bef\uff0c\u8bf7\u91cd\u8bd5":u"\u8bf7\u8f93\u5165\u5b8c\u6574\u5305\u7684\u89e3\u538b\u5bc6\u7801");return result;
        }
        if(status!=RetailResult::Success)return fail(error);
    } else if (!NativeUpdate::extractPackage(archive, job / "payload", root, id, &extracted, &detail, cancel)) return fail(QString::fromStdString(detail));
    if(remoteArchive&&(!fs::remove(NativeUpdate::accessPath(stagedArchive),code)||code))
        return fail("Cannot retire offline staging");
    const auto target = release.asset.targetVersion.isEmpty() ? release.latestVersion : release.asset.targetVersion;
    if(portable&&!isUpdate(options.installed,QString::fromStdString(extracted.package.version),QString::fromStdString(extracted.package.releaseId)))
        return fail("Offline package is not an update for this installation");
    if (!portable&&extracted.package.version != target.toStdString()) return fail("Inner package version differs from signed discovery");
    // An older full-package bridge has its own identity; a package targeting
    // the advertised release must match both signed identities, including
    // same-version candidate replacements. Legacy discovery had no identity.
    if (UpdateVersions::compareApplicationVersions(target,release.latestVersion)==0 && !release.releaseId.isEmpty()
        && extracted.package.releaseId != release.releaseId.toStdString())
        return fail("Inner package release identity differs from signed discovery");
    if(extracted.package.kind=="patch"){
        NativeUpdate::Package current;
        if(!NativeUpdate::loadInstalledPackage(root,id.publicKey,id.product,id.profile,&current,&detail)
            ||!NativeUpdate::matchesInstalledBase(current,extracted.package))
            return fail(QString::fromUtf16(u"\u5f53\u524d\u5b89\u88c5\u4e0e\u66f4\u65b0\u5305\u4e0d\u5339\u914d\uff0c\u8bf7\u91cd\u65b0\u68c0\u67e5\u66f4\u65b0\u3002\u4e0b\u8f7d\u7684\u6587\u4ef6\u5df2\u4fdd\u7559\u3002"));
    }
    const auto executable = id.product + (id.profile.rfind("win-", 0) == 0 ? ".exe" : "");
    // Retail extraction has already verified the package signature and every
    // complete-payload digest above. Bootstrap the handoff from that verified
    // launcher even for portable imports: an installed launcher may contain
    // the very update defect this package is intended to repair.
    const auto packagedLauncher = job / "payload" / executable;
    if(portable && !NativeUpdate::plainPath(packagedLauncher))
        return fail("Verified offline package is missing its updater executable");
    const auto candidate = fs::exists(NativeUpdate::accessPath(packagedLauncher)) ? packagedLauncher : root / executable;
    if (!NativeUpdate::plainPath(candidate) || !NativeUpdate::makeDirectory(job, &detail)) return fail("Unsafe updater executable");
    const auto worker = job / (id.profile.rfind("win-", 0) == 0 ? "worker.exe" : "worker");
    fs::copy_file(NativeUpdate::accessPath(candidate), NativeUpdate::accessPath(worker), fs::copy_options::none, code);
    if (code || !NativeUpdate::syncFile(worker, &detail)) return fail("Cannot prepare native updater");
    QProcess probe;BackgroundProcess::prepare(probe); probe.setProgram(QString::fromUtf8(worker.u8string().c_str())); probe.setArguments({"--update-protocol"});
    probe.start();
    if (!probe.waitForStarted(5000) || !probe.waitForFinished(5000) || probe.exitStatus() != QProcess::NormalExit || probe.exitCode() != 0
        || probe.readAllStandardOutput().trimmed() != QByteArray::fromStdString(id.product + ":update/1")) {
        probe.kill(); probe.waitForFinished(5000); return fail("Native updater self-test failed; application remains open");
    }
    if (!NativeUpdate::durableWrite(job / "manifest", extracted.manifest, &detail)
        || (portable&&!NativeUpdate::durableWrite(job/"complete-payload","1\n",&detail))
        || !NativeUpdate::durableWrite(job / "presentation", "1\n", &detail)
        || !NativeUpdate::durableWrite(job / "signature", {reinterpret_cast<const char *>(extracted.signature.data()), extracted.signature.size()}, &detail)) return fail(QString::fromStdString(detail));
    if (cancel()) return fail("Installation cancelled");
    if(!prepareUserDataHandoff(options.installRoot))return fail("Cannot preserve user data for the target runtime");
    if(preservesLocalReleaseOrdering(downloaded)
        &&UpdateVersions::compareApplicationVersions(QString::fromStdString(extracted.package.version),options.installed.currentVersion)==0){
        auto superseded=cachedSameVersionReleases(options,QString::fromStdString(extracted.package.version),QString::fromStdString(extracted.package.releaseId));
        superseded.prepend(options.installed.currentReleaseId);
        const auto record=supersessionRecord(options,QString::fromStdString(extracted.package.releaseId),superseded);
        if(record.isEmpty()||!NativeUpdate::durableWrite(job/"installed-supersession.json",record.toStdString(),&detail))
            return fail("Cannot preserve offline release ordering");
    }
    const auto parent=options.handoffParentExecutable.isEmpty()?fs::path{}:native(options.handoffParentExecutable);
    if (!NativeUpdate::startUpdateWorker(worker, root, jobId, extracted.package.manifestId, &detail,
            NativeUpdate::WorkerOperation::Update,parent)) return fail(QString::fromStdString(detail));
    cleanup.dismiss();
    result.handoffJobId=QString::fromStdString(jobId);
    result.handoffManifestId=QString::fromStdString(extracted.package.manifestId);
    result.state = UpdateSnapshot::State::Preparing;
    return result;
}
}
