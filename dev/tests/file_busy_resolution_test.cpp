#include <QtTest>
#include <QLabel>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include "runtime/native_file_operation_host.h"
#include "runtime/file_operations.h"
#include "runtime/file_lock_resolution.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/file_browser.h"
#include "ui/models/local_files.h"
#include "helpers/widget_test_entry.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

class FileBusyResolutionTests final : public QObject {
    Q_OBJECT
    static AppDialog *dialog(QWidget *owner){
        for(auto *item:owner->findChildren<AppDialog *>())if(item->isVisible())return item;
        return nullptr;
    }
    static bool mentions(AppDialog *dialog,qint64 pid){
        const auto pattern=QRegularExpression(QStringLiteral("PID %1(?:\\D|$)").arg(pid));
        for(auto *label:dialog->findChildren<QLabel *>())if(label->text().contains(pattern))return true;
        return false;
    }
private slots:
    void confirmedUniqueHolderIsStoppedAndOperationRetried(){
#ifndef Q_OS_WIN
        QSKIP("Windows sharing failure integration");
#else
        QTemporaryDir root;QVERIFY(root.isValid());const auto path=root.filePath("busy.txt");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("content"),qint64(7));file.close();
        QProcess locked;locked.start(QCoreApplication::applicationFilePath(),{"--hold",path,"3"});
        QVERIFY(locked.waitForStarted(5000));QVERIFY(locked.waitForReadyRead(5000));
        FileBrowser browser;browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QSignalSpy finished(browser.localFiles(),&LocalFiles::operationFinished);
        QSignalSpy failures(FileOperations::instance(),&FileOperations::nativeFailure);
        browser.localFiles()->removePermanently({path});
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(),15000);QVERIFY(!finished.first().at(0).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(),15000);
        QVERIFY2(failures.last().at(2).toMap().value("retrySafe").toBool(),qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(failures.last().at(2)).toJson(QJsonDocument::Compact))));
        QTRY_VERIFY_WITH_TIMEOUT(dialog(&browser),15000);auto *confirmation=dialog(&browser);
        QVERIFY(mentions(confirmation,locked.processId()));QVERIFY(confirmation->findChild<QWidget *>("dialogCancelButton"));confirmation->accept();
        QTRY_VERIFY_WITH_TIMEOUT(locked.state()==QProcess::NotRunning,15000);
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(path),15000);
        QTRY_VERIFY_WITH_TIMEOUT(finished.size()>=2,15000);QVERIFY(finished.last().at(0).toBool());
