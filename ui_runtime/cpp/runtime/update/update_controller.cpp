#include "update_controller.h"
#include "update_transfer.h"
#include "update_installation.h"
#include "update_presentation.h"
#include "retail_archive.h"
#include "job_lifecycle.h"
#include "launcher_service.h"
#include "artifact_download.h"
#include "versions.h"
#include "runtime/runtime_paths.h"
#include "runtime/proxy_settings.h"
#include "generated_application_info.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkProxyFactory>
#include <QNetworkProxyQuery>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <QtEndian>
#include <utility>
#include <QUrlQuery>

namespace UpdateProtocol {
QString UpdateOptions::defaultProduct(){return QString::fromLatin1(ApplicationInfo::product);}
namespace {
constexpr char offlineMagic[] = "CRFOFF1";
constexpr quint32 maxOfflineManifest = 256 * 1024;
QByteArray readManifest(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.size() <= 256 * 1024 ? file.readAll() : QByteArray();
}
UpdateSnapshot failed(QString error) {
    UpdateSnapshot value; value.state = UpdateSnapshot::State::Failed; value.error = std::move(error); return value;
}
QString cachedManifest(const UpdateOptions &options) {
    const QString name=options.internalCode.isEmpty()?QString("last-signed-manifest.json"):
        "candidate-"+QString::fromLatin1(QCryptographicHash::hash(options.internalCode.toLatin1(),QCryptographicHash::Sha256).toHex())+".json";
    return QDir(options.cacheDirectory).filePath(name);
}
QString pendingManifest(const UpdateOptions &options) { return cachedManifest(options) + ".ready"; }
bool saveDiscovery(const UpdateOptions &options, const QByteArray &envelope) {
    if(envelope.size()>maxOfflineManifest)return false;
    const QJsonObject value{{"format",2},{"sourceVersion",options.installed.currentVersion},
        {"sourceReleaseId",options.installed.currentReleaseId},
        {"envelope",QJsonDocument::fromJson(envelope).object()}};
    const auto bytes=QJsonDocument(value).toJson(QJsonDocument::Compact);
    if(bytes.size()>maxOfflineManifest+1024)return false;
    QSaveFile file(cachedManifest(options));
    return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit();
}
QByteArray discoveryEnvelope(const UpdateOptions &options,const QByteArray &bytes) {
    const auto value=QJsonDocument::fromJson(bytes).object();
    if(value.value("format").toInt()==2){
        if(value.value("sourceVersion").toString()!=options.installed.currentVersion
            ||value.value("sourceReleaseId").toString()!=options.installed.currentReleaseId)return {};
        const auto envelope=QJsonDocument(value.value("envelope").toObject()).toJson(QJsonDocument::Compact);
        return envelope.size()<=maxOfflineManifest?envelope:QByteArray();
    }
    // Legacy discovery has no acquisition identity. It cannot prove that even
    // a higher display version was observed by this installed release, so it
    // must never resurrect availability after installation replacement. A
    // fresh signed response is saved in the identity-bound format above.
    return {};
}
QByteArray readDiscovery(const UpdateOptions &options){
    QFile file(cachedManifest(options));
    if(!file.open(QIODevice::ReadOnly)||file.size()>maxOfflineManifest+1024)return {};
    return discoveryEnvelope(options,file.readAll());
}
bool savePending(const UpdateOptions &options, const UpdateSnapshot &snapshot) {
    const QJsonObject value{{"format", 1}, {"offline", snapshot.offline},
        {"selfContainedOffline", snapshot.selfContainedOffline},
        {"sourceVersion",options.installed.currentVersion},{"sourceReleaseId",options.installed.currentReleaseId},
        {"envelope", QString::fromLatin1(snapshot.release.signedEnvelope.toBase64())}};
    const auto bytes = QJsonDocument(value).toJson(QJsonDocument::Compact);
    QSaveFile file(pendingManifest(options));
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
UpdateSnapshot restoredSnapshot(UpdateOptions options,const std::shared_ptr<std::atomic_bool> &cancelled){
    UpdateSnapshot result;result.state=UpdateSnapshot::State::Idle;
    const bool pending=QFileInfo::exists(pendingManifest(options));
    QFile file(pending?pendingManifest(options):cachedManifest(options));
    if(!file.open(QIODevice::ReadOnly)||file.size()>(pending?384*1024:maxOfflineManifest+1024))return result;
    const auto bytes=file.readAll();
    const auto value=pending?QJsonDocument::fromJson(bytes).object():QJsonObject();
    if(pending&&(value.value("format").toInt()!=1||!value.value("offline").isBool()))return result;
    // Pending artifacts written before acquisition identity was persisted can
    // belong to a replaced installation. They are not admissible evidence for
    // the current release, even when their display version is higher.
    if(pending&&(!value.value("sourceVersion").isString()||!value.value("sourceReleaseId").isString()))return result;
    readInstalledIdentity(&options);QString error;
    const auto envelope=pending?QByteArray::fromBase64(value.value("envelope").toString().toLatin1()):discoveryEnvelope(options,bytes);
    if(!verifyManifest(envelope,options.publicKeyDer,options.installed,&result.release,&error))return result;
    const bool bound=value.value("sourceVersion").isString();
    if(pending&&result.release.updateAvailable&&(
        value.value("sourceVersion").toString()!=options.installed.currentVersion
            ||value.value("sourceReleaseId").toString()!=options.installed.currentReleaseId)){
        const Context source{value.value("sourceVersion").toString(),value.value("sourceReleaseId").toString(),options.installed.profile};
        Release original;
        if(bound&&verifyManifest(envelope,options.publicKeyDer,source,&original,&error)&&original.updateAvailable){
            ArtifactDownload retired;
            if(retired.retire(options.cacheDirectory,original.asset)){
                file.close();QFile::remove(pendingManifest(options));
            }
        }
        result.release={};return result;
    }
    result.restoredFromDisk=true;result.offline=true;
    if(!pending){result.state=result.release.updateAvailable?UpdateSnapshot::State::Available:UpdateSnapshot::State::Current;return result;}
    if(!result.release.updateAvailable){
        result.state=UpdateSnapshot::State::Current;
        // Preserve ambiguous legacy same-version caches: a missing installed
        // release ID is not proof that this exact candidate was installed.
        const int order=UpdateVersions::compareApplicationVersions(options.installed.currentVersion,result.release.latestVersion);
        const bool installed=order>0||(order==0&&!result.release.releaseId.isEmpty()
            &&result.release.releaseId==options.installed.currentReleaseId);
        if(installed&&value.value("sourceVersion").isString()){
            const Context source{value.value("sourceVersion").toString(),value.value("sourceReleaseId").toString(),options.installed.profile};
            Release original;
            if(verifyManifest(envelope,options.publicKeyDer,source,&original,&error)&&original.updateAvailable){
                ArtifactDownload retired;
                if(retired.retire(options.cacheDirectory,original.asset)){
                    file.close();QFile::remove(pendingManifest(options));
                }
            }
        }
        return result;
    }
    ArtifactDownload sink;
    if(!sink.open(options.cacheDirectory,result.release.asset,[cancelled]{return cancelled->load();},ArtifactDownload::OpenMode::ExistingVerified)
        ||sink.state()!=ArtifactDownload::State::Verified){result.release={};return result;}
    result.state=UpdateSnapshot::State::Ready;result.received=result.release.asset.size;
    result.verifiedArchive=sink.verifiedPath();result.offline=value.value("offline").toBool();
    result.selfContainedOffline=value.value("selfContainedOffline").toBool();return result;
}
}

UpdateController::UpdateController(UpdateOptions options, QObject *parent)
    : QObject(parent), m_options(std::move(options)) {
    connect(QCoreApplication::instance(),&QCoreApplication::aboutToQuit,this,&UpdateController::stopWorkers);
    connect(ProxySettings::notifier(),&ProxySettings::Notifier::changed,this,&UpdateController::networkRouteChanged);
    if(!QRegularExpression("^[0-9]{6}$").match(m_options.internalCode).hasMatch())m_options.internalCode.clear();
    m_snapshot.state = m_options.enabled ? UpdateSnapshot::State::Idle : UpdateSnapshot::State::Disabled;
    if (!m_options.enabled && !m_options.publicKeyDer.isEmpty() && !m_options.manifestUrl.isEmpty())
        m_snapshot.error = QString::fromUtf16(u"\u5f53\u524d\u8fd0\u884c\u6a21\u5f0f\u4e0d\u6267\u884c\u81ea\u66f4\u65b0");
}
UpdateController::~UpdateController() {
    stopWorkers();
    delete m_cleanupThread;delete m_thread;
}
void UpdateController::stopWorkers(){
    if(m_destroying)return;
    m_destroying=true;
    cancel();
    if(m_cancelled)m_cancelled->store(true);
    m_pendingUpdate={};m_pendingCancellation.reset();
    m_pendingHistoryMutation={};m_historyRefreshPending=false;
    if(m_cleanupCancelled)m_cleanupCancelled->store(true);
    // The worker's queued abort must run while QCoreApplication still exists.
    if(m_cleanupThread)m_cleanupThread->wait();
    if(m_thread)m_thread->wait();
}
UpdateController *UpdateController::instance() {
    static UpdateController *owner = [] {
        UpdateOptions options;
        options.product = QString::fromLatin1(ApplicationInfo::product);
        options.installed.currentVersion = QString::fromLatin1(ApplicationInfo::version);
        options.installed.profile = QString::fromStdString(NativeUpdate::applicationInstallIdentity().profile);
        options.manifestUrl = QUrl(QString::fromLatin1(ApplicationInfo::manifestUrl));
        options.publicKeyDer = QByteArray::fromBase64(ApplicationInfo::publicKeyBase64);
        options.fullPasswordRevision=embeddedPasswordRevision();options.fullPassword=embeddedFullPassword();
        options.cacheDirectory = RuntimePaths::updateDirectory();
        options.internalCode = RuntimePaths::settings().value("update/internalCode").toString().trimmed();
        options.enabled = !options.publicKeyDer.isEmpty() && !options.manifestUrl.isEmpty();
        // Development binaries can inspect the real channel, but cannot replace
        // their checkout. Only the packaged runtime gets an installation root.
        const auto launcher=RuntimePaths::launchTarget(QCoreApplication::applicationFilePath());
        if (options.enabled && launcher!=QFileInfo(QCoreApplication::applicationFilePath()).absoluteFilePath())
            options.installRoot = QFileInfo(launcher).absolutePath();
        options.developerAudience=options.installRoot.isEmpty();
        options.routes = [](const QUrl &) { return ProxySettings::routes(); };
        auto *controller = new UpdateController(std::move(options), QCoreApplication::instance());
        controller->restoreCachedState();
        controller->startCleanup();
        if(!controller->m_options.installRoot.isEmpty())controller->startAutomaticChecks();
        return controller;
    }();
    return owner;
}
bool UpdateController::setInternalCode(const QString &value) {
    const QString code=value.trimmed();
    if(m_destroying||updateOperationActive()||(!code.isEmpty()&&!QRegularExpression("^[0-9]{6}$").match(code).hasMatch()))return false;
    if(code==m_options.internalCode)return true;
    auto settings=RuntimePaths::settings();settings.setValue("update/internalCode",code);settings.sync();
    if(settings.status()!=QSettings::NoError)return false;
    // Candidate authorization must not survive clearing/changing the code via
    // a previously downloaded snapshot or offline manifest fallback.
    if(!m_options.internalCode.isEmpty()){
        QFile::remove(cachedManifest(m_options));QFile::remove(pendingManifest(m_options));
    }
    m_options.internalCode=code;
    m_snapshot={};m_snapshot.state=m_options.enabled?UpdateSnapshot::State::Idle:UpdateSnapshot::State::Disabled;
    emit changed();return true;
}
void UpdateController::publish(const UpdateSnapshot &snapshot) {
    if(!snapshot.error.isEmpty())qWarning().noquote()<<"update-operation-error"<<snapshot.error;
    m_snapshot = snapshot;
    m_snapshot.fullPasswordChanged=m_snapshot.release.asset.kind==AssetKind::Full
        &&m_snapshot.release.asset.fileName.endsWith(".7z",Qt::CaseInsensitive)
        &&!m_snapshot.release.asset.passwordRevision.isEmpty()
        &&m_snapshot.release.asset.passwordRevision!=m_options.fullPasswordRevision;
    emit changed();
}
bool UpdateController::commitRestartExitBarrier(){
    if(m_snapshot.state!=UpdateSnapshot::State::Preparing||m_options.installRoot.isEmpty()
        ||m_snapshot.handoffJobId.isEmpty()||m_snapshot.handoffManifestId.size()!=64)return false;
    const auto jobId=m_snapshot.handoffJobId.toStdString();
    if(!NativeUpdate::validUpdateJobId(jobId))return false;
    std::string error;
    const auto root=std::filesystem::u8path(m_options.installRoot.toUtf8().constData());
    const auto receipt=m_snapshot.handoffManifestId.toStdString()+"\n"+jobId+"\n";
    if(!NativeUpdate::durableWrite(NativeUpdate::updateJobsDirectory(root)/jobId/"exit-ready",receipt,&error)){
        qWarning("Update exit barrier receipt failed: %s",error.c_str());return false;
    }
    return true;
}
bool UpdateController::hasPendingDownload()const{return QFileInfo::exists(pendingManifest(m_options));}
void UpdateController::startCleanup(){
    if(m_destroying||m_options.installRoot.isEmpty())return;
    if(m_cleanupThread||m_thread||m_pendingUpdate){m_cleanupAgain=true;return;}
    const auto root=std::filesystem::u8path(m_options.installRoot.toUtf8().constData());
    const NativeUpdate::InstallIdentity identity{m_options.product.toStdString(),m_options.installed.profile.toStdString(),
        {m_options.publicKeyDer.begin(),m_options.publicKeyDer.end()}};
    const auto cancelled=std::make_shared<std::atomic_bool>(false);m_cleanupCancelled=cancelled;
    auto *thread=QThread::create([root,identity,cancelled]{
        std::string error;
        if(!cancelled->load()){
            NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root));
            if(lock.acquired()){
                // Retirement of a committed journal only removes old program
                // copies. Never roll back a live installation from maintenance.
                if(NativeUpdate::recoverInstall(root,identity,&error,{},[]{return false;})==NativeUpdate::InstallResult::Failed)
                    qWarning("Committed transaction retirement deferred: %s",error.c_str());
                if(!NativeUpdate::collectFinishedUpdateJobs(root,lock,&error))
                    qWarning("Finished update job cleanup deferred: %s",error.c_str());
            }
        }
        if(!NativeUpdate::collectRetiredInstallations(root,&error,[cancelled]{return cancelled->load();}))
            qWarning("Retired installation cleanup deferred: %s",error.c_str());
        if(!cancelled->load())NativeUpdate::VersionHistory(root,identity).collect();
    });
    m_cleanupThread=thread;thread->setParent(this);
    connect(thread,&QThread::finished,this,[this,thread]{
        if(m_destroying)return;
        m_cleanupThread=nullptr;m_cleanupCancelled.reset();thread->deleteLater();
        drainBackgroundWork(true);
    });
    thread->start(QThread::LowPriority);
}
bool UpdateController::updateOperationActive() const {
    return bool(m_pendingUpdate)||bool(m_afterAutomaticCheck)||(m_thread&&m_workerRole==WorkerRole::Update);
}
bool UpdateController::deferUntilAutomaticCheckEnds(std::function<void()> operation){
    if(!operation||m_afterAutomaticCheck||m_snapshot.state!=UpdateSnapshot::State::Checking||m_snapshot.manualCheckActive)return false;
    m_afterAutomaticCheck=std::move(operation);
    if(m_pendingCancellation)m_pendingCancellation->store(true);else if(m_cancelled)m_cancelled->store(true);else {m_afterAutomaticCheck={};return false;}
    return true;
}
void UpdateController::drainBackgroundWork(bool prefetchHistory){
    if(m_destroying||m_thread||m_cleanupThread)return;
    if(m_pendingUpdate){
        auto pending=std::move(m_pendingUpdate);m_pendingUpdate={};m_pendingCancellation.reset();
        pending();return;
    }
    if(m_snapshot.state==UpdateSnapshot::State::Preparing)return;
    if(m_historyRefreshPending){
        m_historyRefreshPending=false;auto mutation=std::move(m_pendingHistoryMutation);m_pendingHistoryMutation={};
        historyOperation(std::move(mutation));return;
    }
    if(m_cleanupAgain){m_cleanupAgain=false;startCleanup();return;}
    if(prefetchHistory&&!m_options.installRoot.isEmpty()&&!m_history.loaded&&!m_history.busy)refreshHistory();
}
void UpdateController::start(std::function<UpdateSnapshot(const std::shared_ptr<std::atomic_bool> &)> operation,
                             bool notifyDownload, WorkerRole role,std::shared_ptr<std::atomic_bool> cancellation,QThread::Priority priority) {
    if(m_destroying)return;
    if(!cancellation)cancellation=std::make_shared<std::atomic_bool>(false);
    // History and cleanup share history locks. Accept one foreground job now,
    // but launch it only after both retire, never in a competing thread.
    if(role==WorkerRole::Update&&(m_cleanupThread||(m_thread&&m_workerRole==WorkerRole::History))){
        m_pendingCancellation=cancellation;
        QElapsedTimer admission;admission.start();
        qInfo()<<"update-foreground queued cleanup"<<bool(m_cleanupThread)<<"history"<<bool(m_thread);
        m_pendingUpdate=[this,operation=std::move(operation),notifyDownload,cancellation,priority,admission]()mutable{
            qInfo()<<"update-foreground queue-ms"<<admission.elapsed();
            start(std::move(operation),notifyDownload,WorkerRole::Update,cancellation,priority);
        };
        m_snapshot.busy=true;m_snapshot.maintenancePaused=false;emit changed();
        return;
    }
    m_workerRole=role;m_cancelled=cancellation;
    const auto completed = std::make_shared<UpdateSnapshot>();
    m_thread = QThread::create([operation = std::move(operation), completed, cancellation] {
        try { *completed = operation(cancellation); }
        catch (const std::exception &exception) { *completed = failed(QString::fromUtf8(exception.what())); }
    });
    m_thread->setParent(this);
    auto *thread = m_thread;
    connect(thread, &QThread::finished, this, [this, thread, completed, notifyDownload, role] {
        if(m_destroying)return;
        const bool cancelled=m_cancelled && m_cancelled->load();
        m_thread = nullptr;
        m_cancelled.reset();
        thread->deleteLater();
        if(role==WorkerRole::History)return;
        completed->busy = false;
        const bool maintenance=completed->maintenancePaused;
        const bool userOperation=notifyDownload||m_snapshot.manualCheckActive||m_snapshot.state==UpdateSnapshot::State::Refreshing;
        if (m_savedDownload) {
            if (completed->state != UpdateSnapshot::State::Ready) {
                auto preserved = *m_savedDownload;
                preserved.error = completed->error;
                *completed = std::move(preserved);
            } else if (m_savedDownload->verifiedArchive != completed->verifiedArchive) {
                ArtifactDownload retired;
                retired.retire(m_options.cacheDirectory,m_savedDownload->release.asset);
            }
            m_savedDownload.reset();
        }
        if(m_importOrigin){
            if(completed->state!=UpdateSnapshot::State::Preparing &&
               (cancelled || (!completed->passwordRequired &&
                (!completed->error.isEmpty() || completed->state==UpdateSnapshot::State::Failed)))){
                auto restored=*m_importOrigin;
                if(!cancelled){
                    restored.error=completed->error;
                    restored.checkFailed=false;restored.networkFailed=false;
                    restored.manualCheckActive=false;restored.maintenancePaused=false;
                    if(restored.state!=UpdateSnapshot::State::Ready)restored.state=UpdateSnapshot::State::Failed;
                }
                *completed=std::move(restored);
            }
            if(!(completed->portableOffline && completed->passwordRequired))m_importOrigin.reset();
        }
        const auto exportPath=std::exchange(completed->offlineExportPath, {});
        const auto exportError=std::exchange(completed->offlineExportError, {});
        publish(*completed);
        if(!exportPath.isEmpty()||!exportError.isEmpty())emit offlineExportFinished(exportPath,exportError);
        if(m_afterAutomaticCheck){auto next=std::move(m_afterAutomaticCheck);m_afterAutomaticCheck={};next();return;}
        if(maintenance&&userOperation)emit maintenanceNoticeRequested();
        if (!maintenance && completed->replacement) emit downloadedCandidateUpdateAvailable();
        if (!maintenance && completed->passwordRequired) emit fullPackagePasswordRequested();
        if (notifyDownload && !completed->replacement && completed->state == UpdateSnapshot::State::Ready && completed->error.isEmpty()
            && !completed->verifiedArchive.isEmpty()) emit downloadCompleted();
        if (completed->state == UpdateSnapshot::State::Preparing && completed->error.isEmpty()) emit restartAuthorized();
        m_cleanupAgain=true;drainBackgroundWork(true);
    });
    if(role==WorkerRole::Update){
        m_snapshot.busy = true;
        m_snapshot.maintenancePaused=false;
        emit changed();
    }
    thread->start(priority);
}
void UpdateController::cancel() {
    m_afterAutomaticCheck={};
    if(m_importOrigin && !updateOperationActive()){
        auto origin=*m_importOrigin;m_importOrigin.reset();
        publish(origin);emit cancelRequested();return;
    }
    if(m_pendingCancellation){
        m_pendingCancellation->store(true);emit cancelRequested();return;
    }
    // Update cancellation must not discard an unrelated metadata refresh.
    if(m_workerRole==WorkerRole::History)return;
    if (!m_cancelled) return;
    m_cancelled->store(true);
    emit cancelRequested();
}
bool UpdateController::check(bool manual) {
    if(m_destroying)return false;
    if (!m_options.enabled) {
        emit operationRejected(m_snapshot.error.isEmpty()
            ? QString::fromUtf16(u"\u66f4\u65b0\u670d\u52a1\u672a\u914d\u7f6e\uff0c\u6682\u65f6\u65e0\u6cd5\u68c0\u67e5\u66f4\u65b0") : m_snapshot.error);
        return false;
    }
    if (updateOperationActive()) {
        if(manual&&!m_snapshot.manualCheckActive&&m_snapshot.state==UpdateSnapshot::State::Checking){
            m_snapshot.manualCheckActive=true;emit changed();return true;
        }
        return false;
    }
    if (m_snapshot.state == UpdateSnapshot::State::Ready) return false;
    const auto previous=m_snapshot;
    m_snapshot.state = UpdateSnapshot::State::Checking;
    m_snapshot.manualCheckActive = manual;
    m_snapshot.checkFailed = false; m_snapshot.networkFailed = false;
    m_snapshot.error.clear();
    auto options = m_options;
    start([this, options, previous](const auto &cancelled) mutable {
        readInstalledIdentity(&options);
        QUrl url = options.manifestUrl;
        QUrlQuery query(url); query.removeAllQueryItems("profile"); query.addQueryItem("profile", options.installed.profile); url.setQuery(query);
        const auto response = fetch(options, url, cancelled, this);
        UpdateSnapshot result;
        if (response.failure == TransferResult::Failure::Cancelled) { result.state = UpdateSnapshot::State::Idle; return result; }
        if (response.maintenance) {
            result=previous;result.state=UpdateSnapshot::State::Maintenance;result.maintenancePaused=true;
            result.manualCheckActive=false;result.offline=false;result.checkFailed=false;result.networkFailed=false;
            result.error.clear();return result;
        }
        QByteArray bytes = response.bytes;
        if (response.failure == TransferResult::Failure::Transport) {
            bytes = readDiscovery(options);
            result.offline = true;
        } else if (response.failure != TransferResult::Failure::None) {
            auto rejected = failed(response.error); rejected.checkFailed = true; return rejected;
        }
        QString error;
        if (!verifyManifest(bytes, options.publicKeyDer, options.installed, &result.release, &error))
        {
            auto rejected = failed(result.offline ? response.error : error);
            rejected.networkFailed = result.offline; rejected.checkFailed = true; return rejected;
        }
        if (!result.offline) {
            result.candidateAccess=response.candidateAccess;
            // The UI decides visibility after completion so a manual check can
            // join an automatic request without launching another network job.
            recordPublicIdentity(options,result.release,response.publicReleaseId,response.publicIdentityHeaderPresent);
            if (!QDir().mkpath(options.cacheDirectory)) return failed("Cannot create update cache");
            if (!saveDiscovery(options,bytes))
                return failed("Cannot persist signed manifest");
        }
        result.state = result.release.updateAvailable ? UpdateSnapshot::State::Available : UpdateSnapshot::State::Current;
        return result;
    });
    return true;
}

