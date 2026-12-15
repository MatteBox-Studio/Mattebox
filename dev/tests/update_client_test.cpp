#include <QtTest>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTemporaryDir>
#include "runtime/update/update_controller.h"
#include "runtime/application_identity.h"
#include "runtime/update/update_transfer.h"
#include "runtime/update/update_presentation.h"
#include "runtime/update/artifact_download.h"
#include "runtime/runtime_paths.h"
#include "runtime/proxy_settings.h"
#include "runtime/update/package_archive.h"
#include "runtime/update/retail_archive.h"
#include "runtime/update/update_schedule.h"
#include "runtime/update/update_installation.h"
#include <QJsonArray>
#include <QTimer>
#include <QCryptographicHash>
#include <QTimeZone>
#include <QRegularExpression>
#include <QSettings>
#include "helpers/update_network_fixture.h"
using namespace UpdateProtocol;
using namespace UpdateFixture;

class UpdateClientTest final : public QObject {
    Q_OBJECT
    QTemporaryDir m_settings;
    QJsonObject fixture;
    QByteArray envelope, body = QByteArray(1024 * 1024 + 7, 'x');
    UpdateOptions options(const QString &cache, const std::shared_ptr<Script> &script) {
        UpdateOptions result;
        result.installed = {"0.2-release", QString(64, 'a'), "win-x64"};
        result.manifestUrl = QUrl("https://updates.invalid/manifest");
        result.publicKeyDer = QByteArray::fromBase64(fixture.value("publicKeyDer").toString().toLatin1());
        result.cacheDirectory = cache; result.enabled = true;
        result.route = [](const QUrl &) { return QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 8119); };
        result.networkFactory = [script] { return new Network(script); };
        return result;
    }
