#include <QtTest>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QProcess>
#include "runtime/update/install_transaction.h"
#include "runtime/update/native_io.h"
#include "runtime/update/job_lifecycle.h"
#include "runtime/update/package_archive.h"
#include "miniz.h"

namespace fs = std::filesystem;
namespace {
QByteArray decoded(const QJsonValue &value) { return QByteArray::fromBase64(value.toString().toLatin1()); }
fs::path path(const QString &value) { return fs::u8path(value.toUtf8().constData()); }
bool write(const fs::path &file, const QByteArray &bytes) {
    std::string error;
    return NativeUpdate::makeDirectory(file.parent_path(), &error)
        && NativeUpdate::durableWrite(file, {bytes.constData(), size_t(bytes.size())}, &error);
}
struct Crash {};
bool zipFile(const fs::path &target, const std::vector<std::pair<std::string, QByteArray>> &entries) {
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) return false;
    bool okay = true;
    for (const auto &[name, bytes] : entries) okay = okay && mz_zip_writer_add_mem(&zip, name.c_str(), bytes.constData(), size_t(bytes.size()), MZ_BEST_SPEED);
    void *buffer = nullptr; size_t size = 0;
    okay = okay && mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size);
    if (okay) okay = write(target, QByteArray(static_cast<char *>(buffer), qsizetype(size)));
    mz_free(buffer); mz_zip_writer_end(&zip); return okay;
}
}
class UpdateTransactionTest final : public QObject {
    Q_OBJECT
    QJsonObject fixture;
    NativeUpdate::InstallIdentity identity(const QJsonObject &row) {
        const auto key = decoded(fixture.value("publicKeyDer"));
        return {"CRoundedFrame", row.value("profile").toString().toStdString(), {key.begin(), key.end()}};
    }
    bool prepare(const fs::path &root, const fs::path &stage, const QJsonObject &row) {
        const auto old = row.value("old").toObject(), next = row.value("new").toObject();
        for (auto it = old.begin(); it != old.end(); ++it) if (!write(root / path(it.key()), decoded(it.value()))) return false;
        if (!write(root / "config/settings.ini", "user settings")) return false;
        if (!write(root / "runtime/update.manifest", decoded(row.value("baseline")))
            || !write(root / "runtime/update.signature", decoded(row.value("baselineSignature")))) return false;
        for (auto it = next.begin(); it != next.end(); ++it)
            if ((row.value("kind") == "full" || old.value(it.key()) != it.value()) && !write(stage / path(it.key()), decoded(it.value()))) return false;
        return true;
    }
    void verify(const fs::path &root, const QJsonObject &files) {
        for (auto it = files.begin(); it != files.end(); ++it) {
            std::string bytes, error;
            QVERIFY2(NativeUpdate::readBounded(root / path(it.key()), 1024, &bytes, &error), error.c_str());
            QCOMPARE(QByteArray(bytes.data(), qsizetype(bytes.size())), decoded(it.value()));
        }
        std::string bytes, error;
        QVERIFY(NativeUpdate::readBounded(root / "config/settings.ini", 1024, &bytes, &error));
        QCOMPARE(bytes, std::string("user settings"));
    }
private slots:
    void completedJobsKeepBoundedRecordsWithoutRetainingProgramBytes(){
        QTemporaryDir temporary;QVERIFY(temporary.isValid());const auto root=path(temporary.path());
        const auto jobs=NativeUpdate::updateDirectory(root)/"jobs";
        QVERIFY(write(root/"config/settings.ini","keep settings"));
        QVERIFY(write(jobs/"user-notes"/"keep.txt","not an updater job"));
        const auto time=fs::file_time_type::clock::now()-std::chrono::hours(1);
        std::string error;
        for(int index=0;index<20;++index){
            const auto id=QString::number(index,16).rightJustified(32,'0').toStdString();
            const auto job=jobs/id;
            QVERIFY(write(job/"payload/runtime/data.txt","staged bytes"));QVERIFY(write(job/"worker","owned helper"));
            QVERIFY(write(job/"presentation","1\n"));
            const std::string record="failed\nfailure "+std::to_string(index)+"\n";
            QVERIFY(write(job/"result",QByteArray::fromStdString(record+std::string(16384-record.size(),' '))));
            fs::last_write_time(NativeUpdate::accessPath(job/"result"),time+std::chrono::seconds(index));
        }
        const auto outcome=NativeUpdate::latestUpdateOutcome(root,&error);QVERIFY2(outcome.has_value(),error.c_str());
        QCOMPARE(outcome->jobId,std::string(30,'0')+"13");QCOMPARE(outcome->detail,std::string("failure 19"));
        NativeUpdate::InstallLock wrong(root/"another-lock");QVERIFY(wrong.acquired());
        QVERIFY(!NativeUpdate::collectFinishedUpdateJobs(root,wrong,&error));
        NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root));QVERIFY(lock.acquired());
        QVERIFY2(NativeUpdate::collectFinishedUpdateJobs(root,lock,&error),error.c_str());
        int retained=0;
        for(const auto &entry:fs::directory_iterator(NativeUpdate::accessPath(jobs))){
            if(!NativeUpdate::validUpdateJobId(entry.path().filename().u8string()))continue;
            ++retained;QVERIFY(fs::exists(entry.path()/"result"));QVERIFY(!fs::exists(entry.path()/"payload"));
            QVERIFY(!fs::exists(entry.path()/"worker"));
            QVERIFY(!fs::exists(entry.path()/"presentation"));
        }
        QCOMPARE(retained,1);QVERIFY(fs::exists(jobs/"user-notes/keep.txt"));QVERIFY(fs::exists(root/"config/settings.ini"));
        QVERIFY2(NativeUpdate::collectFinishedUpdateJobs(root,lock,&error),error.c_str());
        QCOMPARE(NativeUpdate::latestUpdateOutcome(root,&error)->noticeId,outcome->noticeId);
    }
    void reservedOutcomeReportsInterruptionWithoutAllocatingAnotherRecord(){
        QTemporaryDir temporary;const auto root=path(temporary.path());
        const auto job=NativeUpdate::updateDirectory(root)/"jobs"/std::string(32,'a');
        QVERIFY(write(job/"result",QByteArray(16384,' ')));std::string error;
        auto outcome=NativeUpdate::latestUpdateOutcome(root,&error);QVERIFY2(outcome.has_value(),error.c_str());
        QCOMPARE(outcome->status,std::string("interrupted"));
        QVERIFY(write(job/"result","applied\n0.3-release\n"));
        outcome=NativeUpdate::latestUpdateOutcome(root,&error);QVERIFY(outcome.has_value());
        QCOMPARE(outcome->status,std::string("applied"));
        QVERIFY(write(job/"result","forged-state\n"));error.clear();
        QVERIFY(!NativeUpdate::latestUpdateOutcome(root,&error));QVERIFY(!error.empty());
    }
    void ownedCleanupRejectsLinksBeforeRemovingAnyPayload(){
        QTemporaryDir temporary;QVERIFY(temporary.isValid());
        const auto root=path(temporary.path()),job=root/"job",outside=root/"outside",link=job/"escape";
        QVERIFY(write(job/"payload.txt","staged"));QVERIFY(write(outside/"sentinel.txt","keep"));
        const auto unlink=qScopeGuard([&]{std::error_code ignored;fs::remove(NativeUpdate::accessPath(link),ignored);});
#ifdef Q_OS_WIN
        QProcess junction;junction.start("cmd.exe",{"/c","mklink","/J",QDir::toNativeSeparators(QString::fromStdWString(link.wstring())),QDir::toNativeSeparators(QString::fromStdWString(outside.wstring()))});
        QVERIFY(junction.waitForFinished(5000));
        QVERIFY2(junction.exitCode()==0,qPrintable(QString::fromLocal8Bit(junction.readAllStandardOutput()+junction.readAllStandardError())));
#else
        std::error_code linked;fs::create_directory_symlink(outside,link,linked);QVERIFY(!linked);
#endif
        std::string error;
        QVERIFY(!NativeUpdate::removeOwnedTree(job,&error));QVERIFY(!error.empty());
        QVERIFY(fs::exists(job/"payload.txt"));QVERIFY(fs::exists(outside/"sentinel.txt"));
        std::error_code removed;fs::remove(NativeUpdate::accessPath(link),removed);QVERIFY(!removed);
        QVERIFY2(NativeUpdate::removeOwnedTree(job,&error),error.c_str());
        QVERIFY(!fs::exists(job));QVERIFY(fs::exists(outside/"sentinel.txt"));
    }
    void initTestCase() {
        QFile source(QStringLiteral(FRAME_UPDATE_DEPLOYMENT_FIXTURE)); QVERIFY(source.open(QIODevice::ReadOnly));
        fixture = QJsonDocument::fromJson(source.readAll()).object(); QVERIFY(!fixture.isEmpty());
    }
    void everyWriteAheadBoundaryRecoversIdempotently() {
        for (const auto &value : fixture.value("cases").toArray()) {
            const auto row = value.toObject(); const auto id = identity(row);
            const auto raw = decoded(row.value("manifest")), signature = decoded(row.value("signature"));
            std::vector<std::string> points;
            {
                QTemporaryDir directory; const auto root = path(directory.path()), stage = root / "config/runtime/updates/stage/payload";
                QVERIFY(prepare(root, stage, row)); NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root)); QVERIFY(lock.acquired());
                NativeUpdate::InstallLock conflict(NativeUpdate::updateDirectory(root)); QVERIFY(!conflict.acquired());
                std::string error;
                QCOMPARE(NativeUpdate::applyInstall(root, stage, raw.toStdString(), {signature.begin(), signature.end()}, id, &error,
                    [&](const std::string &point) { points.push_back(point); }), NativeUpdate::InstallResult::Applied);
                verify(root, row.value("new").toObject()); QVERIFY(!fs::exists(root / "runtime/old.txt"));
                QCOMPARE(NativeUpdate::recoverInstall(root, id, &error), NativeUpdate::InstallResult::Nothing);
                verify(root, row.value("new").toObject());
            }
            for (const auto &stop : points) {
                QTemporaryDir directory; const auto root = path(directory.path()), stage = root / "config/runtime/updates/stage/payload";
                QVERIFY(prepare(root, stage, row)); std::string error; bool interrupted = false;
                try {
                    NativeUpdate::applyInstall(root, stage, raw.toStdString(), {signature.begin(), signature.end()}, id, &error,
                        [&](const std::string &point) { if (point == stop) throw Crash{}; });
                } catch (const Crash &) { interrupted = true; }
                QVERIFY2(interrupted, stop.c_str());
                if(stop!="committed"){
                    bool called=false;
                    QCOMPARE(NativeUpdate::recoverInstall(root,id,&error,{},[&]{called=true;return false;}),NativeUpdate::InstallResult::Failed);
                    QVERIFY(called);QVERIFY(fs::exists(NativeUpdate::updateDirectory(root)/"transaction/journal"));
                }
                const auto result = NativeUpdate::recoverInstall(root, id, &error);
                QVERIFY2(result != NativeUpdate::InstallResult::Failed, (stop + ": " + error).c_str());
                verify(root, row.value(stop == "committed" ? "new" : "old").toObject());
                QCOMPARE(NativeUpdate::recoverInstall(root, id, &error), NativeUpdate::InstallResult::Nothing);
            }
        }
    }
    void invalidPackageAndWrongBaseNeverMutateActiveFiles() {
        for (const auto &value : fixture.value("cases").toArray()) {
            const auto row = value.toObject(); QTemporaryDir directory;
            const auto root = path(directory.path()), stage = root / "config/runtime/updates/stage/payload";
            QVERIFY(prepare(root, stage, row)); std::string error;
            const auto signature = decoded(row.value("signature")); auto raw = decoded(row.value("manifest"));
            QCOMPARE(NativeUpdate::applyInstall(root, stage, raw.toStdString() + "x=1\n", {signature.begin(), signature.end()}, identity(row), &error), NativeUpdate::InstallResult::Failed);
            verify(root, row.value("old").toObject());
            QVERIFY(write(stage / "runtime/unlisted", "bad"));
            QCOMPARE(NativeUpdate::applyInstall(root, stage, raw.toStdString(), {signature.begin(), signature.end()}, identity(row), &error), NativeUpdate::InstallResult::Failed);
            verify(root, row.value("old").toObject());
        }
    }
    void committedCleanupFailureCannotBlockTheInstalledProgram(){
        for(const auto &value:fixture.value("cases").toArray()){
            const auto row=value.toObject();QTemporaryDir directory;
            const auto root=path(directory.path()),stage=root/"stage";
            QVERIFY(prepare(root,stage,row));std::string error;
            const auto raw=decoded(row.value("manifest")),signature=decoded(row.value("signature"));
            QCOMPARE(NativeUpdate::applyInstall(root,stage,raw.toStdString(),{signature.begin(),signature.end()},identity(row),&error),NativeUpdate::InstallResult::Applied);
            // An unsafe old cleanup destination must be preserved, not used as
            // a reason to reject a valid committed installation.
            QVERIFY(write(NativeUpdate::updateDirectory(root)/"retired-transaction","preserve unknown file"));
            QCOMPARE(NativeUpdate::recoverInstall(root,identity(row),&error,{},[]{return false;}),NativeUpdate::InstallResult::Nothing);
            verify(root,row.value("new").toObject());
            QVERIFY(!fs::exists(NativeUpdate::updateDirectory(root)/"transaction/journal"));
            QCOMPARE(NativeUpdate::recoverInstall(root,identity(row),&error),NativeUpdate::InstallResult::Nothing);
            QVERIFY(!NativeUpdate::collectRetiredInstallations(root,&error));
            std::string preserved;
            QVERIFY(NativeUpdate::readBounded(NativeUpdate::updateDirectory(root)/"retired-transaction",1024,&preserved,&error));
            QCOMPARE(preserved,std::string("preserve unknown file"));
            for(const auto &entry:fs::directory_iterator(NativeUpdate::updateDirectory(root)))
                QVERIFY(entry.path().filename().u8string().rfind("retired-",0)!=0||entry.path().filename()=="retired-transaction");
        }
    }
    void retirementAndCleanupCannotConsumeAnActiveOrUnknownDirectory(){
        QTemporaryDir directory;const auto root=path(directory.path());
        const auto updates=NativeUpdate::updateDirectory(root);
        QVERIFY(write(updates/"transaction/journal","active transaction"));
        QVERIFY(write(updates/"retired-not-an-owned-generation/keep.txt","unknown"));
        QVERIFY(write(updates/"retired-0123456789abcdef-0/backup/0","old bytes"));
        QVERIFY(write(root/"config/settings.ini","user settings"));std::string error;
        QVERIFY(NativeUpdate::collectRetiredInstallations(root,&error,[]{return true;}));
        QVERIFY(fs::exists(updates/"retired-0123456789abcdef-0/backup/0"));
        QVERIFY2(NativeUpdate::collectRetiredInstallations(root,&error),error.c_str());
        QVERIFY(!fs::exists(updates/"retired-0123456789abcdef-0"));
        QVERIFY(fs::exists(updates/"transaction/journal"));
        QVERIFY(fs::exists(updates/"retired-not-an-owned-generation/keep.txt"));
        QVERIFY(fs::exists(root/"config/settings.ini"));
    }
    void realZipExtractionChecksSignatureInventoryAndTraversalBeforeWriting() {
        for (const auto &value : fixture.value("cases").toArray()) {
            const auto row = value.toObject(); const auto id = identity(row);
            QTemporaryDir directory; const auto root = path(directory.path());
            QVERIFY(prepare(root, root / "unused-stage", row));
            const auto old = row.value("old").toObject(), next = row.value("new").toObject();
            std::vector<std::pair<std::string, QByteArray>> entries;
            for (auto it = next.begin(); it != next.end(); ++it) if (row.value("kind") == "full" || old.value(it.key()) != it.value())
                entries.emplace_back(it.key().toStdString(), decoded(it.value()));
            entries.emplace_back("runtime/update.manifest", decoded(row.value("manifest")));
            entries.emplace_back("runtime/update.signature", decoded(row.value("signature")));
            const auto archive = root / "package.zip"; QVERIFY(zipFile(archive, entries));
            NativeUpdate::ExtractedPackage extracted; std::string error;
            QVERIFY2(NativeUpdate::extractPackage(archive, root / "extracted", root, id, &extracted, &error), error.c_str());
            QCOMPARE(extracted.package.kind, row.value("kind").toString().toStdString());
            QCOMPARE(NativeUpdate::applyInstall(root, root / "extracted", extracted.manifest, extracted.signature, id, &error), NativeUpdate::InstallResult::Applied);
            verify(root, next);
            for (const auto *poison : {"../escape", "config/settings.ini", "runtime/extra", "runtime/CON.txt", "runtime/data.txt/child"}) {
                auto invalid = entries; invalid.emplace_back(poison, "injected"); QVERIFY(zipFile(archive, invalid));
                const auto destination = root / ("bad-" + std::to_string(invalid.size()) + '-' + std::to_string(qHash(QString::fromLatin1(poison))));
                QVERIFY(!NativeUpdate::extractPackage(archive, destination, root, id, &extracted, &error));
                QVERIFY(fs::is_empty(destination));
            }
            QVERIFY(zipFile(archive, entries));
            QVERIFY(!NativeUpdate::extractPackage(archive, root / "cancelled", root, id, &extracted, &error, [] { return true; }));
            QVERIFY(fs::is_empty(root / "cancelled"));
        }
    }
    void actualProcessDeathReleasesLockAndRecoversWithoutRelyingOnDestructors() {
        for (const auto &value : fixture.value("cases").toArray()) {
            const auto row = value.toObject();
            for (const auto *stop : {"prepared", "backup-0", "replace-0", "verified", "committed"}) {
                QTemporaryDir directory; const auto root = path(directory.path()), stage = root / "stage";
                QVERIFY(prepare(root, stage, row));
                QVERIFY(write(root / "manifest", decoded(row.value("manifest"))));
                QVERIFY(write(root / "signature", decoded(row.value("signature"))));
                QVERIFY(write(root / "key", decoded(fixture.value("publicKeyDer"))));
                QProcess process;
                process.setProgram(QStringLiteral(FRAME_INSTALL_PROBE));
                process.setArguments({directory.path(), QString::fromUtf8(stage.generic_u8string().c_str()),
                    directory.filePath("manifest"), directory.filePath("signature"), directory.filePath("key"),
                    row.value("profile").toString(), "apply", QString::fromLatin1(stop)});
                process.start(); QVERIFY(process.waitForFinished(15000));
                QCOMPARE(process.exitCode(), 77);
                NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root)); QVERIFY(lock.acquired());
                std::string error;
                QVERIFY2(NativeUpdate::recoverInstall(root, identity(row), &error) != NativeUpdate::InstallResult::Failed, error.c_str());
                verify(root, row.value(std::string(stop) == "committed" ? "new" : "old").toObject());
            }
        }
    }
};
QTEST_GUILESS_MAIN(UpdateTransactionTest)
#include "update_transaction_test.moc"