bool UpdateController::download() {
    if (m_destroying || !m_options.enabled || updateOperationActive() || !m_snapshot.release.updateAvailable) return false;
    m_applyLocal=false;
    m_snapshot.state = UpdateSnapshot::State::Downloading;
    m_snapshot.error.clear(); m_snapshot.verifiedArchive.clear();
    auto options = m_options;
    const auto envelope = m_snapshot.release.signedEnvelope;
    start([this, options, envelope](const auto &cancelled) mutable {
        readInstalledIdentity(&options);
        UpdateSnapshot result; QString error;
        if (!verifyManifest(envelope, options.publicKeyDer, options.installed, &result.release, &error)) return failed(error);
        const auto cancel = [cancelled] { return cancelled->load(); };
        ArtifactDownload sink;
        if (!sink.open(options.cacheDirectory, result.release.asset, cancel)) {
            result.error = sink.errorString();
            result.state = cancel() ? UpdateSnapshot::State::Paused : UpdateSnapshot::State::Failed;
            return result;
        }
        const auto progress = [this, release = result.release](qint64 bytes, double rate, bool verifying) {
            QMetaObject::invokeMethod(this, [this, release, bytes, rate, verifying] {
                auto value = m_snapshot; value.release = release; value.received = bytes; value.bytesPerSecond = rate;
                value.state = verifying ? UpdateSnapshot::State::Verifying : UpdateSnapshot::State::Downloading;
                publish(value);
            }, Qt::QueuedConnection);
        };
        if (sink.state() != ArtifactDownload::State::Verified) {
            if (sink.receivedBytes() != result.release.asset.size) {
                const auto response = fetch(options, result.release.asset.url, cancelled, this, &sink, progress);
                result.received = sink.receivedBytes();
                if (response.failure != TransferResult::Failure::None) {
                    result.state = cancel() ? UpdateSnapshot::State::Paused :
                        (response.maintenance ? UpdateSnapshot::State::Maintenance : UpdateSnapshot::State::Failed);
                    result.error = cancel() ? QString() : response.error;
                    result.maintenancePaused=response.maintenance;
                    if(response.maintenance)result.error=maintenanceMessage(true);
                    return result;
                }
            }
            progress(sink.receivedBytes(), 0, true);
            if (!sink.finish()) {
                result.state = cancel() ? UpdateSnapshot::State::Paused : UpdateSnapshot::State::Failed;
                result.error = sink.errorString(); return result;
            }
        }
        result.received = result.release.asset.size;
        result.verifiedArchive = sink.verifiedPath();
        result.state = UpdateSnapshot::State::Ready;
        if (!savePending(options, result)) return failed("Cannot persist verified pending update");
        return result;
    }, true);
    return true;
}