private slots:
    void restartExitBarrierIsBoundToThePreparedJob(){
        QTemporaryDir root,cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);config.installRoot=root.path();
        UpdateController controller(config);controller.m_snapshot.state=UpdateSnapshot::State::Preparing;
        controller.m_snapshot.handoffJobId=QString(32,'a');controller.m_snapshot.handoffManifestId=QString(64,'b');
        QVERIFY(QDir().mkpath(QDir(root.path()).filePath("config/runtime/updates/jobs/"+controller.m_snapshot.handoffJobId)));
        QVERIFY(controller.commitRestartExitBarrier());
        QFile receipt(QDir(root.path()).filePath("config/runtime/updates/jobs/"+controller.m_snapshot.handoffJobId+"/exit-ready"));
        QVERIFY(receipt.open(QIODevice::ReadOnly));QCOMPARE(receipt.readAll(),QByteArray(64,'b')+'\n'+QByteArray(32,'a')+'\n');
        controller.m_snapshot.handoffJobId="outside";QVERIFY(!controller.commitRestartExitBarrier());
    }
    void defaultProductMatchesApplicationIdentity(){
        UpdateOptions options;
        QCOMPARE(options.product,QString::fromStdString(ApplicationIdentity::product()));
    }
    void allLocalAuthoritiesPreserveSameVersionOrdering(){
        UpdateSnapshot snapshot;
        QVERIFY(!preservesLocalReleaseOrdering(snapshot));
        snapshot.selfContainedOffline=true;
        QVERIFY(preservesLocalReleaseOrdering(snapshot));
        snapshot.selfContainedOffline=false;snapshot.portableOffline=true;
        QVERIFY(preservesLocalReleaseOrdering(snapshot));
    }
    void offlineImportPreemptsAnAutomaticCheck_data(){
        QTest::addColumn<QString>("operation");for(const auto *name:{"import","portable","cancel"})QTest::newRow(name)<<QString::fromLatin1(name);
    }
    void offlineImportPreemptsAnAutomaticCheck(){
        QFETCH(QString,operation);QTemporaryDir root,cache,input;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);config.installRoot=root.path();
        QFile manifest(input.filePath("manifest.json")),archive(input.filePath("archive.7z"));QVERIFY(manifest.open(QIODevice::WriteOnly));QCOMPARE(manifest.write(envelope),qint64(envelope.size()));manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly));QCOMPARE(archive.write(body),qint64(body.size()));archive.close();script->responses={{200,envelope}};
        UpdateController controller(config);QVERIFY(controller.check(false));QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Checking);
        QVERIFY(operation=="portable"?controller.applyPortableOffline(archive.fileName()):controller.importOffline(manifest.fileName(),archive.fileName()));
        QVERIFY(controller.m_afterAutomaticCheck);QVERIFY(!controller.importOffline(manifest.fileName(),archive.fileName()));
        if(operation=="cancel")controller.cancel();QTRY_VERIFY_WITH_TIMEOUT(!controller.snapshot().busy,15000);QVERIFY(!controller.m_afterAutomaticCheck);
        if(operation=="import")QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);
        else if(operation=="portable"){QVERIFY(!controller.snapshot().error.isEmpty());QVERIFY(!controller.snapshot().networkFailed);}
        else QVERIFY(controller.snapshot().state!=UpdateSnapshot::State::Ready);
    }
    void discoveryCannotCrossAnInstallationReplacement_data(){
        QTest::addColumn<bool>("sameVersion");
        QTest::newRow("same-version-replacement")<<true;
        QTest::newRow("higher-version-observation")<<false;
    }
    void discoveryCannotCrossAnInstallationReplacement(){
        QFETCH(bool,sameVersion);QTemporaryDir cache;auto script=std::make_shared<Script>();
        auto config=options(cache.path(),script);Release target;QString error;
        QVERIFY(verifyManifest(envelope,config.publicKeyDer,config.installed,&target,&error));
        if(sameVersion)config.installed.currentVersion=target.latestVersion;
        script->responses={{200,envelope}};
        {UpdateController first(config);QVERIFY(first.check());QTRY_VERIFY(!first.snapshot().busy);
            QCOMPARE(first.snapshot().state,UpdateSnapshot::State::Available);}
        script->requests.clear();
        {UpdateController same(config);QVERIFY(same.restoreCachedState());QTRY_VERIFY(!same.snapshot().busy);
            QCOMPARE(same.snapshot().state,UpdateSnapshot::State::Available);QVERIFY(same.snapshot().offline);}
        config.installed.currentVersion=target.latestVersion;
        config.installed.currentReleaseId=QString(64,'c');
        UpdateController replaced(config);QVERIFY(replaced.restoreCachedState());QTRY_VERIFY(!replaced.snapshot().busy);
        QCOMPARE(replaced.snapshot().state,UpdateSnapshot::State::Idle);
        QVERIFY(!replaced.snapshot().release.updateAvailable);QVERIFY(script->requests.isEmpty());
        script->responses={{0,{}, {},QNetworkReply::ProxyConnectionRefusedError}};
        QVERIFY(replaced.check());QTRY_VERIFY(!replaced.snapshot().busy);
        QVERIFY(replaced.snapshot().networkFailed);QVERIFY(!replaced.snapshot().release.updateAvailable);
        script->responses={{200,envelope}};
        QVERIFY(replaced.check());QTRY_VERIFY(!replaced.snapshot().busy);
        QCOMPARE(replaced.snapshot().state,UpdateSnapshot::State::Available);QVERIFY(!replaced.snapshot().offline);
    }
    void legacySameVersionDiscoveryNeedsFreshEvidence(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);
        Release target;QString error;QVERIFY(verifyManifest(envelope,config.publicKeyDer,config.installed,&target,&error));
        config.installed.currentVersion=target.latestVersion;
        QFile file(cache.filePath("last-signed-manifest.json"));QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(envelope),qint64(envelope.size()));file.close();
        UpdateController controller(config);QVERIFY(controller.restoreCachedState());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Idle);QVERIFY(!controller.snapshot().release.updateAvailable);
        QVERIFY(script->requests.isEmpty());
    }
    void legacyHigherVersionDiscoveryNeedsFreshEvidence(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);
        QFile file(cache.filePath("last-signed-manifest.json"));QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(envelope),qint64(envelope.size()));file.close();
        UpdateController controller(config);QVERIFY(controller.restoreCachedState());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Idle);QVERIFY(!controller.snapshot().release.updateAvailable);
        QVERIFY(script->requests.isEmpty());
        script->responses={{200,envelope}};QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Available);QVERIFY(!controller.snapshot().offline);
    }
    void idleSnapshotCannotRequestUpdateAttention(){
        UpdateSnapshot stale;stale.state=UpdateSnapshot::State::Idle;stale.release.updateAvailable=true;
        const auto presentation=presentUpdate(stale);
        QVERIFY(!presentation.attention);QVERIFY(!presentation.noticeEligible);
    }
    void pendingDownloadCannotOutliveItsSourceInstallation(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);
        Release target;QString error;QVERIFY(verifyManifest(envelope,config.publicKeyDer,config.installed,&target,&error));
        config.installed.currentVersion=target.latestVersion;
        QString archive;
        {UpdateController first(config);script->responses={{200,envelope},{200,body}};
            QVERIFY(first.check());QTRY_VERIFY(!first.snapshot().busy);
            QVERIFY(first.download());QTRY_VERIFY(!first.snapshot().busy);
            QCOMPARE(first.snapshot().state,UpdateSnapshot::State::Ready);archive=first.snapshot().verifiedArchive;}
        QVERIFY(QFileInfo::exists(archive));config.installed.currentReleaseId=QString(64,'c');script->requests.clear();
        UpdateController replaced(config);QVERIFY(replaced.restoreCachedState());QTRY_VERIFY(!replaced.snapshot().busy);
        QCOMPARE(replaced.snapshot().state,UpdateSnapshot::State::Idle);QVERIFY(!replaced.snapshot().release.updateAvailable);
        QVERIFY(!QFileInfo::exists(archive));QVERIFY(!QFileInfo::exists(cache.filePath("last-signed-manifest.json.ready")));
        QVERIFY(script->requests.isEmpty());
    }
    void unboundSameVersionPendingNeedsFreshEvidenceWithoutDeletingTheArchive(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);
        Release target;QString error;QVERIFY(verifyManifest(envelope,config.publicKeyDer,config.installed,&target,&error));
        config.installed.currentVersion=target.latestVersion;QString archive;
        {UpdateController first(config);script->responses={{200,envelope},{200,body}};
            QVERIFY(first.check());QTRY_VERIFY(!first.snapshot().busy);
            QVERIFY(first.download());QTRY_VERIFY(!first.snapshot().busy);
            QCOMPARE(first.snapshot().state,UpdateSnapshot::State::Ready);archive=first.snapshot().verifiedArchive;}
        QFile pending(cache.filePath("last-signed-manifest.json.ready"));QVERIFY(pending.open(QIODevice::ReadOnly));
        auto record=QJsonDocument::fromJson(pending.readAll()).object();pending.close();
        record.remove("sourceVersion");record.remove("sourceReleaseId");
        QVERIFY(pending.open(QIODevice::WriteOnly|QIODevice::Truncate));pending.write(QJsonDocument(record).toJson());pending.close();
        config.installed.currentReleaseId=QString(64,'c');script->requests.clear();
        UpdateController restored(config);QVERIFY(restored.restoreCachedState());QTRY_VERIFY(!restored.snapshot().busy);
        QCOMPARE(restored.snapshot().state,UpdateSnapshot::State::Idle);QVERIFY(!restored.snapshot().release.updateAvailable);
        QVERIFY(QFileInfo::exists(archive));QVERIFY(pending.exists());QVERIFY(script->requests.isEmpty());
        script->responses={{200,envelope}};QVERIFY(restored.check());QTRY_VERIFY(!restored.snapshot().busy);
        QCOMPARE(restored.snapshot().state,UpdateSnapshot::State::Available);QVERIFY(!restored.snapshot().offline);
    }
    void localImportAfterNetworkFailureKeepsTheLocalOutcome_data(){
        QTest::addColumn<QString>("outcome");
        for(const char *name:{"ready","same-release","invalid-portable","cancel"})QTest::newRow(name)<<QString::fromLatin1(name);
    }
    void localImportAfterNetworkFailureKeepsTheLocalOutcome(){
        QFETCH(QString,outcome);QTemporaryDir root,cache,input;auto script=std::make_shared<Script>();
        auto config=options(cache.path(),script);config.installRoot=root.path();
        if(outcome=="same-release"){
            Release release;QString error;QVERIFY(verifyManifest(envelope,config.publicKeyDer,config.installed,&release,&error));
            config.installed.currentVersion=release.latestVersion;config.installed.currentReleaseId=release.releaseId;
        }
        script->responses={{0,{}, {},QNetworkReply::ProxyConnectionRefusedError}};
        UpdateController controller(config);QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.snapshot().networkFailed);const auto origin=controller.snapshot();script->requests.clear();
        QFile manifest(input.filePath("manifest.json")),archive(input.filePath("archive.7z"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));QCOMPARE(manifest.write(envelope),qint64(envelope.size()));manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly));QCOMPARE(archive.write(body),qint64(body.size()));archive.close();
        if(outcome=="invalid-portable")QVERIFY(controller.applyPortableOffline(archive.fileName()));
        else QVERIFY(controller.importOffline(manifest.fileName(),archive.fileName()));
        QVERIFY(!controller.snapshot().networkFailed);QVERIFY(!controller.snapshot().checkFailed);
        if(outcome!="invalid-portable")QVERIFY(presentUpdate(controller.snapshot()).statusText.contains(QString::fromUtf16(u"\u79bb\u7ebf")));
        if(outcome=="cancel")controller.cancel();
        QTRY_VERIFY(!controller.snapshot().busy);const auto result=controller.snapshot();
        QVERIFY(script->requests.isEmpty());
        if(outcome=="cancel"){
            QCOMPARE(result.networkFailed,origin.networkFailed);QCOMPARE(result.error,origin.error);
        }else{
            QVERIFY(!result.networkFailed);QVERIFY(!result.checkFailed);
            if(outcome=="ready"){QCOMPARE(result.state,UpdateSnapshot::State::Ready);QVERIFY(result.offline);}
            else {QCOMPARE(result.state,UpdateSnapshot::State::Failed);QVERIFY(!result.error.isEmpty());QCOMPARE(presentUpdate(result).statusText,updateErrorMessage(result.error));}
            if(outcome=="same-release")QVERIFY(result.error.contains("not an update"));
        }
    }
    void init(){QVERIFY(m_settings.isValid());QVERIFY(RuntimePaths::initialize(m_settings.path(),false));}
    void foregroundAdmissionWhileHistoryPrefetchIsActive_data(){
        QTest::addColumn<QString>("operation");
        QTest::addColumn<bool>("cleanup");
        for(const auto *operation:{"check","download","restart","import","password","restore","history-switch","cancel"})
          for(bool cleanup:{false,true}){
            const auto name=QByteArray(operation)+(cleanup?"-cleanup":"-history");
            QTest::newRow(name.constData())<<QString::fromLatin1(operation)<<cleanup;
          }
    }
    void foregroundAdmissionWhileHistoryPrefetchIsActive(){
        QFETCH(QString,operation);QFETCH(bool,cleanup);
        QTemporaryDir root,cache,input;auto script=std::make_shared<Script>();
        auto config=options(cache.path(),script);config.installRoot=root.path();
        QFile manifest(input.filePath("manifest.json")),archive(input.filePath("archive.zip"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));QCOMPARE(manifest.write(envelope),qint64(envelope.size()));manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly));QCOMPARE(archive.write(body),qint64(body.size()));archive.close();
        UpdateController controller(config);
        if(operation=="download"){
            script->responses={{200,envelope}};QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        }else if(operation=="restart"||operation=="password"||operation=="cancel"){
            QVERIFY(controller.importOffline(manifest.fileName(),archive.fileName()));QTRY_VERIFY(!controller.snapshot().busy);
        }else if(operation=="restore"){
            const QJsonObject discovery{{"format",2},{"sourceVersion",config.installed.currentVersion},
                {"sourceReleaseId",config.installed.currentReleaseId},{"envelope",QJsonDocument::fromJson(envelope).object()}};
            QFile cached(cache.filePath("last-signed-manifest.json"));QVERIFY(cached.open(QIODevice::WriteOnly));
            QCOMPARE(cached.write(QJsonDocument(discovery).toJson(QJsonDocument::Compact)),qint64(QJsonDocument(discovery).toJson(QJsonDocument::Compact).size()));cached.close();
        }
        // Settle setup only, then start background work and issue the foreground
        // command in this same GUI turn: no sleep/wait can hide contention.
        QTRY_VERIFY(!controller.historySnapshot().busy);
        if(cleanup){controller.startCleanup();QVERIFY(controller.m_cleanupThread);}
        else {QVERIFY(controller.refreshHistory());QVERIFY(controller.historySnapshot().busy);}
        QVERIFY(!controller.snapshot().busy);
        const auto previous=controller.snapshot();
        QSignalSpy downloaded(&controller,&UpdateController::downloadCompleted);
        QSignalSpy restarted(&controller,&UpdateController::restartAuthorized);
        script->responses=operation=="download"?QList<Response>{{200,body}}:QList<Response>{{200,envelope}};
        script->requests.clear();
        bool accepted=false;
        if(operation=="check")accepted=controller.check(false);
        else if(operation=="download")accepted=controller.download();
        else if(operation=="import")accepted=controller.importOffline(manifest.fileName(),archive.fileName());
        else if(operation=="password")accepted=controller.submitFullPackagePassword("test-only");
        else if(operation=="restore")accepted=controller.restoreCachedState();
        else if(operation=="history-switch")accepted=controller.requestHistorySwitch(QString(64,'b'));
        else accepted=controller.requestRestartToApply();
        QVERIFY2(accepted,qPrintable(operation));QVERIFY(controller.snapshot().busy);
        QVERIFY(controller.m_pendingUpdate);
        if(operation=="check"){
            QVERIFY(controller.check(true)); // coalesces into the accepted check
            QVERIFY(!controller.importOffline(manifest.fileName(),archive.fileName()));
        }
        if(operation=="cancel")controller.cancel();
        QTRY_VERIFY(!controller.snapshot().busy);
        const auto result=controller.snapshot();
        if(operation=="check"||operation=="restore")QCOMPARE(result.state,UpdateSnapshot::State::Available);
        else if(operation=="history-switch")QVERIFY(result.state!=UpdateSnapshot::State::Preparing);
        else{
            QCOMPARE(result.state,UpdateSnapshot::State::Ready);
            QVERIFY(QFileInfo::exists(result.verifiedArchive));
            if(!previous.verifiedArchive.isEmpty())QCOMPARE(result.verifiedArchive,previous.verifiedArchive);
        }
        if(operation=="cancel")QVERIFY(script->requests.isEmpty());
        QCOMPARE(downloaded.count(),operation=="download"||operation=="import"?1:0);
        QCOMPARE(restarted.count(),0);
        QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void cleanupDrainsForegroundBeforeDeferredHistoryAndCannotStartDuringUpdate(){
        QTemporaryDir root,cache;auto script=std::make_shared<Script>();script->responses={{200,envelope}};
        auto config=options(cache.path(),script);config.installRoot=root.path();UpdateController controller(config);
        controller.startCleanup();QVERIFY(controller.m_cleanupThread);
        QVERIFY(controller.refreshHistory());QVERIFY(controller.m_historyRefreshPending);
        QVERIFY(controller.historySnapshot().busy);QVERIFY(!controller.m_thread);
        QVERIFY(controller.check(false));QVERIFY(controller.m_pendingUpdate);
        controller.startCleanup();QVERIFY(controller.m_cleanupAgain);
        QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Available);
        QTRY_VERIFY(!controller.historySnapshot().busy&&!controller.m_cleanupThread&&!controller.m_cleanupAgain);
        QVERIFY(!controller.m_historyRefreshPending);QVERIFY(!controller.m_pendingUpdate);
        script->responses={{200,envelope}};
        QVERIFY(controller.check());QVERIFY(controller.m_thread);
        controller.startCleanup();QVERIFY(!controller.m_cleanupThread);QVERIFY(controller.m_cleanupAgain);
        QTRY_VERIFY(!controller.snapshot().busy);
        QTRY_VERIFY(!controller.m_cleanupThread&&!controller.m_cleanupAgain);
        QCOMPARE(script->requests.size(),2);QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void historyMutationWaitsForCleanupWithoutPublishingDownloadState(){
        QTemporaryDir root,cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);config.installRoot=root.path();
        UpdateController controller(config);controller.startCleanup();QVERIFY(controller.m_cleanupThread);
        QSignalSpy changed(&controller,&UpdateController::changed),saved(&controller,&UpdateController::historySaved);
        QVERIFY(controller.setHistoryRetention(3));QVERIFY(controller.historySnapshot().busy);
        QVERIFY(!controller.setHistoryPinned(QString(64,'b'),true));
        QVERIFY(controller.refreshHistory());
        QTRY_VERIFY(!controller.historySnapshot().busy&&!controller.m_cleanupThread);
        QCOMPARE(controller.historySnapshot().retention,3);QCOMPARE(saved.count(),1);
        QVERIFY(!controller.snapshot().busy);QCOMPARE(changed.count(),0);QVERIFY(script->requests.isEmpty());
    }
    void failedPortableImportPreservesAnAlreadyVerifiedDownload(){
        QTemporaryDir root,cache;
        auto script=std::make_shared<Script>();auto config=options(cache.path(),script);config.installRoot=root.path();
        UpdateController controller(config);
        script->responses={{200,envelope},{200,body}};
        QVERIFY(controller.check(false));QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);
        const auto verified=controller.snapshot().verifiedArchive;
        QFile invalid(root.filePath("invalid.7z"));QVERIFY(invalid.open(QIODevice::WriteOnly));invalid.write("invalid");invalid.close();
        QVERIFY(controller.applyPortableOffline(invalid.fileName()));QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);
        QCOMPARE(controller.snapshot().verifiedArchive,verified);
        QVERIFY(QFileInfo::exists(verified));QVERIFY(!controller.snapshot().portableOffline);
        QVERIFY(!controller.snapshot().error.isEmpty());
    }
    void offlineBundleRoundTripsWithoutNetworkAndRejectsCorruption(){
        QTemporaryDir inputs,exportCache,importCache;
        auto script=std::make_shared<Script>();
        QFile manifest(inputs.filePath("manifest.json")),archive(inputs.filePath("archive.zip"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));QCOMPARE(manifest.write(envelope),envelope.size());manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly));QCOMPARE(archive.write(body),body.size());archive.close();
        const auto path=inputs.filePath("update.crfoffline");
        UpdateController exporter(options(exportCache.path(),script));
        QVERIFY(exporter.importOffline(manifest.fileName(),archive.fileName()));
        QTRY_VERIFY(!exporter.snapshot().busy);
        QSignalSpy exported(&exporter,&UpdateController::offlineExportFinished);
        QVERIFY(exporter.exportOffline(path));
        QTRY_COMPARE(exported.count(),1);
        QCOMPARE(exported.first().at(0).toString(),path);
        QVERIFY(exported.first().at(1).toString().isEmpty());

        auto importOptions=options(importCache.path(),script);
        QTemporaryDir installRoot;
        importOptions.installRoot=installRoot.path();
        UpdateController importer(importOptions);
        QVERIFY(importer.importOffline(path));
        QVERIFY(importer.m_thread);QCOMPARE(importer.m_thread->priority(),QThread::LowPriority);
        QTRY_VERIFY(!importer.snapshot().busy);
        QCOMPARE(importer.snapshot().state,UpdateSnapshot::State::Ready);
        QVERIFY(importer.snapshot().selfContainedOffline);
        const auto verified=importer.snapshot().verifiedArchive;
        QVERIFY(!verified.isEmpty());
        QVERIFY(importer.requestRestartToApply());
        QTRY_VERIFY(!importer.snapshot().busy);
        QCOMPARE(importer.snapshot().state,UpdateSnapshot::State::Ready);
        QVERIFY(importer.snapshot().selfContainedOffline);
        QVERIFY(importer.snapshot().error.contains("ZIP"));
        QVERIFY(script->requests.isEmpty());

        UpdateController restored(importOptions);
        QVERIFY(restored.restoreCachedState());
        QTRY_VERIFY(!restored.snapshot().busy);
        QCOMPARE(restored.snapshot().state,UpdateSnapshot::State::Ready);
        QVERIFY(restored.snapshot().selfContainedOffline);
        QVERIFY(restored.requestRestartToApply());
        QTRY_VERIFY(!restored.snapshot().busy);
        QVERIFY(script->requests.isEmpty());
        QFile damaged(path);
        QVERIFY(damaged.open(QIODevice::ReadWrite));
        QVERIFY(damaged.seek(damaged.size()-1));
        const auto last=damaged.read(1);
        QCOMPARE(last.size(),1);
        QVERIFY(damaged.seek(damaged.size()-1));
        QVERIFY(damaged.putChar(last.at(0)^1));
        damaged.close();
        QVERIFY(importer.importOffline(path));
        QTRY_VERIFY(!importer.snapshot().busy);
        QVERIFY(!importer.snapshot().error.isEmpty());
        QCOMPARE(importer.snapshot().verifiedArchive,verified);
        QVERIFY(script->requests.isEmpty());
    }
    void historyReadAndMutationNeverPublishOrReplayReadyUpdate(){
        QTemporaryDir root,cache,input;auto script=std::make_shared<Script>();
        auto config=options(cache.path(),script);config.installRoot=root.path();
        QFile manifest(input.filePath("manifest.json")),archive(input.filePath("archive.zip"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));manifest.write(envelope);manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly));archive.write(body);archive.close();
        UpdateController controller(config);
        QVERIFY(controller.importOffline(manifest.fileName(),archive.fileName()));QTRY_VERIFY(!controller.snapshot().busy);
        QTRY_VERIFY(!controller.historySnapshot().busy);
        const auto previous=controller.snapshot();
        QSignalSpy downloaded(&controller,&UpdateController::downloadCompleted);
        QSignalSpy restarted(&controller,&UpdateController::restartAuthorized);
        QVERIFY(controller.refreshHistory());QVERIFY(controller.historySnapshot().busy);
        QVERIFY(!controller.setHistoryPinned(QString(64,'b'),true)); // explicit metadata busy admission
        QTRY_VERIFY(!controller.historySnapshot().busy);
        QVERIFY(controller.setHistoryRetention(3));QTRY_VERIFY(!controller.historySnapshot().busy);
        QCOMPARE(controller.snapshot().state,previous.state);
        QCOMPARE(controller.snapshot().verifiedArchive,previous.verifiedArchive);
        QCOMPARE(controller.snapshot().release.signedEnvelope,previous.release.signedEnvelope);
        QVERIFY(!controller.snapshot().busy);QCOMPARE(downloaded.count(),0);QCOMPARE(restarted.count(),0);
    }
    void replacementChoicesAreAcceptedDuringHistoryPrefetch_data(){
        QTest::addColumn<bool>("useDownloaded");
        QTest::newRow("download-replacement")<<false;
        QTest::newRow("continue-downloaded")<<true;
    }
    void replacementChoicesAreAcceptedDuringHistoryPrefetch(){
        QFETCH(bool,useDownloaded);
        QTemporaryDir cache,root;auto script=std::make_shared<Script>();
        QFile file(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)).absolutePath()).filePath("update_restart.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(file.readAll()).object();
        const auto local=data.value("local").toObject(),latest=data.value("latest").toObject();
        auto config=options(cache.path(),script);config.installRoot=root.path();
        config.publicKeyDer=QByteArray::fromBase64(data.value("publicKeyDer").toString().toLatin1());
        const auto signedBytes=[](const QJsonObject &entry){return QJsonDocument(entry.value("envelope").toObject()).toJson();};
        script->responses={{200,signedBytes(local)},{200,QByteArray::fromBase64(local.value("body").toString().toLatin1())}};
        UpdateController controller(config);QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
        script->responses={{200,signedBytes(latest)}};
        QVERIFY(controller.requestRestartToApply());QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.snapshot().replacement);const auto original=controller.snapshot().verifiedArchive;
        QTRY_VERIFY(!controller.historySnapshot().busy);
        QVERIFY(controller.refreshHistory());QVERIFY(controller.historySnapshot().busy);
        script->responses={{403,"denied"}};script->requests.clear();
        QSignalSpy downloaded(&controller,&UpdateController::downloadCompleted);
        QSignalSpy restarted(&controller,&UpdateController::restartAuthorized);
        QVERIFY(useDownloaded?controller.continueApplyingDownloadedUpdate():controller.downloadLatestInsteadOfApplying());
        QVERIFY(controller.snapshot().busy);QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);
        QCOMPARE(controller.snapshot().verifiedArchive,original);QVERIFY(QFile::exists(original));
        QCOMPARE(bool(controller.snapshot().replacement),!useDownloaded);
        QCOMPARE(downloaded.count(),0);QCOMPARE(restarted.count(),0);
        QCOMPARE(script->requests.size(),useDownloaded?0:1);
    }
    void historyPrefetchCodeChangeAndShutdownCannotReplayQueuedUpdate(){
        QTemporaryDir root,cache;auto script=std::make_shared<Script>();
        auto config=options(cache.path(),script);config.installRoot=root.path();
        UpdateController controller(config);
        QVERIFY(controller.refreshHistory());QVERIFY(controller.historySnapshot().busy);
        QVERIFY(controller.setInternalCode("123456"));
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Idle);
        controller.cancel(); // no foreground work: must not cancel metadata
        QTRY_VERIFY(!controller.historySnapshot().busy);
        QCOMPARE(controller.internalCode(),QString("123456"));
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Idle);
        QVERIFY(controller.refreshHistory());QVERIFY(controller.historySnapshot().busy);
        QVERIFY(controller.check());QVERIFY(controller.snapshot().busy);
        QVERIFY(QMetaObject::invokeMethod(qApp,"aboutToQuit",Qt::DirectConnection));
        QCoreApplication::processEvents();
        QVERIFY(script->requests.isEmpty());QVERIFY(!controller.check());
        QVERIFY(!controller.refreshHistory());QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void historyObserverCanAdmitForegroundWithoutOverwritingEitherWorker(){
        QTemporaryDir root,cache;auto script=std::make_shared<Script>();script->responses={{200,envelope}};
        auto config=options(cache.path(),script);config.installRoot=root.path();UpdateController controller(config);
        bool accepted=false;
        connect(&controller,&UpdateController::historyChanged,&controller,[&]{
            if(controller.historySnapshot().busy&&!accepted)accepted=controller.check(false);
        });
        QVERIFY(controller.refreshHistory());QVERIFY(accepted);QVERIFY(controller.snapshot().busy);
        QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Available);
        QCOMPARE(script->requests.size(),1);QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void actualOriginalInstalledCodeDiscoversCandidateThroughNormalClient(){
        const auto settingsPath=qEnvironmentVariable("FRAME_LIVE_CANDIDATE_SETTINGS");
        if(settingsPath.isEmpty())QSKIP("Explicit original-code candidate acceptance required");
        QFile settingsFile(settingsPath);QVERIFY(settingsFile.open(QIODevice::ReadOnly));const auto before=settingsFile.readAll();settingsFile.close();
        QSettings settings(settingsPath,QSettings::IniFormat);const auto code=settings.value("update/internalCode").toString().trimmed();
        QVERIFY(QRegularExpression("^[0-9]{6}$").match(code).hasMatch());
        QFile metadata(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)).absolutePath()).filePath("../../config/application.json"));
        QVERIFY(metadata.open(QIODevice::ReadOnly));const auto application=QJsonDocument::fromJson(metadata.readAll()).object();
        QTemporaryDir cache;UpdateOptions config;config.enabled=true;config.product=application.value("product").toString();
        config.manifestUrl=QUrl(application.value("manifest_url").toString());config.internalCode=code;
        config.publicKeyDer=QByteArray::fromBase64(application.value("public_key_der_base64").toString().toLatin1());
        config.installed.currentVersion="0.26";
