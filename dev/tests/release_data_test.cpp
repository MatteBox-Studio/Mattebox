#include <QtTest>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include "runtime/update/release_data.h"
#include "runtime/update/launcher_service.h"
#include "runtime/update/native_io.h"

namespace fs=std::filesystem;
class ReleaseDataTest final:public QObject {
    Q_OBJECT
    static QJsonObject read(const QString &path){QFile file(path);if(!file.open(QIODevice::ReadOnly))return {};return QJsonDocument::fromJson(file.readAll()).object();}
    static bool write(const QString &path,const QByteArray &bytes){QFile file(path);return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size();}
    static bool write(const QString &path,const QJsonObject &value){return write(path,QJsonDocument(value).toJson());}
private slots:
    void replacesOnceAndPreservesLaterEditsAcrossRollback(){
        QTemporaryDir directory;const auto path=directory.filePath("user.json");QString error;
        QVERIFY(write(path,QJsonObject{{"value","custom"}}));
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value","first"}},ReleaseData::Policy::ReplaceOnce,"revision-1",&error));
        QCOMPARE(read(path)["value"].toString(),QString("first"));
        QVERIFY(ReleaseData::saveJsonFile(path,{{"value","user edit"}},&error));
        auto edited=read(path);
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value","first"}},ReleaseData::Policy::ReplaceOnce,"revision-1",&error));
        QCOMPARE(read(path)["value"].toString(),QString("user edit"));
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value","second"}},ReleaseData::Policy::ReplaceOnce,"revision-2",&error));
        QVERIFY(ReleaseData::saveJsonFile(path,{{"value","new user edit"}},&error));edited=read(path);
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value","first"}},ReleaseData::Policy::ReplaceOnce,"revision-1",&error));
        QCOMPARE(read(path)["value"].toString(),QString("new user edit"));
        QVERIFY(!ReleaseData::applyJsonFile(path,{{"value","changed silently"}},ReleaseData::Policy::ReplaceOnce,"revision-1",&error));
        QCOMPARE(read(path),edited);
    }
    void defaultsFollowOnlyUntouchedContentAndKeepResetReceipts(){
        QTemporaryDir directory;const auto path=directory.filePath("data.json");QString error;
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value",1}},ReleaseData::Policy::FollowDefaults,{},&error));
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value",2}},ReleaseData::Policy::FollowDefaults,{},&error));
        QCOMPARE(read(path)["value"].toInt(),2);
        auto edited=read(path);edited.insert("value",42);QVERIFY(write(path,edited));
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value",3}},ReleaseData::Policy::FollowDefaults,{},&error));
        QCOMPARE(read(path),edited);
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value",4}},ReleaseData::Policy::ReplaceOnce,"reset",&error));
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value",5}},ReleaseData::Policy::FollowDefaults,{},&error));
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value",4}},ReleaseData::Policy::ReplaceOnce,"reset",&error));
        QCOMPARE(read(path)["value"].toInt(),5);
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value",9}},ReleaseData::Policy::Preserve,{},&error));
        QCOMPARE(read(path)["value"].toInt(),5);
    }
    void failedCommitAndCorruptInputNeverConsumeRevision(){
        QTemporaryDir directory;const auto path=directory.filePath("data.json");QString error;
        QVERIFY(QDir().mkdir(path));
        QVERIFY(!ReleaseData::applyJsonFile(path,{{"value",1}},ReleaseData::Policy::ReplaceOnce,"retry",&error));
        QVERIFY(QDir().rmdir(path));
        QVERIFY(ReleaseData::applyJsonFile(path,{{"value",1}},ReleaseData::Policy::ReplaceOnce,"retry",&error));
        QVERIFY(write(path,QByteArray("corrupt original")));
        QVERIFY(!ReleaseData::applyJsonFile(path,{{"value",2}},ReleaseData::Policy::ReplaceOnce,"next",&error));
        QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),QByteArray("corrupt original"));
        QVERIFY(!ReleaseData::applyJsonFile(directory.filePath("reserved.json"),{{"_releaseData",QJsonObject{}}},ReleaseData::Policy::Preserve,{},&error));
    }
    void signedPublicationDrivesStartupAndTamperingRetainsUserData(){
        QFile fixture(QString::fromUtf8(FRAME_RELEASE_DATA_FIXTURE));QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto value=QJsonDocument::fromJson(fixture.readAll()).object();
        auto identity=NativeUpdate::applicationInstallIdentity();
        const auto key=QByteArray::fromBase64(value["publicKeyDer"].toString().toLatin1());identity.publicKey={key.begin(),key.end()};
        const auto rows=value["profiles"].toObject()[QString::fromStdString(identity.profile)].toArray();
        QTemporaryDir directory;const auto root=fs::u8path(directory.path().toUtf8().constData());
        const auto seed=[&](int index){
            std::string error;QVERIFY(NativeUpdate::removeOwnedTree(root/"runtime",&error));
            const auto row=rows[index].toObject();
            const auto put=[&](const fs::path &relative,const QByteArray &bytes){
                QVERIFY(NativeUpdate::makeDirectory((root/relative).parent_path(),&error));
                QVERIFY(NativeUpdate::durableWrite(root/relative,{bytes.constData(),std::size_t(bytes.size())},&error));
            };
            const auto files=row["files"].toObject();
            for(auto it=files.begin();it!=files.end();++it)put(fs::u8path(it.key().toUtf8().constData()),QByteArray::fromBase64(it.value().toString().toLatin1()));
            put("runtime/update.manifest",QByteArray::fromBase64(row["manifest"].toString().toLatin1()));
            put("runtime/update.signature",QByteArray::fromBase64(row["signature"].toString().toLatin1()));
        };
        QString error;const auto path=directory.filePath("config/demo.json");
        seed(0);QVERIFY2(ReleaseData::applyInstalled(root,identity,&error),qPrintable(error));QCOMPARE(read(path)["value"].toInt(),0);
        auto edited=read(path);edited.insert("value",99);QVERIFY(write(path,edited));
        seed(1);QVERIFY2(ReleaseData::applyInstalled(root,identity,&error),qPrintable(error));QCOMPARE(read(path)["value"].toInt(),1);
        edited=read(path);edited.insert("value",77);QVERIFY(write(path,edited));
        seed(2);QVERIFY2(ReleaseData::applyInstalled(root,identity,&error),qPrintable(error));QCOMPARE(read(path),edited);
        seed(0);QVERIFY2(ReleaseData::applyInstalled(root,identity,&error),qPrintable(error));QCOMPARE(read(path),edited);
        QVERIFY(write(directory.filePath("runtime/defaults/demo.json"),QJsonObject{{"value",666}}));
        QVERIFY(!ReleaseData::applyInstalled(root,identity,&error));QCOMPARE(read(path),edited);
    }
};
QTEST_GUILESS_MAIN(ReleaseDataTest)
#include "release_data_test.moc"
