#include <QtTest>
#include <QTemporaryDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QScopedValueRollback>
#include "runtime/update/version_history.h"
#include "runtime/update/native_io.h"
#include "runtime/update/signature.h"
#include "runtime/update/stable_launcher.h"

namespace fs=std::filesystem;
class VersionHistoryTest final:public QObject {
    Q_OBJECT
    QJsonObject fixture;
    QJsonArray rows;
    NativeUpdate::InstallIdentity identity;
    static std::string data(const QJsonValue &value){return QByteArray::fromBase64(value.toString().toLatin1()).toStdString();}
    static fs::path path(const QString &value){return fs::u8path(value.toUtf8().constData());}
    static bool write(const fs::path &file,const std::string &bytes){
        return NativeUpdate::makeDirectory(file.parent_path(),nullptr)&&NativeUpdate::durableWrite(file,bytes,nullptr);
    }
    bool seed(const fs::path &root,int index){
        const auto row=rows[index].toObject();std::string error;
        if(!NativeUpdate::removeOwnedTree(root/"runtime",&error))return false;
        const auto files=row["files"].toObject();
        for(auto it=files.begin();it!=files.end();++it)if(!write(root/path(it.key()),data(it.value())))return false;
        return write(root/"runtime/update.manifest",data(row["manifest"]))&&write(root/"runtime/update.signature",data(row["signature"]));
    }
    std::string release(int index){return rows[index].toObject()["releaseId"].toString().toStdString();}
    NativeUpdate::Package package(int index){
        const auto row=rows[index].toObject();const auto signature=data(row["signature"]);
        NativeUpdate::Package result;std::string error;
        const bool okay=NativeUpdate::loadPackage(data(row["manifest"]),{signature.begin(),signature.end()},
            identity.publicKey,identity.product,identity.profile,&result,&error);
        if(!okay)QTest::qFail(error.c_str(),__FILE__,__LINE__);
        return result;
    }
    static fs::path store(const fs::path &root){return root/"config/runtime/updates/version-history";}
private slots:
    void initTestCase(){
        QFile input(QString::fromUtf8(FRAME_HISTORY_FIXTURE));QVERIFY(input.open(QIODevice::ReadOnly));
        fixture=QJsonDocument::fromJson(input.readAll()).object();
        const auto key=data(fixture["publicKeyDer"]);
#ifdef Q_OS_WIN
        const std::string profile="win-x64";
#else
        const std::string profile="linux-x64";
#endif
        identity={"CRoundedFrame",profile,{key.begin(),key.end()}};
        rows=fixture["profiles"].toObject()[QString::fromStdString(profile)].toArray();QCOMPARE(rows.size(),3);
    }
    void authenticatedMetadataAndNoUnconfirmedCandidateHistory(){
        QTemporaryDir temporary;const auto root=path(temporary.path());QVERIFY(seed(root,0));
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QCOMPARE(history.retention(),2);QVERIFY(history.save(&error));
        QVERIFY(history.entries().empty());
        QVERIFY(!history.markPublic(release(1),&error));
        QVERIFY(history.markPublic(release(0),&error));QVERIFY2(history.save(&error),error.c_str());
        QVERIFY(seed(root,1));auto entries=history.entries(&error);
        QCOMPARE(entries.size(),std::size_t(1));QCOMPARE(entries[0].releaseId,release(0));
        QVERIFY(entries[0].id.rfind("0.2-release_",0)==0);
        QVERIFY(!history.setRetention(0,&error));QVERIFY(!history.setRetention(11,&error));
        QVERIFY(history.pin(entries[0].id,true,&error));QVERIFY(history.entries()[0].pinned);
        QVERIFY(history.setRetention(1,&error));
        QVERIFY(history.markPublic(release(1),&error));QVERIFY(history.save(&error));
        QVERIFY(seed(root,2));QVERIFY(history.compact(false,&error));
        entries=history.entries();QCOMPARE(entries.size(),std::size_t(1));QVERIFY(entries[0].pinned);
        QVERIFY(history.remove(entries[0].id,&error));QVERIFY(history.entries().empty());
        QVERIFY(!history.remove("../outside",&error));QCOMPARE(history.pinnedCount().value(),std::size_t(0));
    }
    void snapshotProgressUsesPublicOwnerAndPreservesCounters(){
        QTemporaryDir temporary;const auto root=path(temporary.path());QVERIFY(seed(root,0));
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(history.markPublic(release(0),&error));
        std::vector<NativeUpdate::HistoryProgress> events;
        QVERIFY2(history.save(&error,[&](const auto &state){events.push_back(state);}),error.c_str());
        QVERIFY(!events.empty());
        bool copied=false;
        for(const auto &state:events){
            QVERIFY(!state.stage.empty());
            if(state.stage=="copy"&&state.files>0)copied=true;
        }
        QVERIFY(copied);
        QVERIFY(seed(root,1));
        QVERIFY2(history.switchTo(history.entries()[0].id,&error),error.c_str());
    }
    void switchPreservesUserFilesAndRootLauncherAndChecksTheWholeSnapshot(){
        QTemporaryDir temporary;const auto root=path(temporary.path());QVERIFY(seed(root,0));
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(write(root/"config/settings.ini","keep settings"));QVERIFY(write(root/"plugins/user.txt","keep plugin"));
        QVERIFY(history.markPublic(release(0),&error));QVERIFY(history.save(&error));
        QVERIFY(seed(root,2));QVERIFY(history.markPublic(release(2),&error));
        const auto entry=history.entries()[0];const auto executable=identity.product+(identity.profile=="win-x64"?".exe":"");
        QVERIFY2(history.switchTo(entry.id,&error),error.c_str());
        std::string bytes;QVERIFY(NativeUpdate::readBounded(root/"runtime/data.txt",1024,&bytes,&error));QCOMPARE(bytes,std::string("data 0"));
        QVERIFY(NativeUpdate::readBounded(root/executable,1024,&bytes,&error));QCOMPARE(bytes,std::string("new stable launcher"));
        QVERIFY(NativeUpdate::readBounded(root/"config/settings.ini",1024,&bytes,&error));QCOMPARE(bytes,std::string("keep settings"));
        QVERIFY(fs::exists(root/"plugins/user.txt"));
        auto old=package(0);
        for(auto &file:old.files){
            if(file.path==fs::path(executable)){
                file.apply=false;QVERIFY(NativeUpdate::installedFileMatches(root,file,old));
            }
        }
        QVERIFY(write(store(root)/"stable-launcher.signature","tampered"));
        QVERIFY(!NativeUpdate::stableLauncherMatches(root,old));
        QVERIFY2(history.recover(&error),error.c_str());
        const auto next=history.entries()[0];
        QVERIFY(write(store(root)/"snapshots"/next.id/"launcher","tampered"));
        QVERIFY(!history.switchTo(next.id,&error));
        QVERIFY(NativeUpdate::readBounded(root/"runtime/data.txt",1024,&bytes,&error));QCOMPARE(bytes,std::string("data 0"));
    }
    void deltaStorageKeepsMetadataAndProtectsOnlyChangedDependencies(){
        QTemporaryDir temporary;const auto root=path(temporary.path()),stage=root/"staging";
        QVERIFY(seed(root,0));QVERIFY(seed(stage,1));
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(history.markPublic(release(0),&error));
        QVERIFY2(history.protect(stage,package(1),&error),error.c_str());
        QVERIFY(seed(root,1));QVERIFY2(history.compact(true,&error),error.c_str());
        const auto entry=history.entries()[0];const auto snapshot=store(root)/"snapshots"/entry.id;
        QVERIFY(fs::exists(snapshot/"runtime/update.manifest"));
        QVERIFY(!fs::exists(snapshot/"runtime/common.bin"));
        QVERIFY(fs::exists(snapshot/"runtime/data.txt"));
        // Drift in an unrelated shared file cannot block an incremental update,
        // but explicit switching must still validate that full dependency.
        QVERIFY(write(root/"runtime/common.bin","unrelated local drift"));
        auto incoming=package(2);incoming.kind="patch";
        for(auto &file:incoming.files)file.apply=file.path==fs::path("runtime/data.txt");
        QVERIFY2(history.protect(stage,incoming,&error),error.c_str());
        QVERIFY(!history.switchTo(entry.id,&error));
    }
    void compactedActiveSnapshotRetainsIndependentSignedIdentityForNextUpdate(){
        QTemporaryDir temporary;const auto root=path(temporary.path()),stage=root/"staging";
        QVERIFY(seed(root,0));
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(history.markPublic(release(0),&error));QVERIFY(history.save(&error));
        QVERIFY2(history.compact(true,&error),error.c_str());
        std::size_t snapshots=0;
        for(const auto &entry:fs::directory_iterator(store(root)/"snapshots")){
            if(!entry.is_directory())continue;
            ++snapshots;
            QVERIFY(fs::is_regular_file(entry.path()/"runtime/update.manifest"));
            QVERIFY2(fs::is_regular_file(entry.path()/"runtime/update.signature"),"Compaction discarded half of the signed snapshot identity");
        }
        QCOMPARE(snapshots,std::size_t(1));
        QVERIFY(seed(stage,2));
        QVERIFY2(history.protect(stage,package(2),&error),error.c_str());
        QVERIFY(seed(root,2));
        QVERIFY(!history.entries().empty());
        QVERIFY2(history.validate(history.entries()[0].id,&error),error.c_str());
    }
    void legacySharedSignatureUsesOnlyIdenticalAuthenticatedActiveMetadata(){
        for(int corruption:{0,1,2}){
            QTemporaryDir temporary;const auto root=path(temporary.path()),stage=root/"staging";
            QVERIFY(seed(root,0));QVERIFY(seed(stage,1));
            NativeUpdate::VersionHistory history(root,identity);std::string error;
            QVERIFY(history.markPublic(release(0),&error));QVERIFY(history.save(&error));
            QVERIFY2(history.compact(true,&error),error.c_str());
            const auto snapshot=fs::directory_iterator(store(root)/"snapshots")->path();
            QVERIFY(fs::remove(snapshot/"runtime/update.signature"));
            if(corruption==1)QVERIFY(seed(root,1));
            if(corruption==2)QVERIFY(write(root/"runtime/update.signature","invalid"));
            if(corruption){QVERIFY(!history.protect(stage,package(1),&error));continue;}
            QVERIFY2(history.protect(stage,package(1),&error),error.c_str());
            QVERIFY(fs::is_regular_file(snapshot/"runtime/update.signature"));
            QVERIFY(seed(root,1));QVERIFY(!history.entries().empty());
            QVERIFY2(history.validate(history.entries()[0].id,&error),error.c_str());
        }
    }
    void stableLauncherProofCannotBypassRuntimeOrChangedLauncherVerification(){
        QTemporaryDir temporary;const auto root=path(temporary.path());QVERIFY(seed(root,2));
        std::string error;QVERIFY2(NativeUpdate::rememberStableLauncher(root,identity,&error),error.c_str());
        auto old=package(0);
        const auto executable=identity.product+(identity.profile=="win-x64"?".exe":"");
        bool checkedRoot=false,checkedRuntime=false;
        for(auto file:old.files){
            if(file.path==fs::path(executable)){
                QVERIFY(!NativeUpdate::installedFileMatches(root,file,old));
                file.apply=false;QVERIFY(NativeUpdate::installedFileMatches(root,file,old));
                file.critical=false;QVERIFY(!NativeUpdate::installedFileMatches(root,file,old));
                checkedRoot=true;
            }else if(file.critical){
                QVERIFY(write(root/file.path,"corrupt runtime executable"));
                file.apply=false;QVERIFY(!NativeUpdate::installedFileMatches(root,file,old));
                checkedRuntime=true;
            }
        }
        QVERIFY(checkedRoot);QVERIFY(checkedRuntime);
        auto foreign=old;foreign.product="OtherProduct";
        QVERIFY(!NativeUpdate::stableLauncherMatches(root,foreign));
        foreign=old;foreign.profile=identity.profile=="win-x64"?"linux-x64":"win-x64";
        QVERIFY(!NativeUpdate::stableLauncherMatches(root,foreign));
        foreign=old;foreign.verificationKey.clear();
        QVERIFY(!NativeUpdate::stableLauncherMatches(root,foreign));
        QVERIFY(write(root/executable,"corrupt retained launcher"));
        QVERIFY(!NativeUpdate::stableLauncherMatches(root,old));
    }
    void invalidSignatureCannotBecomePublicOrSelectable(){
        QTemporaryDir temporary;const auto root=path(temporary.path());QVERIFY(seed(root,0));
        QVERIFY(write(root/"runtime/update.signature","invalid"));
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(!history.markPublic(release(0),&error));QVERIFY(history.entries().empty());
    }
    void pinOverflowBlocksUpdateButNotExplicitVersionSwitch(){
        QTemporaryDir temporary;const auto root=path(temporary.path());QVERIFY(seed(root,0));
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(history.markPublic(release(0),&error));QVERIFY(history.save(&error));
        QVERIFY(seed(root,1));QVERIFY(history.markPublic(release(1),&error));QVERIFY(history.save(&error));
        QVERIFY(seed(root,2));auto entries=history.entries();QCOMPARE(entries.size(),std::size_t(2));
        for(const auto &entry:entries)QVERIFY(history.pin(entry.id,true,&error));
        QVERIFY(history.setRetention(1,&error));QCOMPARE(history.pinnedCount().value(),std::size_t(2));
        QVERIFY(!history.protect(root/"staging",package(2),&error));
        QVERIFY2(history.switchTo(entries[0].id,&error),error.c_str());
        QVERIFY(history.recover(&error));
    }
    void affectedCorruptionIsQuarantinedWithoutBlockingAnUpdate(){
        QTemporaryDir temporary;const auto root=path(temporary.path()),stage=root/"staging";
        QVERIFY(seed(root,0));QVERIFY(seed(stage,1));
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(history.markPublic(release(0),&error));QVERIFY(history.protect(stage,package(1),&error));
        QVERIFY(seed(root,1));QVERIFY(history.compact(true,&error));
        const auto entry=history.entries()[0];
        QVERIFY(write(root/"runtime/common.bin","corrupt shared dependency"));
        auto incoming=package(2);incoming.kind="patch";
        for(auto &file:incoming.files){
            file.apply=file.path==fs::path("runtime/common.bin");
            if(file.apply)file.sha256=std::string(64,'a');
        }
        QVERIFY2(history.protect(stage,incoming,&error),error.c_str());
        QVERIFY(!fs::exists(store(root)/"snapshots"/entry.id));
        QVERIFY(fs::exists(store(root)/"quarantine"/entry.id/"inventory"));
        QVERIFY(!history.switchTo(entry.id,&error));
        QVERIFY2(history.protect(stage,incoming,&error),error.c_str());
    }
    void interruptedSwitchRestoresOldRuntimeButCommittedSwitchKeepsNewRuntime(){
        for(const bool committed:{false,true}){
            QTemporaryDir temporary;const auto root=path(temporary.path());QVERIFY(seed(root,0));
            const auto tx=root/".frame-version-switch";
            QVERIFY(NativeUpdate::makeDirectory(tx/"old",nullptr));
            fs::rename(root/"runtime",tx/"old/runtime");
            QVERIFY(seed(root,1));QVERIFY(write(tx/"prepared","interrupted-test\n"));
            if(committed)QVERIFY(write(tx/"committed","1\n"));
            QVERIFY(write(root/"config/settings.ini","keep user settings"));
            NativeUpdate::VersionHistory history(root,identity);std::string error,bytes;
            bool barrierCalled=false;
            QCOMPARE(history.recover(&error,[&]{barrierCalled=true;return false;}),committed);
            QCOMPARE(barrierCalled,!committed);
            if(!committed)QVERIFY(fs::exists(tx));
            QVERIFY2(history.recover(&error),error.c_str());
            QVERIFY(NativeUpdate::readBounded(root/"runtime/data.txt",1024,&bytes,&error));
            QCOMPARE(bytes,std::string(committed?"data 1":"data 0"));
            QVERIFY(NativeUpdate::readBounded(root/"config/settings.ini",1024,&bytes,&error));
            QCOMPARE(bytes,std::string("keep user settings"));
            QVERIFY2(history.recover(&error),error.c_str());
            QVERIFY(!fs::exists(tx));
        }
    }
    void oldTargetWithoutCapabilitiesReceivesCompleteSnapshotsAndLegacyIndexes(){
        QScopedValueRollback<NativeUpdate::InstallIdentity> restoreIdentity(identity);
        QScopedValueRollback<QJsonArray> restoreRows(rows);
        const auto legacyPath=QString::fromUtf8(FRAME_HISTORY_FIXTURE).replace("update_history_current.json","update_history_legacy.json");
        QFile input(legacyPath);QVERIFY(input.open(QIODevice::ReadOnly));
        const auto legacy=QJsonDocument::fromJson(input.readAll()).object();
        const auto key=data(legacy["publicKeyDer"]);identity.publicKey={key.begin(),key.end()};
        rows=legacy["profiles"].toObject()[QString::fromStdString(identity.profile)].toArray();
        QCOMPARE(rows.size(),3);
        QTemporaryDir temporary;const auto root=path(temporary.path());
        QVERIFY(seed(root,0));NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(package(0).snapshotStorageFormat.empty());
        QVERIFY(history.markPublic(release(0),&error));QVERIFY2(history.save(&error),error.c_str());
        QVERIFY(seed(root,1));QVERIFY(history.markPublic(release(1),&error));
        const auto old=history.entries()[0];QVERIFY(history.pin(old.id,true,&error));
        QVERIFY2(history.compact(false,&error),error.c_str());
        QVERIFY(fs::exists(store(root)/"pins"/release(0).substr(0,8)/"id"));
        // Migration normalizes the old directory ID; release identity and its
        // pin survive. The menu reloads that same canonical inventory.
        const auto migrated=history.entries();QCOMPARE(migrated.size(),std::size_t(1));
        QCOMPARE(migrated[0].releaseId,release(0));QVERIFY(migrated[0].pinned);
        QVERIFY2(history.switchTo(migrated[0].id,&error),error.c_str());
        QCOMPARE(history.pinnedCount().value(),std::size_t(1));
        QVERIFY(fs::is_directory(store(root)/"pins"/release(0)));
        QVERIFY(fs::is_empty(store(root)/"pins"/release(0)));
        QVERIFY(!fs::exists(store(root)/"pins"/release(0).substr(0,8)));
        for(const auto &entry:history.entries()){
            const auto snapshot=store(root)/"snapshots"/entry.id;
            QVERIFY(fs::is_regular_file(snapshot/"runtime/common.bin"));
            QVERIFY2(history.validate(entry.id,&error),error.c_str());
        }
    }
    void legacyAndShortDuplicatePinsConvergeAndCorruptionFailsClosed(){
        QTemporaryDir temporary;const auto root=path(temporary.path());QVERIFY(seed(root,0));
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(history.markPublic(release(0),&error));QVERIFY(history.save(&error));
        QVERIFY(seed(root,1));const auto entry=history.entries()[0];
        QVERIFY(history.pin(entry.id,true,&error));
        QVERIFY(NativeUpdate::makeDirectory(store(root)/"pins"/release(0),nullptr));
        QCOMPARE(history.pinnedCount().value(),std::size_t(1));
        QVERIFY2(history.compact(true,&error),error.c_str());
        QVERIFY(!fs::exists(store(root)/"pins"/release(0)));
        QVERIFY(history.pin(entry.id,false,&error));
        QCOMPARE(history.pinnedCount().value(),std::size_t(0));
        QVERIFY(write(store(root)/"pins"/release(0).substr(0,8)/"id","invalid"));
        QVERIFY(!history.pinnedCount().has_value());
        QVERIFY(!history.protect(root/"staging",package(2),&error));
        QVERIFY(fs::exists(store(root)/"snapshots"/entry.id));
    }
};
QTEST_GUILESS_MAIN(VersionHistoryTest)
#include "version_history_test.moc"
