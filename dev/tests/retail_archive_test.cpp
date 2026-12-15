#include <QtTest>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include "runtime/update/retail_archive.h"
#include "runtime/update/native_io.h"
#include "runtime/update/update_controller.h"
#include "runtime/update/update_installation.h"
#include "helpers/update_network_fixture.h"
using namespace UpdateProtocol;
namespace fs = std::filesystem;
class RetailArchiveTest final : public QObject {
    Q_OBJECT
    QJsonObject fixture;
    fs::path native(const QString &value) { return fs::u8path(value.toUtf8().constData()); }
    NativeUpdate::InstallIdentity identity() {
        const auto key = QByteArray::fromBase64(fixture.value("publicKey").toString().toLatin1());
        return {"Sample",fixture.value("profile").toString().toStdString(),{key.begin(),key.end()}};
    }
private slots:
    void initTestCase() {
        QFile file(qEnvironmentVariable("FRAME_RETAIL_FIXTURE")); QVERIFY(file.open(QIODevice::ReadOnly));
        fixture=QJsonDocument::fromJson(file.readAll()).object(); QVERIFY(!fixture.isEmpty());
    }
    void portableOfflineVerifiesProgramAndExcludesUserData(){
        QTemporaryDir temporary;QVERIFY(temporary.isValid());
        const auto active=native(temporary.path())/"installed";
        const auto archive=native(fixture.value("directory").toString())/"portable.7z";
        const auto tool=fixture.value("tool").toString();
        const auto target=native(temporary.path())/"job"/"payload";
        QVERIFY(QDir().mkpath(QString::fromStdString(active.string())+"/config"));
        QFile live(QString::fromStdString((active/"config/settings.ini").string()));
        QVERIFY(live.open(QIODevice::WriteOnly));live.write("current configuration");live.close();
        NativeUpdate::ExtractedPackage package;
        QString error;
        QCOMPARE(extractRetailArchive(archive,target,active,identity(),tool,{},&package,&error),RetailResult::Failed);
        QCOMPARE(extractRetailArchive(archive,target,active,identity(),tool,{},&package,&error,{},true),RetailResult::Success);
        QCOMPARE(QString::fromStdString(package.package.version),QString("1.2-release"));
        QVERIFY(!fs::exists(target/"config"));
        QVERIFY(live.open(QIODevice::ReadOnly));QCOMPARE(live.readAll(),QByteArray("current configuration"));
    }
    void signedDoubleAndLegacySingleLayer_data() {
        QTest::addColumn<QString>("name"); QTest::addColumn<QByteArray>("password");
        QTest::newRow("encrypted-double")<<"retail.7z"<<fixture.value("password").toString().toUtf8();
        QTest::newRow("unencrypted-single")<<"plain.7z"<<QByteArray();
    }
    void onlyConfirmedPublicContentRegistersHistoryEvenWithACandidateCode(){
        QTemporaryDir directory;const auto root=native(directory.path())/"installed";
        NativeUpdate::ExtractedPackage package;QString error;
        QCOMPARE(extractRetailArchive(native(fixture.value("directory").toString())/"retail.7z",root,native(directory.path()),identity(),
            fixture.value("tool").toString(),fixture.value("password").toString().toUtf8(),&package,&error),RetailResult::Success);
        std::string detail;
        QVERIFY(NativeUpdate::durableWrite(root/"runtime/update.manifest",package.manifest,&detail));
        QVERIFY(NativeUpdate::durableWrite(root/"runtime/update.signature",{reinterpret_cast<const char *>(package.signature.data()),package.signature.size()},&detail));
        UpdateOptions options;options.product="Sample";options.installRoot=QString::fromUtf8(root.u8string().c_str());
        options.installed.profile=fixture.value("profile").toString();options.publicKeyDer=QByteArray::fromBase64(fixture.value("publicKey").toString().toLatin1());
        options.internalCode="123456";Release verified;verified.releaseId=QString::fromStdString(package.package.releaseId);
        QVERIFY(!recordPublicIdentity(options,verified,{},false));
        QVERIFY(!recordPublicIdentity(options,verified,QString(64,'0'),true));
        QVERIFY(!recordPublicIdentity(options,verified,{},true));
        QVERIFY(!recordPublicIdentity(options,verified,verified.releaseId+'0',true));
        const auto proofs=NativeUpdate::updateDirectory(root)/"version-history/public-releases";
        QVERIFY(!fs::exists(proofs));
        QVERIFY(recordPublicIdentity(options,verified,verified.releaseId,true));
        QVERIFY(fs::is_directory(proofs));
        QCOMPARE(QDir(QString::fromUtf8(proofs.u8string().c_str())).entryList(QDir::Files).size(),1);
        QVERIFY(NativeUpdate::durableWrite(root/"runtime/update.signature","invalid",&detail));
        QVERIFY(!recordPublicIdentity(options,verified,verified.releaseId,true));
    }
    void signedDoubleAndLegacySingleLayer() {
        QFETCH(QString,name); QFETCH(QByteArray,password); QTemporaryDir directory;
        const auto archive=native(fixture.value("directory").toString())/native(name);
        const auto root=native(directory.path()); NativeUpdate::ExtractedPackage package; QString error;
        QVERIFY(isRetailArchive(archive));
        const auto result=extractRetailArchive(archive,root/"payload",root,identity(),fixture.value("tool").toString(),password,&package,&error);
        QVERIFY2(result==RetailResult::Success,qPrintable(error));
        QCOMPARE(package.package.version,std::string("1.2-release"));
        QVERIFY(!package.manifest.empty()); QVERIFY(!package.signature.empty());
        QVERIFY(fs::exists(root/"payload/runtime/space name.txt"));
        QVERIFY(!fs::exists(root/"payload-retail"));
        QVERIFY(!fs::exists(root/"payload/runtime/update.manifest"));
        std::string detail; QVERIFY2(NativeUpdate::validatePayload(root/"payload",root,package.package,&detail),detail.c_str());
    }
    void passwordFailuresCancellationAndToolTamperingPreserveActiveFiles() {
        QTemporaryDir directory; const auto root=native(directory.path());
        QFile retained(directory.filePath("old.txt")); QVERIFY(retained.open(QIODevice::WriteOnly));retained.write("keep");retained.close();
        const auto archive=native(fixture.value("directory").toString())/"retail.7z";
        NativeUpdate::ExtractedPackage package;QString error;
        for(const auto &password:QList<QByteArray>{{},"wrong"}) {
            QCOMPARE(extractRetailArchive(archive,root/"payload",root,identity(),fixture.value("tool").toString(),password,&package,&error),
                password.isEmpty()?RetailResult::PasswordRequired:RetailResult::WrongPassword);
            QVERIFY(fs::is_empty(root/"payload")); QVERIFY(!fs::exists(root/"payload-retail"));
        }
        QCOMPARE(extractRetailArchive(archive,root/"cancelled",root,identity(),fixture.value("tool").toString(),{},&package,&error,[]{return true;}),RetailResult::Failed);
        QCOMPARE(extractRetailArchive(archive,root/"tampered",root,identity(),retained.fileName(),{},&package,&error),RetailResult::Failed);
        QVERIFY(!error.contains(fixture.value("password").toString()));
        QVERIFY(retained.open(QIODevice::ReadOnly));QCOMPARE(retained.readAll(),QByteArray("keep"));
    }
    void unexpectedRootAndForeignIdentityFailClosed() {
        QTemporaryDir directory;const auto root=native(directory.path());
        NativeUpdate::ExtractedPackage package;QString error;
        auto id=identity();id.product="Foreign";
        QCOMPARE(extractRetailArchive(native(fixture.value("directory").toString())/"plain.7z",root/"foreign",root,id,
            fixture.value("tool").toString(),{},&package,&error),RetailResult::Failed);
        QCOMPARE(extractRetailArchive(native(fixture.value("directory").toString())/"invalid.7z",root/"invalid",root,identity(),
            fixture.value("tool").toString(),{},&package,&error),RetailResult::Failed);
    }
    void portablePasswordCancellationRestoresThePreviousState(){
        QTemporaryDir root,cache;
        UpdateOptions config;config.product="Sample";config.enabled=true;
        config.installed={"0.2-release",{},fixture.value("profile").toString()};
        config.installRoot=root.path();config.cacheDirectory=cache.path();config.archiveTool=fixture.value("tool").toString();
        config.publicKeyDer=QByteArray::fromBase64(fixture.value("publicKey").toString().toLatin1());
        UpdateController owner(config);QSignalSpy restart(&owner,&UpdateController::restartAuthorized);
        const auto original=owner.snapshot();
        const auto path=QDir(fixture.value("directory").toString()).filePath("retail.7z");
        QVERIFY(owner.applyPortableOffline(path));QTRY_VERIFY(!owner.snapshot().busy);
        QVERIFY2(owner.snapshot().passwordRequired,qPrintable(owner.snapshot().error));
        QVERIFY(owner.submitFullPackagePassword("wrong"));QTRY_VERIFY(!owner.snapshot().busy);
        QVERIFY(owner.snapshot().passwordIncorrect);
        owner.cancel();
        QCOMPARE(owner.snapshot().state,original.state);
        QVERIFY(owner.snapshot().verifiedArchive.isEmpty());QVERIFY(!owner.snapshot().portableOffline);
        QVERIFY(!owner.snapshot().passwordRequired);QCOMPARE(restart.count(),0);
        QVERIFY(owner.applyPortableOffline(path));QTRY_VERIFY(!owner.snapshot().busy);
        QVERIFY(owner.submitFullPackagePassword(fixture.value("password").toString()));QTRY_VERIFY(!owner.snapshot().busy);
        QVERIFY(!owner.snapshot().passwordRequired);
        QVERIFY(owner.snapshot().state!=UpdateSnapshot::State::Ready);
        QVERIFY(owner.snapshot().verifiedArchive.isEmpty());QCOMPARE(restart.count(),0);
    }
    void controllerPasswordRetriesRetainTheArchiveAndNeverAuthorizeInvalidLauncher(){
        QTemporaryDir root,cache;QFile old(root.filePath("retained.txt"));QVERIFY(old.open(QIODevice::WriteOnly));old.write("keep");old.close();
        const auto source=QDir(fixture.value("directory").toString());
        auto script=std::make_shared<UpdateFixture::Script>();
        UpdateOptions config;config.product="Sample";config.enabled=true;
        config.installed={"0.2-release",{},fixture.value("profile").toString()};
        config.installRoot=root.path();config.cacheDirectory=cache.path();config.archiveTool=fixture.value("tool").toString();
        config.publicKeyDer=QByteArray::fromBase64(fixture.value("publicKey").toString().toLatin1());
        config.manifestUrl=QUrl("https://updates.invalid/manifest");
        config.networkFactory=[script]{return new UpdateFixture::Network(script);};
        config.route=[](const QUrl &){return QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",8119);};
        // Fresh restart checks fail as transport errors; only that permits the
        // already signed local package, never TLS/signature/maintenance errors.
        UpdateController owner(config);QSignalSpy restart(&owner,&UpdateController::restartAuthorized);
        QSignalSpy prompt(&owner,&UpdateController::fullPackagePasswordRequested);
        QVERIFY(owner.importOffline(source.filePath("manifest.json"),source.filePath("retail.7z")));
        QTRY_VERIFY(!owner.snapshot().busy);QCOMPARE(owner.snapshot().state,UpdateSnapshot::State::Ready);
        QVERIFY(owner.snapshot().fullPasswordChanged);const auto cached=owner.snapshot().verifiedArchive;
        QVERIFY(owner.requestRestartToApply());QTRY_VERIFY(!owner.snapshot().busy);
        QVERIFY2(owner.snapshot().passwordRequired,qPrintable(owner.snapshot().error));QCOMPARE(prompt.count(),1);
        QVERIFY(owner.submitFullPackagePassword("wrong"));QTRY_VERIFY(!owner.snapshot().busy);
        QVERIFY(owner.snapshot().passwordIncorrect);QCOMPARE(prompt.count(),2);
        QVERIFY(owner.submitFullPackagePassword(fixture.value("password").toString()));QTRY_VERIFY(!owner.snapshot().busy);
        QVERIFY2(owner.snapshot().error.contains("self-test"),qPrintable(owner.snapshot().error));
        QVERIFY(!owner.snapshot().passwordRequired);QCOMPARE(restart.count(),0);
        QVERIFY(QFileInfo::exists(cached));QVERIFY(QFileInfo::exists(old.fileName()));
        for(const auto &name:QDir(cache.path()).entryList(QDir::Files)){
            if(!name.endsWith(".ready"))continue;
            QFile record(QDir(cache.path()).filePath(name));QVERIFY(record.open(QIODevice::ReadOnly));
            QVERIFY(!record.readAll().contains(fixture.value("password").toString().toUtf8()));
        }
    }
    void signedRetailPairKeepsLegacyZipSelectionAndRejectsMismatchedTargets(){
        const auto variants=fixture.value("variants").toObject();
        const Context context{"0.2-release",{},fixture.value("profile").toString()};
        const auto key=QByteArray::fromBase64(fixture.value("publicKey").toString().toLatin1());
        for(auto it=variants.begin();it!=variants.end();++it){
            Release release;QString error;const auto envelope=it.value().toObject();
            const auto result=verifyManifest(QJsonDocument(envelope).toJson(),key,context,&release,&error);
            QCOMPARE(result,it.key()=="paired");
            if(!result)continue;
            QCOMPARE(release.asset.kind,AssetKind::Full);QCOMPARE(release.asset.fileName,QString("retail.7z"));
            QHash<QByteArray,QByteArray> values;
            for(const auto &line:QByteArray::fromBase64(envelope.value("payload").toString().toLatin1()).split('\n')){
                const auto separator=line.indexOf('=');if(separator>0)values.insert(line.left(separator),line.mid(separator+1));
            }
            QVERIFY(selectAsset(values,context,release,&error));QCOMPARE(release.asset.fileName,QString("native.zip"));
        }
    }
};
QTEST_GUILESS_MAIN(RetailArchiveTest)
#include "retail_archive_test.moc"
