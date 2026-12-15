#include <QtTest>
#include <QCryptographicHash>
#include <QFile>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTemporaryDir>
#include "runtime/update/package_contract.h"
#include "runtime/update/signature.h"

class UpdatePackageTest final : public QObject {
    Q_OBJECT
    QJsonObject fixture;
    static std::vector<std::uint8_t> decoded(const QJsonValue &value) {
        const auto data = QByteArray::fromBase64(value.toString().toLatin1()); return {data.begin(), data.end()};
    }
    static bool write(const QString &root, const std::filesystem::path &relative, const QByteArray &data) {
        const auto path = QDir(root).filePath(QString::fromUtf8(relative.generic_u8string().c_str()));
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
        QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    }
private slots:
    void exactBaseUsesSignedProgramIdentityWithoutWeakeningLegacyChecks(){
        NativeUpdate::Package current,incoming;
        current.product=incoming.product="CRoundedFrame";current.profile=incoming.profile="win-x64";
        current.manifestId=std::string(64,'a');current.releaseId=std::string(64,'b');
        incoming.kind="patch";incoming.baseId=current.manifestId;
        QVERIFY(NativeUpdate::matchesInstalledBase(current,incoming));
        incoming.baseId=std::string(64,'c');QVERIFY(!NativeUpdate::matchesInstalledBase(current,incoming));
        incoming.baseReleaseId=current.releaseId;QVERIFY(NativeUpdate::matchesInstalledBase(current,incoming));
        incoming.baseId=current.manifestId;incoming.baseReleaseId=std::string(64,'c');
        QVERIFY(!NativeUpdate::matchesInstalledBase(current,incoming));
        incoming.baseReleaseId.clear();incoming.baseId="*";QVERIFY(NativeUpdate::matchesInstalledBase(current,incoming));
        incoming.baseReleaseId=std::string(64,'c');QVERIFY(!NativeUpdate::matchesInstalledBase(current,incoming));
        incoming.baseReleaseId=current.releaseId;QVERIFY(NativeUpdate::matchesInstalledBase(current,incoming));
        incoming.profile="linux-x64";QVERIFY(!NativeUpdate::matchesInstalledBase(current,incoming));
    }
    void initTestCase() {
        QFile file(QStringLiteral(FRAME_UPDATE_PACKAGE_FIXTURE)); QVERIFY(file.open(QIODevice::ReadOnly));
        fixture = QJsonDocument::fromJson(file.readAll()).object(); QVERIFY(!fixture.isEmpty());
    }
    void signedPackageMatrixIsTransactionalAndPlatformIsolated() {
        const auto key = decoded(fixture.value("publicKeyDer"));
        for (const auto &entry : fixture.value("cases").toArray()) {
            const auto row = entry.toObject(); const auto bytes = decoded(row.value("manifest"));
            const std::string manifest(bytes.begin(), bytes.end());
            NativeUpdate::Package package; package.version = "unchanged"; std::string error;
            const auto profile = row.value("profile").toString().toStdString();
            const bool accepted = NativeUpdate::loadPackage(manifest, decoded(row.value("signature")), key, "CRoundedFrame", profile, &package, &error);
            QVERIFY2(accepted == row.value("valid").toBool(), qPrintable(row.value("name").toString() + ": " + QString::fromStdString(error)));
            if (!accepted) { QCOMPARE(package.version, std::string("unchanged")); continue; }
            QCOMPARE(package.files.size(), size_t(3)); QCOMPARE(package.version, std::string("0.3-release"));
            QCOMPARE(package.manifestId, QCryptographicHash::hash(QByteArray(manifest.data(), qsizetype(manifest.size())), QCryptographicHash::Sha256).toHex().toStdString());
            QVERIFY(!NativeUpdate::loadPackage(manifest + "x=1\n", decoded(row.value("signature")), key, "CRoundedFrame", profile, &package, &error));
            QVERIFY(!NativeUpdate::loadPackage(manifest, decoded(row.value("signature")), key, "CRoundedFrame", "other-platform", &package, &error));
        }
    }
    void payloadRejectsUnlistedFilesAndKeepsNoncriticalLocalDrift() {
        const auto key = decoded(fixture.value("publicKeyDer"));
        for (const auto &entry : fixture.value("cases").toArray()) {
            const auto row = entry.toObject(); if (!row.value("valid").toBool()) continue;
            const auto bytes = decoded(row.value("manifest")); NativeUpdate::Package package; std::string error;
            QVERIFY(NativeUpdate::loadPackage({bytes.begin(), bytes.end()}, decoded(row.value("signature")), key,
                "CRoundedFrame", row.value("profile").toString().toStdString(), &package, &error));
            QTemporaryDir stage, active; QVERIFY(stage.isValid()); QVERIFY(active.isValid());
            for (size_t i = 0; i < package.files.size(); ++i) {
                const auto &file = package.files[i]; const QByteArray content = i == 0 ? "launcher" : i == 1 ? "application" : "data";
                QVERIFY(write(active.path(), file.path, content));
                if (file.apply) QVERIFY(write(stage.path(), file.path, content));
            }
            const auto from = std::filesystem::u8path(stage.path().toUtf8().constData()), current = std::filesystem::u8path(active.path().toUtf8().constData());
            QVERIFY2(NativeUpdate::validatePayload(from, current, package, &error), error.c_str());
            if (package.kind == "patch") {
                QVERIFY(write(active.path(), package.files[2].path, "local edit"));
                QVERIFY(NativeUpdate::validatePayload(from, current, package, &error));
                QVERIFY(write(active.path(), package.files[0].path, "critical drift"));
                QVERIFY(!NativeUpdate::validatePayload(from, current, package, &error));
                QVERIFY(write(active.path(), package.files[0].path, "launcher"));
            }
            QVERIFY(write(stage.path(), "runtime/unlisted.txt", "extra"));
            QVERIFY(!NativeUpdate::validatePayload(from, current, package, &error));
        }
    }
    void completeExportChecksEverySignedFileEvenWhenInstalledFromAPatch(){
        const auto key=decoded(fixture.value("publicKeyDer"));
        for(const auto &entry:fixture.value("cases").toArray()){
            const auto row=entry.toObject();if(!row.value("valid").toBool())continue;
            const auto bytes=decoded(row.value("manifest"));NativeUpdate::Package package;std::string error;
            QVERIFY(NativeUpdate::loadPackage({bytes.begin(),bytes.end()},decoded(row.value("signature")),key,"CRoundedFrame",row.value("profile").toString().toStdString(),&package,&error));
            if(package.kind!="patch")continue;
            QTemporaryDir payload,active;for(size_t i=0;i<package.files.size();++i)QVERIFY(write(payload.path(),package.files[i].path,i==0?"launcher":i==1?"application":"data"));
            const auto stage=std::filesystem::u8path(payload.path().toUtf8().constData()),root=std::filesystem::u8path(active.path().toUtf8().constData());
            QVERIFY2(NativeUpdate::validateCompletePayload(stage,root,&package,&error),error.c_str());QCOMPARE(package.kind,std::string("full"));
            QVERIFY(write(payload.path(),package.files.back().path,"modified"));QVERIFY(!NativeUpdate::validateCompletePayload(stage,root,&package,&error));
        }
    }
    void rawDigestAndPortablePaths() {
        QCOMPARE(UpdateSignature::sha256Data("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        std::filesystem::path path;
        for (const auto *value : {"../x", "/x", "C:/x", "runtime/a/../../x", "runtime/CON", "runtime/a.", "runtime/a ", "runtime/a\\b", "runtime//a"})
            QVERIFY(!NativeUpdate::safeRelativePath(value, &path));
        QVERIFY(NativeUpdate::safeRelativePath("runtime/a b.txt", &path));
    }
};
QTEST_GUILESS_MAIN(UpdatePackageTest)
#include "update_package_test.moc"