#ifdef Q_OS_WIN
        config.installed.profile="win-x64";
#else
        config.installed.profile="linux-x64";
#endif
        config.cacheDirectory=cache.path();
        config.route=[](const QUrl &)->std::optional<QNetworkProxy>{return QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",1081);};
        UpdateController controller(config);QVERIFY(controller.check(true));QTRY_VERIFY_WITH_TIMEOUT(!controller.snapshot().busy,90000);
        const auto result=controller.snapshot();QVERIFY2(result.state==UpdateSnapshot::State::Available,qPrintable(result.error));
        QVERIFY(!result.offline);QCOMPARE(result.candidateAccess,CandidateAccess::Authorized);
        QCOMPARE(result.release.latestVersion,application.value("version").toString());QVERIFY(!result.release.releaseId.isEmpty());
        QVERIFY(settingsFile.open(QIODevice::ReadOnly));QVERIFY(settingsFile.readAll()==before);
        qInfo()<<"original installed code normal client discovery verified"<<config.installed.profile<<result.release.latestVersion<<result.release.releaseId;
    }
    void candidateFeedbackKeepsPublicUpdatesAndOnlyManualStatus_data(){
        QTest::addColumn<QByteArray>("header");
        QTest::addColumn<QString>("code");
        QTest::addColumn<bool>("manual");
        QTest::addColumn<bool>("newer");
        for(const auto &header:{QByteArray("authorized"),QByteArray("missing-code"),QByteArray("invalid-code"),
                               QByteArray("no-active-candidate"),QByteArray(),QByteArray("unexpected")})
          for(bool manual:{false,true})for(bool newer:{false,true}){
            const auto name=header+(manual?"-manual":"-automatic")+(newer?"-available":"-current");
            QTest::newRow(name.constData())<<header<<(header=="missing-code"?QString():QString("123456"))<<manual<<newer;
          }
        for(bool manual:{false,true})for(bool newer:{false,true}){
            const auto name=QByteArray("inactive-without-code")+(manual?"-manual":"-automatic")+(newer?"-available":"-current");
            QTest::newRow(name.constData())<<QByteArray("no-active-candidate")<<QString()<<manual<<newer;
        }
    }
    void candidateFeedbackKeepsPublicUpdatesAndOnlyManualStatus(){
        QFETCH(QByteArray,header);QFETCH(QString,code);QFETCH(bool,manual);QFETCH(bool,newer);
        QTemporaryDir cache;auto script=std::make_shared<Script>();
        Response response{200,envelope};response.headers.append(QPair<QByteArray,QByteArray>{"X-Candidate-Access",header});
        script->responses={response,{200,body}};
        auto config=options(cache.path(),script);config.internalCode=code;
        if(!newer){
            Release release;QString error;QVERIFY(verifyManifest(envelope,config.publicKeyDer,config.installed,&release,&error));
            config.installed.currentVersion=release.latestVersion;config.installed.currentReleaseId=release.releaseId;
        }
        UpdateController controller(config);QSignalSpy rejected(&controller,&UpdateController::operationRejected);
        QSignalSpy maintenance(&controller,&UpdateController::maintenanceNoticeRequested);
        QVERIFY(controller.check(manual));QTRY_VERIFY(!controller.snapshot().busy);
        const auto snapshot=controller.snapshot();
        QCOMPARE(snapshot.state,newer?UpdateSnapshot::State::Available:UpdateSnapshot::State::Current);
        const auto access=header=="authorized"?CandidateAccess::Authorized:header=="missing-code"?CandidateAccess::MissingCode:
            header=="invalid-code"?CandidateAccess::InvalidCode:header=="no-active-candidate"?CandidateAccess::NoActiveCandidate:CandidateAccess::Unknown;
        QCOMPARE(snapshot.candidateAccess,access);
        const auto view=presentUpdate(snapshot);
        QCOMPARE(view.command,newer?UpdatePresentation::Command::Download:UpdatePresentation::Command::Check);
        QVERIFY(view.buttonEnabled);QCOMPARE(view.previewVisible,newer);
        if(newer)QVERIFY(view.statusText.contains(snapshot.release.latestVersion));
        auto ordinary=snapshot;ordinary.candidateAccess=CandidateAccess::Unknown;
        const auto expected=presentUpdate(ordinary);
        QCOMPARE(view.statusText,expected.statusText);
        QCOMPARE(view.buttonText,expected.buttonText);
        QCOMPARE(view.detailText,expected.detailText);
        QCOMPARE(rejected.count(),0);QCOMPARE(maintenance.count(),0);
        QCOMPARE(script->requests.first().rawHeader("X-Update-Code"),code.toLatin1());
        if(newer){
            QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
            QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);
        }else QVERIFY(!controller.download());
        QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void candidateFeedbackManualJoinAndOfflineCacheDoNotReplayAuthorization(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();
        Response response{200,envelope};response.readyDelayMs=50;
        response.headers.append(QPair<QByteArray,QByteArray>{"X-Candidate-Access","invalid-code"});
        script->responses={response,{0,{}, {},QNetworkReply::HostNotFoundError}};
        auto config=options(cache.path(),script);config.internalCode="123456";
        UpdateController controller(config);QVERIFY(controller.check(false));QVERIFY(controller.check(true));
        QTRY_VERIFY(!controller.snapshot().busy);QCOMPARE(controller.snapshot().candidateAccess,CandidateAccess::InvalidCode);
        QVERIFY(controller.check(true));QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.snapshot().offline);
        QCOMPARE(controller.snapshot().candidateAccess,CandidateAccess::Unknown);
    }
    void candidateFeedbackRequiresSuccessfulSameOriginManifestResponse(){
        for(const auto &mode:{"same","foreign","artifact","failed","http-error","redirect"}){
            QTemporaryDir cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);
            Response response{200,envelope};response.headers.append(QPair<QByteArray,QByteArray>{"X-Candidate-Access","authorized"});
            if(QByteArray(mode)=="failed")response.error=QNetworkReply::SslHandshakeFailedError;
            if(QByteArray(mode)=="http-error")response.status=403;
            if(QByteArray(mode)=="redirect"){
                Response redirect{302,{}};redirect.redirect=QUrl("https://foreign.invalid/manifest");
                redirect.headers=response.headers;script->responses.append(redirect);
            }
            script->responses.append(response);
            const auto url=QByteArray(mode)=="foreign"?QUrl("https://foreign.invalid/manifest"):
                QByteArray(mode)=="artifact"?QUrl("https://updates.invalid/files/archive.zip"):config.manifestUrl;
            UpdateController controller(config);
            const auto result=fetch(config,url,std::make_shared<std::atomic_bool>(false),&controller);
            QCOMPARE(result.candidateAccess,QByteArray(mode)=="same"?CandidateAccess::Authorized:CandidateAccess::Unknown);
        }
    }
    void candidateFeedbackCannotSurviveInvalidManifestSignature(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();
        auto object=QJsonDocument::fromJson(envelope).object();object.insert("signature",QString("invalid"));
        Response response{200,QJsonDocument(object).toJson()};response.headers.append(QPair<QByteArray,QByteArray>{"X-Candidate-Access","authorized"});
        script->responses={response};auto config=options(cache.path(),script);config.internalCode="123456";
        UpdateController controller(config);QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Failed);
        QCOMPARE(controller.snapshot().candidateAccess,CandidateAccess::Unknown);
    }
    void installedPartialResumesThroughConfiguredProxy(){
        const auto installation=qEnvironmentVariable("FRAME_INSTALLED_RESUME_ROOT");
        if(installation.isEmpty())QSKIP("Explicit installed-cache copy acceptance required");
        const QDir source(QDir(installation).filePath("config/runtime/updates"));
        QFile applicationFile(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)).absolutePath()).filePath("../../config/application.json"));
        QVERIFY(applicationFile.open(QIODevice::ReadOnly));
        const auto application=QJsonDocument::fromJson(applicationFile.readAll()).object();
        QTemporaryDir cache;QVERIFY(cache.isValid());
        UpdateOptions config;config.enabled=true;config.product=application.value("product").toString();
        config.manifestUrl=QUrl(application.value("manifest_url").toString());
        config.publicKeyDer=QByteArray::fromBase64(application.value("public_key_der_base64").toString().toLatin1());
        QFile inventory(QDir(installation).filePath("runtime/update.manifest"));QVERIFY(inventory.open(QIODevice::ReadOnly));
        QMap<QByteArray,QByteArray> fields;
        for(const auto &line:inventory.readAll().split('\n')){const auto split=line.indexOf('=');if(split>0)fields.insert(line.left(split),line.mid(split+1).trimmed());}
        config.installed={QString::fromUtf8(fields.value("version")),QString::fromLatin1(fields.value("release_id")),QString::fromLatin1(fields.value("profile"))};
        QVERIFY(!config.installed.currentVersion.isEmpty());
        config.installRoot=installation;readInstalledIdentity(&config);config.installRoot.clear();
        QVERIFY(!config.installed.currentReleaseId.isEmpty());
        const auto preferences=QDir(installation).filePath("config/settings.ini");
        config.route=[preferences](const QUrl &)->std::optional<QNetworkProxy>{
            QSettings settings(preferences,QSettings::IniFormat);const auto value=ProxySettings::read(settings);
            return QNetworkProxy(value.protocol=="http"?QNetworkProxy::HttpProxy:QNetworkProxy::Socks5Proxy,value.address,value.port);
        };
        Release release;QString error;bool selected=false;
        auto manifests=source.entryList({"candidate-*.json"},QDir::Files,QDir::Time);
        manifests.append("last-signed-manifest.json");
        for(const auto &name:manifests){
            QFile manifest(source.filePath(name));if(!manifest.open(QIODevice::ReadOnly))continue;
            auto bytes=manifest.readAll();const auto wrapper=QJsonDocument::fromJson(bytes).object();
            if(wrapper.value("format").toInt()==2&&wrapper.value("envelope").isObject())
                bytes=QJsonDocument(wrapper.value("envelope").toObject()).toJson(QJsonDocument::Compact);
            Release candidate;QString candidateError;
            if(!verifyManifest(bytes,config.publicKeyDer,config.installed,&candidate,&candidateError))continue;
            if(!QFileInfo::exists(source.filePath(candidate.asset.sha256+".part"))||
               !QFileInfo::exists(source.filePath(candidate.asset.sha256+".json")))continue;
            release=std::move(candidate);selected=true;break;
        }
        QVERIFY2(selected,"Installed cache has no signed manifest matching its resumable partial");
        const auto digest=release.asset.sha256;
        const auto hash=[](const QString &path){QFile file(path);if(!file.open(QIODevice::ReadOnly))return QByteArray();QCryptographicHash hash(QCryptographicHash::Sha256);hash.addData(&file);return hash.result();};
        QMap<QString,QByteArray> original;
        for(const auto &suffix:{".part",".json"}){
            const auto name=digest+suffix;const auto path=source.filePath(name);original.insert(path,hash(path));
            QVERIFY(!original.value(path).isEmpty());QVERIFY(QFile::copy(path,cache.filePath(name)));
        }
        const auto offset=QFileInfo(cache.filePath(digest+".part")).size();QVERIFY(offset>0&&offset<release.asset.size);
        config.cacheDirectory=cache.path();UpdateController controller(config);
        QVERIFY(controller.check());QTRY_VERIFY_WITH_TIMEOUT(!controller.snapshot().busy,90000);
        QCOMPARE(controller.snapshot().release.asset.sha256,digest);
        QVERIFY(controller.download());QTRY_VERIFY_WITH_TIMEOUT(!controller.snapshot().busy,180000);
        for(auto it=original.cbegin();it!=original.cend();++it)QCOMPARE(hash(it.key()),it.value());
        const auto result=controller.snapshot();QVERIFY2(result.state==UpdateSnapshot::State::Ready,qPrintable(result.error));
        QCOMPARE(result.received,release.asset.size);QCOMPARE(hash(result.verifiedArchive).toHex(),digest);
        qInfo()<<"installed partial resumed and verified"<<offset<<result.received<<digest<<"original cache unchanged";
    }
    void transportRetryRereadsConfigurationAndSecurityErrorsNeverRetry(){
        for(const bool secureFailure:{false,true}){
            QTemporaryDir cache;auto script=std::make_shared<Script>();auto port=std::make_shared<std::atomic_int>(45101);
            auto config=options(cache.path(),script);config.route=[port](const QUrl &){return QNetworkProxy(QNetworkProxy::Socks5Proxy,"proxy.invalid",quint16(port->load()));};
            Response partial{200,body.left(5),{},secureFailure?QNetworkReply::SslHandshakeFailedError:QNetworkReply::TimeoutError};
            partial.afterRead=[port]{port->store(45102);};
            script->responses={{200,envelope},partial,{206,body.mid(5),"bytes 5-"+QByteArray::number(body.size()-1)+'/'+QByteArray::number(body.size())}};
            UpdateController controller(config);QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
            QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
            QCOMPARE(script->requests.size(),secureFailure?2:3);
            QCOMPARE(controller.snapshot().state,secureFailure?UpdateSnapshot::State::Failed:UpdateSnapshot::State::Ready);
            if(!secureFailure)QCOMPARE(script->proxies.last().port(),quint16(45102));
            QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
        }
    }
    void timedOutPartialDownloadRetriesCurrentConfiguredRouteAndResumes(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();
        auto config=options(cache.path(),script);
        config.route=[](const QUrl &){return QNetworkProxy(QNetworkProxy::Socks5Proxy,"proxy.invalid",45231);};
        Response partial{200,body.left(5),{},QNetworkReply::TimeoutError};
        script->responses={{200,envelope},partial,
            {206,body.mid(5),"bytes 5-"+QByteArray::number(body.size()-1)+'/'+QByteArray::number(body.size())}};
        UpdateController controller(config);QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);
        QCOMPARE(script->requests.size(),3);QCOMPARE(script->requests.last().rawHeader("Range"),QByteArray("bytes=5-"));
        for(const auto &proxy:script->proxies){QCOMPARE(proxy.hostName(),QString("proxy.invalid"));QCOMPARE(proxy.port(),quint16(45231));}
        QCOMPARE(script->requests.last().transferTimeout(),UpdateProtocol::ArtifactNoProgressTimeoutMs);
        QCOMPARE(UpdateProtocol::ArtifactNoProgressTimeoutMs,4000);
        QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void transientDownloadRetriesAreBoundedAndRetainPartialBytes(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();
        Response timeout{0,{}, {},QNetworkReply::TimeoutError};
        script->responses={{200,envelope},{200,body.left(5),{},QNetworkReply::RemoteHostClosedError}};
        for(int index=0;index<10;++index)script->responses.append(timeout);
        UpdateController controller(options(cache.path(),script));QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Failed);QCOMPARE(controller.snapshot().received,5);
        QCOMPARE(script->requests.size(),12);QCOMPARE(script->requests.last().rawHeader("Range"),QByteArray("bytes=5-"));
        QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void applicationQuitStopsHeldNetworkBeforeApplicationTeardown(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();
        Response held{200,envelope};held.hold=true;script->responses.append(held);
        UpdateController controller(options(cache.path(),script));
        QVERIFY(controller.check());QTRY_COMPARE(script->replies.load(),1);
        QVERIFY(QMetaObject::invokeMethod(qApp,"aboutToQuit",Qt::DirectConnection));
        QCOMPARE(script->replies.load(),0);QCOMPARE(script->managers.load(),0);
    }
    void proxyChangesRestartOnlyLiveNetworkAndResumePartial_data(){
        QTest::addColumn<bool>("artifact");
        QTest::newRow("manifest")<<false;QTest::newRow("partial-artifact")<<true;
    }
    void proxyChangesRestartOnlyLiveNetworkAndResumePartial(){
        QFETCH(bool,artifact);
        QTemporaryDir cache,preferences;auto script=std::make_shared<Script>();
        auto config=options(cache.path(),script);auto port=std::make_shared<std::atomic_int>(8119);
        config.route=[port](const QUrl &){return QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",quint16(port->load()));};
        auto consumed=std::make_shared<std::atomic_bool>(false);
        Response held{200,artifact?body:envelope};held.hold=true;held.afterRead=[consumed]{consumed->store(true);};
        if(artifact)script->responses.append({200,envelope});
        script->responses.append(held);
        script->responses.append(artifact?Response{206,body.mid(5),QByteArray("bytes 5-")+QByteArray::number(body.size()-1)+'/'+QByteArray::number(body.size())}:Response{200,envelope});
        UpdateController controller(config);QSignalSpy completed(&controller,&UpdateController::downloadCompleted);
        QVERIFY(controller.check());
        if(artifact){QTRY_VERIFY(!controller.snapshot().busy);QVERIFY(controller.download());}
        QTRY_VERIFY(consumed->load());
        const int requests=artifact?2:1;QCOMPARE(script->requests.size(),requests);
        QSettings settings(preferences.filePath("preferences.ini"),QSettings::IniFormat);
        QCOMPARE(ProxySettings::save(settings,{}),ProxySettings::SaveResult::Unchanged);
        QTest::qWait(50);QCOMPARE(script->requests.size(),requests);QVERIFY(controller.snapshot().busy);
        port->store(8120);
        QCOMPARE(ProxySettings::save(settings,{"http","127.0.0.1",8120}),ProxySettings::SaveResult::Saved);
        QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,artifact?UpdateSnapshot::State::Ready:UpdateSnapshot::State::Available);
        QCOMPARE(script->requests.size(),requests+1);
        if(artifact){QCOMPARE(script->requests.last().rawHeader("Range"),QByteArray("bytes=5-"));QCOMPARE(completed.count(),1);}
        QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void proxyChangesRemainBoundedAndNeverFallBackToDirect_data(){
        QTest::addColumn<QString>("mode");
        for(const auto &mode:{"limit","direct","cancel","already-finished"})QTest::newRow(mode)<<QString::fromLatin1(mode);
    }
    void proxyChangesRemainBoundedAndNeverFallBackToDirect(){
        QFETCH(QString,mode);QTemporaryDir cache,preferences;
        auto script=std::make_shared<Script>();auto port=std::make_shared<std::atomic_int>(8119);
        auto config=options(cache.path(),script);
        config.route=[port,mode](const QUrl &){return mode=="direct"&&port->load()!=8119?QNetworkProxy(QNetworkProxy::NoProxy):
            QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",quint16(port->load()));};
        UpdateController controller(config);
        for(int index=0;index<(mode=="limit"?11:1);++index){
            Response held{200,envelope};held.hold=mode!="already-finished";
            held.afterRead=[&,port]{
                QMetaObject::invokeMethod(&controller,[&,port]{
                    const int next=port->fetch_add(1)+1;
                    QSettings settings(preferences.filePath("preferences.ini"),QSettings::IniFormat);
                    // Cancel before publishing a new route; otherwise the other worker may
                    // legitimately start its route retry before cancellation has been issued.
                    if(mode=="cancel")controller.cancel();
                    QCOMPARE(ProxySettings::save(settings,{"http","127.0.0.1",quint16(next)}),ProxySettings::SaveResult::Saved);
                },Qt::QueuedConnection);
            };
            script->responses.append(held);
        }
        QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(script->requests.size(),mode=="limit"?11:1);
        if(mode=="limit")QVERIFY(controller.snapshot().error.contains("limit exceeded"));
        if(mode=="direct")QVERIFY(controller.snapshot().error.contains("direct fallback is prohibited"));
        if(mode=="already-finished")QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Available);
        if(mode=="cancel")QVERIFY(!controller.snapshot().release.updateAvailable);
        QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void previousInstallFailureRestoresWithoutRequiringADiscoveryCache(){
        QTemporaryDir root,cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);
        config.installRoot=root.path();
        const auto directory=QDir(root.path()).filePath("config/runtime/updates/jobs/"+QString(32,'a'));
        QVERIFY(QDir().mkpath(directory));QFile record(QDir(directory).filePath("result"));
        QVERIFY(record.open(QIODevice::WriteOnly));record.write("failed\nno space left on device\n");record.close();
        UpdateController restored(config);QVERIFY(restored.restoreCachedState());QTRY_VERIFY(!restored.snapshot().busy);
        QCOMPARE(restored.snapshot().state,UpdateSnapshot::State::Failed);
        QVERIFY(restored.snapshot().error.contains(QString::fromUtf16(u"\u78c1\u76d8\u7a7a\u95f4\u4e0d\u8db3")));
        QVERIFY(script->requests.isEmpty());
        QVERIFY(record.open(QIODevice::WriteOnly|QIODevice::Truncate));record.write("applied\n0.3-release\n");record.close();
        UpdateController applied(config);QVERIFY(applied.restoreCachedState());QTRY_VERIFY(!applied.snapshot().busy);
        QCOMPARE(applied.snapshot().state,UpdateSnapshot::State::Idle);QVERIFY(applied.snapshot().error.isEmpty());
    }
    void failedNativePreparationKeepsDownloadAndRemovesOnlyItsJob_data(){
        QTest::addColumn<QString>("fixturePath");
        QTest::newRow("self-test")<<QStringLiteral(FRAME_UPDATE_PREPARATION_FIXTURE);
        QTest::newRow("signed-identities")<<QStringLiteral(FRAME_UPDATE_IDENTITY_FIXTURE);
        QTest::newRow("semantic-alias")<<QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_IDENTITY_FIXTURE)).absolutePath()).filePath("update_preparation_identity_alias.json");
    }
    void failedNativePreparationKeepsDownloadAndRemovesOnlyItsJob(){
        QFETCH(QString,fixturePath);
        QFile fixture(fixturePath);QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto document=QJsonDocument::fromJson(fixture.readAll()).object();
        for(const auto &entry:document.value("cases").toArray()){
            const auto row=entry.toObject();
#ifdef Q_OS_WIN
            if(row.value("profile")!="win-x64")continue;
#else
            if(row.value("profile")!="linux-x64")continue;
#endif
            QTemporaryDir root,cache;QVERIFY(QDir(root.path()).mkpath("runtime"));
            QFile old(QDir(root.path()).filePath("runtime/retained.txt"));QVERIFY(old.open(QIODevice::WriteOnly));old.write("keep");old.close();
            auto script=std::make_shared<Script>();auto config=options(cache.path(),script);
            config.installRoot=root.path();config.installed.profile=row.value("profile").toString();
            config.publicKeyDer=QByteArray::fromBase64(document.value("publicKeyDer").toString().toLatin1());
            const auto bytes=QByteArray::fromBase64(row.value("archive").toString().toLatin1());
            const auto envelope=QJsonDocument(row.value("envelope").toObject()).toJson(QJsonDocument::Compact);
            UpdateSnapshot downloaded;QString error;QVERIFY2(verifyManifest(envelope,config.publicKeyDer,config.installed,&downloaded.release,&error),qPrintable(error));
            downloaded.state=UpdateSnapshot::State::Ready;downloaded.verifiedArchive=QDir(cache.path()).filePath("preparation.zip");
            QFile archive(downloaded.verifiedArchive);QVERIFY(archive.open(QIODevice::WriteOnly));QCOMPARE(archive.write(bytes),bytes.size());archive.close();
            UpdateController owner(config);auto cancel=std::make_shared<std::atomic_bool>(false);
            for(int attempt=0;attempt<3;++attempt){
                const auto result=prepareInstallation(config,downloaded,cancel,&owner,true);
                QCOMPARE(result.state,UpdateSnapshot::State::Ready);QVERIFY(!result.error.isEmpty());
                const auto name=row.value("name").toString();
                const bool mismatch=name.endsWith("mismatched");
                QVERIFY2(result.error.contains(mismatch?"release identity":"self-test"),qPrintable(name+": "+result.error));
                QVERIFY(QFileInfo::exists(downloaded.verifiedArchive));QVERIFY(QFileInfo::exists(old.fileName()));
                const QDir jobs(QDir(root.path()).filePath("config/runtime/updates/jobs"));
                QCOMPARE(jobs.entryList(QDir::Dirs|QDir::NoDotAndDotDot).size(),0);
            }
        }
    }
    void proxySettingsValidatePersistAndIgnoreNoOp() {
        QSignalSpy changes(ProxySettings::notifier(),&ProxySettings::Notifier::changed);
        QTemporaryDir root;QSettings settings(root.filePath("preferences.ini"),QSettings::IniFormat);
        const ProxySettings::Configuration defaults;
        QVERIFY(ProxySettings::read(settings)==defaults);
        QCOMPARE(ProxySettings::save(settings,defaults),ProxySettings::SaveResult::Unchanged);
        QVERIFY(!settings.contains("network/proxy"));
        for(const auto &invalid:QList<ProxySettings::Configuration>{{"direct","127.0.0.1",1080},
            {"http","bad-address",1080},{"socks5","127.0.0.1",0},{"http","0.0.0.0",1080}})
            QCOMPARE(ProxySettings::save(settings,invalid),ProxySettings::SaveResult::Invalid);
        const ProxySettings::Configuration chosen{"http","::1",1081};
        QCOMPARE(changes.count(),0);
        QCOMPARE(ProxySettings::save(settings,chosen),ProxySettings::SaveResult::Saved);
        QCOMPARE(changes.count(),1);
        QSettings restored(root.filePath("preferences.ini"),QSettings::IniFormat);
        QVERIFY(ProxySettings::read(restored)==chosen);
        QCOMPARE(ProxySettings::save(restored,chosen),ProxySettings::SaveResult::Unchanged);
        QCOMPARE(changes.count(),1);
        restored.setValue("network/proxy",QVariantMap{{"protocol","http"},{"address","127.0.0.1"},{"port",70000}});
        QCOMPARE(ProxySettings::read(restored).port,quint16(0));
    }
    void proxyRoutesPersistAndFailOverWithoutImplicitDirect() {
        QTemporaryDir root;QSettings settings(root.filePath("preferences.ini"),QSettings::IniFormat);
        QCOMPARE(ProxySettings::save(settings,{"http","127.0.0.2",8120}),ProxySettings::SaveResult::Saved);
        auto value=ProxySettings::readSettings(settings);QCOMPARE(value.entries.size(),1);
        QCOMPARE(value.entries.first().configuration.address,QString("127.0.0.2"));
        value.entries.append({{"socks5","127.0.0.3",8121},true});
        QCOMPARE(ProxySettings::saveSettings(settings,value),ProxySettings::SaveResult::Saved);
        QSettings restored(root.filePath("preferences.ini"),QSettings::IniFormat);
        QVERIFY(ProxySettings::readSettings(restored)==value);
        QTemporaryDir cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);
        config.routes=[](const QUrl &){return QList<QNetworkProxy>{
            QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.2",8120),
            QNetworkProxy(QNetworkProxy::Socks5Proxy,"127.0.0.3",8121)};};
        script->responses={{0,{}, {},QNetworkReply::ProxyConnectionRefusedError},{200,envelope}};
        UpdateController owner(config);auto cancel=std::make_shared<std::atomic_bool>(false);
        auto result=fetch(config,config.manifestUrl,cancel,&owner,nullptr,{});
        QCOMPARE(result.failure,TransferResult::Failure::None);QCOMPARE(script->proxies.size(),2);
        QCOMPARE(script->proxies.at(0).port(),quint16(8120));QCOMPARE(script->proxies.at(1).port(),quint16(8121));
        script->requests.clear();script->proxies.clear();
        config.routes=[](const QUrl &){return QList<QNetworkProxy>{};};
        result=fetch(config,config.manifestUrl,cancel,&owner,nullptr,{});
        QCOMPARE(result.failure,TransferResult::Failure::Transport);QVERIFY(script->requests.isEmpty());
        config.routes=[](const QUrl &){return QList<QNetworkProxy>{QNetworkProxy(QNetworkProxy::NoProxy)};};
        script->responses={{200,envelope}};result=fetch(config,config.manifestUrl,cancel,&owner,nullptr,{});
        QCOMPARE(result.failure,TransferResult::Failure::None);QCOMPARE(script->proxies.last().type(),QNetworkProxy::NoProxy);
    }
    void cachedDiscoveryRestoresBeforeButDoesNotReplaceTheSessionNetworkCheck() {
        QTemporaryDir cache;auto script=std::make_shared<Script>();auto config=options(cache.path(),script);
        script->responses={{200,envelope}};
        {UpdateController first(config);QVERIFY(first.check());QTRY_VERIFY(!first.snapshot().busy);}
        script->requests.clear();script->responses={{200,envelope}};
        UpdateController restored(config);QSignalSpy completed(&restored,&UpdateController::downloadCompleted);
        QVERIFY(restored.restoreCachedState());QTRY_VERIFY(!restored.snapshot().busy);
        QCOMPARE(restored.snapshot().state,UpdateSnapshot::State::Available);
        QVERIFY(restored.snapshot().restoredFromDisk);QVERIFY(restored.snapshot().offline);
        QVERIFY(script->requests.isEmpty());QCOMPARE(completed.count(),0);
        QVERIFY(restored.startAutomaticChecks());QTRY_COMPARE(script->requests.size(),1);
        QTRY_VERIFY(!restored.snapshot().busy);QVERIFY(!restored.snapshot().offline);
        QVERIFY(!restored.snapshot().restoredFromDisk);
        QFile invalid(QDir(cache.path()).filePath("last-signed-manifest.json"));
        QVERIFY(invalid.open(QIODevice::WriteOnly));invalid.write("{}");invalid.close();
        UpdateController rejected(config);QVERIFY(rejected.restoreCachedState());QTRY_VERIFY(!rejected.snapshot().busy);
        QCOMPARE(rejected.snapshot().state,UpdateSnapshot::State::Idle);QVERIFY(!rejected.snapshot().release.updateAvailable);
    }
    void manualCheckJoinsAutomaticRequestWithoutAnotherNetworkJob() {
        QTemporaryDir cache;auto script=std::make_shared<Script>();
        Response pending{200,envelope};pending.hold=true;script->responses={pending};
        UpdateController controller(options(cache.path(),script));
        QVERIFY(controller.check(false));QVERIFY(controller.snapshot().busy);
        QVERIFY(!controller.snapshot().manualCheckActive);
        QVERIFY(controller.check());QVERIFY(controller.snapshot().manualCheckActive);
        QTRY_COMPARE(script->requests.size(),1);controller.cancel();QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(script->requests.size(),1);
    }
    void automaticChecksUseWallClockAndRetireWhileReady() {
        const auto hour=QDateTime(QDate(2026,10,21),QTime(10,0),QTimeZone::UTC);
        QCOMPARE(millisecondsUntilNextUpdateHour(hour),3600000);
        QCOMPARE(millisecondsUntilNextUpdateHour(hour.addMSecs(3599999)),1);
        QCOMPARE(millisecondsUntilNextUpdateHour(hour.addSecs(37*60)),23*60*1000);
        QTemporaryDir cache,input;auto script=std::make_shared<Script>();
        script->responses={{200,envelope}};UpdateController controller(options(cache.path(),script));
        QVERIFY(controller.startAutomaticChecks());QVERIFY(!controller.startAutomaticChecks());
        QTRY_COMPARE(controller.snapshot().state,UpdateSnapshot::State::Available);
        QTRY_VERIFY(!controller.snapshot().busy);QCOMPARE(script->requests.size(),1);
        auto *clock=controller.findChild<QTimer *>("automaticUpdateClock");QVERIFY(clock);QVERIFY(clock->isActive());
        QVERIFY(clock->remainingTime()>0);QVERIFY(clock->remainingTime()<=3600000);
        QFile manifest(input.filePath("manifest.json")),archive(input.filePath("archive.zip"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));manifest.write(envelope);manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly));archive.write(body);archive.close();
        QVERIFY(controller.importOffline(manifest.fileName(),archive.fileName()));QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);QVERIFY(!clock->isActive());
        QCOMPARE(script->requests.size(),1);
    }
    void sameVersionPackagedIdentitySurvivesCheckDownloadAndRestartRefresh() {
        QTemporaryDir cache,root;auto script=std::make_shared<Script>();
        QFile file(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)).absolutePath()).filePath("update_restart.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(file.readAll()).object();
        const auto current=data.value("installed").toObject().value("win-x64").toObject();
        QVERIFY(QDir(root.path()).mkpath("runtime"));
        for(const auto &pair:{qMakePair(QString("manifest"),QString("update.manifest")),qMakePair(QString("signature"),QString("update.signature"))}){
            QFile target(root.filePath("runtime/"+pair.second));QVERIFY(target.open(QIODevice::WriteOnly));
            const auto bytes=QByteArray::fromBase64(current.value(pair.first).toString().toLatin1());QCOMPARE(target.write(bytes),qint64(bytes.size()));
        }
        auto config=options(cache.path(),script);config.installRoot=root.path();
        config.installed.currentVersion="0.3-beta-10";config.installed.currentReleaseId.clear();
        config.publicKeyDer=QByteArray::fromBase64(data.value("publicKeyDer").toString().toLatin1());
        const auto local=data.value("local").toObject();
        const auto signedBytes=QJsonDocument(local.value("envelope").toObject()).toJson();
        script->responses={{200,signedBytes},{200,QByteArray::fromBase64(local.value("body").toString().toLatin1())},{200,signedBytes}};
        UpdateController controller(config);QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Available);
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);
        QVERIFY(controller.requestRestartToApply());QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.snapshot().error.contains("ZIP"));
    }
    void restartRefreshFailuresKeepLocalAndClassifySecurity_data() {
        QTest::addColumn<int>("status"); QTest::addColumn<int>("networkError");
        QTest::addColumn<bool>("routeMissing"); QTest::addColumn<bool>("localValidation");
        QTest::newRow("no-route") << 0 << int(QNetworkReply::NoError) << true << true;
        QTest::newRow("dns") << 0 << int(QNetworkReply::HostNotFoundError) << false << true;
        QTest::newRow("timeout") << 0 << int(QNetworkReply::TimeoutError) << false << true;
        QTest::newRow("tls") << 0 << int(QNetworkReply::SslHandshakeFailedError) << false << false;
        QTest::newRow("authentication") << 0 << int(QNetworkReply::AuthenticationRequiredError) << false << false;
        for (int status : {401,403,404,410,500})
            QTest::newRow(qPrintable(QString::number(status))) << status << int(QNetworkReply::NoError) << false << false;
        QTest::newRow("invalid-manifest") << 200 << int(QNetworkReply::NoError) << false << false;
    }
    void restartRefreshFailuresKeepLocalAndClassifySecurity() {
        QFETCH(int,status); QFETCH(int,networkError); QFETCH(bool,routeMissing); QFETCH(bool,localValidation);
        QTemporaryDir cache, root, input; auto script = std::make_shared<Script>();
        auto config = options(cache.path(),script); config.installRoot = root.path();
        if(routeMissing)config.route = [](const QUrl &) {return std::optional<QNetworkProxy>();};
        QFile manifest(input.filePath("manifest.json")), archive(input.filePath("archive.zip"));
        QVERIFY(manifest.open(QIODevice::WriteOnly)); manifest.write(envelope); manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly)); archive.write(body); archive.close();
        UpdateController controller(config);QSignalSpy restarted(&controller,&UpdateController::restartAuthorized);
        QVERIFY(controller.importOffline(manifest.fileName(),archive.fileName()));QTRY_VERIFY(!controller.snapshot().busy);
        const auto original=controller.snapshot().verifiedArchive;
        Response response;response.status=status;response.error=QNetworkReply::NetworkError(networkError);response.body="invalid response";
        script->responses={response};
        QVERIFY(controller.requestRestartToApply());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);QCOMPARE(restarted.count(),0);
        QCOMPARE(controller.snapshot().verifiedArchive,original);QVERIFY(QFile::exists(original));
        QCOMPARE(controller.snapshot().error.contains("ZIP"),localValidation);
        QCOMPARE(script->requests.size(),routeMissing?0:1);
    }
    void withdrawnOnlineUpdateKeepsLocalWithoutOfferingAnEmptyDownload(){
        QTemporaryDir cache,root,input;auto script=std::make_shared<Script>();
        QFile vectors(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)).absolutePath()).filePath("update_restart.json"));
        QVERIFY(vectors.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(vectors.readAll()).object();
        const auto local=data.value("local").toObject(),current=data.value("latest").toObject();
        const auto envelope=[](const QJsonObject &value){return QJsonDocument(value.value("envelope").toObject()).toJson();};
        auto config=options(cache.path(),script);config.installRoot=root.path();
        config.publicKeyDer=QByteArray::fromBase64(data.value("publicKeyDer").toString().toLatin1());
        Release installed;QString error;QVERIFY(verifyManifest(envelope(current),config.publicKeyDer,config.installed,&installed,&error));
        config.installed.currentVersion=installed.latestVersion;config.installed.currentReleaseId=installed.releaseId;
        QFile manifest(input.filePath("manifest.json")),archive(input.filePath("archive.zip"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));manifest.write(envelope(local));manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly));archive.write(QByteArray::fromBase64(local.value("body").toString().toLatin1()));archive.close();
        UpdateController controller(config);QSignalSpy choice(&controller,&UpdateController::downloadedCandidateUpdateAvailable);
        QSignalSpy restarted(&controller,&UpdateController::restartAuthorized);
        QVERIFY(controller.importOffline(manifest.fileName(),archive.fileName()));QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(!controller.snapshot().selfContainedOffline);
        const auto retained=controller.snapshot().verifiedArchive;
        for(int attempt=0;attempt<2;++attempt){
            script->responses={{200,envelope(current)}};
            QVERIFY(controller.requestRestartToApply());QTRY_VERIFY(!controller.snapshot().busy);
            QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);QVERIFY(!controller.snapshot().replacement);
            QVERIFY(controller.snapshot().error.contains(QString::fromUtf16(u"\u4e0d\u518d\u63d0\u4f9b")));
            QCOMPARE(controller.snapshot().verifiedArchive,retained);QVERIFY(QFileInfo::exists(retained));
            QCOMPARE(choice.count(),0);QCOMPARE(restarted.count(),0);QVERIFY(!controller.downloadLatestInsteadOfApplying());
        }
        QCOMPARE(script->requests.size(),2);
        UpdateController restored(config);QVERIFY(restored.restoreCachedState());QTRY_VERIFY(!restored.snapshot().busy);
        QCOMPARE(restored.snapshot().state,UpdateSnapshot::State::Ready);QCOMPARE(restored.snapshot().verifiedArchive,retained);
    }
    void changedOnlinePackagePreservesLocalUntilReplacementIsVerified() {
        QTemporaryDir cache, root; auto script = std::make_shared<Script>();
        QFile file(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)).absolutePath()).filePath("update_restart.json"));
        QVERIFY(file.open(QIODevice::ReadOnly)); const auto data = QJsonDocument::fromJson(file.readAll()).object();
        const auto local = data.value("local").toObject(), latest = data.value("latest").toObject();
        const auto signedBytes = [](const QJsonObject &entry) { return QJsonDocument(entry.value("envelope").toObject()).toJson(); };
        auto config = options(cache.path(), script); config.installRoot = root.path();
        config.publicKeyDer = QByteArray::fromBase64(data.value("publicKeyDer").toString().toLatin1());
        UpdateController controller(config);
        QSignalSpy complete(&controller, &UpdateController::downloadCompleted);
        QSignalSpy choice(&controller, &UpdateController::downloadedCandidateUpdateAvailable);
        script->responses = {{200, signedBytes(local)}, {200, QByteArray::fromBase64(local.value("body").toString().toLatin1())}};
        QVERIFY(controller.check()); QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.download()); QTRY_VERIFY(!controller.snapshot().busy); QCOMPARE(complete.count(), 1);
        const auto original = controller.snapshot().verifiedArchive; QVERIFY(QFile::exists(original));
        script->responses = {{200, signedBytes(latest)}};
        QVERIFY(controller.requestRestartToApply()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(choice.count(), 1); QCOMPARE(complete.count(), 1);
        QCOMPARE(controller.snapshot().verifiedArchive, original); QVERIFY(controller.snapshot().replacement);
        script->responses = {{403, "denied"}};
        QVERIFY(controller.downloadLatestInsteadOfApplying()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Ready);
        QCOMPARE(controller.snapshot().verifiedArchive, original); QVERIFY(QFile::exists(original));
        QCOMPARE(complete.count(), 1); QVERIFY(controller.snapshot().replacement);
        script->responses = {{200, QByteArray::fromBase64(latest.value("body").toString().toLatin1())}};
        QVERIFY(controller.downloadLatestInsteadOfApplying()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Ready); QCOMPARE(complete.count(), 2);
        QVERIFY(!controller.snapshot().replacement); QVERIFY(QFile::exists(controller.snapshot().verifiedArchive));
        QVERIFY(!QFile::exists(original));
    }
    void actualGatewayDownloadAndSignedExtraction(){
        if(qEnvironmentVariable("WIDGETS_UPDATE_LIVE_ACCEPTANCE")!="1")QSKIP("Explicit managed-proxy live acceptance required");
        QTemporaryDir cache,stage,installed;QVERIFY(cache.isValid());QVERIFY(stage.isValid());QVERIFY(installed.isValid());
        QFile metadata(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)).absolutePath()).filePath("../../config/application.json"));
        QVERIFY(metadata.open(QIODevice::ReadOnly));const auto application=QJsonDocument::fromJson(metadata.readAll()).object();
        UpdateOptions config;config.enabled=true;config.product=application.value("product").toString();
        config.manifestUrl=QUrl(application.value("manifest_url").toString());
        config.publicKeyDer=QByteArray::fromBase64(application.value("public_key_der_base64").toString().toLatin1());
        config.installed.currentVersion="0.1-release";