bool UpdateController::requestRestartToApply() {
    return prepareDownloaded(m_snapshot.portableOffline || m_snapshot.selfContainedOffline);
}

bool UpdateController::downloadLatestInsteadOfApplying() {
    if (m_destroying || updateOperationActive() || m_snapshot.state != UpdateSnapshot::State::Ready || !m_snapshot.replacement
        || !m_snapshot.replacement->updateAvailable) return false;
    m_savedDownload = m_snapshot;
    const auto latest = *m_snapshot.replacement;
    m_snapshot = {}; m_snapshot.release = latest; m_snapshot.state = UpdateSnapshot::State::Available;
    if (download()) return true;
    m_snapshot = *m_savedDownload; m_savedDownload.reset(); return false;
}

bool UpdateController::continueApplyingDownloadedUpdate() {
    if (m_destroying || updateOperationActive() || m_snapshot.state != UpdateSnapshot::State::Ready || !m_snapshot.replacement) return false;
    m_snapshot.replacement.reset();
    return prepareDownloaded(true);
}

bool UpdateController::submitFullPackagePassword(const QString &value) {
    if(m_destroying||!m_options.enabled||updateOperationActive()||m_snapshot.state!=UpdateSnapshot::State::Ready)return false;
    auto password=value.toUtf8();
    if(password.isEmpty()||password.size()>1024||password.contains('\0')||password.contains('\r')||password.contains('\n'))return false;
    return prepareDownloaded(m_applyLocal,std::move(password));
}
bool UpdateController::prepareDownloaded(bool local,QByteArray password){
    if(m_destroying||!m_options.enabled||updateOperationActive()||m_snapshot.state!=UpdateSnapshot::State::Ready)return false;
    m_applyLocal=local;
    const auto downloaded=m_snapshot;const auto options=m_options;
    m_snapshot.state=UpdateSnapshot::State::Refreshing;m_snapshot.error.clear();
    start([this,options,downloaded,local,password=std::move(password)](const auto &cancelled) mutable {
        auto clearPassword=qScopeGuard([&]{password.detach();password.fill('\0');});
        auto result=downloaded;
        try{result=prepareInstallation(options,downloaded,cancelled,this,local,password);}
        catch(const std::exception &){
            result.state=UpdateSnapshot::State::Ready;
            result.passwordRequired=false;result.passwordIncorrect=false;result.replacement.reset();
            result.error="Cannot prepare update; application and downloaded package are retained";
        }
        return result;
    },false,WorkerRole::Update,{},QThread::LowPriority);
    return true;
}

