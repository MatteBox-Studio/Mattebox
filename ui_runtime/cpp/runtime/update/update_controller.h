#pragma once
#include "manifest.h"
#include "version_history.h"
#include <QObject>
#include <QNetworkProxy>
#include <QThread>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QNetworkAccessManager;
class UpdateClientTest;

namespace UpdateProtocol {
enum class CandidateAccess { Unknown, Authorized, MissingCode, InvalidCode, NoActiveCandidate };
struct UpdateOptions {
    static QString defaultProduct();
    QString product = defaultProduct();
    Context installed;
    QUrl manifestUrl;
    QByteArray publicKeyDer;
    QString cacheDirectory;
    QString installRoot;
    QString internalCode;
    QString archiveTool, fullPasswordRevision, handoffParentExecutable;
    QByteArray fullPassword;
    bool enabled = false;
    bool developerAudience = false;
    std::function<std::optional<QNetworkProxy>(const QUrl &)> route;
    std::function<QList<QNetworkProxy>(const QUrl &)> routes;
    // A fresh manager is constructed/destroyed on the job thread, never a GUI object.
    std::function<QNetworkAccessManager *()> networkFactory;
};

struct UpdateSnapshot {
    enum class State { Disabled, Idle, Checking, Current, Available, Downloading, Verifying,
                       Paused, Ready, Maintenance, Failed, Preparing, Refreshing };
    State state = State::Disabled;
    Release release;
    std::optional<Release> replacement;
    qint64 received = 0;
    double bytesPerSecond = 0;
    QString error, verifiedArchive;
    QString handoffJobId, handoffManifestId;
    QString offlineExportPath, offlineExportError;
    bool busy = false, offline = false;
    bool portableOffline = false;
    bool selfContainedOffline = false;
    bool restoredFromDisk = false;
    bool restoringCachedState = false;
    bool manualCheckActive = false, checkFailed = false, networkFailed = false, fullPasswordChanged = false;
    bool maintenancePaused = false;
    bool passwordRequired = false, passwordIncorrect = false;
    CandidateAccess candidateAccess = CandidateAccess::Unknown;
};

struct HistorySnapshot {
    std::vector<NativeUpdate::HistoryVersion> versions;
    int retention=2;
    bool supported=false,busy=false,loaded=false;
    QString error;
};
class UpdateController final : public QObject {
    Q_OBJECT
public:
    explicit UpdateController(UpdateOptions options, QObject *parent = nullptr);
    ~UpdateController() override;
    static UpdateController *instance();
    UpdateSnapshot snapshot() const { return m_snapshot; }
    QString currentVersion() const { return m_options.installed.currentVersion; }
    QString productName() const { return m_options.product; }
    bool developerAudience() const { return m_options.developerAudience; }
    QString internalCode() const { return m_options.internalCode; }
    bool setInternalCode(const QString &code);
    bool check(bool manual = true);
    bool startAutomaticChecks();
    bool download();
    bool importOffline(const QString &manifestPath, const QString &archivePath = {});
    bool exportOffline(const QString &destination);
    bool applyPortableOffline(const QString &path);
    bool restoreCachedState();
    void cancel();
    bool requestRestartToApply();
    bool commitRestartExitBarrier();
    bool downloadLatestInsteadOfApplying();
    bool continueApplyingDownloadedUpdate();
    bool submitFullPackagePassword(const QString &password);
    HistorySnapshot historySnapshot()const{return m_history;}
    bool refreshHistory();
    bool setHistoryRetention(int limit);
    bool setHistoryPinned(const QString &id,bool pinned);
    bool deleteHistoryVersion(const QString &id);
    bool requestHistorySwitch(const QString &id);
signals:
    void changed();
    void cancelRequested();
    void networkRouteChanged();
    void restartAuthorized();
    void downloadCompleted();
    void offlineExportFinished(const QString &path, const QString &error);
    void downloadedCandidateUpdateAvailable();
    void operationRejected(const QString &message);
    void maintenanceNoticeRequested();
    void fullPackagePasswordRequested();
    void historyChanged();
    void historySaved();
    void historyError(const QString &message);
private:
    friend class ::UpdateClientTest;
    enum class WorkerRole { Update, History };
    void stopWorkers();
    void start(std::function<UpdateSnapshot(const std::shared_ptr<std::atomic_bool> &)> operation,
               bool notifyDownload = false, WorkerRole role = WorkerRole::Update,
               std::shared_ptr<std::atomic_bool> cancellation = {},
               QThread::Priority priority = QThread::InheritPriority);
    bool updateOperationActive() const;
    bool deferUntilAutomaticCheckEnds(std::function<void()> operation);
    void drainBackgroundWork(bool prefetchHistory=false);
    void publish(const UpdateSnapshot &snapshot);
    bool prepareDownloaded(bool explicitlyUseLocal, QByteArray password = {});
    bool hasPendingDownload()const;
    void startCleanup();
    bool historyOperation(std::function<bool(NativeUpdate::VersionHistory &,std::string *)> mutation={});
    UpdateOptions m_options;
    UpdateSnapshot m_snapshot;
    HistorySnapshot m_history;
    std::optional<UpdateSnapshot> m_savedDownload;
    std::optional<UpdateSnapshot> m_importOrigin;
    QThread *m_thread = nullptr;
    WorkerRole m_workerRole = WorkerRole::Update;
    std::function<void()> m_pendingUpdate;
    std::function<void()> m_afterAutomaticCheck;
    std::shared_ptr<std::atomic_bool> m_pendingCancellation;
    QThread *m_cleanupThread = nullptr;
    std::shared_ptr<std::atomic_bool> m_cleanupCancelled;
    QObject *m_automaticChecks = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancelled;
    bool m_applyLocal = false;
    bool m_cleanupAgain=false,m_destroying=false;
    bool m_historyRefreshPending=false;
    std::function<bool(NativeUpdate::VersionHistory &,std::string *)> m_pendingHistoryMutation;
};
}
