#include <QtTest>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QStandardPaths>
#include "runtime/runtime_paths.h"
#include "generated_application_info.h"
#include "runtime/first_screen_codec.h"
#include "runtime/imported/user_data_crypto.h"
#include "runtime/tab_manifest_store.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSysInfo>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QSemaphore>
#include <QMutex>
#include <QLockFile>

class RuntimePathsTest final:public QObject {
    Q_OBJECT
    static void write(const QString &path,const QByteArray &bytes){
        QDir().mkpath(QFileInfo(path).absolutePath());QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(bytes),qint64(bytes.size()));
    }
private slots:
    void tabLocationDecodesLegacyAndCompressedFirstScreens(){
        const QVariantMap screen{{"schema",1},{"directory","/sample"},{"rows",QVariantList{QVariantMap{{"name",QString(200,QLatin1Char('x'))}}}}};
        const auto raw=QJsonDocument::fromVariant(screen).toJson(QJsonDocument::Compact);const auto compressed=FirstScreenCodec::encode(screen);
        QVERIFY(compressed.startsWith("FSSZ1"));
        for(const auto &bytes:{raw,compressed}){
            const QVariantMap tab{{"directory","/sample"},{"firstScreen",QString::fromLatin1(bytes.toBase64())}};
            const QVariantMap manifest{{"schema",1},{"current",0},{"tabs",QVariantList{tab}}};
            QCOMPARE(RuntimePaths::tabManifestLocation(manifest).value("firstScreen").toMap(),screen);
        }
    }
    void tabManifestWorkerCoalescesAndFlushes(){
        QSemaphore started,release;QMutex mutex;QList<int> written;const auto unblock=qScopeGuard([&]{release.release();});
        const auto writer=[&](const QString &,const QVariantMap &value,const std::atomic_bool *cancel){
            const int generation=value.value("current").toInt();if(generation==1){started.release();release.acquire();}
            if(cancel->load())return false;QMutexLocker guard(&mutex);written.append(generation);return true;
        };
        const auto value=[](int current){return QVariantMap{{"schema",1},{"current",current},{"tabs",QVariantList{}}};};
        TabManifestStore store(value(0),nullptr,writer);QVERIFY(store.submit(value(1)));QVERIFY(started.tryAcquire(1,3000));
        bool replacedCompleted=false,replacedSuccess=true;
        QVERIFY(store.submit(value(2),this,[&](bool okay){replacedSuccess=okay;replacedCompleted=true;}));QVERIFY(store.submit(value(3)));bool completed=false,success=false;
        QVERIFY(store.flush(this,[&](bool okay){success=okay;completed=true;}));QVERIFY(!completed);release.release();
        QTRY_VERIFY_WITH_TIMEOUT(completed,5000);QVERIFY(success);QVERIFY(replacedCompleted);QVERIFY(!replacedSuccess);QVERIFY(store.idle());QMutexLocker guard(&mutex);QCOMPARE(written,QList<int>({1,3}));
    }
    void tabManifestWorkerHonorsLockAndPreservesOnFailure(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QVariantMap initial{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/before"}}}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",initial));QLockFile lock(RuntimePaths::userDataKeyFile()+".lock");lock.setStaleLockTime(0);QVERIFY(lock.tryLock(0));
        TabManifestStore store(initial);auto changed=initial;changed["tabs"]=QVariantList{QVariantMap{{"directory","/after"}}};
        bool finished=false,success=false;QVERIFY(store.submit(changed,this,[&](bool okay){success=okay;finished=true;}));
        QTest::qWait(50);QVERIFY(!finished);QTemporaryDir other;QString error;
        QVERIFY(!RuntimePaths::initialize(other.path(),false,&error));QVERIFY(!error.isEmpty());QCOMPARE(RuntimePaths::applicationRoot(),QDir(data.path()).absolutePath());
        lock.unlock();QTRY_VERIFY_WITH_TIMEOUT(finished,5000);QVERIFY(success);
        bool okay=false;QCOMPARE(RuntimePaths::userData("fileBrowser/tabs",&okay).toMap(),changed);QVERIFY(okay);
        const auto path=RuntimePaths::userDataFile("fileBrowser/tabs");QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));auto corrupt=file.readAll();file.close();corrupt[corrupt.size()-1]^=1;write(path,corrupt);
        finished=false;QVERIFY(store.submit(initial,this,[&](bool result){success=result;finished=true;}));QTRY_VERIFY_WITH_TIMEOUT(finished,5000);QVERIFY(!success);
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),corrupt);
    }
    void tabManifestRejectsConcurrentChanges(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QVariantMap initial{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/before"}}}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",initial));bool okay=false;const auto baseline=RuntimePaths::tabManifestSnapshot(&okay);QVERIFY(okay);
        TabManifestStore store(initial,nullptr,{},baseline);auto external=initial;external["tabs"]=QVariantList{QVariantMap{{"directory","/external"}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",external));auto local=initial;local["tabs"]=QVariantList{QVariantMap{{"directory","/local"}}};
        bool finished=false,success=true;QVERIFY(store.submit(local,this,[&](bool result){success=result;finished=true;}));QTRY_VERIFY_WITH_TIMEOUT(finished,5000);QVERIFY(!success);
        QCOMPARE(RuntimePaths::userData("fileBrowser/tabs",&okay).toMap(),external);QVERIFY(okay);
    }
    void tabManifestRejectsReinitializedRoot(){
        QTemporaryDir first,second;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(first.path(),false));
        const QVariantMap initial{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/before"}}}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",initial));TabManifestStore store(initial);
        QVERIFY(RuntimePaths::initialize(second.path(),false));QVERIFY(RuntimePaths::initialize(first.path(),false));
        auto changed=initial;changed["tabs"]=QVariantList{QVariantMap{{"directory","/after"}}};bool finished=false,success=true;
        QVERIFY(store.submit(changed,this,[&](bool result){success=result;finished=true;}));QTRY_VERIFY_WITH_TIMEOUT(finished,5000);QVERIFY(!success);
        bool okay=false;QCOMPARE(RuntimePaths::userData("fileBrowser/tabs",&okay).toMap(),initial);QVERIFY(okay);
    }
    void tabManifestRebasesVolumeLabels(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QVariantMap initial{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/before"}}}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",initial));bool okay=false;const auto baseline=RuntimePaths::tabManifestSnapshot(&okay);QVERIFY(okay);
        TabManifestStore store(initial,nullptr,{},baseline);const QVariantMap external{{"C","external"}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/location",QVariantMap{{"directory","/before"},{"volumeLabels",external}}));
        bool finished=false,success=false;QVERIFY(store.submit(initial,this,[&](bool result){success=result;finished=true;}));QTRY_VERIFY_WITH_TIMEOUT(finished,5000);QVERIFY(success);
        QCOMPARE(RuntimePaths::tabManifestSnapshot(&okay).value("volumeLabels").toMap(),external);QVERIFY(okay);
        finished=false;const QVariantMap local{{"C","local"}};QVERIFY(store.updateLocation(QVariantMap{{"directory","/before"},{"volumeLabels",local}},this,[&](bool result){success=result;finished=true;}));
        QTRY_VERIFY_WITH_TIMEOUT(finished,5000);QVERIFY(success);QCOMPARE(RuntimePaths::tabManifestSnapshot(&okay).value("volumeLabels").toMap(),local);QVERIFY(okay);
    }
    void tabRecoveryPreservesAuthenticatedManifest(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QVariantMap initial{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/private-location"}}}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",initial));QString id;QVERIFY(RuntimePaths::writeTabRecovery(data.path(),initial,&id));
        bool okay=false;QCOMPARE(RuntimePaths::tabRecoveryRecords(&okay),QStringList{id});QVERIFY(okay);QCOMPARE(RuntimePaths::tabRecoveryRecord(id,&okay),initial);QVERIFY(okay);
        const auto path=QDir(RuntimePaths::folderTabCacheDirectory()).filePath(QStringLiteral("recovery-")+id+QStringLiteral(".bin"));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));auto bytes=file.readAll();file.close();QVERIFY(!bytes.contains("/private-location"));
        bytes[bytes.size()-1]^=1;write(path,bytes);QVERIFY(RuntimePaths::tabRecoveryRecord(id,&okay).isEmpty());QVERIFY(!okay);QVERIFY(!RuntimePaths::removeTabRecovery(id));QVERIFY(QFileInfo::exists(path));
    }
    void tabRecoveryRunsAsynchronously(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QVariantMap initial{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/before"}}}}};QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",initial));
        TabManifestStore store(initial);bool finished=false,success=false;QString id;
        QVERIFY(store.writeRecovery(initial,this,[&](bool result,QString saved){success=result;id=std::move(saved);finished=true;}));
        QVERIFY(!store.writeRecovery(initial,this,[](bool,QString){}));QTRY_VERIFY_WITH_TIMEOUT(finished,5000);QVERIFY(success);bool okay=false;
        QCOMPARE(RuntimePaths::tabRecoveryRecord(id,&okay),initial);QVERIFY(okay);
    }
    void tabRecoveryCapacityPreservesExistingRecords(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QVariantMap initial{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/before"}}}}};QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",initial));
        QString first;for(int i=0;i<256;++i){QString id;QVERIFY(RuntimePaths::writeTabRecovery(data.path(),initial,&id));if(first.isEmpty())first=id;}
        QString rejected=QStringLiteral("sentinel");QVERIFY(!RuntimePaths::writeTabRecovery(data.path(),initial,&rejected));QVERIFY(rejected.isEmpty());bool okay=false;
        QCOMPARE(RuntimePaths::tabRecoveryRecords(&okay).size(),256);QVERIFY(okay);QCOMPARE(RuntimePaths::tabRecoveryRecord(first,&okay),initial);QVERIFY(okay);
    }
    void tabStoragePerformanceProbe(){
        if(!qEnvironmentVariableIsSet("FRAME_TAB_STORAGE_BENCH"))QSKIP("Diagnostic probe is opt-in");
        const int count=qEnvironmentVariableIntValue("FRAME_TAB_STORAGE_COUNT"),screenBytes=qEnvironmentVariableIntValue("FRAME_TAB_STORAGE_SCREEN");
        QVERIFY(count>0&&count<=256&&screenBytes>=0&&qint64(count)*screenBytes<=256*1024);
        QTemporaryDir data;const auto previousRoot=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previousRoot,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVariantList tabs;for(int i=0;i<count;++i){const auto directory=QString("/benchmark/tab-%1").arg(i);QVariantList rows;
            for(int j=0;j<screenBytes/190;++j){const auto name=QString("item-%1.txt").arg(j,4,10,QLatin1Char('0'));
                rows.append(QVariantMap{{"name",name},{"path",directory+'/'+name},{"parentPath",directory},{"folder",false},{"bytes",4096},{"modified",1700000000000LL}});}
            const auto screen=QJsonDocument::fromVariant(QVariantMap{{"schema",1},{"directory",directory},{"rows",rows}}).toJson(QJsonDocument::Compact).toBase64();
            tabs.append(QVariantMap{{"directory",directory},{"mode",1},{"sort",0},{"descending",false},{"expanded",QStringList{}},{"x",0},{"y",0},{"anchor",QString()},{"offset",0},
                {"firstScreen",QString::fromLatin1(screen)}});}
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",QVariantMap{{"schema",1},{"current",0},{"tabs",tabs}}));
        QFile ready(qEnvironmentVariable("FRAME_TAB_STORAGE_READY"));if(!ready.fileName().isEmpty()){QVERIFY(ready.open(QIODevice::WriteOnly));QCOMPARE(ready.write("ready"),qint64(5));ready.close();}
        QJsonArray durations;bool okay=false;for(int i=0;i<30;++i){
            QElapsedTimer elapsed;elapsed.start();auto location=RuntimePaths::userData("fileBrowser/location",&okay).toMap();QVERIFY(okay);
            location.insert("scrollY",i+1);QVERIFY(RuntimePaths::setUserData("fileBrowser/location",location));durations.append(double(elapsed.nsecsElapsed())/1000000.0);
        }
        qInfo().noquote()<<"TAB_STORAGE_BENCH"<<QJsonDocument(QJsonObject{{"tabs",count},{"screenBytesPerTab",screenBytes},
            {"encryptedBytes",QFileInfo(RuntimePaths::userDataFile("fileBrowser/tabs")).size()},{"elapsedMs",durations}}).toJson(QJsonDocument::Compact);
    }
    void browserRecordsConsolidateWithoutLosingLegacyValues(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QVariantList{QString("bookmark")}));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/addressBookmarks",QVariantList{QString("address")}));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/contextMenuOrder",QVariantMap{{"schema",2}}));
        const QVariantMap firstScreen{{"schema",1},{"fixture","visible-rows"}};
        const auto encodedScreen=QString::fromLatin1(QJsonDocument::fromVariant(firstScreen).toJson(QJsonDocument::Compact).toBase64());
        const QVariantMap tabs{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/saved"},{"expanded",QStringList{"/saved/child"}},
            {"mode",1},{"sort",2},{"descending",true},{"x",3},{"y",47},{"anchor","/saved/item"},{"offset",8},{"firstScreen",encodedScreen}}}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",tabs));
        QFile keyFile(RuntimePaths::userDataKeyFile());QVERIFY(keyFile.open(QIODevice::ReadOnly));
        const auto key=QByteArray::fromBase64(QJsonDocument::fromJson(keyFile.readAll()).object().value("key").toString().toLatin1());
        const auto legacy=[&](const QString &relative,const QString &name,const QVariant &value){
            const auto payload=QJsonDocument(QJsonObject{{"key",name},{"value",QJsonValue::fromVariant(value)}}).toJson(QJsonDocument::Compact);
            write(data.filePath("config/secure/browser/"+relative),UserDataCrypto::seal(key,payload));
        };
        const QVariantMap location{{"schema",1},{"directory","/saved"}};
        const QVariantMap application{{"copy",false}},commands{{"id",QVariantMap{{"title","private-title"}}},{"kept",QVariantMap{{"title","retained"}}}};
        const auto system="fileBrowser/systemCommands/"+QSysInfo::kernelType();
        legacy("session.bin","fileBrowser/location",location);legacy("applicationCommands.bin","fileBrowser/applicationCommands",application);
        legacy("systemCommands/"+QSysInfo::kernelType()+".bin",system,commands);
        legacy("documentPreviewPlacement.bin","fileBrowser/documentPreviewPlacement",QVariantMap{{"right",true}});
        bool okay=false;QCOMPARE(RuntimePaths::userData("fileBrowser/location",&okay).toMap().value("directory"),location.value("directory"));QVERIFY(okay);
        const auto restored=RuntimePaths::userData("fileBrowser/location",&okay).toMap();QVERIFY(okay);
        QCOMPARE(restored.value("firstScreen").toMap(),firstScreen);QCOMPARE(restored.value("scrollY").toInt(),47);QCOMPARE(restored.value("scrollIdentity").toString(),QString("/saved/item"));
        QCOMPARE(RuntimePaths::userData("fileBrowser/applicationCommands",&okay).toMap(),application);QVERIFY(okay);
        QCOMPARE(RuntimePaths::userData(system,&okay).toMap(),commands);QVERIFY(okay);
        QCOMPARE(QJsonDocument::fromVariant(RuntimePaths::userData("fileBrowser/tabs",&okay).toMap().value("tabs")).toJson(QJsonDocument::Compact),QJsonDocument::fromVariant(tabs.value("tabs")).toJson(QJsonDocument::Compact));QVERIFY(okay);
        QCOMPARE(RuntimePaths::userData("fileBrowser/documentPreviewPlacement",&okay).toMap().value("right"),QVariant(true));QVERIFY(okay);
        const QVariantMap changedApplication{{"copy",true}},changedTabs{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/other"}}}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/applicationCommands",changedApplication));QCOMPARE(RuntimePaths::userData(system,&okay).toMap(),commands);QVERIFY(okay);
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",changedTabs));QCOMPARE(RuntimePaths::userData("fileBrowser/location",&okay).toMap().value("directory"),QVariant("/other"));QVERIFY(okay);
        QFile consolidated(RuntimePaths::userDataFile("fileBrowser/tabs"));QVERIFY(consolidated.open(QIODevice::ReadOnly));
        QVERIFY(!QJsonDocument::fromJson(UserDataCrypto::open(key,consolidated.readAll())).object().value("value").toObject().contains("_location"));consolidated.close();
        const auto browser=data.filePath("config/secure/browser");
        QCOMPARE(QDir(browser).entryList({"*.bin"},QDir::Files).size(),5);QVERIFY(!QDir(browser+"/systemCommands").exists());
        QVERIFY(!QFileInfo::exists(browser+"/session.bin"));QVERIFY(!QFileInfo::exists(browser+"/applicationCommands.bin"));
        QVERIFY(!QFileInfo::exists(browser+"/documentPreviewPlacement.bin"));
        QVERIFY(RuntimePaths::prepareLegacyUserData());QVERIFY(!RuntimePaths::settings().value("fileBrowser/location").toByteArray().isEmpty());
        QVERIFY(!RuntimePaths::settings().value(system).toByteArray().isEmpty());
        const QVariantMap changedLocation{{"schema",1},{"directory","/newer"}},changedCommands{{"id",QVariantMap{{"title","changed"}}}};
        const auto seal=[&](const QString &name,const QVariant &value){return UserDataCrypto::seal(key,QJsonDocument(QJsonObject{{"key",name},{"value",QJsonValue::fromVariant(value)}}).toJson(QJsonDocument::Compact));};
        auto previousRuntime=RuntimePaths::settings();previousRuntime.setValue("fileBrowser/location",seal("fileBrowser/location",changedLocation));previousRuntime.setValue(system,seal(system,changedCommands));previousRuntime.sync();
        QVERIFY(RuntimePaths::migrateUserData());QCOMPARE(RuntimePaths::userData("fileBrowser/location",&okay).toMap().value("directory"),changedLocation.value("directory"));QVERIFY(okay);
        auto expectedCommands=changedCommands;expectedCommands.insert("kept",commands.value("kept"));
        QCOMPARE(RuntimePaths::userData(system,&okay).toMap(),expectedCommands);QVERIFY(okay);QCOMPARE(QDir(browser).entryList({"*.bin"},QDir::Files).size(),5);
        const QVariantMap caughtUpTabs{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/newer"}}}}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",caughtUpTabs));QFile reconciled(RuntimePaths::userDataFile("fileBrowser/tabs"));QVERIFY(reconciled.open(QIODevice::ReadOnly));
        QVERIFY(!QJsonDocument::fromJson(UserDataCrypto::open(key,reconciled.readAll())).object().value("value").toObject().contains("_location"));
    }
    void failedBrowserConsolidationPreservesEveryInput(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QString("seed")));const auto browser=data.filePath("config/secure/browser");
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",QVariantMap{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"directory","/preserved"}}}}}));
        QFile destination(browser+"/tabs.bin");QVERIFY(destination.open(QIODevice::ReadOnly));const auto original=destination.readAll();destination.close();
        write(browser+"/session.bin","invalid");write(browser+"/applicationCommands.bin","also-invalid");
        bool okay=true;RuntimePaths::userData("fileBrowser/location",&okay);QVERIFY(!okay);
        QFile first(browser+"/session.bin"),second(browser+"/applicationCommands.bin");QVERIFY(first.open(QIODevice::ReadOnly));QVERIFY(second.open(QIODevice::ReadOnly));
        QCOMPARE(first.readAll(),QByteArray("invalid"));QCOMPARE(second.readAll(),QByteArray("also-invalid"));QVERIFY(destination.open(QIODevice::ReadOnly));QCOMPARE(destination.readAll(),original);
    }
    void shellSettingsUseTheirAppropriateStorage(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QString("seed")));
        QFile keyFile(RuntimePaths::userDataKeyFile());QVERIFY(keyFile.open(QIODevice::ReadOnly));
        const auto key=QByteArray::fromBase64(QJsonDocument::fromJson(keyFile.readAll()).object().value("key").toString().toLatin1());
        const QString name="fileBrowser/includeSpecialShellCommands";
        const auto plain=QJsonDocument(QJsonObject{{"key",name},{"value",true}}).toJson(QJsonDocument::Compact);
        write(RuntimePaths::userDataFile(name),UserDataCrypto::seal(key,plain));bool okay=false;
        QVERIFY(RuntimePaths::userData(name,&okay).toBool());QVERIFY(okay);QVERIFY(RuntimePaths::settings().value(name).toBool());QVERIFY(!QFileInfo::exists(RuntimePaths::userDataFile(name)));
        const auto initialized="fileBrowser/systemCommands/"+QSysInfo::kernelType()+"/openWithInitialized";
        const auto initializedPlain=QJsonDocument(QJsonObject{{"key",initialized},{"value",true}}).toJson(QJsonDocument::Compact);
        write(RuntimePaths::userDataFile(initialized),UserDataCrypto::seal(key,initializedPlain));
        QVERIFY(RuntimePaths::userData(initialized,&okay).toBool());QVERIFY(okay);QVERIFY(!QFileInfo::exists(RuntimePaths::userDataFile(initialized)));
        const QString choices="fileBrowser/systemCommands/winnt";const QVariantMap selected{{"id",QVariantMap{{"title","private-title"}}}};
        auto settings=RuntimePaths::settings();settings.setValue(choices,selected);settings.sync();
        QCOMPARE(RuntimePaths::userData(choices,&okay).toMap(),selected);QVERIFY(okay);QVERIFY(!RuntimePaths::settings().contains(choices));
        QFile encrypted(RuntimePaths::userDataFile(choices));QVERIFY(encrypted.open(QIODevice::ReadOnly));const auto bytes=encrypted.readAll();QVERIFY(!bytes.isEmpty());QVERIFY(!bytes.contains("private-title"));
    }
    void quickAccessUsesTheCurrentPlatformsStandardLocations(){
        const QList<QPair<QString,QStandardPaths::StandardLocation>> expected={
          {"system-desktop",QStandardPaths::DesktopLocation},{"system-downloads",QStandardPaths::DownloadLocation},
          {"system-documents",QStandardPaths::DocumentsLocation},{"system-pictures",QStandardPaths::PicturesLocation},
          {"system-videos",QStandardPaths::MoviesLocation},{"system-music",QStandardPaths::MusicLocation}};
        const auto rows=RuntimePaths::bookmarkLocations();
        for(const auto &item:expected){
            const auto path=QStandardPaths::writableLocation(item.second);int count=0;
            for(const auto &entry:rows){const auto row=entry.toMap();if(row.value("id").toString()!=item.first)continue;
                ++count;QCOMPARE(row.value("path").toString(),QDir::fromNativeSeparators(path));QCOMPARE(row.value("parent").toString(),QString("system-quick"));}
            QCOMPARE(count,path.isEmpty()?0:1);
        }
    }
    void launchTargetUsesOnlyAnExistingAdjacentOuterLauncher(){
        QTemporaryDir directory;const QDir root(directory.path());
        const auto name=QFileInfo(QCoreApplication::applicationFilePath()).fileName();
        const auto runtime=root.filePath("runtime/"+name);
        write(runtime,"runtime");
        QCOMPARE(RuntimePaths::launchTarget(runtime),runtime);
        write(root.filePath(name),"launcher");
        QCOMPARE(RuntimePaths::launchTarget(runtime),root.filePath(name));
        const auto source=root.filePath("build/"+name);
        write(source,"source");
        QCOMPARE(RuntimePaths::launchTarget(source),source);
        QCOMPARE(RuntimePaths::launchTarget(root.filePath(name)),root.filePath(name));
    }
    void deploymentRootIsIndependentOfWorkingDirectory(){
        QTemporaryDir directory;const QDir root(directory.path());
#ifdef Q_OS_WIN
        write(root.filePath("CRoundedFrame.exe"),"launcher");
#else
        write(root.filePath("CRoundedFrame"),"launcher");
#endif
        QDir().mkpath(root.filePath("runtime"));
        write(root.filePath("CMakeLists.txt"),"project");
        write(root.filePath("dev/config/application.json"),QJsonDocument(QJsonObject{{"product",QString::fromLatin1(ApplicationInfo::product)}}).toJson());
        write(root.filePath("ui_runtime/cpp/CMakeLists.txt"),"project");
        QCOMPARE(RuntimePaths::resolveApplicationRoot(root.filePath("runtime"),"/unused"),root.path());
        QCOMPARE(RuntimePaths::resolveApplicationRoot(root.filePath("build/release/windows"),root.path()),root.path());
        QCOMPARE(RuntimePaths::resolveApplicationRoot(root.filePath("build/release/windows"),{}),root.path());
        QVERIFY(!QFileInfo::exists(root.filePath("build/not-created/deep")));
        QCOMPARE(RuntimePaths::resolveApplicationRoot(root.filePath("build/not-created/deep"),{}),root.path());
        QCOMPARE(RuntimePaths::resolveApplicationRoot(root.filePath("other"),"/unused"),root.filePath("other"));
    }
    void sourceRootFollowsRelocatedProject(){
        QTemporaryDir directory;const QDir base(directory.path());
        const auto original=base.filePath("old-project"),relocated=base.filePath("new-project");
        write(QDir(original).filePath("CMakeLists.txt"),"project");
        write(QDir(original).filePath("dev/config/application.json"),QJsonDocument(QJsonObject{{"product",QString::fromLatin1(ApplicationInfo::product)}}).toJson());
        write(QDir(original).filePath("ui_runtime/cpp/CMakeLists.txt"),"project");
        QDir().mkpath(QDir(original).filePath("build/nested"));
        QCOMPARE(RuntimePaths::resolveApplicationRoot(QDir(original).filePath("build/nested"),{}),original);
        QVERIFY(QDir().rename(original,relocated));
        QCOMPARE(RuntimePaths::resolveApplicationRoot(QDir(relocated).filePath("build/nested"),{}),relocated);
        QCOMPARE(RuntimePaths::resolveApplicationRoot(base.filePath("external-build"),relocated),relocated);
        QCOMPARE(RuntimePaths::resolveApplicationRoot(base.filePath("external-build"),original),base.filePath("external-build"));
        write(QDir(relocated).filePath("dev/config/application.json"),"{\"product\":\"WrongProduct\"}");
        QCOMPARE(RuntimePaths::resolveApplicationRoot(base.filePath("external-build"),relocated),base.filePath("external-build"));
    }
    void everyUserFileUsesOneRoot(){
        QTemporaryDir directory;QString error;
        QVERIFY2(RuntimePaths::initialize(directory.path(),false,&error),qPrintable(error));
        QCOMPARE(RuntimePaths::userConfigDirectory(),directory.path()+"/config");
        QCOMPARE(RuntimePaths::logDirectory(),directory.path()+"/config/runtime/logs");
        QCOMPARE(RuntimePaths::windowStateFile(),directory.path()+"/config/settings.ini");
        auto settings=RuntimePaths::settings();settings.setValue("theme/mode","dark");settings.sync();
        QCOMPARE(settings.status(),QSettings::NoError);
        QCOMPARE(QFileInfo(settings.fileName()).absoluteFilePath(),directory.path()+"/config/settings.ini");
        QCOMPARE(RuntimePaths::settings().value("theme/mode").toString(),QString("dark"));
    }
    void migrationPreservesPreferencesAndConflictingLogs(){
        QTemporaryDir directory;const QDir root(directory.path());
        const QString target=root.filePath("portable"),legacy=root.filePath("legacy/appdata");
        QVERIFY(RuntimePaths::initialize(target,false));
        QSettings old(root.filePath("old-preferences.ini"),QSettings::IniFormat);
        old.setValue("theme/mode","dark");old.setValue("theme/darkPrimaryColor","#123456");
        old.setValue("ui/zoomPercent",90);old.sync();
        {auto settings=RuntimePaths::settings();settings.setValue("ui/zoomPercent",125);settings.sync();}
        write(legacy+"/logs/runtime.log","legacy log");
        write(RuntimePaths::logDirectory()+"/runtime.log","new log");
        write(legacy+"/window-state.ini","[main]\nstate=0\n");
        write(legacy+"/CRoundedFrame-logs-20261020.zip","archive");
        QString error;QVERIFY2(RuntimePaths::migrateLegacyStorage(legacy,old,&error),qPrintable(error));
        auto current=RuntimePaths::settings();
        QCOMPARE(current.value("theme/mode").toString(),QString("dark"));
        QCOMPARE(current.value("theme/darkPrimaryColor").toString(),QString("#123456"));
        QCOMPARE(current.value("ui/zoomPercent").toInt(),125);
        QVERIFY(old.allKeys().isEmpty());
        QVERIFY(QFileInfo::exists(RuntimePaths::logDirectory()+"/runtime-legacy-2.log"));
        QVERIFY(QFileInfo::exists(RuntimePaths::windowStateFile()));
        QVERIFY(QFileInfo::exists(target+"/CRoundedFrame-logs-20261020.zip"));
        QVERIFY(!QFileInfo::exists(legacy));
        old.setValue("theme/mode","light");old.sync();
        QVERIFY(RuntimePaths::migrateLegacyStorage(legacy,old));
        QCOMPARE(RuntimePaths::settings().value("theme/mode").toString(),QString("dark"));
    }
    void unwritableRootDoesNotFallBackElsewhere(){
        QTemporaryDir directory;const QString file=directory.filePath("not-a-directory");write(file,"unchanged");
        QString error;QVERIFY(!RuntimePaths::initialize(file,false,&error));QVERIFY(!error.isEmpty());
        QVERIFY(!QFileInfo::exists(directory.filePath("config")));
    }
};
QTEST_GUILESS_MAIN(RuntimePathsTest)
#include "runtime_paths_test.moc"