bool UpdateController::applyPortableOffline(const QString &path){
    if(m_destroying||!m_options.enabled||m_options.installRoot.isEmpty()||m_importOrigin||path.size()>32768||path.contains(QChar::Null)||!QDir::isAbsolutePath(path))return false;
    if(updateOperationActive())return deferUntilAutomaticCheckEnds([this,path]{applyPortableOffline(path);});
    m_importOrigin=m_snapshot;
    m_snapshot={};
    m_snapshot.state=UpdateSnapshot::State::Ready;
    m_snapshot.verifiedArchive=path;
    m_snapshot.offline=true;
    m_snapshot.portableOffline=true;
    return prepareDownloaded(true);
}

bool UpdateController::exportOffline(const QString &destination) {
    if(m_destroying || !m_options.enabled || updateOperationActive() ||
       m_snapshot.state != UpdateSnapshot::State::Ready || m_snapshot.verifiedArchive.isEmpty())return false;
    const auto ready=m_snapshot;
    start([ready,destination](const auto &cancelled) {
        auto result=ready;
        result.offlineExportPath=destination;
        const auto fail=[&](const char *error) {
            result.offlineExportError=QString::fromLatin1(error);
            return result;
        };
        QFile source(ready.verifiedArchive);
        QSaveFile output(destination);
        const auto &envelope=ready.release.signedEnvelope;
        const auto &asset=ready.release.asset;
        if(QFileInfo(destination).absoluteFilePath()==QFileInfo(source).absoluteFilePath() ||
           (QFileInfo::exists(destination) && QFileInfo(destination).canonicalFilePath()==QFileInfo(source).canonicalFilePath()))
            return fail("The offline package cannot replace its verified source");
        if(envelope.isEmpty() || envelope.size()>maxOfflineManifest ||
           !source.open(QIODevice::ReadOnly) || source.size()!=asset.size ||
           !output.open(QIODevice::WriteOnly))return fail("Cannot open the offline package");
        char length[sizeof(quint32)];
        qToBigEndian(quint32(envelope.size()),length);
        if(output.write(offlineMagic,sizeof(offlineMagic)-1)!=sizeof(offlineMagic)-1 ||
           output.write(length,sizeof(length))!=sizeof(length) || output.write(envelope)!=envelope.size())
            return fail("Cannot write the offline package header");
        QCryptographicHash digest(QCryptographicHash::Sha256);
        while(!source.atEnd()){
            if(cancelled->load())return fail("Offline export cancelled");
            const auto bytes=source.read(256*1024);
            if(bytes.isEmpty()||output.write(bytes)!=bytes.size())return fail("Cannot copy the update archive");
            digest.addData(bytes);
        }
        if(digest.result().toHex()!=asset.sha256)return fail("The verified source archive has changed");
        if(cancelled->load())return fail("Offline export cancelled");
        if(!output.commit())return fail("Cannot save the offline package");
        return result;
    });
    return true;
}

