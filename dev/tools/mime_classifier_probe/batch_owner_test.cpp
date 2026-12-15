#include "../../../ui_runtime/cpp/runtime/mime_batch_owner.h"
#include "../../../ui_runtime/cpp/runtime/mime_provider_identity.h"
#include "../../../ui_runtime/cpp/runtime/mime_classification_cache.h"
#include "../../../ui_runtime/cpp/runtime/mime_classification_service.h"
#include "../../../ui_runtime/cpp/runtime/directory_monitor.h"
#include "../../../ui_runtime/cpp/runtime/file_types.h"
#include <QCoreApplication>
#include <QDir>
#include <QPointer>
#include <QFile>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QMimeDatabase>
#include <QMimeType>
#include <QtTest>

class MimeBatchOwnerTests final : public QObject {
    Q_OBJECT
private:
    static QString helper() {
        QString name = "MimeClassifierProbe";
#ifdef Q_OS_WIN
        name += ".exe";
#endif
        return QDir(QCoreApplication::applicationDirPath()).filePath(name);
    }
private slots:
    void sessionVerifiesInSameHelperAndRejectsCancellation(){
        MimeBatchOwner owner(helper());QObject first,second;int prepared=0,completed=0;
        QVERIFY(owner.submitSession({"first.unknown"},&first,[&](bool okay,QList<int> flags,QByteArray identity,QStringList watch){
            QVERIFY(okay);QCOMPARE(flags.size(),1);QCOMPARE(identity.size(),64);QVERIFY(!watch.isEmpty());++prepared;QVERIFY(owner.confirmSession());
        },[&](bool okay,QList<int> flags,QByteArray,QStringList){QVERIFY(okay);QCOMPARE(flags.size(),1);++completed;}));
        QTRY_COMPARE_WITH_TIMEOUT(completed,1,15000);QCOMPARE(prepared,1);
        QVERIFY(owner.submitSession({"second.unknown"},&second,[&](bool okay,QList<int>,QByteArray,QStringList){QVERIFY(okay);++prepared;owner.invalidate();},
            [&](bool okay,QList<int> flags,QByteArray identity,QStringList){QVERIFY(!okay);QVERIFY(flags.isEmpty());QVERIFY(identity.isEmpty());++completed;}));
        QTRY_COMPARE_WITH_TIMEOUT(completed,2,15000);QCOMPARE(prepared,2);QCOMPARE(owner.pendingCount(),0);
    }
    void sessionReadsLargeFragmentedInput(){
        MimeBatchOwner owner(helper());QObject lifetime;bool done=false;
        const QStringList names{QString(32768,QChar(0x4e2d)),QString(32768,QChar(1))};
        QVERIFY(owner.submitSession(names,&lifetime,[&](bool okay,QList<int> flags,QByteArray,QStringList){QVERIFY(okay);QCOMPARE(flags.size(),2);QVERIFY(owner.confirmSession());},
            [&](bool okay,QList<int> flags,QByteArray,QStringList){QVERIFY(okay);QCOMPARE(flags.size(),2);done=true;}));
        QTRY_VERIFY_WITH_TIMEOUT(done,15000);
    }
    void destroyedBatchOwnerIsDistinguishableFromBackpressure(){
        auto *batch=new MimeBatchOwner(helper());MimeClassificationService service(batch);QObject lifetime;
        QSignalSpy available(&service,&MimeClassificationService::capacityAvailable);QVERIFY(service.available());
        delete batch;QVERIFY(!service.available());QVERIFY(!available.isEmpty());
        QVERIFY(!service.request({"name"},&lifetime,[](bool,QList<int>){}));
    }
    void cancellingQueuedOwnerSignalsCapacity(){
        MimeBatchOwner batch(helper());MimeClassificationService service(&batch);QSignalSpy available(&service,&MimeClassificationService::capacityAvailable);
        QList<QObject *> owners;for(int i=0;i<16;++i){auto *owner=new QObject(&service);owners.append(owner);
            QVERIFY(service.request({QString("queued-%1").arg(i)},owner,[](bool,QList<int>){}));}
        QObject overflow;QVERIFY(!service.request({"overflow"},&overflow,[](bool,QList<int>){}));
        delete owners.takeFirst();QCOMPARE(available.size(),1);
        QVERIFY(service.request({"admitted"},&overflow,[](bool,QList<int>){}));
    }
    void releaseCancelsOnlyItsOwner(){
        MimeBatchOwner batch(helper());MimeClassificationService service(&batch);QObject first,second;int firstCallbacks=0,secondCallbacks=0;
        QVERIFY(service.request({"first.unknown"},&first,[&](bool,QList<int>){++firstCallbacks;}));
        QVERIFY(service.request({"second.unknown"},&second,[&](bool okay,QList<int> values){QVERIFY(okay);QCOMPARE(values.size(),1);++secondCallbacks;}));
        service.release(&first);QTRY_COMPARE_WITH_TIMEOUT(secondCallbacks,1,15000);QCOMPARE(firstCallbacks,0);
        int flags=0;QVERIFY(service.lookup("second.unknown",&flags));service.release(&second);QVERIFY(!service.lookup("second.unknown",&flags));
    }
    void monitorChangeInvalidatesAndAllowsFreshClassification(){
        MimeBatchOwner batch(helper());MimeClassificationService service(&batch);QObject lifetime;int completed=0,flags=-1;
        const auto complete=[&](bool okay,QList<int> values){QVERIFY(okay);QCOMPARE(values.size(),1);++completed;};
        QVERIFY(service.request({"change.unknown"},&lifetime,complete));QTRY_COMPARE_WITH_TIMEOUT(completed,1,15000);
        QVERIFY(service.lookup("change.unknown",&flags));const auto epoch=service.providerGeneration();
        auto *monitor=service.findChild<DirectoryMonitor *>();QVERIFY(monitor);emit monitor->changed("provider");
        QVERIFY(service.providerGeneration()!=epoch);QVERIFY(!service.lookup("change.unknown",&flags));
        QVERIFY(service.request({"change.unknown"},&lifetime,complete));QTRY_COMPARE_WITH_TIMEOUT(completed,2,15000);
        QVERIFY(service.lookup("change.unknown",&flags));
    }
    void missingMonitorSubscriptionRejectsWholeResult(){
        qApp->setProperty("mimeTestMissingMonitor",true);const auto cleanup=qScopeGuard([]{qApp->setProperty("mimeTestMissingMonitor",QVariant());});
        MimeBatchOwner batch(helper());MimeClassificationService service(&batch);QObject lifetime;bool done=false;
        QVERIFY(service.request({"missing.unknown"},&lifetime,[&](bool okay,QList<int> values){QVERIFY(!okay);QVERIFY(values.isEmpty());done=true;}));
        QTRY_VERIFY_WITH_TIMEOUT(done,15000);int flags=0;QVERIFY(!service.lookup("missing.unknown",&flags));
    }
    void ownerDestroyedWhileMonitorPendingRetiresWork(){
        qApp->setProperty("mimeTestHoldMonitor",true);const auto cleanup=qScopeGuard([]{qApp->setProperty("mimeTestHoldMonitor",QVariant());});
        MimeBatchOwner batch(helper());MimeClassificationService service(&batch);auto *lifetime=new QObject;int callbacks=0;
        QVERIFY(service.request({"pending.unknown"},lifetime,[&](bool,QList<int>){++callbacks;}));
        QTRY_VERIFY_WITH_TIMEOUT(service.findChild<DirectoryMonitor *>(),15000);delete lifetime;
        QTRY_VERIFY_WITH_TIMEOUT(!service.findChild<DirectoryMonitor *>(),10000);QCOMPARE(callbacks,0);
        int flags=0;QVERIFY(!service.lookup("pending.unknown",&flags));
    }
    void serviceRequiresVerifiedEpochAndInvalidatesIt(){
        MimeBatchOwner batch(helper());MimeClassificationService service(&batch);QObject lifetime;bool done=false;
        int flags=-1;QVERIFY(!service.lookup("test.unknown",&flags));const auto before=service.providerGeneration();
        QVERIFY(service.request({"test.unknown"},&lifetime,[&](bool okay,QList<int> values){QVERIFY(okay);QCOMPARE(values.size(),1);done=true;}));
        QVERIFY(!done);QTRY_VERIFY_WITH_TIMEOUT(done,15000);QVERIFY(service.lookup("test.unknown",&flags));
        service.invalidate();QVERIFY(service.providerGeneration()!=before);QVERIFY(!service.lookup("test.unknown",&flags));
    }
    void truncatedAndOversizedRepliesFailWithoutPartialData(){
        for(const auto argument:{"--truncated","--oversized"}){
            MimeBatchOwner owner(helper(),nullptr,{argument});QObject lifetime;bool done=false;
            QVERIFY(owner.submitVerified({"example.unknown"},&lifetime,[&](bool ok,QList<int> values,QByteArray identity){
                QVERIFY(!ok);QVERIFY(values.isEmpty());QVERIFY(identity.isEmpty());done=true;
            }));
            QTRY_VERIFY_WITH_TIMEOUT(done,10000);QCOMPARE(owner.pendingCount(),0);
        }
    }
    void hungHelperTimesOutAndQueueContinues(){
        MimeBatchOwner owner(helper(),nullptr,{"--hang"},100);QObject first,second;int failures=0;
        const auto complete=[&](bool ok,QList<int> values){QVERIFY(!ok);QVERIFY(values.isEmpty());++failures;};
        QVERIFY(owner.submit({"one"},&first,complete));QVERIFY(owner.submit({"two"},&second,complete));
        QTRY_COMPARE_WITH_TIMEOUT(failures,2,10000);QCOMPARE(owner.pendingCount(),0);
    }
    void admissionBoundsEscapedUnicodeBeforeBuildingWholeRequest(){
        MimeBatchOwner owner(helper());QObject lifetime;
        QStringList names;for(int i=0;i<256;++i)names.append(QString(32768,QChar(1)));
        QVERIFY(!owner.submit(names,&lifetime,[](bool,QList<int>){}));QCOMPARE(owner.pendingCount(),0);
        names={QString(32768,QChar(0x4e2d)),QString(32768,QChar(1))};bool done=false;
        QVERIFY(owner.submit(names,&lifetime,[&](bool ok,QList<int> flags){QVERIFY(ok);QCOMPARE(flags.size(),2);done=true;}));
        QTRY_VERIFY_WITH_TIMEOUT(done,15000);
    }
    void providerInvalidationRejectsActiveAndQueuedReceipts(){
        MimeBatchOwner owner(helper());QObject first,second,third;int failures=0,successes=0;
        const auto old=[&](bool ok,QList<int> values,QByteArray identity){QVERIFY(!ok);QVERIFY(values.isEmpty());QVERIFY(identity.isEmpty());++failures;};
        QVERIFY(owner.submitVerified({"old.one"},&first,old));
        QVERIFY(owner.submitVerified({"old.two"},&second,old));
        owner.invalidate();
        QVERIFY(owner.submitVerified({"new.name"},&third,[&](bool ok,QList<int> values,QByteArray identity){
            QVERIFY(ok);QCOMPARE(values.size(),1);QCOMPARE(identity.size(),64);++successes;
        }));
        QTRY_COMPARE_WITH_TIMEOUT(failures,2,15000);QTRY_COMPARE_WITH_TIMEOUT(successes,1,15000);
        QCOMPARE(owner.pendingCount(),0);
    }
    void unknownNamesMatchQtFullNameLookup(){
        const QStringList names{"ordinary.gz","art.xcf.gz","document.eps.gz","ART.XCF.GZ","unusual.unknown"};
        for(const auto &name:names){QVERIFY(!FileTypes::knownImageName(name));QVERIFY(!FileTypes::knownVideoName(name));}
        MimeBatchOwner owner(helper());QObject lifetime;bool finished=false;
        QVERIFY(owner.submit(names,&lifetime,[&](bool ok,QList<int> actual){
            QVERIFY(ok);QCOMPARE(actual.size(),names.size());const QMimeDatabase database;
            for(int i=0;i<names.size();++i){int expected=0;
                for(const auto &type:database.mimeTypesForFileName(names[i])){
                    const auto mime=type.name();if(mime.startsWith("image/"))expected|=1;
                    if(mime.startsWith("video/"))expected|=2;if(mime.startsWith("audio/"))expected|=4;
                }
                QCOMPARE(actual[i],expected);
            }
            finished=true;
        }));
        QTRY_VERIFY_WITH_TIMEOUT(finished,15000);
    }
    void classificationLeaseRejectsStaleAndBoundsMemory(){
        MimeClassificationCache cache;int flags=-1;const QByteArray first(64,'a'),second(64,'b');
        QVERIFY(!cache.lookup("same.name",&flags));const auto original=cache.verifyProvider(first);
        QVERIFY(cache.store(original,first,"same.name",1));QVERIFY(cache.lookup("same.name",&flags));QCOMPARE(flags,1);
        QCOMPARE(cache.verifyProvider(first),original);const auto newer=cache.verifyProvider(second);
        QVERIFY(newer!=original);QVERIFY(!cache.lookup("same.name",&flags));
        QVERIFY(!cache.store(original,first,"same.name",1));QVERIFY(cache.store(newer,second,"same.name",2));
        cache.invalidate();QVERIFY(!cache.lookup("same.name",&flags));QVERIFY(!cache.store(newer,second,"same.name",2));
        const auto current=cache.verifyProvider(first);
        for(int i=0;i<MimeClassificationCache::MaxEntries;++i)QVERIFY(cache.store(current,first,QString::number(i),0));
        QVERIFY(cache.store(current,first,"overflow",0));QCOMPARE(cache.size(),MimeClassificationCache::MaxEntries);
        QVERIFY(!cache.lookup("0",&flags));QVERIFY(cache.lookup("overflow",&flags));
    }
    void providerIdentityTracksChangesAndFailsClosed(){
        QTemporaryDir temp;QVERIFY(temp.isValid());const auto library=temp.filePath("core");
        QFile core(library);QVERIFY(core.open(QIODevice::WriteOnly));QCOMPARE(core.write("core"),qint64(4));core.close();
        const auto root=temp.filePath("mime");const QStringList roots{root};
        const auto before=mimeProviderIdentity(roots,library,{});QCOMPARE(before.size(),64);
        QVERIFY(QDir().mkpath(root+"/packages"));QFile xml(root+"/packages/custom.xml");
        QVERIFY(xml.open(QIODevice::WriteOnly));QCOMPARE(xml.write("a"),qint64(1));xml.close();
        const auto added=mimeProviderIdentity(roots,library,{});QVERIFY(added!=before);
        QVERIFY(xml.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(xml.write("b"),qint64(1));xml.close();
        const auto changed=mimeProviderIdentity(roots,library,{});QVERIFY(changed!=added);
        QVERIFY(mimeProviderIdentity(roots,library,"1")!=changed);
        QVERIFY(mimeProviderIdentity(roots,temp.filePath("absent"),{}).isEmpty());
        QFile oversized(root+"/packages/oversized.xml");QVERIFY(oversized.open(QIODevice::WriteOnly));
        QVERIFY(oversized.resize(65*1024*1024));oversized.close();
        QVERIFY(mimeProviderIdentity(roots,library,{}).isEmpty());
    }
    void verifiedResultIncludesProviderIdentity(){
        MimeBatchOwner owner(helper());QObject lifetime;int callbacks=0;
        const auto expected=mimeProviderIdentity(mimeProviderRoots(),mimeProviderCoreLibrary(),qgetenv("QT_NO_MIME_CACHE"));
        QCOMPARE(expected.size(),64);
        QVERIFY(owner.submitVerified({"item.unknown"},&lifetime,[&](bool ok,QList<int> flags,QByteArray identity){
            QVERIFY(ok);QCOMPARE(flags.size(),1);QCOMPARE(identity,expected);++callbacks;
        }));
        QTRY_COMPARE_WITH_TIMEOUT(callbacks,1,15000);QCOMPARE(owner.pendingCount(),0);
    }
    void classifiesInOrderAndRetires() {
        MimeBatchOwner owner(helper());
        QObject first, second;
        int callbacks = 0;
        const QStringList names{"image.svg", "archive.tar.gz", "Unknown.unknown", "IMAGE.JPEG"};
        const auto complete = [&](bool ok, QList<int> actual) {
            QVERIFY(ok);
            QCOMPARE(actual.size(), names.size());
            for (int i = 0; i < names.size(); ++i) {
                int expected = 0;
                if (FileTypes::accepts(FileTypes::Images, names[i], false)) expected |= 1;
                if (FileTypes::accepts(FileTypes::Videos, names[i], false)) expected |= 2;
                if (FileTypes::accepts(FileTypes::Audio, names[i], false)) expected |= 4;
                QCOMPARE(actual[i], expected);
            }
            ++callbacks;
        };
        QVERIFY(owner.submit(names, &first, complete));
        QVERIFY(owner.submit(names, &second, complete));
        QTRY_COMPARE_WITH_TIMEOUT(callbacks, 2, 15000);
        QCOMPARE(owner.pendingCount(), 0);
    }
    void cancelsDestroyedOwnerAndBoundsAdmission() {
        MimeBatchOwner owner(helper());
        auto *lifetime = new QObject;
        int callbacks = 0;
        QVERIFY(owner.submit(QStringList{QString(30000, 'x')}, lifetime,
                             [&](bool, QList<int>) { ++callbacks; }));
        delete lifetime;
        QTRY_COMPARE_WITH_TIMEOUT(owner.pendingCount(), 0, 10000);
        QCOMPARE(callbacks, 0);
        QObject other;
        QVERIFY(!owner.submit(QStringList{QString(32769, 'x')}, &other, [](bool, QList<int>) {}));
        QStringList many; for (int i = 0; i < 4097; ++i) many.append("x");
        QVERIFY(!owner.submit(many, &other, [](bool, QList<int>) {}));
    }
    void failedLaunchCompletesWithoutLeakingQueue() {
        MimeBatchOwner owner(QDir(QCoreApplication::applicationDirPath()).filePath("missing-mime-helper"));
        QObject lifetime;
        int callbacks = 0;
        QVERIFY(owner.submit({"test.unknown"}, &lifetime, [&](bool ok, QList<int> flags) {
            QVERIFY(!ok); QVERIFY(flags.isEmpty()); ++callbacks;
        }));
        QTRY_COMPARE_WITH_TIMEOUT(callbacks, 1, 10000);
        QCOMPARE(owner.pendingCount(), 0);
    }
};
QTEST_GUILESS_MAIN(MimeBatchOwnerTests)
#include "batch_owner_test.moc"
