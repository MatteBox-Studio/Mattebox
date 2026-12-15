#include <QtTest>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QElapsedTimer>
#include <QLockFile>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QtEndian>
#include <QThread>
#include <QSemaphore>
#include <QAbstractItemView>
#include <thread>
#include <functional>
#include <stdexcept>
#include "ui/controls/file_browser.h"
#include "ui/controls/file_startup_snapshot.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/models/local_files.h"
#include "ui/models/local_file_snapshot.h"
#include "ui/models/file_hierarchy.h"
#include "ui/controls/file_table.h"
#include "runtime/folder_tab_cache.h"
#include "runtime/tab_manifest_store.h"
#include "runtime/tab_snapshot_manifest.h"
#include "runtime/runtime_paths.h"
#include "runtime/process_stats_backend.h"
#include "runtime/file_operations.h"

namespace RuntimePathsInternal {
void withStorageMutexForTest(const std::function<void()> &operation);
void setTemporaryCacheKeyReadHookForTest(void (*hook)());
}
namespace {
QSemaphore temporaryKeyReadEntered,temporaryKeyReadResume;
void pauseTemporaryKeyRead(){temporaryKeyReadEntered.release();temporaryKeyReadResume.acquire();}
}

class FolderTabCacheTests final:public QObject {
    Q_OBJECT
    static QByteArray randomChunk(int seed){
        QByteArray bytes(FolderTabCache::maximumChunkBytes,Qt::Uninitialized);quint32 state=quint32(seed+1);
        for(auto &byte:bytes){state^=state<<13;state^=state>>17;state^=state<<5;byte=char(state>>24);}return bytes;
    }
    static bool writeRecord(const QString &token,const QByteArray &value){
        qsizetype offset=0;return FolderTabCache::writeChunks(token,[&](QByteArray *chunk){
            if(offset>=value.size())return FolderTabCache::ChunkResult::End;
            *chunk=value.mid(offset,FolderTabCache::maximumChunkBytes);offset+=chunk->size();return FolderTabCache::ChunkResult::Data;
        });
    }
    static bool readRecord(const QString &token,QByteArray *value){
        value->clear();return FolderTabCache::readChunks(token,[&](const QByteArray &chunk){value->append(chunk);return true;});
    }
    static void writeRecordAsync(const QString &token,const QByteArray &value,QObject *owner){
        FolderTabCache::writeChunksAsync(token,owner,[value,offset=qsizetype(0)](QByteArray *chunk)mutable{
            if(offset>=value.size())return FolderTabCache::ChunkResult::End;
            *chunk=value.mid(offset,FolderTabCache::maximumChunkBytes);offset+=chunk->size();return FolderTabCache::ChunkResult::Data;
        });
    }
    static LocalFileSnapshot::Rows captureRows(LocalFiles *model,const QString &directory,const QSet<QString> &expanded){
        QObject owner;auto *capture=LocalFileSnapshotCapture::create(model,directory,expanded,&owner);if(!capture)return {};
        LocalFileSnapshotChunkDecoder decoder(directory);while(true){QByteArray chunk;const auto status=capture->next(&chunk);
            if(status==FolderTabCache::ChunkResult::End)return decoder.finish();
            if(status!=FolderTabCache::ChunkResult::Data||!decoder.append(chunk))return {};
        }
    }
private slots:
    void snapshotStreamRejectsKeyReplacementBetweenChunks(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto token=FolderTabCache::createToken();QVERIFY(writeRecord(token,QByteArray(FolderTabCache::maximumChunkBytes+64,'a')));
        const auto path=RuntimePaths::userDataKeyFile(),held=path+".held";
        QSemaphore entered,resume;std::atomic_bool accepted{true};std::thread reader;
        const auto cleanup=qScopeGuard([&]{if(reader.joinable()){resume.release();reader.join();}if(QFile::exists(held)){QFile::remove(path);QFile::rename(held,path);}});
        reader=std::thread([&]{int chunks=0;accepted=FolderTabCache::readChunks(token,[&](const QByteArray &){if(++chunks==1){entered.release();resume.acquire();}return true;});});
        QVERIFY(entered.tryAcquire(1,10000));QVERIFY(QFile::rename(path,held));
        QFile replacement(path);QVERIFY(replacement.open(QIODevice::WriteOnly));
        const auto bytes=QJsonDocument(QJsonObject{{"schema","CRoundedFrame.UserDataKey.v1"},{"key",QString::fromLatin1(QByteArray(32,'x').toBase64())}}).toJson(QJsonDocument::Compact);
        QCOMPARE(replacement.write(bytes),qint64(bytes.size()));replacement.close();resume.release();reader.join();QVERIFY(!accepted.load());
    }
    void temporaryCacheRejectsKeyReplacementDuringRead(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto envelope=RuntimePaths::sealTemporaryCache("snapshot");QVERIFY(!envelope.isEmpty());
        const auto path=RuntimePaths::userDataKeyFile(),held=path+".held";
        for(bool replace:{false,true}){
            QByteArray result;std::thread reader;
            RuntimePathsInternal::setTemporaryCacheKeyReadHookForTest(&pauseTemporaryKeyRead);
            const auto cleanup=qScopeGuard([&]{if(reader.joinable()){temporaryKeyReadResume.release();reader.join();}RuntimePathsInternal::setTemporaryCacheKeyReadHookForTest(nullptr);if(QFile::exists(held)){QFile::remove(path);QFile::rename(held,path);}});
            reader=std::thread([&]{result=RuntimePaths::openTemporaryCache(envelope);});
            QVERIFY(temporaryKeyReadEntered.tryAcquire(1,10000));QVERIFY(QFile::rename(path,held));
            if(replace){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
                const auto bytes=QJsonDocument(QJsonObject{{"schema","CRoundedFrame.UserDataKey.v1"},{"key",QString::fromLatin1(QByteArray(32,'x').toBase64())}}).toJson(QJsonDocument::Compact);
                QCOMPARE(file.write(bytes),qint64(bytes.size()));file.close();}
            temporaryKeyReadResume.release();reader.join();QVERIFY(result.isEmpty());
        }
        RuntimePathsInternal::setTemporaryCacheKeyReadHookForTest(nullptr);
        QCOMPARE(RuntimePaths::openTemporaryCache(envelope),QByteArray("snapshot"));
    }
    void temporaryCacheReadDoesNotWaitForUserDataWriter(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto token=FolderTabCache::createToken();QVERIFY(writeRecord(token,"authenticated snapshot"));
        QSemaphore locked,release,done;QByteArray result;std::atomic_bool okay{false};
        std::thread holder([&]{RuntimePathsInternal::withStorageMutexForTest([&]{locked.release();release.acquire();});});
        std::thread reader;
        const auto join=qScopeGuard([&]{release.release();if(holder.joinable())holder.join();if(reader.joinable())reader.join();});
        QVERIFY(locked.tryAcquire(1,10000));
        reader=std::thread([&]{okay=readRecord(token,&result);done.release();});
        const bool completedWhileLocked=done.tryAcquire(1,2000);
        release.release();holder.join();reader.join();
        QVERIFY(completedWhileLocked);QVERIFY(okay.load());QCOMPARE(result,QByteArray("authenticated snapshot"));
    }
    void committedSnapshotRemainsReadableDuringWriterLock(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto token=FolderTabCache::createToken();QVERIFY(writeRecord(token,"old"));
        QLockFile held(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin.lock"));held.setStaleLockTime(0);QVERIFY(held.tryLock(0));
        QByteArray value;QVERIFY(readRecord(token,&value));QCOMPARE(value,QByteArray("old"));held.unlock();
        QSemaphore entered,release;std::atomic_bool okay{false};std::thread writer([&]{int step=0;okay=FolderTabCache::writeChunks(token,[&](QByteArray *chunk){if(step++==0){*chunk="new";entered.release();release.acquire();return FolderTabCache::ChunkResult::Data;}return FolderTabCache::ChunkResult::End;});});
        const auto join=qScopeGuard([&]{if(writer.joinable()){release.release();writer.join();}});QVERIFY(entered.tryAcquire(1,10000));QVERIFY(readRecord(token,&value));QCOMPARE(value,QByteArray("old"));release.release();writer.join();QVERIFY(okay.load());
        QVERIFY(readRecord(token,&value));QCOMPARE(value,QByteArray("new"));
    }
    void openReadKeepsAuthenticatedSnapshotDuringReplacementOrRemoval(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        for(bool remove:{false,true}){
            const auto token=FolderTabCache::createToken();const QByteArray original(FolderTabCache::maximumChunkBytes+64,'a');QVERIFY(writeRecord(token,original));
            QSemaphore entered,release;std::atomic_bool readOkay{false};QByteArray received;
            std::thread reader([&]{readOkay=FolderTabCache::readChunks(token,[&](const QByteArray &chunk){received+=chunk;if(received.size()==FolderTabCache::maximumChunkBytes){entered.release();release.acquire();}return true;});});
            const auto join=qScopeGuard([&]{if(reader.joinable()){release.release();reader.join();}});QVERIFY(entered.tryAcquire(1,10000));
            const bool changed=remove?FolderTabCache::remove(token):writeRecord(token,"replacement");release.release();reader.join();QVERIFY(readOkay.load());QCOMPARE(received,original);
            QByteArray after;if(changed){if(remove)QVERIFY(!readRecord(token,&after));else {QVERIFY(readRecord(token,&after));QCOMPARE(after,QByteArray("replacement"));}}
            else {QVERIFY(readRecord(token,&after));QCOMPARE(after,original);}
        }
    }
    void damagedStreamTailNeverCompletesSuccessfully(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto token=FolderTabCache::createToken();QVERIFY(writeRecord(token,"authenticated-data"));QFile file(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin"));QVERIFY(file.open(QIODevice::ReadWrite));QVERIFY(file.seek(file.size()-1));char byte;QCOMPARE(file.read(&byte,1),qint64(1));QVERIFY(file.seek(file.size()-1));byte^=1;QCOMPARE(file.write(&byte,1),qint64(1));file.close();
        QObject owner;bool finished=false,published=false;QByteArray staging;FolderTabCache::readChunksAsync(token,&owner,[&](const QByteArray &chunk){staging+=chunk;return true;},[&](bool okay){published=okay;finished=true;});
        QTRY_VERIFY_WITH_TIMEOUT(finished,10000);QVERIFY(!staging.isEmpty());QVERIFY(!published);
    }
    void pendingLeaseValidityIsSpecificToItsDirectory(){
        QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));
        for(const auto &name:{QStringLiteral("A"),QStringLiteral("B")}){QFile item(root.filePath(name+"/item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));}
        LocalFiles model;model.setRootPath(files.path());QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(files.path()),10000);
        const auto a=root.filePath("A"),b=root.filePath("B");for(const auto &path:{a,b}){const auto index=model.index(path);QVERIFY(index.isValid());model.fetchMore(index);}
        QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(a)&&model.isDirectoryLoaded(b),10000);QObject owner;
        const auto leaseA=model.retainPendingSnapshotDirectories(a,{},&owner),leaseB=model.retainPendingSnapshotDirectories(b,{},&owner);QVERIFY(leaseA&&leaseB);
        const auto row=[&](const QString &name,bool folder){return QVariantMap{{"name",name},{"path",root.filePath(name)},{"folder",folder}};};
        model.adoptSearchEntries(files.path(),{row("A",false),row("B",true)},true);
        QVERIFY(!model.pendingSnapshotLeaseValid(leaseA));QVERIFY(model.pendingSnapshotLeaseValid(leaseB));
        model.releasePendingSnapshotDirectories(leaseA);QVERIFY(model.pendingSnapshotLeaseValid(leaseB));model.releasePendingSnapshotDirectories(leaseB);
    }
    void pendingRetentionRejectsOversizedDirectoryAndRecovers(){
        QTemporaryDir files;QVERIFY(files.isValid());LocalFiles model(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);model.setWatchingEnabled(false);
        QVariantList entries;for(int i=0;i<8193;++i){const auto name=QString("entry-%1").arg(i);entries.append(QVariantMap{{"name",name},{"path",files.filePath(name)},{"folder",false}});}
        model.adoptSearchEntries(files.path(),entries,true);QVERIFY(model.isDirectoryLoaded(files.path()));QObject owner;
        QVERIFY(!model.retainPendingSnapshotDirectories(files.path(),{},&owner));
        model.adoptSearchEntries(files.path(),{entries.first()},true);const auto lease=model.retainPendingSnapshotDirectories(files.path(),{},&owner);QVERIFY(lease);
        model.releasePendingSnapshotDirectories(lease);
    }
    void concurrentScreensRespectCombinedBudget(){
        QVariantList tabs;const auto bytes=QByteArray(32768,'x');for(int i=0;i<10;++i)
            tabs.append(QVariantMap{{"cacheToken",QString::number(i)},{"firstScreen",QString::fromLatin1(bytes.toBase64())}});
        const auto trimmed=TabSnapshotManifest::trimScreens({{"tabs",tabs}},1024*1024).value("tabs").toList();
        int count=0,total=0;for(const auto &value:trimmed){const auto tab=value.toMap();const auto encoded=tab.value("firstScreen").toByteArray();
            if(encoded.isEmpty())continue;++count;total+=QByteArray::fromBase64(encoded).size();QVERIFY(!tab.value("cacheToken").toString().isEmpty());}
        QCOMPARE(count,8);QCOMPARE(total,256*1024);
    }
    void inactiveRealDirectoryRefreshIsRecaptured(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));const auto target=root.filePath("Target");
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(target));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);auto *model=browser->localFiles();QVERIFY(model);
        QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});QObject blocker;bool blockerDone=false;
        FolderTabCache::WriteObserver observer;observer.chunk=[&](const QByteArray &){entered.release();release.acquire();return true;};
        FolderTabCache::writeChunksAsync(FolderTabCache::createToken(),&blocker,[sent=false](QByteArray *chunk)mutable{
            if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="blocked";return FolderTabCache::ChunkResult::Data;
        },[&](bool ok){blockerDone=ok;},std::move(observer));
        QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);
        QFile item(QDir(target).filePath("new.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();
        model->reloadDirectory(target,true);
        QTRY_VERIFY_WITH_TIMEOUT(model->index(item.fileName()).isValid(),10000);
        QFile second(QDir(target).filePath("second.txt"));QVERIFY(second.open(QIODevice::WriteOnly));second.close();
        model->reloadDirectory(target,true);QTRY_VERIFY_WITH_TIMEOUT(model->index(second.fileName()).isValid(),10000);
        release.release();QTRY_VERIFY_WITH_TIMEOUT(blockerDone,10000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
        QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabCacheToken.isEmpty(),10000);QByteArray stored;QVERIFY(readRecord(tabs->stateAt(0).tabCacheToken,&stored));
        LocalFileSnapshotChunkDecoder decoder(target);QVERIFY(decoder.append(stored));const auto rows=decoder.finish();QVERIFY(rows);
        QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(item.fileName())));
        QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(second.fileName())));
    }
    void inactiveMutationDuringPendingCaptureIsCommitted(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QFile entry(files.filePath("before.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));entry.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QPointer<LocalFiles> model=browser->localFiles();
        QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});QObject blocker;bool blockerDone=false;
        FolderTabCache::WriteObserver observer;observer.chunk=[&](const QByteArray &){entered.release();release.acquire();return true;};
        FolderTabCache::writeChunksAsync(FolderTabCache::createToken(),&blocker,[sent=false](QByteArray *chunk)mutable{
            if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="blocked";return FolderTabCache::ChunkResult::Data;
        },[&](bool ok){blockerDone=ok;},std::move(observer));
        QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);QPointer<FileBrowser> oldBrowser=browser;
        window.showPage(SideNavigation::LayoutPage);QVERIFY(oldBrowser.isNull());QVERIFY(model);
        const auto row=[&](const QString &name){return QVariantMap{{"name",name},{"path",files.filePath(name)},{"folder",false}};};
        model->adoptSearchEntries(files.path(),{row("before.txt"),row("after.txt")},true);release.release();
        QTRY_VERIFY_WITH_TIMEOUT(blockerDone,10000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
        QTRY_VERIFY_WITH_TIMEOUT(!tabs->stateAt(0).tabCacheToken.isEmpty(),10000);
        QByteArray stored;QVERIFY(readRecord(tabs->stateAt(0).tabCacheToken,&stored));
        LocalFileSnapshotChunkDecoder decoder(files.path());QVERIFY(decoder.append(stored));const auto rows=decoder.finish();QVERIFY(rows);
        QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(files.filePath("after.txt"))));
    }
    void smallFirstScreenCompletesWithinPreviousStorageBudget(){
        QTemporaryDir files;QVERIFY(files.isValid());
        for(int i=0;i<10;++i){QFile file(files.filePath(QString("entry-%1.txt").arg(i)));QVERIFY(file.open(QIODevice::WriteOnly));}
        FileBrowser browser;browser.resize(500,160);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        auto *local=browser.localFiles();QTRY_VERIFY(local->isDirectoryLoaded(files.path()));QTRY_VERIFY(browser.settleRestoration());
        const auto baseline=FileStartupSnapshot::capture(local,browser.activeView(),files.path(),100);
        const auto complete=FileStartupSnapshot::capture(local,browser.activeView(),files.path(),100,true);
        QVERIFY(!baseline.isEmpty());QVERIFY(!complete.isEmpty());QVERIFY(complete.value("completeDirectory").toBool());
        const auto raw=QJsonDocument::fromVariant(baseline).toJson(QJsonDocument::Compact);
        const auto encoded=FileStartupSnapshot::encodeTabSnapshot(complete);QVERIFY(!encoded.isEmpty());QVERIFY(encoded.size()<=raw.size());
        const auto decoded=FileStartupSnapshot::decode(FileStartupSnapshot::decodeTabSnapshot(encoded),files.path());QVERIFY(decoded);QVERIFY(decoded->completeStartupDirectory);
        for(int i=0;i<10;++i)QVERIFY(decoded->paths.contains(LocalFiles::pathIdentity(files.filePath(QString("entry-%1.txt").arg(i)))));
        QCOMPARE(FileStartupSnapshot::decodeTabSnapshot(raw),baseline);
        QByteArray oversized=QByteArrayLiteral("FSSZ1");oversized.append(QByteArray(4,char(0xff)));QVERIFY(FileStartupSnapshot::decodeTabSnapshot(oversized).isEmpty());
    }
    void invalidatedCaptureRestartsWithoutAnotherLease(){
        QTemporaryDir files;QVERIFY(files.isValid());QFile file(files.filePath("before.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        LocalFiles local;local.setRootPath(files.path());QTRY_VERIFY(local.isDirectoryLoaded(files.path()));
        QObject owner;auto *capture=LocalFileSnapshotCapture::create(&local,files.path(),{},&owner);QVERIFY(capture);
        QObject leases[3];QList<quint64> held;for(auto &item:leases){const auto lease=local.retainSnapshotDirectories(files.path(),{},&item);QVERIFY(lease);held.append(lease);}
        QVERIFY(local.setData(local.index(files.filePath("before.txt")),QStringLiteral("after.txt"),Qt::EditRole));
        QTRY_VERIFY_WITH_TIMEOUT(capture->invalidated(),10000);QVERIFY(capture->restart());
        LocalFileSnapshotChunkDecoder decoder(files.path());while(true){QByteArray chunk;const auto result=capture->next(&chunk);
            if(result==FolderTabCache::ChunkResult::End)break;QVERIFY(result==FolderTabCache::ChunkResult::Data);QVERIFY(decoder.append(chunk));}
        const auto rows=decoder.finish();QVERIFY(rows);QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(files.filePath("after.txt"))));
        QVERIFY(!rows->paths.contains(LocalFiles::pathIdentity(files.filePath("before.txt"))));
        for(const auto lease:held)local.releaseSnapshotDirectories(lease);
    }
    void retainedTabWaitsForSnapshotLeaseCapacity(){
        QTemporaryDir files;QVERIFY(files.isValid());QFile file(files.filePath("entry.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        FileBrowser browser;browser.resize(800,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        auto *local=browser.localFiles();QTRY_VERIFY(local->isDirectoryLoaded(files.path()));
        const auto rows=captureRows(local,files.path(),{});QVERIFY(rows);
        QObject leases[4];QList<quint64> held;for(auto &owner:leases){const auto id=local->retainSnapshotDirectories(files.path(),{},&owner);QVERIFY(id);held.append(id);}
        auto state=browser.state();state.rows=rows;state.retainedRowsPrepared=true;QObject lifetime;bool complete=false;FileBrowser::TabPreparation result=FileBrowser::TabPreparation::Rejected;
        browser.prepareTabState(state,&lifetime,[&](FileBrowser::TabPreparation value){result=value;complete=true;});
        // A retained first screen is the presentation source. Snapshot-lease
        // pressure may defer background capture, but must never gate the tab.
        QCoreApplication::processEvents();QVERIFY(complete);QVERIFY(result!=FileBrowser::TabPreparation::Rejected);local->releaseSnapshotDirectories(held.takeFirst());
        for(const auto id:held)local->releaseSnapshotDirectories(id);
    }
    void expandedDirectoryReceiptsGatePreparedTabPresentation(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("one/child"));QVERIFY(QDir(files.path()).mkpath("two/child"));
        FileBrowser browser;browser.resize(800,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QObject lifetime;
        for(const auto &name:{QStringLiteral("one"),QStringLiteral("two"),QStringLiteral("one")}){
            auto state=browser.newTabState(files.filePath(name));state.mode=FileBrowser::Mode::Tree;state.expanded.insert(QDir(state.directory).filePath("child"));
            const bool cold=!browser.localFiles()->isDirectoryLoaded(state.directory)||!browser.localFiles()->isDirectoryLoaded(*state.expanded.cbegin());
            bool ready=false;browser.prepareTabState(state,&lifetime,[&](FileBrowser::TabPreparation result){QVERIFY(result==FileBrowser::TabPreparation::Ready);browser.restoreState(state);ready=true;});
            QVERIFY(ready);QCOMPARE(LocalFiles::pathIdentity(browser.directory()),LocalFiles::pathIdentity(state.directory));QVERIFY(browser.activeView());QVERIFY(!browser.presentationPending());
            if(cold)QCOMPARE(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),0);
            QTRY_VERIFY(browser.settleRestoration());
            auto *tree=qobject_cast<QTreeView *>(browser.activeView());QVERIFY(tree);
            QCOMPARE(tree->model()->rowCount(tree->rootIndex()),1);
        }
    }
    void legacySnapshotOmitsUnrelatedAncestorBranches(){
        QTemporaryDir data;QVERIFY(data.isValid());
        const auto ancestor=data.path(),directory=QDir(ancestor).filePath("target"),child=QDir(directory).filePath("child.txt");
        const auto sibling=QDir(ancestor).filePath("sibling"),nested=QDir(sibling).filePath("nested.txt");
        const auto entry=[](const QString &path,const QString &parent,bool folder,bool complete){
            return QVariantMap{{"path",path},{"parent",parent},{"metadata",QVariantMap{{"name",QFileInfo(path).fileName()},{"folder",folder},{"listedRoot",parent.isEmpty()}}},{"complete",complete}};
        };
        const QVariantList entries{entry(ancestor,{},true,true),entry(sibling,ancestor,true,true),entry(nested,sibling,false,false),entry(directory,ancestor,true,true),entry(child,directory,false,false)};
        const auto json=QJsonDocument::fromVariant(QVariantMap{{"schema",1},{"directory",directory},{"rows",entries}}).toJson(QJsonDocument::Compact);
        LocalFileSnapshotChunkDecoder decoder(directory);QVERIFY(decoder.append(QByteArrayLiteral("CRFS1")+qCompress(json,1)));
        const auto rows=decoder.finish();QVERIFY(rows);
        QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(directory)));QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(child)));
        QVERIFY(!rows->paths.contains(LocalFiles::pathIdentity(sibling)));QVERIFY(!rows->paths.contains(LocalFiles::pathIdentity(nested)));
        const auto parent=rows->paths.constFind(LocalFiles::pathIdentity(ancestor));QVERIFY(parent!=rows->paths.cend());QVERIFY(!rows->rows.at(*parent).childrenComplete);
        const auto target=rows->paths.constFind(LocalFiles::pathIdentity(directory));QVERIFY(target!=rows->paths.cend());QVERIFY(rows->rows.at(*target).childrenComplete);
    }
    void legacySnapshotIsAuthenticatedAndReplacedAtomically(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto directory=data.path(),child=QDir(directory).filePath("child.txt"),token=FolderTabCache::createToken();
        const QVariantList entries{QVariantMap{{"path",directory},{"parent",QString()},{"metadata",QVariantMap{{"name","root"},{"folder",true},{"listedRoot",true}}},{"complete",true}},
            QVariantMap{{"path",child},{"parent",directory},{"metadata",QVariantMap{{"name","child.txt"},{"folder",false}}},{"complete",false}}};
        const auto json=QJsonDocument::fromVariant(QVariantMap{{"schema",1},{"directory",directory},{"rows",entries}}).toJson(QJsonDocument::Compact);
        const auto sealed=RuntimePaths::sealTemporaryCache(token.toLatin1()+QByteArrayLiteral("CRFS1")+qCompress(json,1));QVERIFY(!sealed.isEmpty());
        QVERIFY(QDir().mkpath(RuntimePaths::folderTabCacheDirectory()));const auto path=QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin");
        QFile legacy(path);QVERIFY(legacy.open(QIODevice::WriteOnly));QCOMPARE(legacy.write(sealed),sealed.size());legacy.close();
        const auto other=FolderTabCache::createToken();QFile mismatched(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(other+".bin"));
        QVERIFY(mismatched.open(QIODevice::WriteOnly));QCOMPARE(mismatched.write(sealed),sealed.size());mismatched.close();QByteArray rejected;QVERIFY(!readRecord(other,&rejected));
        LocalFileSnapshotChunkDecoder decoder(directory);QVERIFY(FolderTabCache::readChunks(token,[&](const QByteArray &chunk){return decoder.append(chunk);}));
        const auto rows=decoder.finish();QVERIFY(rows);QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(child)));
        QVERIFY(!FolderTabCache::writeChunks(token,[](QByteArray *){return FolderTabCache::ChunkResult::Error;}));
        QVERIFY(legacy.open(QIODevice::ReadOnly));QCOMPARE(legacy.readAll(),sealed);legacy.close();
        QVERIFY(writeRecord(token,"replacement"));QVERIFY(legacy.open(QIODevice::ReadOnly));QCOMPARE(legacy.read(5),QByteArray("CRFT2"));
    }
    void corruptRecoveryDoesNotPreventNewSnapshot(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(!RuntimePaths::sealTemporaryCache(QByteArrayLiteral("key initialization")).isEmpty());
        const auto directory=RuntimePaths::folderTabCacheDirectory();QVERIFY(QDir().mkpath(directory));
        const auto damagedPath=QDir(directory).filePath("recovery-0123456789abcdef.bin");QFile damaged(damagedPath);
        QVERIFY(damaged.open(QIODevice::WriteOnly));QCOMPARE(damaged.write("damaged"),qint64(7));damaged.close();
        const auto token=FolderTabCache::createToken();bool finished=false,okay=false;QByteArray value("fresh snapshot");
        FolderTabCache::writeChunksAsync(token,this,[value,sent=false](QByteArray *chunk)mutable{
            if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk=value;return FolderTabCache::ChunkResult::Data;
        },[&](bool success){okay=success;finished=true;});
        QTRY_VERIFY_WITH_TIMEOUT(finished,10000);QVERIFY(okay);QByteArray decoded;QVERIFY(readRecord(token,&decoded));QCOMPARE(decoded,value);
        QVERIFY(damaged.open(QIODevice::ReadOnly));QCOMPARE(damaged.readAll(),QByteArray("damaged"));
    }
    void snapshotManifestMergePreservesLiveIndependentFieldsAndBudget(){
        const QVariantMap live{{"directory","/old"},{"expanded",QStringList{"/new"}},{"selection",QStringList{"selected"}},{"history",QVariantList{"history"}},{"treeHeader","wide"},{"cacheToken","old"}};
        const QVariantMap snapshot{{"directory","/snapshot"},{"expanded",QStringList{"/snapshot/child"}},{"selection",QStringList{"stale"}},{"history",QVariantList{"stale"}},{"treeHeader","narrow"},{"cacheToken","new"},{"firstScreen",QString(800,'x')}};
        const auto merged=TabSnapshotManifest::merge(live,snapshot);QCOMPARE(merged.value("directory").toString(),QString("/snapshot"));QCOMPARE(merged.value("cacheToken").toString(),QString("new"));
        QCOMPARE(merged.value("selection"),live.value("selection"));QCOMPARE(merged.value("history"),live.value("history"));QCOMPARE(merged.value("treeHeader"),live.value("treeHeader"));
        const auto trimmed=TabSnapshotManifest::trimScreens({{"schema",1},{"current",0},{"tabs",QVariantList{merged}}},400);
        const auto tab=trimmed.value("tabs").toList().first().toMap();QVERIFY(!tab.contains("firstScreen"));QCOMPARE(tab.value("selection"),live.value("selection"));QVERIFY(QJsonDocument::fromVariant(trimmed).toJson(QJsonDocument::Compact).size()<=400);
    }
    void failedWriteObserverNeverInterruptsStoredSnapshot(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QObject owner;const auto token=FolderTabCache::createToken();bool done=false,success=false;std::atomic<int> failures{0},finished{0};
        FolderTabCache::WriteObserver observer;observer.chunk=[](const QByteArray &)->bool{throw std::runtime_error("observer failure");};
        observer.failed=[&]{++failures;};observer.finished=[&]{++finished;};
        FolderTabCache::writeChunksAsync(token,&owner,[sent=false](QByteArray *chunk)mutable{if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="durable";return FolderTabCache::ChunkResult::Data;},
            [&](bool okay){success=okay;done=true;},std::move(observer));
        QTRY_VERIFY_WITH_TIMEOUT(done,10000);QVERIFY(success);QCOMPARE(failures.load(),1);QCOMPARE(finished.load(),0);
        QByteArray stored;QVERIFY(readRecord(token,&stored));QCOMPARE(stored,QByteArray("durable"));
    }
    void cancelledWriteObserverCannotPublishPartialSnapshot(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *owner=new QObject;const auto token=FolderTabCache::createToken();QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});std::atomic<int> finished{0};
        FolderTabCache::WriteObserver observer;observer.chunk=[&](const QByteArray &){entered.release();release.acquire();return true;};observer.finished=[&]{++finished;};
        FolderTabCache::writeChunksAsync(token,owner,[](QByteArray *chunk){*chunk="partial";return FolderTabCache::ChunkResult::Data;},{},std::move(observer));
        QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);delete owner;release.release();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QCOMPARE(finished.load(),0);
        QByteArray stored;QVERIFY(!readRecord(token,&stored));
    }
    void committedCaptureCanBecomeStaleBeforeItsGuiReceipt(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        LocalFiles model(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);model.setWatchingEnabled(false);
        const auto make=[&](const QString &name){return QVariantMap{{"name",name},{"path",files.filePath(name)},{"folder",false}};};
        model.adoptSearchEntries(files.path(),{make("before.txt")},true);QObject owner;
        auto *capture=LocalFileSnapshotCapture::create(&model,files.path(),{},&owner);QVERIFY(capture);
        const auto token=FolderTabCache::createToken();QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});bool done=false,success=false;
        FolderTabCache::WriteObserver observer;observer.chunk=[](const QByteArray &){return true;};observer.finished=[&]{entered.release();release.acquire();};
        FolderTabCache::writeChunksAsync(token,capture,[capture](QByteArray *chunk){return capture->next(chunk);},[&](bool okay){success=okay;done=true;},std::move(observer));
        QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);model.adoptSearchEntries(files.path(),{make("before.txt"),make("after.txt")},true);QVERIFY(capture->invalidated());
        release.release();QTRY_VERIFY_WITH_TIMEOUT(done,10000);QVERIFY(success);QVERIFY(capture->invalidated());QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
    }
    void oversizedTreeSnapshotNeverClaimsACompleteFrame(){
        QTemporaryDir files;QDir root(files.path());for(int i=0;i<530;++i){QFile item(root.filePath(QString("Item-%1.txt").arg(i,4,10,QLatin1Char('0'))));QVERIFY(item.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),530);
        auto *source=browser->localFiles();QVariantList entries;const auto append=[&](const QModelIndex &index){auto metadata=source->cachedEntryMetadata(index);
            metadata.insert("path",source->filePath(index));metadata.insert("parentPath",source->filePath(index.parent()));metadata.insert("displayName",index.data(Qt::DisplayRole));metadata.insert("listedRoot",source->isListedRoot(index));entries.append(metadata);};
        QList<QModelIndex> ancestors;for(auto index=source->index(files.path());index.isValid();index=index.parent())ancestors.prepend(index);for(const auto &index:ancestors)append(index);
        const auto parent=source->index(files.path());for(int i=0;i<source->rowCount(parent);++i)append(source->index(i,0,parent));
        const QVariantMap complete{{"schema",1},{"directory",files.path()},{"rows",entries},{"completeDirectory",true},{"directoryRows",530},{"completePaths",QVariantList{files.path()}}};
        const auto encoded=FileStartupSnapshot::encodeTabSnapshot(complete);qInfo()<<"oversized-snapshot-measure"<<entries.size()<<encoded.size();
        const auto fullRows=captureRows(source,files.path(),{});QVERIFY(fullRows);
        const auto compact=FileStartupSnapshot::compactFromRows(fullRows,files.path(),{}, {},"token","key",32*1024);QVERIFY(!compact.isEmpty());QVERIFY(compact.size()<=32*1024);
        QVERIFY(!FileStartupSnapshot::compactFromRows(fullRows,files.path(),{}, {},"token","key",1).size());
        auto tooLarge=std::make_shared<LocalFileRows>(*fullRows);QVERIFY(!tooLarge->rows.isEmpty());const auto prototype=tooLarge->rows.last();const auto metadata=tooLarge->startupMetadata.value(LocalFiles::pathIdentity(prototype.path));QVERIFY(!metadata.isEmpty());
        for(int i=0;i<1700;++i){auto row=prototype;row.editName=QString("extra-%1-").arg(i)+QString(180,'x');row.path=QDir(files.path()).filePath(row.editName);row.display[0]=row.editName;
            auto record=metadata;record.insert("name",row.editName);record.insert("displayName",row.editName);record.insert("path",row.path);
            tooLarge->paths.insert(LocalFiles::pathIdentity(row.path),tooLarge->rows.size());tooLarge->startupMetadata.insert(LocalFiles::pathIdentity(row.path),record);tooLarge->rows.append(std::move(row));}
        QVERIFY(FileStartupSnapshot::compactFromRows(tooLarge,files.path(),{}, {},"token","key",32*1024).isEmpty());
        auto snapshot=FileStartupSnapshot::capture(browser->localFiles(),view,files.path(),browser->state().tileZoom,true);
        QVERIFY(!snapshot.isEmpty());QVERIFY(!snapshot.contains("completePaths"));snapshot.insert("snapshotToken","token");snapshot.insert("tabViewKey","key");
        QVERIFY(!FileStartupSnapshot::decodeBound(snapshot,files.path(),"token","key",{},{}));
    }
    void failedManifestCommitKeepsPreviousSnapshot(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
        TemplateWindow window;window.restoreNavigation();window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int target=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),target+1);
        auto *store=dynamic_cast<TabManifestStore *>(window.findChild<QObject *>("tabManifestStore"));QVERIFY(store);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle()&&store->idle(),10000);
        const auto token=tabs->stateAt(target).tabCacheToken;QVERIFY(!token.isEmpty());QByteArray oldSnapshot;QVERIFY(readRecord(token,&oldSnapshot));
        QFile manifest(RuntimePaths::userDataFile("fileBrowser/tabs"));QVERIFY(manifest.open(QIODevice::ReadOnly));const auto original=manifest.readAll();manifest.close();QVERIFY(!original.isEmpty());
        auto damaged=original;damaged[damaged.size()-1]^=1;QVERIFY(manifest.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(manifest.write(damaged),qint64(damaged.size()));manifest.close();
        tabs->activate(target);QTRY_COMPARE(tabs->currentIndex(),target);tabs->activate(target+1);QTRY_COMPARE(tabs->currentIndex(),target+1);
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle()&&store->idle(),10000);QVERIFY(manifest.open(QIODevice::ReadOnly));QCOMPARE(manifest.readAll(),damaged);manifest.close();
        QByteArray retained;QVERIFY(readRecord(token,&retained));QCOMPARE(retained,oldSnapshot);
        QVERIFY(manifest.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(manifest.write(original),qint64(original.size()));manifest.close();
    }
    void eachCommittedTabSnapshotHasAnImmutableToken(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));QFile child(root.filePath("Target/child.txt"));QVERIFY(child.open(QIODevice::WriteOnly));child.close();
        TemplateWindow window;window.resize(900,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(root.filePath("Target")));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int target=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),target+1);
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);const auto firstState=tabs->stateAt(target);const auto first=firstState.tabCacheToken;QVERIFY(!first.isEmpty());
        const auto screen=FileStartupSnapshot::decodeTabSnapshot(firstState.tabPresentation);QVERIFY(!screen.isEmpty());const auto key=screen.value("tabViewKey").toByteArray();
        QVERIFY(FileStartupSnapshot::decodeBound(screen,firstState.directory,first,key,{},{}));
        QVERIFY(!FileStartupSnapshot::decodeBound(screen,firstState.directory,first+"x",key,{},{}));
        QVERIFY(!FileStartupSnapshot::decodeBound(screen,firstState.directory,first,key+"x",{},{}));
        auto legacyScreen=screen;legacyScreen.remove("snapshotToken");QVERIFY(FileStartupSnapshot::decode(legacyScreen,firstState.directory));QVERIFY(!FileStartupSnapshot::decodeBound(legacyScreen,firstState.directory,first,key,{},{}));
        tabs->activate(target);QTRY_COMPARE(tabs->currentIndex(),target);tabs->activate(target+1);QTRY_COMPARE(tabs->currentIndex(),target+1);
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);const auto second=tabs->stateAt(target).tabCacheToken;QVERIFY(!second.isEmpty());QVERIFY2(first!=second,"A later capture overwrote the previously committed snapshot token");
        const auto identity=tabs->stateAt(target).runtimeTabId;QVERIFY(identity);
        tabs->activate(target);QTRY_COMPARE(tabs->currentIndex(),target);tabs->activate(target+1);QTRY_COMPARE(tabs->currentIndex(),target+1);tabs->move(target,target+1);
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QCOMPARE(tabs->stateAt(target+1).runtimeTabId,identity);
        const auto third=tabs->stateAt(target+1).tabCacheToken;QVERIFY(!third.isEmpty());QVERIFY(third!=second);
        const auto survivor=tabs->stateAt(target).runtimeTabId;tabs->activate(target+1);QTRY_COMPARE(tabs->currentIndex(),target+1);tabs->activate(target);QTRY_COMPARE(tabs->currentIndex(),target);
        tabs->close(target+1);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QCOMPARE(tabs->count(),1);QCOMPARE(tabs->stateAt(0).runtimeTabId,survivor);
    }
    void blockedReadDoesNotHoldUnrelatedTokenAndPreservesOwnOrder(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QObject owner;const auto a=FolderTabCache::createToken(),b=FolderTabCache::createToken();QVERIFY(writeRecord(a,"before"));
        QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});bool readDone=false,otherDone=false,sameDone=false;
        FolderTabCache::readChunksAsync(a,&owner,[&](const QByteArray &){entered.release();release.acquire();return true;},[&](bool){readDone=true;});
        QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);
        auto write=[&](const QString &token,bool *done){FolderTabCache::writeChunksAsync(token,&owner,[sent=false](QByteArray *chunk)mutable{
            if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="after";return FolderTabCache::ChunkResult::Data;
        },[done](bool okay){*done=okay;});};
        write(a,&sameDone);write(b,&otherDone);QTRY_VERIFY_WITH_TIMEOUT(otherDone,5000);QVERIFY(!sameDone);QVERIFY(!readDone);
        release.release();QTRY_VERIFY_WITH_TIMEOUT(readDone,10000);QTRY_VERIFY_WITH_TIMEOUT(sameDone,10000);QTRY_VERIFY(FolderTabCache::idle());
        QByteArray result;QVERIFY(readRecord(a,&result));QCOMPARE(result,QByteArray("after"));
    }
    void queuedRemovePrecedesLaterReadOfSameToken(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QObject owner;const auto a=FolderTabCache::createToken(),b=FolderTabCache::createToken();QVERIFY(writeRecord(a,"old"));
        QSemaphore entered,release;const auto unblock=qScopeGuard([&]{release.release();});bool writeDone=false,readDone=false,readOkay=true;
        FolderTabCache::WriteObserver observer;observer.chunk=[&](const QByteArray &){entered.release();release.acquire();return true;};
        FolderTabCache::writeChunksAsync(b,&owner,[sent=false](QByteArray *chunk)mutable{if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="other";return FolderTabCache::ChunkResult::Data;},[&](bool){writeDone=true;},std::move(observer));
        QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);QLockFile held(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(a+".bin.lock"));held.setStaleLockTime(0);QVERIFY(held.tryLock(0));FolderTabCache::removeAsync(a);
        FolderTabCache::readChunksAsync(a,&owner,[](const QByteArray &){return true;},[&](bool okay){readOkay=okay;readDone=true;});
        QTest::qWait(100);QVERIFY(!readDone);held.unlock();release.release();QTRY_VERIFY_WITH_TIMEOUT(writeDone&&readDone,10000);QVERIFY(!readOkay);QTRY_VERIFY(FolderTabCache::idle());
    }
    void blockedRemovalDoesNotDelayUnrelatedCommit(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QObject owner;const auto old=FolderTabCache::createToken(),next=FolderTabCache::createToken();QVERIFY(writeRecord(old,"old"));
        QLockFile held(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(old+".bin.lock"));held.setStaleLockTime(0);QVERIFY(held.tryLock(0));
        FolderTabCache::removeAsync(old);bool done=false,okay=false;
        FolderTabCache::writeChunksAsync(next,&owner,[sent=false](QByteArray *chunk)mutable{if(sent)return FolderTabCache::ChunkResult::End;sent=true;*chunk="new";return FolderTabCache::ChunkResult::Data;},[&](bool result){okay=result;done=true;});
        QTRY_VERIFY_WITH_TIMEOUT(done,800);QVERIFY(okay);QVERIFY(held.isLocked());QVERIFY(QFileInfo::exists(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(old+".bin")));
        held.unlock();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QByteArray actual;QVERIFY(readRecord(next,&actual));QCOMPARE(actual,QByteArray("new"));
    }
    void recoveryCopyAuthenticatesAndRetainsOnlyCommittedTokens(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QObject owner;const auto source=FolderTabCache::createToken();const QByteArray value=randomChunk(27)+randomChunk(28);
        writeRecordAsync(source,value,&owner);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QByteArray original;QVERIFY(readRecord(source,&original));QCOMPARE(original,value);
        bool complete=false,success=false;QString copy;FolderTabCache::copyForRecoveryAsync(source,&owner,[&](bool okay,QString target){success=okay;copy=target;complete=true;});
        QTRY_VERIFY_WITH_TIMEOUT(complete,10000);QVERIFY(success);QVERIFY(!copy.isEmpty());QVERIFY(copy!=source);
        QByteArray duplicate;QVERIFY(readRecord(copy,&duplicate));QCOMPARE(duplicate,value);
        const auto path=QDir(RuntimePaths::folderTabCacheDirectory()).filePath(source+".bin");QFile file(path);QVERIFY(file.open(QIODevice::ReadWrite));QVERIFY(file.seek(file.size()-1));QByteArray byte=file.read(1);byte[0]^=1;QVERIFY(file.seek(file.size()-1));QCOMPARE(file.write(byte),qint64(1));file.close();
        complete=false;FolderTabCache::copyForRecoveryAsync(source,&owner,[&](bool okay,QString target){success=okay;QVERIFY(target.isEmpty());complete=true;});
        QTRY_VERIFY_WITH_TIMEOUT(complete,10000);QVERIFY(!success);duplicate.clear();QVERIFY(readRecord(copy,&duplicate));QCOMPARE(duplicate,value);
        const auto before=QDir(RuntimePaths::folderTabCacheDirectory()).entryList({"*.bin"},QDir::Files);auto *cancelled=new QObject;
        FolderTabCache::copyForRecoveryAsync(copy,cancelled,[](bool,QString){});delete cancelled;QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
        QCOMPARE(QDir(RuntimePaths::folderTabCacheDirectory()).entryList({"*.bin"},QDir::Files),before);
        FolderTabCache::releaseRecoveryTokens({copy});QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QVERIFY(!QFileInfo::exists(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(copy+".bin")));
        FolderTabCache::removeAsync(source);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
    }
    void missingProbeDoesNotTreatCorruptionAsAbsence(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));const auto token=FolderTabCache::createToken();
        bool finished=false,missing=false;FolderTabCache::isMissingAsync(token,this,[&](bool result){missing=result;finished=true;});
        QTRY_VERIFY(finished);QVERIFY(missing);
        QVERIFY(QDir().mkpath(RuntimePaths::folderTabCacheDirectory()));QFile damaged(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin"));
        QVERIFY(damaged.open(QIODevice::WriteOnly));QCOMPARE(damaged.write("damaged"),qint64(7));damaged.close();
        finished=false;FolderTabCache::isMissingAsync(token,this,[&](bool result){missing=result;finished=true;});QTRY_VERIFY(finished);QVERIFY(!missing);
    }
    void cacheTransactionRejectsRootChangeUntilAuthenticatedCommit(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir first,second;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(first.path(),false));
        const auto token=FolderTabCache::createToken();int count=0;bool switched=true;QString error;
        QVERIFY(FolderTabCache::writeChunks(token,[&](QByteArray *chunk){
            if(count++==0){*chunk="one";return FolderTabCache::ChunkResult::Data;}
            if(count==2){switched=RuntimePaths::initialize(second.path(),false,&error);*chunk="two";return FolderTabCache::ChunkResult::Data;}
            return FolderTabCache::ChunkResult::End;
        }));
        QVERIFY(!switched);QVERIFY(!error.isEmpty());QCOMPARE(RuntimePaths::applicationRoot(),QDir(first.path()).absolutePath());
        QByteArray value;QVERIFY(readRecord(token,&value));QCOMPARE(value,QByteArray("onetwo"));QVERIFY(FolderTabCache::remove(token));
        QVERIFY(RuntimePaths::initialize(second.path(),false));
    }
    void queuedSnapshotCannotCrossRootEpochEvenWhenPathReturns(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir first,second;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(first.path(),false));
        QObject owner;const auto one=FolderTabCache::createToken(),two=FolderTabCache::createToken();bool firstDone=false,secondDone=false,switched=false,secondOkay=true;
        FolderTabCache::writeChunksAsync(one,&owner,[part=0](QByteArray *chunk)mutable{if(part++)return FolderTabCache::ChunkResult::End;*chunk="first";return FolderTabCache::ChunkResult::Data;},
            [&](bool okay){firstDone=okay;switched=RuntimePaths::initialize(second.path(),false)&&RuntimePaths::initialize(first.path(),false);});
        FolderTabCache::writeChunksAsync(two,&owner,[part=0](QByteArray *chunk)mutable{if(part++)return FolderTabCache::ChunkResult::End;*chunk="stale";return FolderTabCache::ChunkResult::Data;},
            [&](bool okay){secondOkay=okay;secondDone=true;});
        QTRY_VERIFY_WITH_TIMEOUT(secondDone,10000);QVERIFY(firstDone);QVERIFY(switched);QVERIFY(!secondOkay);
        QByteArray value;QVERIFY(readRecord(one,&value));QCOMPARE(value,QByteArray("first"));QVERIFY(!readRecord(two,&value));
        FolderTabCache::removeAsync(one);FolderTabCache::removeAsync(two);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
    }
    void largeSnapshotReportsActualProcessMemoryAndBatchLatency(){
        QTemporaryDir files;QVERIFY(files.isValid());ProcessStatsBackend stats;
        const auto sample=[&]{return stats.sample(false,true,false).value("memoryDetails").toMap();};
        const auto before=sample();QElapsedTimer elapsed;elapsed.start();
        auto model=std::make_unique<LocalFiles>(nullptr,LocalFiles::DirectoryAdmission{},LocalFiles::ReadPolicy::ReceiptsOnly);
        QVariantList entries;for(int i=0;i<20000;++i){const auto name=QString("entry-%1.txt").arg(i,5,10,QLatin1Char('0'));
            entries.append(QVariantMap{{"name",name},{"path",files.filePath(name)},{"folder",false},{"bytes",i}});}
        model->adoptSearchEntries(files.path(),entries,true);entries.clear();const auto populated=sample();const auto populateMs=elapsed.elapsed();
        QObject owner;auto *capture=LocalFileSnapshotCapture::create(model.get(),files.path(),{},&owner);QVERIFY(capture);
        LocalFileSnapshotChunkDecoder decoder(files.path());qint64 maxBatchUs=0;int chunks=0;elapsed.restart();
        for(;;){QByteArray chunk;QElapsedTimer batch;batch.start();const auto result=capture->next(&chunk);maxBatchUs=qMax(maxBatchUs,batch.nsecsElapsed()/1000);
            if(result==FolderTabCache::ChunkResult::End)break;QCOMPARE(result,FolderTabCache::ChunkResult::Data);QVERIFY(decoder.append(chunk));++chunks;}
        const auto captured=sample();const auto rows=decoder.finish();QVERIFY(rows);const auto captureMs=elapsed.elapsed();
        auto restored=std::make_unique<LocalFiles>(nullptr,LocalFiles::DirectoryAdmission{},LocalFiles::ReadPolicy::ReceiptsOnly);
        elapsed.restart();restored->restoreRows(rows);const auto restoredMemory=sample();const auto restoreMs=elapsed.elapsed();
        QVERIFY(restored->isDirectoryLoaded(files.path()));QVERIFY(chunks>=157);
        qInfo()<<"snapshot-memory-20000"<<"before"<<before<<"populated"<<populated<<"decoded"<<captured<<"restored"<<restoredMemory
               <<"populate-ms"<<populateMs<<"capture-ms"<<captureMs<<"restore-ms"<<restoreMs<<"max-batch-us"<<maxBatchUs;
    }
    void chunkedSnapshotCapturesLargeDirectoriesInBoundedGuiBatches(){
        QTemporaryDir files;LocalFiles model(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);QVariantList entries;
        for(int i=0;i<5000;++i){const auto name=QString("entry-%1.txt").arg(i,5,10,QLatin1Char('0'));
            entries.append(QVariantMap{{"name",name},{"path",files.filePath(name)},{"folder",false},{"bytes",i},{"modified",qint64(1700000000000)}});}
        model.adoptSearchEntries(files.path(),entries,true);QVERIFY(model.isDirectoryLoaded(files.path()));QObject owner;
        auto *capture=LocalFileSnapshotCapture::create(&model,files.path(),{},&owner);QVERIFY(capture);
        LocalFileSnapshotChunkDecoder decoder(files.path());int chunks=0;
        while(true){QByteArray chunk;const auto result=capture->next(&chunk);if(result==FolderTabCache::ChunkResult::End)break;
            QCOMPARE(result,FolderTabCache::ChunkResult::Data);QVERIFY(!chunk.isEmpty());QVERIFY(chunk.size()<=FolderTabCache::maximumChunkBytes);QVERIFY(decoder.append(chunk));++chunks;}
        QVERIFY(chunks>=40);const auto rows=decoder.finish();QVERIFY(rows);
        const auto directory=rows->paths.constFind(LocalFiles::pathIdentity(files.path()));QVERIFY(directory!=rows->paths.cend());QVERIFY(rows->rows.at(*directory).childrenComplete);
        QCOMPARE(rows->rows.at(*directory).children.size(),5000);QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(files.filePath("entry-04999.txt"))));
        delete capture;auto *cancelled=LocalFileSnapshotCapture::create(&model,files.path(),{},&owner);QVERIFY(cancelled);
        QByteArray first;QCOMPARE(cancelled->next(&first),FolderTabCache::ChunkResult::Data);
        model.adoptSearchEntries(files.path(),{entries.first()},true);QByteArray discarded;QCOMPARE(cancelled->next(&discarded),FolderTabCache::ChunkResult::Error);delete cancelled;
        LocalFileSnapshotChunkDecoder malformed(files.path());QVERIFY(!malformed.append(QByteArray(4,'\0')));
    }
    void chunkedSnapshotWritesAndReadsThroughTheSingleWorker(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        LocalFiles model(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);QVariantList entries;
        for(int i=0;i<3000;++i){const auto name=QString("entry-%1.txt").arg(i,5,10,QLatin1Char('0'));
            entries.append(QVariantMap{{"name",name},{"path",files.filePath(name)},{"folder",false},{"bytes",i}});}
        model.adoptSearchEntries(files.path(),entries,true);QObject owner;auto *capture=LocalFileSnapshotCapture::create(&model,files.path(),{},&owner);QVERIFY(capture);
        const auto token=FolderTabCache::createToken();bool written=false,writeOkay=false;const QPointer<LocalFileSnapshotCapture> source=capture;
        FolderTabCache::writeChunksAsync(token,capture,[source](QByteArray *chunk){return source?source->next(chunk):FolderTabCache::ChunkResult::Error;},[&](bool okay){writeOkay=okay;written=true;});
        QTRY_VERIFY_WITH_TIMEOUT(written,30000);QVERIFY(writeOkay);delete capture;
        auto decoder=std::make_shared<LocalFileSnapshotChunkDecoder>(files.path());bool read=false,readOkay=false;
        FolderTabCache::readChunksAsync(token,&owner,[decoder](const QByteArray &chunk){return decoder->append(chunk);},[&](bool okay){readOkay=okay;read=true;});
        QTRY_VERIFY_WITH_TIMEOUT(read,30000);QVERIFY(readOkay);const auto rows=decoder->finish();QVERIFY(rows);
        const auto root=rows->paths.constFind(LocalFiles::pathIdentity(files.path()));QVERIFY(root!=rows->paths.cend());QCOMPARE(rows->rows.at(*root).children.size(),3000);
        FolderTabCache::removeAsync(token);QTRY_VERIFY(FolderTabCache::idle());
    }
    void snapshotCaptureSurvivesUnrelatedSiblingRetirement(){
        QTemporaryDir files;const auto a=files.filePath("A"),b=files.filePath("B");LocalFiles model(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
        const auto folder=[](const QString &path){return QVariantMap{{"name",QFileInfo(path).fileName()},{"path",path},{"folder",true}};};
        model.adoptSearchEntries(files.path(),{folder(a),folder(b)},true);QVariantList entries;
        for(int i=0;i<300;++i){const auto name=QString("item-%1.txt").arg(i,3,10,QLatin1Char('0'));entries.append(QVariantMap{{"name",name},{"path",QDir(a).filePath(name)},{"folder",false}});}
        model.adoptSearchEntries(a,entries,true);QObject owner;auto *capture=LocalFileSnapshotCapture::create(&model,a,{},&owner);QVERIFY(capture);
        LocalFileSnapshotChunkDecoder decoder(a);QByteArray first;QCOMPARE(capture->next(&first),FolderTabCache::ChunkResult::Data);QVERIFY(decoder.append(first));
        model.adoptSearchEntries(files.path(),{folder(a)},true);QVERIFY(!model.index(b).isValid());
        while(true){QByteArray chunk;const auto result=capture->next(&chunk);if(result==FolderTabCache::ChunkResult::End)break;QCOMPARE(result,FolderTabCache::ChunkResult::Data);QVERIFY(decoder.append(chunk));}
        const auto rows=decoder.finish();QVERIFY(rows);const auto root=rows->paths.constFind(LocalFiles::pathIdentity(a));QVERIFY(root!=rows->paths.cend());QCOMPARE(rows->rows.at(*root).children.size(),300);delete capture;
    }
    void retiredSnapshotModelRejectsLateBrowserAdmissionAndKeepsCapture(){
        QTemporaryDir files;std::function<void(QString)> resolved;LocalFiles::DirectoryAdmission admission;
        admission.required=[](const QString &){return true;};
        admission.resolve=[&](const QString &,QObject *,std::function<void(QString)> complete){resolved=std::move(complete);};
        LocalFiles model(nullptr,std::move(admission));model.setWatchingEnabled(false);QVariantList entries;
        for(int i=0;i<300;++i){const auto name=QString("item-%1").arg(i,3,10,QLatin1Char('0'));entries.append(QVariantMap{{"name",name},{"path",files.filePath(name)},{"folder",false}});}
        model.adoptSearchEntries(files.path(),entries,true);QObject owner;
        bool callback=false;model.prepareLocation(files.filePath("delayed"),&owner,[&](QString){callback=true;});QVERIFY(resolved);
        auto *capture=LocalFileSnapshotCapture::create(&model,files.path(),{},&owner);QVERIFY(capture);
        auto *operations=FileOperations::instance();const auto before=files.filePath("item-000"),after=files.filePath("renamed");
        std::thread queued([operations,before,after]{emit operations->renamed(before,after);});queued.join();
        model.retireForSnapshot();resolved(files.filePath("delayed"));QCoreApplication::processEvents();QVERIFY(!callback);QVERIFY(model.index(before).isValid());QVERIFY(!model.index(after).isValid());
        LocalFileSnapshotChunkDecoder decoder(files.path());for(;;){QByteArray chunk;const auto status=capture->next(&chunk);
            if(status==FolderTabCache::ChunkResult::End)break;QCOMPARE(status,FolderTabCache::ChunkResult::Data);QVERIFY(decoder.append(chunk));}
        const auto rows=decoder.finish();QVERIFY(rows);const auto root=rows->paths.constFind(LocalFiles::pathIdentity(files.path()));QVERIFY(root!=rows->paths.cend());QCOMPARE(rows->rows.at(*root).children.size(),300);
    }
    void closingTabSuppressesLateCaptureFailure(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Target"));QFile file(root.filePath("Target/item.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
        QVERIFY(tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
        const auto captures=[&]{int count=0;for(auto *child:tabs->children())if(dynamic_cast<LocalFileSnapshotCapture *>(child))++count;return count;};
        QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(root.filePath("Target")),10000);
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle()&&captures()==0,10000);
        QObject owners[4];for(int i=0;i<4;++i){
            const auto lease=browser->localFiles()->retainSnapshotDirectories(root.filePath("Target"),{},&owners[i]);
            const auto diagnostic=QString("lease %1/4 rejected: loaded=%2 structural=%3 cacheIdle=%4 captures=%5")
                .arg(i+1).arg(browser->localFiles()->isDirectoryLoaded(root.filePath("Target")))
                .arg(browser->localFiles()->structuralChangeInProgress()).arg(FolderTabCache::idle()).arg(captures());
            QVERIFY2(lease,qPrintable(diagnostic));
        }
        tabs->close(1);QCOMPARE(tabs->count(),1);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);QTest::qWait(100);
        QVERIFY(!window.findChild<QObject *>("sharedCommandToast"));
    }
    void chunkWorkerRequestsBatchesOnOwnerThreadAndCancelsSupersededWrites(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QObject owner;const auto token=FolderTabCache::createToken();bool firstDone=false,firstOkay=true,secondDone=false,secondOkay=false,onOwnerThread=true;
        FolderTabCache::writeChunksAsync(token,&owner,[&](QByteArray *chunk){onOwnerThread&=QThread::currentThread()==owner.thread();*chunk="old";return FolderTabCache::ChunkResult::Data;},[&](bool success){firstDone=true;firstOkay=success;});
        int next=0;FolderTabCache::writeChunksAsync(token,&owner,[&](QByteArray *chunk){
            onOwnerThread&=QThread::currentThread()==owner.thread();if(next++==2)return FolderTabCache::ChunkResult::End;*chunk=QByteArray::number(next);return FolderTabCache::ChunkResult::Data;
        },[&](bool success){secondDone=true;secondOkay=success;});
        QTRY_VERIFY_WITH_TIMEOUT(firstDone&&secondDone,15000);QVERIFY(!firstOkay);QVERIFY(secondOkay);QVERIFY(onOwnerThread);
        QByteArray value;QVERIFY(FolderTabCache::readChunks(token,[&](const QByteArray &chunk){value+=chunk;return true;}));QCOMPARE(value,QByteArray("12"));
        auto *cancelled=new QObject;FolderTabCache::writeChunksAsync(token,cancelled,[](QByteArray *chunk){*chunk="cancel";return FolderTabCache::ChunkResult::Data;});delete cancelled;
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);value.clear();QVERIFY(FolderTabCache::readChunks(token,[&](const QByteArray &chunk){value+=chunk;return true;}));QCOMPARE(value,QByteArray("12"));
        FolderTabCache::removeAsync(token);QTRY_VERIFY(FolderTabCache::idle());
    }
    void newerParentReceiptsRespectOnlyLiveRootAndLeases(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));
        const auto a=root.filePath("A"),b=root.filePath("B");LocalFiles model(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
        const auto folder=[](const QString &path){return QVariantMap{{"name",QFileInfo(path).fileName()},{"path",path},{"folder",true}};};
        model.adoptSearchEntries(files.path(),{folder(a),folder(b)},true);model.adoptSearchEntries(a,{folder(QDir(a).filePath("Child"))},true);model.adoptSearchEntries(b,{},true);
        model.setWatchingEnabled(false);model.watchDirectory(a);model.adoptSearchEntries(files.path(),{folder(b)},true);
        QVERIFY(model.index(a).isValid());QVERIFY(model.isDirectoryLoaded(a));
        model.watchDirectory(b);model.adoptSearchEntries(files.path(),{folder(b)},true);QVERIFY(!model.index(a).isValid());
        model.adoptSearchEntries(files.path(),{folder(a),folder(b)},true);model.adoptSearchEntries(a,{folder(QDir(a).filePath("Child"))},true);
        QObject owner;const auto lease=model.retainSnapshotDirectories(a,{},&owner);QVERIFY(lease);
        model.adoptSearchEntries(files.path(),{folder(b)},true);QVERIFY(model.index(a).isValid());QVERIFY(model.isDirectoryLoaded(a));
        model.releaseSnapshotDirectories(lease);model.adoptSearchEntries(files.path(),{folder(b)},true);QVERIFY(!model.index(a).isValid());
    }
    void chunkTransactionsPreserveAtomicityAndAuthenticateTheWholeFile(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto token=FolderTabCache::createToken();QVERIFY(writeRecord(token,"old-snapshot"));
        int produced=0;QVERIFY(FolderTabCache::writeChunks(token,[&](QByteArray *chunk){
            if(produced==10)return FolderTabCache::ChunkResult::End;
            *chunk=randomChunk(produced++);return FolderTabCache::ChunkResult::Data;
        }));
        const auto path=QDir(RuntimePaths::folderTabCacheDirectory()).filePath(token+".bin");QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.size()>2*1024*1024);QCryptographicHash before(QCryptographicHash::Sha256);QVERIFY(before.addData(&file));const auto digest=before.result();file.close();
        int received=0;QVERIFY(FolderTabCache::readChunks(token,[&](const QByteArray &chunk){
            const bool matches=chunk==randomChunk(received);++received;return matches;
        }));QCOMPARE(received,10);
        int failed=0;QVERIFY(!FolderTabCache::writeChunks(token,[&](QByteArray *chunk){
            if(++failed==3)return FolderTabCache::ChunkResult::Error;*chunk="replacement";return FolderTabCache::ChunkResult::Data;
        }));
        QVERIFY(file.open(QIODevice::ReadOnly));QCryptographicHash after(QCryptographicHash::Sha256);QVERIFY(after.addData(&file));QCOMPARE(after.result(),digest);file.close();
        QVERIFY(file.open(QIODevice::ReadWrite));QVERIFY(file.seek(80));char byte;QCOMPARE(file.read(&byte,1),qint64(1));QVERIFY(file.seek(80));byte^=1;QCOMPARE(file.write(&byte,1),qint64(1));file.close();
        QVERIFY(!FolderTabCache::readChunks(token,[](const QByteArray &){return true;}));
        QVERIFY(!FolderTabCache::writeChunks(token,[](QByteArray *chunk){*chunk="must-not-overwrite";return FolderTabCache::ChunkResult::Data;}));
        QVERIFY(FolderTabCache::remove(token));
    }
    void completeSnapshotRequiresEveryExpandedDirectoryAndFitsBudget(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Parent/Empty"));
        QFile child(root.filePath("Parent/item.txt"));QVERIFY(child.open(QIODevice::WriteOnly));child.close();
        FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(browser.navigate(files.path()));
        auto *local=browser.localFiles();QTRY_VERIFY(local->isDirectoryLoaded(files.path()));
        const auto parent=root.filePath("Parent"),empty=root.filePath("Parent/Empty");
        QVERIFY(!captureRows(local,files.path(),{parent}));
        local->prepareLocation(parent,&browser,[](const QString &){});QTRY_VERIFY(local->isDirectoryLoaded(parent));
        local->prepareLocation(empty,&browser,[](const QString &){});QTRY_VERIFY(local->isDirectoryLoaded(empty));
        const auto snapshot=captureRows(local,files.path(),{parent,empty});QVERIFY(snapshot);
        for(const auto &path:{files.path(),parent,empty}){
            const auto found=snapshot->paths.constFind(LocalFiles::pathIdentity(path));QVERIFY(found!=snapshot->paths.cend());QVERIFY(snapshot->rows.at(*found).childrenComplete);
        }
        LocalFileSnapshotChunkDecoder malformed(files.filePath("wrong"));QObject owner;auto *capture=LocalFileSnapshotCapture::create(local,files.path(),{parent,empty},&owner);QVERIFY(capture);
        QByteArray chunk;QCOMPARE(capture->next(&chunk),FolderTabCache::ChunkResult::Data);QVERIFY(!malformed.append(chunk));
    }
    void networkSnapshotCompressesAThousandCachedRows(){
        QTemporaryDir files;LocalFiles local(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);QVariantList entries;
        for(int i=0;i<1000;++i){const auto name=QString("document-%1.txt").arg(i,4,10,QLatin1Char('0'));
            entries.append(QVariantMap{{"name",name},{"path",files.filePath(name)},{"folder",false},{"link",i==7},{"bytes",i},{"modified",qint64(1700000000000)}});}
        local.adoptSearchEntries(files.path(),entries,true);QVERIFY(local.isDirectoryLoaded(files.path()));QElapsedTimer elapsed;elapsed.start();
        const auto rows=captureRows(&local,files.path(),{});QVERIFY(rows);qInfo()<<"network-snapshot-1000-rows"<<rows->rows.size()<<"capture-ms"<<elapsed.elapsed();
        QVERIFY(rows->startupMetadata.value(LocalFiles::pathIdentity(files.filePath("document-0007.txt"))).value("link").toBool());
    }
    void completeSnapshotRestoresUnsortedSiblingOrder(){
        QTemporaryDir files;QVERIFY(files.isValid());
        for(int cycle=0;cycle<24;++cycle){
            const auto root=files.filePath(QString("tree-%1").arg(cycle));
            LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
            const auto entry=[](const QString &path){return QVariantMap{{"name",QFileInfo(path).fileName()},{"path",path},{"folder",true}};};
            const auto zeta=QDir(root).filePath("Zeta"),alpha=QDir(root).filePath("Alpha");
            source.adoptSearchEntries(root,{entry(zeta),entry(alpha)},true);
            source.adoptSearchEntries(zeta,{entry(QDir(zeta).filePath("Child"))},true);
            source.adoptSearchEntries(alpha,{entry(QDir(alpha).filePath("Child"))},true);
            const auto rows=captureRows(&source,root,{zeta,alpha});QVERIFY(rows);
            LocalFiles restored(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);restored.restoreRows(rows);
            const auto before=source.index(root),after=restored.index(root);QCOMPARE(source.rowCount(before),2);QCOMPARE(restored.rowCount(after),source.rowCount(before));
            for(int row=0;row<source.rowCount(before);++row)QCOMPARE(restored.filePath(restored.index(row,0,after)),source.filePath(source.index(row,0,before)));
        }
    }
    void computerRootSnapshotRoundTripsWithoutFilesystemReads(){
        LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);const auto root=QDir::rootPath();
        source.adoptSearchEntries({},QVariantList{QVariantMap{{"name",root},{"path",root},{"folder",true},{"kind","drive"},{"hidden",false}}},true);
        QVERIFY(source.isDirectoryLoaded({}));const auto snapshot=captureRows(&source,{},{});QVERIFY(snapshot);
        LocalFiles restored(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);restored.restoreRows(snapshot);QVERIFY(restored.isDirectoryLoaded({}));QVERIFY(restored.index(root).isValid());
    }
    void detailsMissingRootDoesNotExposeComputerRows(){
        QTemporaryDir files;QVERIFY(files.isValid());LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);const auto root=QDir::rootPath();source.adoptSearchEntries({},QVariantList{QVariantMap{{"name",root},{"path",root},{"folder",true},{"kind","drive"}}},true);const auto rows=captureRows(&source,{},{});QVERIFY(rows);LocalFileSnapshot snapshot(rows,&source,nullptr);FileTable table(&snapshot);table.setDirectory(files.filePath("missing"));QCOMPARE(table.model()->rowCount(table.rootIndex()),0);table.setDirectory({});QVERIFY(table.model()->rowCount(table.rootIndex())>0);
    }
    void snapshotTracksConfirmedMetadataWithoutChangingRows(){
        QTemporaryDir files;QVERIFY(files.isValid());const auto path=files.filePath("item.txt");LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
        const auto entry=[&](qint64 bytes){return QVariantMap{{"name","item.txt"},{"path",path},{"folder",false},{"bytes",bytes}};};
        source.adoptSearchEntries(files.path(),{entry(1)},true);const auto rows=captureRows(&source,files.path(),{});QVERIFY(rows);LocalFileSnapshot projection(rows,&source,nullptr);const auto item=projection.indexForPath(path);QVERIFY(item.isValid());QCOMPARE(item.data(FileModel::BytesRole).toLongLong(),qint64(1));QSignalSpy changes(&projection,&QAbstractItemModel::dataChanged);
        source.adoptSearchEntries(files.path(),{entry(7)},true);QTRY_COMPARE(item.data(FileModel::BytesRole).toLongLong(),qint64(7));QVERIFY(!changes.isEmpty());
        emit source.directoryReadFailed(files.path(),{{"stage","test-offline"}});QCOMPARE(item.data(FileModel::BytesRole).toLongLong(),qint64(1));source.adoptSearchEntries(files.path(),{entry(6)},true);QTRY_COMPARE(item.data(FileModel::BytesRole).toLongLong(),qint64(6));
        source.adoptSearchEntries(files.path(),{},true);source.adoptSearchEntries(files.path(),{entry(8)},true);QCOMPARE(item.data(FileModel::BytesRole).toLongLong(),qint64(1));
        projection.bindNative(nullptr);source.adoptSearchEntries(files.path(),{entry(9)},true);QCOMPARE(item.data(FileModel::BytesRole).toLongLong(),qint64(1));
    }
    void snapshotMetadataObserverMayDestroyProjection(){
        QTemporaryDir files;QVERIFY(files.isValid());const auto path=files.filePath("item.txt");LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);const auto entry=[&](qint64 bytes){return QVariantMap{{"name","item.txt"},{"path",path},{"folder",false},{"bytes",bytes}};};source.adoptSearchEntries(files.path(),{entry(1)},true);const auto rows=captureRows(&source,files.path(),{});QVERIFY(rows);auto *projection=new LocalFileSnapshot(rows,&source,nullptr);QPointer<LocalFileSnapshot> guard=projection;connect(projection,&QAbstractItemModel::dataChanged,&source,[projection]{delete projection;});source.adoptSearchEntries(files.path(),{entry(2)},true);QVERIFY(!guard);
    }
    void computerSnapshotReceivesVolumeLabelAndCapacity(){
        LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);const auto volume=QDir::rootPath()+"crf-test-vol";
        source.adoptSearchEntries({},QVariantList{QVariantMap{{"name","crf-test-vol"},{"path",volume},{"folder",true},{"kind","drive"}}},true);const auto rows=captureRows(&source,{},{});QVERIFY(rows);LocalFileSnapshot projection(rows,&source,nullptr);const auto item=projection.indexForPath(volume);QVERIFY(item.isValid());QSignalSpy changes(&projection,&QAbstractItemModel::dataChanged);
        FileVolumes::instance()->adoptLabel({{"path",volume},{"known",true},{"label","CRF Test Volume"},{"type",3}});QTRY_VERIFY(item.data(Qt::DisplayRole).toString().contains("CRF Test Volume"));
        FileVolumes::instance()->restoreLabelHints({{"capacities",QVariantMap{{volume,QVariantList{qint64(4096),qint64(1024)}}}}});QTRY_COMPARE(item.data(FileModel::VolumeTotalRole).toLongLong(),qint64(4096));QCOMPARE(item.data(FileModel::VolumeAvailableRole).toLongLong(),qint64(1024));FileVolumes::instance()->restoreLabelHints({{"capacities",QVariantMap{{volume,QVariantList{qint64(0),qint64(0)}}}}});QCOMPARE(item.data(FileModel::VolumeTotalRole).toLongLong(),qint64(4096));QVERIFY(!changes.isEmpty());
    }
    void snapshotKeepsConfirmedDisplayedName(){
        LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);const auto volume=QDir::rootPath()+"crf-sortvol";
        source.adoptSearchEntries({},QVariantList{QVariantMap{{"name","crf-sortvol"},{"path",volume},{"folder",true},{"kind","drive"}}},true);
        FileVolumes::instance()->adoptLabel({{"path",volume},{"known",true},{"label","Zeta Volume"},{"type",3}});const auto native=source.index(volume);QVERIFY(native.isValid());const auto shown=native.data(Qt::DisplayRole).toString();QVERIFY(shown.contains("Zeta Volume"));
        const auto rows=captureRows(&source,{},{});QVERIFY(rows);LocalFileSnapshot projection(rows,nullptr,nullptr);const auto item=projection.indexForPath(volume);QVERIFY(item.isValid());QCOMPARE(item.data(Qt::DisplayRole).toString(),shown);
    }
    void computerSnapshotSortMatchesConfirmedSource(){
        LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);const auto first=QDir::rootPath()+"crf-sort-a",second=QDir::rootPath()+"crf-sort-z";
        source.adoptSearchEntries({},QVariantList{QVariantMap{{"name","crf-sort-a"},{"path",first},{"folder",true},{"kind","drive"}},QVariantMap{{"name","crf-sort-z"},{"path",second},{"folder",true},{"kind","drive"}}},true);
        FileVolumes::instance()->adoptLabel({{"path",first},{"known",true},{"label","Zulu"},{"type",3}});FileVolumes::instance()->adoptLabel({{"path",second},{"known",true},{"label","Alpha"},{"type",3}});
        const auto rows=captureRows(&source,{},{});QVERIFY(rows);LocalFileSnapshot projection(rows,nullptr,nullptr);FileViewFilter filter;filter.setSourceModel(&projection);filter.sort(0);QCOMPARE(filter.rowCount(),2);const auto before=filter.index(0,0).data(FileModel::IdentityRole).toString();QCOMPARE(LocalFiles::pathIdentity(before),LocalFiles::pathIdentity(second));
        projection.bindNative(&source);QCOMPARE(LocalFiles::pathIdentity(filter.index(0,0).data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(before));FileVolumes::instance()->adoptLabel({{"path",first},{"known",true},{"label","Zulu"},{"type",3}});QCOMPARE(LocalFiles::pathIdentity(filter.index(0,0).data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(before));
    }
    void networkTabStorageReplacesAndRemovesOnlyTheMatchingRecord(){
        QTRY_VERIFY(FolderTabCache::idle());
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QString first(16,'a'),second(16,'b');const QByteArray firstValue("private-directory-one"),secondValue("private-directory-two");
        QVERIFY(writeRecord(first,firstValue));QVERIFY(writeRecord(second,secondValue));
        const auto path=QDir(RuntimePaths::folderTabCacheDirectory()).filePath(first+".bin");QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));
        const auto encrypted=file.readAll();file.close();QVERIFY(!encrypted.contains(firstValue));QVERIFY(!encrypted.contains(secondValue));
        QFile otherFile(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(second+".bin"));QVERIFY(otherFile.open(QIODevice::ReadOnly));const auto otherEncrypted=otherFile.readAll();otherFile.close();QVERIFY(!otherEncrypted.contains(secondValue));
        QVERIFY(RuntimePaths::prepareLegacyUserData());
        auto damaged=encrypted;damaged[damaged.size()/2]=char(damaged.at(damaged.size()/2)^1);QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(file.write(damaged),qint64(damaged.size()));file.close();
        QByteArray invalid;QVERIFY(!readRecord(first,&invalid));QVERIFY(!writeRecord(first,"must-not-overwrite"));
        QVERIFY(readRecord(second,&invalid));QCOMPARE(invalid,secondValue);
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),damaged);file.close();QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(file.write(encrypted),qint64(encrypted.size()));file.close();
        const auto key=RuntimePaths::userDataKeyFile(),held=key+".held";QVERIFY(QFile::rename(key,held));
        QVERIFY(RuntimePaths::sealTemporaryCache("new-key-must-not-replace-missing-key").isEmpty());QVERIFY(QFile::rename(held,key));
        QByteArray actual;QVERIFY(readRecord(first,&actual));QCOMPARE(actual,firstValue);
        QVERIFY(writeRecord(first,"replacement"));QVERIFY(FolderTabCache::remove(first));
        QVERIFY(!readRecord(first,&actual));QVERIFY(readRecord(second,&actual));QCOMPARE(actual,secondValue);
        QVERIFY(FolderTabCache::remove(second));QVERIFY(!QFileInfo::exists(path));
        QVERIFY(!writeRecord("invalid",firstValue));
    }
    void networkTabStorageRetiresAbandonedSessions(){
        QTRY_VERIFY(FolderTabCache::idle());
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));const QString abandoned(16,'a');QVERIFY(writeRecord(abandoned,"old"));
        const auto current=FolderTabCache::createToken();QCOMPARE(current.size(),16);writeRecordAsync(current,"new",this);QTRY_VERIFY(FolderTabCache::idle());QVERIFY(QFileInfo::exists(QDir(RuntimePaths::folderTabCacheDirectory()).filePath(current+".bin")));
        QByteArray actual;QVERIFY(!readRecord(abandoned,&actual));QVERIFY(readRecord(current,&actual));QCOMPARE(actual,QByteArray("new"));
        FolderTabCache::removeAsync(current);QTRY_VERIFY(FolderTabCache::idle());QVERIFY(QDir(RuntimePaths::folderTabCacheDirectory()).entryList({"*.bin"},QDir::Files).isEmpty());
    }
    void cleanupRetiresAbandonedSessionLocksWithoutSnapshots(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;QVERIFY(data.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));const auto directory=RuntimePaths::folderTabCacheDirectory();QVERIFY(QDir().mkpath(directory));
        const auto templatePath=QDir(directory).filePath("session-aaaaaaaa.lock");
        QLockFile live(templatePath);live.setStaleLockTime(0);QVERIFY(live.tryLock(0));
        QFile source(templatePath);QVERIFY(source.open(QIODevice::ReadOnly));auto contents=source.readAll();source.close();
        const auto newline=contents.indexOf('\n');QVERIFY(newline>0);contents.replace(0,newline,"999999999");
        const auto stalePath=QDir(directory).filePath("session-bbbbbbbb.lock");QFile stale(stalePath);
        QVERIFY(stale.open(QIODevice::WriteOnly));QCOMPARE(stale.write(contents),qint64(contents.size()));stale.close();
        FolderTabCache::cleanupAbandonedAsync();QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
        QVERIFY(!QFileInfo::exists(stalePath));QVERIFY(QFileInfo::exists(templatePath));
        live.unlock();QVERIFY(!QFileInfo::exists(templatePath));
    }
    void snapshotLeasesRetainOnlyLiveCaptureDirectories(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("A"));QVERIFY(root.mkdir("B"));
        const auto a=root.filePath("A"),b=root.filePath("B");LocalFiles model(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
        const auto folder=[](const QString &path){return QVariantMap{{"name",QFileInfo(path).fileName()},{"path",path},{"folder",true}};};
        model.adoptSearchEntries(files.path(),{folder(a),folder(b)},true);
        model.adoptSearchEntries(a,{folder(QDir(a).filePath("Child"))},true);model.adoptSearchEntries(b,{},true);
        model.setWatchingEnabled(false);model.watchDirectory(b);
        QObject first,second,third,fourth,fifth;
        const auto one=model.retainSnapshotDirectories(a,{},&first),two=model.retainSnapshotDirectories(a,{},&second);
        const auto three=model.retainSnapshotDirectories(a,{},&third),four=model.retainSnapshotDirectories(a,{},&fourth);
        QVERIFY(one&&two&&three&&four);QVERIFY(!model.retainSnapshotDirectories(a,{},&fifth));
        QVERIFY(model.snapshotLeaseProtects(a));QVERIFY(model.snapshotLeaseProtects(files.path()));QVERIFY(!model.snapshotLeaseProtects(b));
        model.releaseUnreferencedDirectories({},true);QVERIFY(model.isDirectoryLoaded(a));QVERIFY(model.isDirectoryLoaded(b));
        model.releaseSnapshotDirectories(one);model.releaseSnapshotDirectories(one);model.releaseSnapshotDirectories(three);model.releaseSnapshotDirectories(four);
        QVERIFY(model.isDirectoryLoaded(a));
        auto *last=new QObject;const auto replacement=model.retainSnapshotDirectories(a,{},last);QVERIFY(replacement);
        model.releaseSnapshotDirectories(two);QVERIFY(model.isDirectoryLoaded(a));delete last;QVERIFY(!model.isDirectoryLoaded(a));
        QVERIFY(model.isDirectoryLoaded(b));
        const auto pending=model.retainSnapshotDirectories(a,{},&fifth,false);QVERIFY(pending);QVERIFY(model.snapshotLeaseProtects(a));
        model.releaseSnapshotDirectories(pending);QVERIFY(!model.snapshotLeaseProtects(a));
        model.adoptSearchEntries(files.path(),{folder(a),folder(b)},true);model.adoptSearchEntries(a,{},true);
        model.setRootPath(a);const auto switching=model.retainSnapshotDirectories(b,{},&fifth);QVERIFY(switching);
        model.releaseUnreferencedDirectories({},true);model.releaseSnapshotDirectories(switching);
        QVERIFY(model.isDirectoryLoaded(a));QVERIFY(model.isDirectoryLoaded(b));
    }
    void rejectedTabCacheReplacementPreservesLastSnapshot(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto token=FolderTabCache::createToken();QVERIFY(writeRecord(token,"valid-last-snapshot"));
        bool rejected=false;FolderTabCache::writeChunksAsync(token,this,[](QByteArray *chunk){*chunk=QByteArray(FolderTabCache::maximumChunkBytes+1,'x');return FolderTabCache::ChunkResult::Data;},[&](bool okay){QVERIFY(!okay);rejected=true;});QTRY_VERIFY(rejected);QTRY_VERIFY(FolderTabCache::idle());
        QByteArray result;QVERIFY(readRecord(token,&result));QCOMPARE(result,QByteArray("valid-last-snapshot"));
        // Queued producers retain only one bounded chunk while the worker
        // serializes them; a later valid replacement must still commit.
        const QByteArray payload(FolderTabCache::maximumChunkBytes,'x');QStringList filler;
        for(int i=0;i<9;++i){const auto id=FolderTabCache::createToken();filler.append(id);writeRecordAsync(id,payload,this);}
        writeRecordAsync(token,"newer-snapshot",this);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),30000);
        QVERIFY(readRecord(token,&result));QCOMPARE(result,QByteArray("newer-snapshot"));
        for(const auto &id:filler)FolderTabCache::removeAsync(id);
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),30000);
        QVERIFY(FolderTabCache::remove(token));
    }
    void networkTabStorageKeepsAnotherLiveSession(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto directory=RuntimePaths::folderTabCacheDirectory();QVERIFY(QDir().mkpath(directory));
        const QString other(16,'b');QLockFile lease(QDir(directory).filePath("session-"+other.left(8)+".lock"));QVERIFY(lease.tryLock(0));
        QVERIFY(writeRecord(other,"other"));const auto own=FolderTabCache::createToken();writeRecordAsync(own,"own",this);QTRY_VERIFY(FolderTabCache::idle());
        QByteArray actual;QVERIFY(readRecord(other,&actual));QCOMPARE(actual,QByteArray("other"));
        FolderTabCache::removeAsync(own);QTRY_VERIFY(FolderTabCache::idle());QVERIFY(readRecord(other,&actual));lease.unlock();
        const auto next=FolderTabCache::createToken();writeRecordAsync(next,"next",this);QTRY_VERIFY(FolderTabCache::idle());QVERIFY(!readRecord(other,&actual));
        FolderTabCache::removeAsync(next);QTRY_VERIFY(FolderTabCache::idle());QVERIFY(QDir(directory).entryList({"*.bin"},QDir::Files).isEmpty());
    }
    void mainTabManifestRetainsAnEarlierSessionSnapshot(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{FolderTabCache::setPersistentTokens({});RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QString saved(16,'c');QVERIFY(writeRecord(saved,"previous-session"));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",QVariantMap{{"schema",1},{"current",0},{"tabs",QVariantList{QVariantMap{{"cacheToken",saved}}}}}));
        const auto transient=FolderTabCache::createToken();writeRecordAsync(transient,"current-session",this);QTRY_VERIFY(FolderTabCache::idle());
        QByteArray actual;QVERIFY(readRecord(saved,&actual));QCOMPARE(actual,QByteArray("previous-session"));
        FolderTabCache::removeAsync(transient);QTRY_VERIFY(FolderTabCache::idle());QVERIFY(FolderTabCache::remove(saved));
    }
    void networkTabStorageSupportsIndependentLargeEntries(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QByteArray value(FolderTabCache::maximumChunkBytes+1,'x');QVERIFY(writeRecord(QString(16,'f'),value));QVERIFY(FolderTabCache::remove(QString(16,'f')));
        QStringList saved;for(int i=0;i<12;++i){const auto token=QString("%1").arg(i+1,16,16,QLatin1Char('0'));QVERIFY(writeRecord(token,value));saved.append(token);}
        QCOMPARE(QDir(RuntimePaths::folderTabCacheDirectory()).entryList({"*.bin"},QDir::Files).size(),saved.size());QByteArray read;for(const auto &token:saved){QVERIFY(readRecord(token,&read));QCOMPARE(read,value);}
        for(const auto &token:saved)QVERIFY(FolderTabCache::remove(token));QVERIFY(QDir(RuntimePaths::folderTabCacheDirectory()).entryList({"*.bin"},QDir::Files).isEmpty());
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FolderTabCacheTests)
#include "folder_tab_cache_test.moc"
