#include <QtTest>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QDir>
#include <QProcess>
#include <filesystem>
#include "runtime/update/artifact_download.h"

using UpdateProtocol::ArtifactDownload;
using UpdateProtocol::Asset;

class UpdateDownloadTest final : public QObject {
    Q_OBJECT
    const QByteArray body = "signed-artifact-content";
    Asset asset() const {
        Asset value;
        value.url = QUrl("https://updates.invalid/releases/app.7z");
        value.size = body.size();
        value.sha256 = QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex();
        value.fileName = "../remote-name-is-not-a-local-path.7z";
        return value;
    }
    bool seed(const QString &directory) {
        ArtifactDownload first;
        return first.open(directory, asset()) && first.beginResponse(200, {}, body.size())
            && first.append(QByteArrayView(body).first(5));
    }
private slots:
    void responseResumePreservesTheLockedSink_data(){
        QTest::addColumn<bool>("complete");QTest::newRow("partial")<<false;QTest::newRow("complete-before-finish")<<true;
    }
    void responseResumePreservesTheLockedSink(){
        QFETCH(bool,complete);QTemporaryDir root;ArtifactDownload sink,other;
        QVERIFY(!sink.resumeResponse());QVERIFY(sink.open(root.path(),asset()));
        QVERIFY(sink.beginResponse(200,{},body.size()));
        const auto count=complete?body.size():qsizetype(5);QVERIFY(sink.append(QByteArrayView(body).first(count)));
        QVERIFY(sink.resumeResponse());QCOMPARE(sink.state(),ArtifactDownload::State::Ready);
        QCOMPARE(sink.receivedBytes(),count);QCOMPARE(sink.complete(),complete);
        QVERIFY(!other.open(root.path(),asset()));
        if(!complete){
            QCOMPARE(sink.rangeHeader(),QByteArray("bytes=5-"));
            QVERIFY(sink.beginResponse(206,QByteArray("bytes 5-")+QByteArray::number(body.size()-1)+'/'+QByteArray::number(body.size()),body.size()-5));
            QVERIFY(sink.append(QByteArrayView(body).sliced(5)));
        }
        QVERIFY(sink.complete());QVERIFY(sink.finish());QVERIFY(!sink.complete());
        QVERIFY(!sink.resumeResponse());
    }
    void retirementSharesIdentityPathsAndDownloadLock(){
        QTemporaryDir root;QVERIFY(seed(root.path()));const auto selected=asset();
        const auto base=QDir(root.path()).filePath(QString::fromLatin1(selected.sha256));
        QFile unrelated(root.filePath("user-notes"));QVERIFY(unrelated.open(QIODevice::WriteOnly));unrelated.write("keep");unrelated.close();
        ArtifactDownload held,retired;QVERIFY(held.open(root.path(),selected));
        QVERIFY(!retired.retire(root.path(),selected));QVERIFY(QFileInfo::exists(base+".part"));held.close();
        QVERIFY(retired.retire(root.path(),selected));
        for(const auto &suffix:{".archive",".part",".json",".lock"})QVERIFY(!QFileInfo::exists(base+suffix));
        QVERIFY(QFileInfo::exists(unrelated.fileName()));QVERIFY(retired.retire(root.path(),selected));
        QVERIFY(QDir().mkdir(base+".json"));QFile partial(base+".part");QVERIFY(partial.open(QIODevice::WriteOnly));partial.write("keep");partial.close();
        QVERIFY(!retired.retire(root.path(),selected));QVERIFY(QFileInfo::exists(partial.fileName()));
    }
    void inspectionNeverCreatesOrRetiresDownloadFiles(){
        QTemporaryDir root;const auto cache=root.filePath("missing/cache");ArtifactDownload sink;
        const auto inspect=[&](const QString &path){return sink.open(path,asset(),{},ArtifactDownload::OpenMode::ExistingVerified);};
        QVERIFY(!inspect(cache));QVERIFY(!QFileInfo::exists(root.filePath("missing")));
        QVERIFY(seed(root.path()));
        const auto original=QDir(root.path()).entryList(QDir::Files);
        QVERIFY(!inspect(root.path()));QCOMPARE(QDir(root.path()).entryList(QDir::Files),original);
        QVERIFY(sink.open(root.path(),asset()));QVERIFY(sink.beginResponse(200,{},body.size()));
        QVERIFY(sink.append(body));QVERIFY(sink.finish());const auto final=sink.verifiedPath();sink.close();
        QVERIFY(inspect(root.path()));QCOMPARE(sink.state(),ArtifactDownload::State::Verified);sink.close();
        QFile corrupt(final);QVERIFY(corrupt.open(QIODevice::WriteOnly));corrupt.write(QByteArray(body.size(),'z'));corrupt.close();
        QVERIFY(!inspect(root.path()));QVERIFY(corrupt.open(QIODevice::ReadOnly));
        QCOMPARE(corrupt.readAll(),QByteArray(body.size(),'z'));corrupt.close();
        QVERIFY(!QFileInfo::exists(final.chopped(8)+".part"));
    }
    void linkedCacheParentsNeverWriteOutsideOwnedDirectory(){
        QTemporaryDir root,outside;const auto link=root.filePath("linked");
#ifdef Q_OS_WIN
        QProcess process;process.start("cmd.exe",{"/c","mklink","/J",QDir::toNativeSeparators(link),QDir::toNativeSeparators(outside.path())});
        QVERIFY(process.waitForFinished(5000));
        QVERIFY2(process.exitCode()==0,qPrintable(QString::fromLocal8Bit(process.readAllStandardOutput()+process.readAllStandardError())));
#else
        std::error_code error;std::filesystem::create_directory_symlink(outside.path().toStdString(),link.toStdString(),error);QVERIFY(!error);
#endif
        ArtifactDownload sink;QVERIFY(!sink.open(QDir(link).filePath("cache"),asset()));
        QVERIFY(!sink.open(link,asset(),{},ArtifactDownload::OpenMode::ExistingVerified));
        QVERIFY(QDir(outside.path()).entryList(QDir::AllEntries|QDir::NoDotAndDotDot).isEmpty());
        std::error_code removed;
        QVERIFY(std::filesystem::remove(std::filesystem::u8path(link.toUtf8().constData()),removed));
        QVERIFY(!removed);
    }
    void resumeAcrossDestructionAndVerifyCachedArtifact() {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        QVERIFY(seed(cache.path()));
        ArtifactDownload next;
        QVERIFY(next.open(cache.path(), asset()));
        QCOMPARE(next.receivedBytes(), 5);
        QCOMPARE(next.rangeHeader(), QByteArray("bytes=5-"));
        const auto range = "bytes 5-" + QByteArray::number(body.size() - 1) + '/' + QByteArray::number(body.size());
        QVERIFY(next.beginResponse(206, range, body.size() - 5));
        QVERIFY(next.append(QByteArrayView(body).sliced(5)));
        QVERIFY(next.finish());
        const auto path = next.verifiedPath();
        QVERIFY(path.startsWith(cache.path() + '/'));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), body);
        file.close();
        next.close();
        QVERIFY(next.open(cache.path(), asset()));
        QCOMPARE(next.state(), ArtifactDownload::State::Verified);
        next.close();
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(QByteArray(body.size(), 'x')), body.size());
        file.close();
        QVERIFY(next.open(cache.path(), asset()));
        QCOMPARE(next.state(), ArtifactDownload::State::Ready);
        QCOMPARE(next.receivedBytes(), 0);
    }
    void fullResponseRestartsWithoutAppendingOldPartial() {
        QTemporaryDir cache;
        QVERIFY(seed(cache.path()));
        ArtifactDownload next;
        QVERIFY(next.open(cache.path(), asset()));
        QVERIFY(next.beginResponse(200, {}, body.size()));
        QCOMPARE(next.receivedBytes(), 0);
        QVERIFY(next.append(body));
        QVERIFY(next.finish());
    }
    void badHeadersNeverDestroyResume_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("range");
        QTest::addColumn<qint64>("length");
        QTest::addColumn<QByteArray>("encoding");
        QTest::newRow("maintenance") << 503 << QByteArray() << qint64(-1) << QByteArray();
        QTest::newRow("not-found") << 404 << QByteArray() << qint64(-1) << QByteArray();
        QTest::newRow("range-not-satisfiable") << 416 << QByteArray() << qint64(-1) << QByteArray();
        QTest::newRow("wrong-offset") << 206 << QByteArray("bytes 0-22/23") << qint64(-1) << QByteArray();
        QTest::newRow("wrong-total") << 206 << QByteArray("bytes 5-22/24") << qint64(-1) << QByteArray();
        QTest::newRow("overflow") << 206 << QByteArray("bytes 5-99999999999999999999999/23") << qint64(-1) << QByteArray();
        QTest::newRow("missing-range") << 206 << QByteArray() << qint64(-1) << QByteArray();
        QTest::newRow("short-length") << 200 << QByteArray() << qint64(3) << QByteArray();
        QTest::newRow("compressed") << 200 << QByteArray() << qint64(-1) << QByteArray("gzip");
        QTest::newRow("unexpected-range") << 200 << QByteArray("bytes 0-22/23") << qint64(-1) << QByteArray();
        QTest::newRow("redirect") << 302 << QByteArray() << qint64(-1) << QByteArray();
    }
    void badHeadersNeverDestroyResume() {
        QFETCH(int, status); QFETCH(QByteArray, range); QFETCH(qint64, length); QFETCH(QByteArray, encoding);
        QTemporaryDir cache;
        QVERIFY(seed(cache.path()));
        ArtifactDownload next;
        QVERIFY(next.open(cache.path(), asset()));
        QVERIFY(!next.beginResponse(status, range, length, encoding));
        QVERIFY(next.open(cache.path(), asset()));
        QCOMPARE(next.receivedBytes(), 5);
    }
    void completedPartialVerifiesWithoutAnotherRequest() {
        QTemporaryDir cache;
        {
            ArtifactDownload first;
            QVERIFY(first.open(cache.path(), asset()));
            QVERIFY(first.beginResponse(200, {}));
            QVERIFY(first.append(body));
        }
        ArtifactDownload next;
        QVERIFY(next.open(cache.path(), asset()));
        QVERIFY(next.rangeHeader().isEmpty());
        QVERIFY(next.finish());
    }
    void identityChangeAndCorruptionCannotPublish() {
        QTemporaryDir cache;
        QVERIFY(seed(cache.path()));
        auto changed = asset();
        changed.url = QUrl("https://updates.invalid/other.7z");
        ArtifactDownload next;
        QVERIFY(next.open(cache.path(), changed));
        QCOMPARE(next.receivedBytes(), 0);
        QVERIFY(next.beginResponse(200, {}));
        QVERIFY(next.append(QByteArray(body.size(), 'x')));
        QVERIFY(!next.finish());
        QVERIFY(next.verifiedPath().isEmpty());
        QVERIFY(next.open(cache.path(), changed));
        QCOMPARE(next.receivedBytes(), 0);
    }
    void exclusiveOwnerAndDestructorRelease() {
        QTemporaryDir cache;
        ArtifactDownload second;
        {
            ArtifactDownload first;
            QVERIFY(first.open(cache.path(), asset()));
            QVERIFY(first.beginResponse(200, {}));
            QVERIFY(first.append(QByteArrayView(body).first(5)));
            QVERIFY(!second.open(cache.path(), asset()));
        }
        QVERIFY(second.open(cache.path(), asset()));
        QCOMPARE(second.receivedBytes(), 5);
    }
    void earlyBodyOverflowAndIncompleteTransfersFailClosed() {
        QTemporaryDir cache;
        ArtifactDownload sink;
        QVERIFY(sink.open(cache.path(), asset()));
        QVERIFY(!sink.append(body));
        QVERIFY(sink.open(cache.path(), asset()));
        QVERIFY(sink.beginResponse(200, {}));
        QVERIFY(!sink.append(body + 'x'));
        QVERIFY(sink.open(cache.path(), asset()));
        QVERIFY(sink.beginResponse(200, {}));
        QVERIFY(sink.append(QByteArrayView(body).first(3)));
        QVERIFY(!sink.finish());
        QVERIFY(sink.open(cache.path(), asset()));
        QCOMPARE(sink.receivedBytes(), 3);
        QVERIFY(sink.verifiedPath().isEmpty());
    }
    void boundedChunkAndInvalidIdentity() {
        QTemporaryDir cache;
        auto large = asset(); large.size = 1024 * 1024;
        ArtifactDownload sink;
        QVERIFY(sink.open(cache.path(), large));
        QVERIFY(sink.beginResponse(200, {}));
        QVERIFY(!sink.append(QByteArray(256 * 1024 + 1, 'x')));
        auto invalid = asset(); invalid.url = QUrl("http://updates.invalid/app");
        QVERIFY(!sink.open(cache.path(), invalid));
        QVERIFY(!sink.open("relative-cache", asset()));
    }
};
QTEST_GUILESS_MAIN(UpdateDownloadTest)
#include "update_download_test.moc"