#endif
    }
    void cancellingDoesNotStopHolder(){
#ifndef Q_OS_WIN
        QSKIP("Windows sharing failure integration");
#else
        QTemporaryDir root;const auto path=root.filePath("busy.txt");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QProcess locked;locked.start(QCoreApplication::applicationFilePath(),{"--hold",path,"3"});
        QVERIFY(locked.waitForStarted(5000));QVERIFY(locked.waitForReadyRead(5000));
        FileBrowser browser;browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        browser.localFiles()->removePermanently({path});QTRY_VERIFY_WITH_TIMEOUT(dialog(&browser),15000);
        auto *confirmation=dialog(&browser);QVERIFY(mentions(confirmation,locked.processId()));
        confirmation->close();QVERIFY(QFileInfo::exists(path));QCOMPARE(locked.state(),QProcess::Running);
        locked.write("\n");locked.closeWriteChannel();QVERIFY(locked.waitForFinished(5000));
#endif
    }
    void confirmedOpenersAreAllTerminated(){
#ifndef Q_OS_WIN
        QSKIP("Windows sharing failure integration");
#else
        QTemporaryDir root;const auto path=root.filePath("busy.txt");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QProcess locked,other;locked.start(QCoreApplication::applicationFilePath(),{"--hold",path,"3"});
        other.start(QCoreApplication::applicationFilePath(),{"--hold",path,"7"});
        QVERIFY(locked.waitForStarted(5000));QVERIFY(other.waitForStarted(5000));
        QVERIFY(locked.waitForReadyRead(5000));QVERIFY(other.waitForReadyRead(5000));
        FileBrowser browser;browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QSignalSpy failures(FileOperations::instance(),&FileOperations::nativeFailure);
        browser.localFiles()->removePermanently({path});QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(),15000);
        QVERIFY2(failures.last().at(2).toMap().value("retrySafe").toBool(),qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(failures.last().at(2)).toJson(QJsonDocument::Compact))));
        QTRY_VERIFY_WITH_TIMEOUT(dialog(&browser),15000);
        auto *message=dialog(&browser);QVERIFY(mentions(message,locked.processId()));QVERIFY(mentions(message,other.processId()));QVERIFY(message->findChild<QWidget *>("dialogCancelButton"));message->accept();
        QTRY_VERIFY_WITH_TIMEOUT(locked.state()==QProcess::NotRunning,15000);
        QTRY_VERIFY_WITH_TIMEOUT(other.state()==QProcess::NotRunning,15000);
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(path),15000);
#endif
    }
    void changedOpenerSetIsRejected(){
#ifndef Q_OS_WIN
        QSKIP("Windows sharing failure integration");
#else
        QTemporaryDir root;const auto path=root.filePath("busy.txt");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QProcess locked,other;locked.start(QCoreApplication::applicationFilePath(),{"--hold",path,"3"});
        QVERIFY(locked.waitForStarted(5000));QVERIFY(locked.waitForReadyRead(5000));
        FileBrowser browser;browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        browser.localFiles()->removePermanently({path});QTRY_VERIFY_WITH_TIMEOUT(dialog(&browser),15000);
        auto *confirmation=dialog(&browser);QVERIFY(mentions(confirmation,locked.processId()));
        other.start(QCoreApplication::applicationFilePath(),{"--hold",path,"7"});QVERIFY(other.waitForStarted(5000));QVERIFY(other.waitForReadyRead(5000));
        confirmation->accept();QTest::qWait(1500);
        QVERIFY(QFileInfo::exists(path));QCOMPARE(locked.state(),QProcess::Running);QCOMPARE(other.state(),QProcess::Running);
        locked.write("\n");locked.closeWriteChannel();QVERIFY(locked.waitForFinished(5000));
        other.write("\n");other.closeWriteChannel();QVERIFY(other.waitForFinished(5000));
#endif
    }
    void occupiedChildExplainsWhyAutomaticRetryIsUnavailable(){
#ifndef Q_OS_WIN
        QSKIP("Windows sharing failure integration");
#else
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkdir("occupied"));const auto path=root.filePath("occupied");
        const auto child=path+"/locked.txt";QFile file(child);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QProcess locked;locked.start(QCoreApplication::applicationFilePath(),{"--hold",child,"3"});
        QVERIFY(locked.waitForStarted(5000));QVERIFY(locked.waitForReadyRead(5000));
        FileBrowser browser;browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QSignalSpy failures(FileOperations::instance(),&FileOperations::nativeFailure);
        browser.localFiles()->removePermanently({path});
        QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(),15000);
        const auto receipt=failures.last().at(2).toMap();QVERIFY(!receipt.value("retrySafe").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(dialog(&browser),15000);auto *message=dialog(&browser);
        QVERIFY(mentions(message,locked.processId()));message->accept();
        QVERIFY(QFileInfo::exists(path));QCOMPARE(locked.state(),QProcess::Running);
        locked.write("\n");locked.closeWriteChannel();QVERIFY(locked.waitForFinished(5000));
#endif
    }
};

int main(int argc,char **argv){
    if(argc==2&&QByteArray(argv[1])=="--native-file-operation-host")return NativeFileOperationHost::run(argc,argv);
    if(argc==2&&QByteArray(argv[1])=="--file-lock-resolution-host")return FileLockResolution::runHost(argc,argv);
#ifdef Q_OS_WIN
    if(argc==4&&QByteArray(argv[1])=="--hold"){
        const auto path=QString::fromLocal8Bit(argv[2]);const auto native=QDir::toNativeSeparators(path);
        const auto file=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,QByteArray(argv[3]).toUInt(),nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        if(file==INVALID_HANDLE_VALUE)return 2;fputs("ready\n",stdout);fflush(stdout);char input[4];fgets(input,sizeof(input),stdin);CloseHandle(file);return 0;
    }
#endif
    QApplication app(argc,argv);WidgetTestEnvironment::ApplicationResources resources;WidgetTestEnvironment::install(app);
    FileBusyResolutionTests tests;return QTest::qExec(&tests,argc,argv);
}
#include "file_busy_resolution_test.moc"
