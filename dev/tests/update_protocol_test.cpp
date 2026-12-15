#include <QtTest>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include "runtime/update/manifest.h"
#include "runtime/update/versions.h"
#include "runtime/update/signature.h"

class UpdateProtocolTest final : public QObject {
    Q_OBJECT
    QJsonObject vectors;
private slots:
    void initTestCase(){
        QFile file(QStringLiteral(FRAME_UPDATE_FIXTURE));QVERIFY(file.open(QIODevice::ReadOnly));
        vectors=QJsonDocument::fromJson(file.readAll()).object();QVERIFY(!vectors.isEmpty());
    }
    void sourceVersionOrderAndAliases(){
        const QStringList ordered={"3.0-alpha-1","3.0-alpha-2","3.0-beta-1","3.0-beta-12","3.0-release","3.1","4.0-alpha-1"};
        for(int i=1;i<ordered.size();++i)QVERIFY(UpdateVersions::compareApplicationVersions(ordered[i],ordered[i-1])>0);
        QCOMPARE(UpdateVersions::compareApplicationVersions("v03.00-bata-01","3.0-beta-1"),0);
        QCOMPARE(UpdateVersions::compareApplicationVersions("3.0+build.2","3.0-release"),0);
        QVERIFY(UpdateVersions::compareApplicationVersions("999999999999999999.0","999999999999999998.9")>0);
        for(const auto &value:{"nightly","3","3.0-release-1","3.0/../x"})QVERIFY(!UpdateVersions::isValid(value));
    }
    void completeVersionOrderAndReplacementMatrix(){
        QFile file(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_FIXTURE)).absolutePath()).filePath("update_version_matrix.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));const auto matrix=QJsonDocument::fromJson(file.readAll()).object();
        const auto ordered=matrix.value("ordered").toArray();QVERIFY(ordered.size()>20);
        for(int left=0;left<ordered.size();++left)for(int right=0;right<ordered.size();++right){
            const QString a=ordered[left].toString(),b=ordered[right].toString();
            QVERIFY(UpdateVersions::isValid(a));
            QCOMPARE(UpdateVersions::compareApplicationVersions(a,b),(left>right)-(left<right));
            UpdateProtocol::Context context{b,QString(64,'a'),"win-x64"};
            QCOMPARE(UpdateProtocol::isUpdate(context,a,QString(64,'a')),left>right);
            QCOMPARE(UpdateProtocol::isUpdate(context,a,QString(64,'b')),left>=right);
        }
        for(const auto &entry:matrix.value("equivalent").toArray()){
            const auto pair=entry.toArray();QCOMPARE(UpdateVersions::compareApplicationVersions(pair[0].toString(),pair[1].toString()),0);
        }
        for(const auto &entry:matrix.value("invalid").toArray())QVERIFY(!UpdateVersions::isValid(entry.toString()));
        UpdateProtocol::Context legacy{"0.2-beta-10",{},"linux-x64"};
        QVERIFY(!UpdateProtocol::isUpdate(legacy,"0.2-beta-10",QString(64,'b')));
        QVERIFY(UpdateProtocol::isUpdate(legacy,"0.2-beta-11",QString(64,'b')));
        UpdateProtocol::Context offline{"0.12",QString(64,'c'),"win-x64",{QString(64,'a'),QString(64,'b')}};
        QVERIFY(!UpdateProtocol::isUpdate(offline,"0.12",QString(64,'a')));
        QVERIFY(!UpdateProtocol::isUpdate(offline,"0.12",QString(64,'b')));
        QVERIFY(UpdateProtocol::isUpdate(offline,"0.12",QString(64,'d')));
    }
    void signedSelectionMatrix(){
        const auto key=QByteArray::fromBase64(vectors.value("publicKeyDer").toString().toLatin1());
        for(auto entry:vectors.value("cases").toArray()){
            const auto row=entry.toObject(),ctx=row.value("context").toObject();
            UpdateProtocol::Context context{ctx.value("currentVersion").toString(),ctx.value("currentReleaseId").toString(),ctx.value("profile").toString()};
            UpdateProtocol::Release result;result.latestVersion="unchanged";QString error;
            const bool valid=UpdateProtocol::verifyManifest(QJsonDocument(row.value("envelope").toObject()).toJson(QJsonDocument::Compact),key,context,&result,&error);
            QVERIFY2(valid==row.value("valid").toBool(),qPrintable(row.value("name").toString()+": "+error));
            if(!valid){QCOMPARE(result.latestVersion,QString("unchanged"));continue;}
            QCOMPARE(int(result.asset.kind),row.value("kind").toInt());QCOMPARE(result.updateAvailable,result.asset.kind!=UpdateProtocol::AssetKind::None);
            QVERIFY(result.notes.contains("Resume and verify"));
            if(row.value("name").toString()=="baseline-full-bridge"){
                QCOMPARE(result.asset.targetVersion,QString("3.0-release"));QVERIFY(result.asset.baselineFallback);
            }
        }
    }
    void signedExactContentIdentitySelectsCompatibleFallbackWithoutAcceptingCorruption(){
        QFile file(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_FIXTURE)).absolutePath()).filePath("update_exact_bases.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));const auto fixture=QJsonDocument::fromJson(file.readAll()).object();
        const auto key=QByteArray::fromBase64(fixture.value("publicKeyDer").toString().toLatin1());
        for(const auto &value:fixture.value("cases").toArray()){
            const auto row=value.toObject(),source=row.value("context").toObject();
            UpdateProtocol::Context context{source.value("currentVersion").toString(),source.value("currentReleaseId").toString(),source.value("profile").toString()};
            UpdateProtocol::Release result;result.latestVersion="unchanged";QString error;
            const auto valid=UpdateProtocol::verifyManifest(QJsonDocument(row.value("envelope").toObject()).toJson(),key,context,&result,&error);
            QVERIFY2(valid==row.value("valid").toBool(),qPrintable(row.value("name").toString()+": "+error));
            if(!valid){QCOMPARE(result.latestVersion,QString("unchanged"));continue;}
            QCOMPARE(int(result.asset.kind),row.value("kind").toInt());
            if(!row.value("filename").toString().isEmpty())QCOMPARE(result.asset.fileName,row.value("filename").toString());
        }
    }
    void tamperingAndInvalidTrustFailClosed(){
        auto envelope=vectors.value("cases").toArray().first().toObject().value("envelope").toObject();
        const auto key=QByteArray::fromBase64(vectors.value("publicKeyDer").toString().toLatin1());
        UpdateProtocol::Context context{"3.0-beta-1",QString(64,'a'),"win-x64"};UpdateProtocol::Release result;QString error;
        const auto verify=[&](const QJsonObject &object,const QByteArray &trust){return UpdateProtocol::verifyManifest(QJsonDocument(object).toJson(),trust,context,&result,&error);};
        QVERIFY(!verify(envelope,{}));QVERIFY(!verify(envelope,"not a key"));
        auto changed=envelope;changed["payload"]=(QByteArray::fromBase64(envelope.value("payload").toString().toLatin1())+"x=1\n").toBase64().constData();
        QVERIFY(!verify(changed,key));changed=envelope;changed["schema"]=2;QVERIFY(!verify(changed,key));
        changed=envelope;changed["signature"]="not base64";QVERIFY(!verify(changed,key));
        QVERIFY(!UpdateProtocol::verifyManifest(QByteArray(256*1024+1,'x'),key,context,&result,&error));
        context.currentVersion="invalid";QVERIFY(!verify(envelope,key));
    }
    void nativeStreamingHashAndCopyAgree(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto source=directory.filePath("payload.bin"),target=directory.filePath("copied.bin");
        QByteArray payload(1024*1024+7,'x');payload[20]='y';QFile file(source);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(payload),qint64(payload.size()));file.close();
        const auto digest=UpdateSignature::sha256File(std::filesystem::u8path(source.toUtf8().constData()),std::filesystem::u8path(target.toUtf8().constData()));
        QCOMPARE(QString::fromStdString(digest),QString::fromLatin1(QCryptographicHash::hash(payload,QCryptographicHash::Sha256).toHex()));
        QFile copied(target);QVERIFY(copied.open(QIODevice::ReadOnly));QCOMPARE(copied.readAll(),payload);
    }
};
QTEST_GUILESS_MAIN(UpdateProtocolTest)
#include "update_protocol_test.moc"
