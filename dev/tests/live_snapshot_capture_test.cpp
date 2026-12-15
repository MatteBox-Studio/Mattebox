#include <QApplication>
#include <QDir>
#include <QFile>
#include <QPointer>
#include <QSemaphore>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTest>
#include <memory>
#include "runtime/runtime_paths.h"
#include "ui/models/live_snapshot_capture.h"
#include "ui/models/local_files.h"

class LiveSnapshotCaptureTests final:public QObject {
  Q_OBJECT
private slots:
  void completeAndBudgetFailure(){
    QTemporaryDir files,data;QVERIFY(files.isValid());QVERIFY(data.isValid());const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QFile item(QDir(files.path()).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();LocalFiles source;source.setRootPath(files.path());QTRY_VERIFY_WITH_TIMEOUT(source.isDirectoryLoaded(files.path()),10000);
    QObject owner;bool done=false,success=false;LocalFileSnapshot::Rows rows;qint64 bytes=0;
    QPointer<LiveSnapshotCapture> capture=LiveSnapshotCapture::start(&source,files.path(),{},&owner,512*1024,[&](bool okay,LocalFileSnapshot::Rows value,qint64 size){done=true;success=okay;rows=std::move(value);bytes=size;});QVERIFY(capture);
    QTRY_VERIFY_WITH_TIMEOUT(done,10000);QVERIFY(success);QVERIFY(rows);QVERIFY(bytes>0);QVERIFY(rows->paths.contains(LocalFiles::pathIdentity(item.fileName())));QTRY_VERIFY(capture.isNull());
    done=false;success=true;capture=LiveSnapshotCapture::start(&source,files.path(),{},&owner,1,[&](bool okay,LocalFileSnapshot::Rows value,qint64){done=true;success=okay;QVERIFY(!value);});QVERIFY(capture);QTRY_VERIFY_WITH_TIMEOUT(done,10000);QVERIFY(!success);QTRY_VERIFY(capture.isNull());
  }
  void invalidationDoesNotPublish(){
    QTemporaryDir files,data;QVERIFY(files.isValid());QVERIFY(data.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QFile item(QDir(files.path()).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();LocalFiles source;source.setRootPath(files.path());QTRY_VERIFY_WITH_TIMEOUT(source.isDirectoryLoaded(files.path()),10000);
    QObject owner;bool done=false,success=true;auto *capture=LiveSnapshotCapture::start(&source,files.path(),{},&owner,512*1024,[&](bool okay,LocalFileSnapshot::Rows rows,qint64){done=true;success=okay;QVERIFY(!rows);});QVERIFY(capture);
    const auto index=source.index(item.fileName());QVERIFY(index.isValid());emit source.dataChanged(index,index,{Qt::DisplayRole});QTRY_VERIFY_WITH_TIMEOUT(done,10000);QVERIFY(!success);
  }
  void ownerDestructionCancelsAndBoundsCapacity(){
    QTemporaryDir files,data;QVERIFY(files.isValid());QVERIFY(data.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QFile item(QDir(files.path()).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();LocalFiles source;source.setRootPath(files.path());QTRY_VERIFY_WITH_TIMEOUT(source.isDirectoryLoaded(files.path()),10000);
    auto first=std::make_unique<QObject>(),second=std::make_unique<QObject>();QObject third;int called=0;auto completion=[&](bool,LocalFileSnapshot::Rows,qint64){++called;};
    QPointer<LiveSnapshotCapture> a=LiveSnapshotCapture::start(&source,files.path(),{},first.get(),512*1024,completion),b=LiveSnapshotCapture::start(&source,files.path(),{},second.get(),512*1024,completion);QVERIFY(a&&b);const char *reason=nullptr;
    auto doomed=std::make_unique<QObject>();auto resource=std::make_shared<int>(42);std::weak_ptr<int> released=resource;QVERIFY(LiveSnapshotCapture::whenAvailable(doomed.get(),[resource]{}));resource.reset();QVERIFY(!released.expired());doomed.reset();QVERIFY(released.expired());
    QVERIFY(!LiveSnapshotCapture::start(&source,files.path(),{},&third,512*1024,completion,&reason));QCOMPARE(QByteArray(reason),QByteArray("capacity"));bool woke=false,admitted=false;
    QVERIFY(LiveSnapshotCapture::whenAvailable(&third,[&]{woke=true;QPointer<LiveSnapshotCapture> next=LiveSnapshotCapture::start(&source,files.path(),{},&third,512*1024,completion);admitted=bool(next);if(next)delete next.data();}));
    first.reset();QVERIFY(a.isNull());QTRY_VERIFY_WITH_TIMEOUT(woke,10000);QVERIFY(admitted);second.reset();QVERIFY(b.isNull());QCoreApplication::processEvents();QCOMPARE(called,0);
    QPointer<LiveSnapshotCapture> c=LiveSnapshotCapture::start(&source,files.path(),{},&third,512*1024,completion);QVERIFY(c);delete c.data();QCOMPARE(called,0);
  }
  void workerOutlivesDestroyedOwnerSafely(){
    QTemporaryDir files,data;QVERIFY(files.isValid());QVERIFY(data.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
    QFile item(QDir(files.path()).filePath("item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.close();LocalFiles source;source.setRootPath(files.path());QTRY_VERIFY_WITH_TIMEOUT(source.isDirectoryLoaded(files.path()),10000);
    auto *pool=QThreadPool::globalInstance();const int threads=pool->maxThreadCount();pool->setMaxThreadCount(1);QSemaphore entered,release;const auto cleanup=qScopeGuard([&]{release.release();pool->waitForDone(10000);pool->setMaxThreadCount(threads);});
    pool->start([&]{entered.release();release.acquire();});QTRY_VERIFY_WITH_TIMEOUT(entered.available()>0,10000);int called=0;auto owner=std::make_unique<QObject>();QPointer<LiveSnapshotCapture> capture=LiveSnapshotCapture::start(&source,files.path(),{},owner.get(),512*1024,[&](bool,LocalFileSnapshot::Rows,qint64){++called;});QVERIFY(capture);
    QCoreApplication::processEvents();owner.reset();QVERIFY(capture.isNull());release.release();QVERIFY(pool->waitForDone(10000));QCoreApplication::processEvents();QCOMPARE(called,0);
  }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(LiveSnapshotCaptureTests)
#include "live_snapshot_capture_test.moc"
