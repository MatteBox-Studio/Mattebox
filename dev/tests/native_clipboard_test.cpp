#include "ui/pages/files_page.h"
#include "ui/controls/file_browser.h"
#include "runtime/runtime_paths.h"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QAbstractItemView>
#include <QtTest>

// Clipboard ownership does not require a presented desktop. Menu layout and
// native exposure remain separately asserted by FileBrowserTests.
class NativeClipboardTests final:public QObject {
    Q_OBJECT
    QTemporaryDir m_settings;
private slots:
    void initTestCase(){QVERIFY(RuntimePaths::initialize(m_settings.path(),false));}
    void nativeCopyCutAndCleanPathsRetainTheirMimeAndReceipts(){
        QTemporaryDir temporary;QFile file(temporary.filePath("copy.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("fixture");file.close();QVERIFY(QDir(temporary.path()).mkdir("folder with spaces"));
        FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();
        auto *browser=page.browser();QVERIFY(browser->navigate(temporary.path()));
        QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),2);
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            browser->setMode(mode);browser->selectIds({temporary.filePath("copy.txt")});
            for(const auto *key:{"linkAction","cutAction"}){
                auto *command=page.findChild<QAction *>(key);QVERIFY(command);QVERIFY(command->isEnabled());command->trigger();
                QCOMPARE(QApplication::clipboard()->mimeData()->urls(),QList<QUrl>{QUrl::fromLocalFile(temporary.filePath("copy.txt"))});
                QCOMPARE(QApplication::clipboard()->mimeData()->hasFormat("application/x-frame-cut"),QByteArray(key)=="cutAction");
                QVERIFY(page.findChild<QWidget *>("sharedToastSurface"));
            }
            browser->selectIds({temporary.filePath("copy.txt"),temporary.filePath("folder with spaces")});
            auto *paths=page.findChild<QAction *>("copyPathsAction");QVERIFY(paths);paths->trigger();QStringList expected;
            for(const auto &path:browser->selectedIds())expected.append(QDir::toNativeSeparators(QDir::cleanPath(path)));
            QCOMPARE(QApplication::clipboard()->text(),expected.join('\n'));
            QVERIFY(!QApplication::clipboard()->mimeData()->hasUrls());QVERIFY(!QApplication::clipboard()->mimeData()->hasFormat("application/x-frame-cut"));
        }
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(NativeClipboardTests)
#include "native_clipboard_test.moc"