bool UpdateController::importOffline(const QString &manifestPath, const QString &archivePath) {
    if (m_destroying || !m_options.enabled || m_importOrigin || manifestPath.size()>32768 || archivePath.size()>32768 ||
        manifestPath.contains(QChar::Null) || archivePath.contains(QChar::Null)) return false;
    if(updateOperationActive())return deferUntilAutomaticCheckEnds([this,manifestPath,archivePath]{importOffline(manifestPath,archivePath);});
    // Retain the existing replacement/retirement owner for verified downloads.
    // Other origins need the same rollback without owning an archive to retire.
    if(m_snapshot.state==UpdateSnapshot::State::Ready)m_savedDownload=m_snapshot;
    else m_importOrigin=m_snapshot;
    const bool selfContained=archivePath.isEmpty();
    m_applyLocal=selfContained;
    // Local preparation is not a download session: it must not permanently
    // suppress the navigation notice before a package has even been admitted.
    m_snapshot={};
    m_snapshot.state = UpdateSnapshot::State::Refreshing;
    m_snapshot.offline=true;
    auto options = m_options;
    start([options, manifestPath, archivePath, selfContained](const auto &cancelled) mutable {
        readInstalledIdentity(&options);
        UpdateSnapshot result; QString error;
        QFile source(archivePath.isEmpty()?manifestPath:archivePath);
        if(!source.open(QIODevice::ReadOnly))return failed("Cannot open the offline archive");
        QByteArray envelope;
        if(archivePath.isEmpty()){
            if(source.read(sizeof(offlineMagic)-1)!=offlineMagic)return failed("Invalid offline package header");
            const auto length=source.read(sizeof(quint32));
            if(length.size()!=sizeof(quint32))return failed("Incomplete offline package header");
            const auto size=qFromBigEndian<quint32>(length.constData());
            if(size==0||size>maxOfflineManifest)return failed("Invalid offline manifest size");
            envelope=source.read(size);
            if(envelope.size()!=size)return failed("Incomplete offline manifest");
        }else envelope=readManifest(manifestPath);
        const qint64 archiveOffset=source.pos();
        const qint64 archiveSize=source.size()-archiveOffset;
        if (!verifyManifest(envelope, options.publicKeyDer, options.installed, &result.release, &error)) return failed(error);
        if (!result.release.updateAvailable) return failed("Offline package is not an update for this installation");
        if(archiveSize!=result.release.asset.size)return failed("Offline archive size mismatch");
        ArtifactDownload sink;
        const auto cancel = [cancelled] { return cancelled->load(); };
        if (!sink.open(options.cacheDirectory, result.release.asset, cancel)) return failed(sink.errorString());
        const bool writeArchive = sink.state() != ArtifactDownload::State::Verified && sink.receivedBytes() != archiveSize;
        if (writeArchive && !sink.beginResponse(200, {}, archiveSize)) return failed(sink.errorString());
        QCryptographicHash digest(QCryptographicHash::Sha256);
        for (qint64 remaining = archiveSize; remaining > 0;) {
            if (cancel()) { result.state = UpdateSnapshot::State::Paused; return result; }
            const auto chunk = source.read(qMin<qint64>(remaining, 256 * 1024));
            if (chunk.isEmpty()) return failed("Cannot read offline archive");
            if (writeArchive && !sink.append(chunk)) return failed(sink.errorString());
            digest.addData(chunk);
            remaining -= chunk.size();
        }
        const auto verifiedDigest=digest.result().toHex();
        if (!writeArchive && verifiedDigest != result.release.asset.sha256)
            return failed("Offline archive verification failed");
        // The import loop already hashes the exact bytes written to the owned
        // partial. Publish that proof instead of reading a large archive from
        // disk a second time before installation preparation reads it again.
        if (sink.state() != ArtifactDownload::State::Verified && !sink.finish(verifiedDigest)) return failed(sink.errorString());
        if (!saveDiscovery(options,envelope)) return failed("Cannot cache offline manifest");
        result.state = UpdateSnapshot::State::Ready; result.received = result.release.asset.size;
        result.verifiedArchive = sink.verifiedPath(); result.offline = true;
        result.selfContainedOffline = selfContained;
        if (!savePending(options, result)) return failed("Cannot persist verified pending update");
        return result;
    },true,WorkerRole::Update,{},QThread::LowPriority);
    return true;
}

bool UpdateController::restoreCachedState() {
    const auto root=std::filesystem::u8path(m_options.installRoot.toUtf8().constData());
    const bool hasJobs=!m_options.installRoot.isEmpty()&&QFileInfo::exists(QString::fromUtf8(NativeUpdate::updateJobsDirectory(root).u8string().c_str()));
    if (m_destroying || !m_options.enabled || updateOperationActive() || m_snapshot.state != UpdateSnapshot::State::Idle
        || (!QFileInfo::exists(pendingManifest(m_options))&&!QFileInfo::exists(cachedManifest(m_options))&&!hasJobs)) return false;
    auto options = m_options;
    m_snapshot.state = UpdateSnapshot::State::Verifying;
    m_snapshot.restoringCachedState = true;
    start([options](const auto &cancelled) {
        auto result=restoredSnapshot(options,cancelled);
        const auto failure=previousInstallationFailure(options,result.state==UpdateSnapshot::State::Ready);
        if(!failure.isEmpty()){
            if(result.state!=UpdateSnapshot::State::Ready)result.state=UpdateSnapshot::State::Failed;
            result.error=failure;
        }
        return result;
    });
    return true;
}
}