#ifdef Q_OS_WIN
        config.installed.profile="win-x64";
#else
        config.installed.profile="linux-x64";
#endif
        config.cacheDirectory=cache.path();
        config.route=[](const QUrl &)->std::optional<QNetworkProxy>{return QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",1081);};
        UpdateController controller(config);QVERIFY(controller.check());QTRY_VERIFY_WITH_TIMEOUT(!controller.snapshot().busy,90000);
        QVERIFY2(controller.snapshot().state==UpdateSnapshot::State::Available,qPrintable(controller.snapshot().error));
        QVERIFY(controller.download());QTRY_VERIFY_WITH_TIMEOUT(!controller.snapshot().busy,180000);
        const auto result=controller.snapshot();QVERIFY2(result.state==UpdateSnapshot::State::Ready,qPrintable(result.error));
        NativeUpdate::InstallIdentity identity{config.product.toStdString(),config.installed.profile.toStdString(),
            {config.publicKeyDer.begin(),config.publicKeyDer.end()}};
        NativeUpdate::ExtractedPackage extracted;std::string error;
        const auto native=[](const QString &path){return std::filesystem::u8path(path.toUtf8().constData());};
        if(isRetailArchive(native(result.verifiedArchive))){
            QFile password(qEnvironmentVariable("FRAME_LIVE_RETAIL_PASSWORD_FILE"));
            QVERIFY2(password.open(QIODevice::ReadOnly),"Live retail acceptance requires the local password file");
            auto secret=password.read(1025);if(secret.endsWith('\n'))secret.chop(1);if(secret.endsWith('\r'))secret.chop(1);
            QVERIFY(!secret.isEmpty()&&secret.size()<=1024);
            QString detail;
            QVERIFY2(extractRetailArchive(native(result.verifiedArchive),native(stage.filePath("payload")),native(installed.path()),identity,
                qEnvironmentVariable("FRAME_LIVE_RETAIL_TOOL"),secret,&extracted,&detail)==RetailResult::Success,qPrintable(detail));
            secret.fill('\0');
        }else{
            QVERIFY2(NativeUpdate::extractPackage(native(result.verifiedArchive),native(stage.filePath("payload")),native(installed.path()),identity,&extracted,&error),error.c_str());
        }
        QCOMPARE(QString::fromStdString(extracted.package.version),result.release.latestVersion);
        QCOMPARE(QString::fromStdString(extracted.package.releaseId),result.release.releaseId);
        qInfo()<<"actual gateway verified"<<config.installed.profile<<result.release.latestVersion<<result.received<<result.release.asset.sha256;
    }
    void internalCodeIsSixDigitsAndFlowsThroughSharedTransport(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();
        script->responses={{200,envelope},{200,body}};
        auto config=options(cache.path(),script);config.internalCode="012345";
        UpdateController controller(config);
        QCOMPARE(controller.internalCode(),QString("012345"));
        QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(script->requests.size(),2);
        for(const auto &request:script->requests)QCOMPARE(request.rawHeader("X-Update-Code"),QByteArray("012345"));
        config.internalCode="12\r\nInjected: yes";
        auto invalidScript=std::make_shared<Script>();invalidScript->responses={{200,envelope}};
        config.networkFactory=[invalidScript]{return new Network(invalidScript);};
        UpdateController invalid(config);QVERIFY(invalid.internalCode().isEmpty());
        QVERIFY(invalid.check());QTRY_VERIFY(!invalid.snapshot().busy);
        QVERIFY(invalidScript->requests.first().rawHeader("X-Update-Code").isEmpty());
    }
    void internalCodeNeverLeaksToCrossOriginRedirect(){
        QTemporaryDir cache;auto script=std::make_shared<Script>();
        Response redirect;redirect.status=302;redirect.redirect=QUrl("https://other.invalid/manifest");
        script->responses={redirect,{200,envelope}};
        auto config=options(cache.path(),script);config.internalCode="012345";
        UpdateController controller(config);QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(script->requests.size(),2);
        QCOMPARE(script->requests.first().rawHeader("X-Update-Code"),QByteArray("012345"));
        QVERIFY(script->requests.last().rawHeader("X-Update-Code").isEmpty());
    }
    void clearingInternalCodeInvalidatesReadyStateAndPrivateManifest(){
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        QTemporaryDir cache;auto script=std::make_shared<Script>();script->responses={{200,envelope},{200,body}};
        auto config=options(cache.path(),script);config.internalCode="012345";
        UpdateController controller(config);QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        const auto privateManifests=QDir(cache.path()).entryList({"candidate-*.json"},QDir::Files);
        QCOMPARE(privateManifests.size(),1);QVERIFY(!QFile::exists(cache.filePath("last-signed-manifest.json")));
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);
        QVERIFY(!controller.setInternalCode("123"));QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);
        QVERIFY(controller.setInternalCode(""));QVERIFY(controller.snapshot().verifiedArchive.isEmpty());
        QVERIFY(!controller.snapshot().release.updateAvailable);QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Idle);
        QVERIFY(!QFile::exists(cache.filePath(privateManifests.first())));QVERIFY(!controller.requestRestartToApply());
    }
    void initTestCase() {
        QFile file(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)); QVERIFY(file.open(QIODevice::ReadOnly));
        fixture = QJsonDocument::fromJson(file.readAll()).object();
        envelope = QJsonDocument(fixture.value("envelope").toObject()).toJson();
    }
    void checkDownloadAndReleaseEverySession() {
        QTemporaryDir cache; auto script = std::make_shared<Script>();
        script->responses = {{200, envelope}, {200, body}};
        UpdateController controller(options(cache.path(), script));
        QVERIFY(controller.check()); QVERIFY(!controller.check()); QVERIFY(!controller.download());
        QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Available);
        QVERIFY(controller.snapshot().release.notes.contains("Resume"));
        QCOMPARE(script->managers.load(), 0); QCOMPARE(script->replies.load(), 0);
        QVERIFY(controller.download());
        QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Ready);
        QCOMPARE(controller.snapshot().received, qint64(body.size()));
        QFile archive(controller.snapshot().verifiedArchive); QVERIFY(archive.open(QIODevice::ReadOnly)); QCOMPARE(archive.readAll(), body);
        QCOMPARE(script->requests.size(), 2); QVERIFY(script->requests.first().url().query().contains("profile=win-x64"));
        QCOMPARE(script->managers.load(), 0); QCOMPARE(script->replies.load(), 0);
    }
    void transportOnlyOfflineFallback_data() {
        QTest::addColumn<int>("status"); QTest::addColumn<int>("error"); QTest::addColumn<bool>("offline");
        QTest::newRow("no-network") << 0 << int(QNetworkReply::HostNotFoundError) << true;
        QTest::newRow("TLS") << 0 << int(QNetworkReply::SslHandshakeFailedError) << false;
        QTest::newRow("authentication") << 401 << int(QNetworkReply::AuthenticationRequiredError) << false;
        QTest::newRow("server-error") << 500 << int(QNetworkReply::InternalServerError) << false;
        QTest::newRow("tamper") << 200 << int(QNetworkReply::NoError) << false;
    }
    void transportOnlyOfflineFallback() {
        QFETCH(int, status); QFETCH(int, error); QFETCH(bool, offline);
        QTemporaryDir cache; auto script = std::make_shared<Script>();
        script->responses = {{200, envelope}, {status, "tampered", {}, QNetworkReply::NetworkError(error)}};
        UpdateController controller(options(cache.path(), script));
        QVERIFY(controller.check()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Available);
        QVERIFY(controller.check()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().offline, offline);
        QCOMPARE(controller.snapshot().state, offline ? UpdateSnapshot::State::Available : UpdateSnapshot::State::Failed);
    }
    void maintenanceNeverUsesOfflineCache() {
        QTemporaryDir cache; auto script = std::make_shared<Script>();
        script->responses = {{200, envelope}, {503, "{\"schema\":1,\"state\":\"maintenance\"}"}};
        UpdateController controller(options(cache.path(), script));
        QVERIFY(controller.check()); QTRY_VERIFY(!controller.snapshot().busy);
        const auto candidate=controller.snapshot().release;
        QVERIFY(controller.check()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Maintenance);
        QVERIFY(!controller.snapshot().offline);
        QCOMPARE(controller.snapshot().release.signedEnvelope,candidate.signedEnvelope);
        QCOMPARE(controller.snapshot().release.asset.sha256,candidate.asset.sha256);
    }
    void maintenanceAutomaticRetryIsQuietAndManualCheckUsesTheSameNotice() {
        for(const bool developer:{false,true}){
            QTemporaryDir cache;auto script=std::make_shared<Script>();
            const Response maintenance{503,"{\"schema\":1,\"state\":\"maintenance\"}"};
            script->responses={maintenance,maintenance};auto config=options(cache.path(),script);config.developerAudience=developer;
            UpdateController controller(config);QSignalSpy notice(&controller,&UpdateController::maintenanceNoticeRequested);
            QVERIFY(controller.startAutomaticChecks());QTRY_VERIFY(!controller.snapshot().busy&&controller.snapshot().state==UpdateSnapshot::State::Maintenance);
            QCOMPARE(notice.count(),0);auto *clock=controller.findChild<QTimer *>("automaticUpdateClock");
            QVERIFY(clock&&clock->isActive());QVERIFY(clock->interval()>0);
            if(developer)QCOMPARE(clock->interval(),30000);else QVERIFY(clock->interval()<=3600000);
            QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);QCOMPARE(notice.count(),1);
            QVERIFY(!controller.snapshot().offline);QCOMPARE(script->requests.size(),2);
            QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
        }
    }
    void maintenanceDownloadKeepsPartialAndResumesWithoutWritingTheMarker() {
        QTemporaryDir cache;auto script=std::make_shared<Script>();UpdateController controller(options(cache.path(),script));
        Response partial{200,body};partial.hold=true;
        partial.afterRead=[&controller]{QMetaObject::invokeMethod(&controller,&UpdateController::cancel,Qt::QueuedConnection);};
        script->responses={{200,envelope},partial,{503,"{\"schema\":1,\"state\":\"maintenance\"}"},
            {206,body.mid(5),"bytes 5-"+QByteArray::number(body.size()-1)+'/'+QByteArray::number(body.size())}};
        QSignalSpy notice(&controller,&UpdateController::maintenanceNoticeRequested);
        QVERIFY(controller.check());QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);QCOMPARE(controller.snapshot().received,5);
        const auto candidate=controller.snapshot().release;
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Maintenance);QCOMPARE(notice.count(),1);
        QCOMPARE(controller.snapshot().received,5);QCOMPARE(controller.snapshot().release.signedEnvelope,candidate.signedEnvelope);
        const auto parts=QDir(cache.path()).entryList({"*.part"},QDir::Files);QCOMPARE(parts.size(),1);
        QFile file(QDir(cache.path()).filePath(parts.first()));QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),body.left(5));file.close();
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);QCOMPARE(notice.count(),1);
        QCOMPARE(script->requests.last().rawHeader("Range"),QByteArray("bytes=5-"));
        QCOMPARE(script->managers.load(),0);QCOMPARE(script->replies.load(),0);
    }
    void redirectsStayBoundedAndCannotDowngrade() {
        QTemporaryDir cache; auto script = std::make_shared<Script>();
        Response redirect; redirect.status = 302; redirect.redirect = QUrl("/signed-manifest");
        script->responses = {redirect, {200, envelope}};
        UpdateController controller(options(cache.path(), script));
        QVERIFY(controller.check()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Available);
        QCOMPARE(script->requests.last().url(), QUrl("https://updates.invalid/signed-manifest"));
        redirect.redirect = QUrl("http://updates.invalid/unsafe");
        script->responses = {redirect};
        QVERIFY(controller.check()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Failed);
        QCOMPARE(script->requests.size(), 3);
        redirect.redirect = QUrl("/loop"); script->responses.fill(redirect, 7);
        QVERIFY(controller.check()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Failed);
        QCOMPARE(script->requests.size(), 9);
        QCOMPARE(script->managers.load(), 0); QCOMPARE(script->replies.load(), 0);
    }
    void cancelAndResumeDownload() {
        QTemporaryDir cache; auto script = std::make_shared<Script>();
        UpdateController controller(options(cache.path(), script));
        Response partial{200, body}; partial.hold = true;
        partial.afterRead = [&controller] { QMetaObject::invokeMethod(&controller, &UpdateController::cancel, Qt::QueuedConnection); };
        script->responses = {{200, envelope}, partial,
            {206, body.mid(5), "bytes 5-" + QByteArray::number(body.size() - 1) + '/' + QByteArray::number(body.size())}};
        QVERIFY(controller.check()); QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.download()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Paused);
        QCOMPARE(controller.snapshot().received, 5);
        QVERIFY(controller.download()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Ready);
        QCOMPARE(script->requests.last().rawHeader("Range"), QByteArray("bytes=5-"));
    }
    void noRouteAndDisabledPolicyNeverConstructNetworkSession() {
        QTemporaryDir cache; auto script = std::make_shared<Script>();
        auto config = options(cache.path(), script); config.enabled = false;
        UpdateController disabled(config); QVERIFY(!disabled.check()); QVERIFY(!disabled.importOffline("x", "y"));
        config.enabled = true; config.route = {};
        UpdateController noRoute(config); QVERIFY(noRoute.check()); QTRY_VERIFY(!noRoute.snapshot().busy);
        QCOMPARE(noRoute.snapshot().state, UpdateSnapshot::State::Failed); QVERIFY(script->requests.isEmpty());
        config.route = [](const QUrl &) { return QNetworkProxy(QNetworkProxy::NoProxy); };
        UpdateController direct(config); QVERIFY(direct.check()); QTRY_VERIFY(!direct.snapshot().busy);
        QCOMPARE(direct.snapshot().state, UpdateSnapshot::State::Failed); QVERIFY(script->requests.isEmpty());
    }
    void offlineImportHasNoNetworkAndSurvivesControllerRecreation() {
        QTemporaryDir cache, input; auto script = std::make_shared<Script>();
        QFile manifest(input.filePath("manifest.json")), archive(input.filePath("archive.7z"));
        QVERIFY(manifest.open(QIODevice::WriteOnly)); manifest.write(envelope); manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly)); archive.write(body); archive.close();
        UpdateController controller(options(cache.path(), script));
        QVERIFY(controller.importOffline(manifest.fileName(), archive.fileName())); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Ready);
        QVERIFY(controller.snapshot().offline); QVERIFY(script->requests.isEmpty());
        QVERIFY(!controller.check());
        UpdateController restored(options(cache.path(), script));
        QSignalSpy repeatedPrompt(&restored, &UpdateController::downloadCompleted);
        QVERIFY(restored.restoreCachedState()); QTRY_VERIFY(!restored.snapshot().busy);
        QVERIFY(restored.snapshot().offline); QCOMPARE(restored.snapshot().state, UpdateSnapshot::State::Ready);
        QVERIFY(script->requests.isEmpty()); QCOMPARE(repeatedPrompt.count(), 0);
        QTemporaryDir installation;auto failedConfig=options(cache.path(),script);failedConfig.installRoot=installation.path();
        const auto job=QDir(installation.path()).filePath("config/runtime/updates/jobs/"+QString(32,'b'));
        QVERIFY(QDir().mkpath(job));QFile result(QDir(job).filePath("result"));
        QVERIFY(result.open(QIODevice::WriteOnly));result.write("failed\nno space left on device\n");result.close();
        UpdateController failedRestore(failedConfig);QSignalSpy noDuplicatePrompt(&failedRestore,&UpdateController::downloadCompleted);
        QVERIFY(failedRestore.restoreCachedState());QTRY_VERIFY(!failedRestore.snapshot().busy);
        QCOMPARE(failedRestore.snapshot().state,UpdateSnapshot::State::Ready);
        QCOMPARE(failedRestore.snapshot().verifiedArchive,restored.snapshot().verifiedArchive);
        QVERIFY(failedRestore.snapshot().error.contains(QString::fromUtf16(u"\u5df2\u4fdd\u7559\u66f4\u65b0\u5305")));
        QCOMPARE(noDuplicatePrompt.count(),0);QVERIFY(script->requests.isEmpty());
        QFile corrupt(restored.snapshot().verifiedArchive); QVERIFY(corrupt.open(QIODevice::WriteOnly));
        QVERIFY(corrupt.write(QByteArray(body.size(), 'z')) == body.size()); corrupt.close();
        UpdateController rejected(options(cache.path(), script));
        QVERIFY(rejected.restoreCachedState()); QTRY_VERIFY(!rejected.snapshot().busy);
        QCOMPARE(rejected.snapshot().state, UpdateSnapshot::State::Idle);
        QVERIFY(rejected.snapshot().verifiedArchive.isEmpty()); QVERIFY(script->requests.isEmpty());
        // Discovery-only restoration must not delete a corrupt archive or
        // manufacture partial downloads before the user starts a transfer.
        QVERIFY(QFileInfo::exists(corrupt.fileName()));
        QCOMPARE(QDir(cache.path()).entryList({"*.part"},QDir::Files).size(),0);
        auto installed=options(cache.path(),script);
        installed.installed.currentVersion=restored.snapshot().release.latestVersion;
        installed.installed.currentReleaseId.clear();
        UpdateController unknownIdentity(installed);QVERIFY(unknownIdentity.restoreCachedState());
        QTRY_VERIFY(!unknownIdentity.snapshot().busy);QCOMPARE(unknownIdentity.snapshot().state,UpdateSnapshot::State::Current);
        QVERIFY(QFileInfo::exists(corrupt.fileName()));
        installed.installed.currentReleaseId=restored.snapshot().release.releaseId;
        UpdateController alreadyInstalled(installed);QVERIFY(alreadyInstalled.restoreCachedState());
        QTRY_VERIFY(!alreadyInstalled.snapshot().busy);
        QCOMPARE(alreadyInstalled.snapshot().state,UpdateSnapshot::State::Current);
        QVERIFY(!QFileInfo::exists(corrupt.fileName()));
        QVERIFY(QDir(cache.path()).entryList({"*.ready","*.part","*.archive"},QDir::Files).isEmpty());
    }
    void completedPartialImportsWithoutAnotherResponseAndCannotRestartSourceRuntime() {
        QTemporaryDir cache, input; auto script = std::make_shared<Script>();
        auto config = options(cache.path(), script); Release release; QString error;
        QVERIFY(verifyManifest(envelope, config.publicKeyDer, config.installed, &release, &error));
        {
            ArtifactDownload sink; QVERIFY(sink.open(cache.path(), release.asset));
            QVERIFY(sink.beginResponse(200, {}, body.size()));
            for (qsizetype offset = 0; offset < body.size(); offset += 256 * 1024) QVERIFY(sink.append(body.mid(offset, 256 * 1024)));
        }
        QFile manifest(input.filePath("manifest.json")), archive(input.filePath("archive.zip"));
        QVERIFY(manifest.open(QIODevice::WriteOnly)); manifest.write(envelope); manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly)); archive.write(body); archive.close();
        UpdateController controller(config); QSignalSpy restart(&controller, &UpdateController::restartAuthorized);
        QVERIFY(controller.importOffline(manifest.fileName(), archive.fileName())); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Ready);
        QVERIFY(controller.requestRestartToApply()); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Ready);
        QVERIFY(!controller.snapshot().error.isEmpty()); QCOMPARE(restart.count(), 0);
        QVERIFY(script->requests.isEmpty());
    }
};
QTEST_GUILESS_MAIN(UpdateClientTest)
#include "update_client_test.moc"
