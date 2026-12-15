#pragma once
#include <QClipboard>
#include <QTreeView>
#include "runtime/file_operations.h"

void FileShellPipelineTests::consoleCapacitySkipsAllDriveDiscovery(){
    auto *volumes=FileVolumes::instance();
    QTRY_VERIFY_WITH_TIMEOUT(!volumes->m_job&&!volumes->m_capacityRequestQueued,15000);
    volumes->m_systemCapacityAdmission.invalidate();
    volumes->requestSystemCapacity();
    const auto first=volumes->m_systemCapacityAdmission;
    QVERIFY(first.isValid());
    for(int i=0;i<20;++i)volumes->requestSystemCapacity();
    QVERIFY(volumes->m_systemCapacityAdmission==first);
    QVERIFY(!volumes->m_job&&!volumes->m_capacityRequestQueued);
    QTRY_VERIFY_WITH_TIMEOUT(volumes->capacity(FileVolumes::systemRoot(),false).first>0,15000);
    volumes->m_lastTopologyRead.start();
    for(int i=0;i<20;++i)volumes->ensureTopology();
    QVERIFY(!volumes->m_job);
}

void FileShellPipelineTests::treeCopyPastesIntoParentUntilSelectionChanges(){
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(QDir(directory.path()).mkdir("nested"));
    const auto nested=directory.filePath("nested");
    const auto source=directory.filePath("nested/sample.txt");
    QFile file(source);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("sample"),qint64(6));
    file.close();
    FilesPage page(nullptr,nullptr,true);
    page.resize(1000,700);
    page.show();
    QVERIFY(QTest::qWaitForWindowExposed(&page));
    auto *browser=page.browser();
    browser->setMode(FileBrowser::Mode::Tree);
    QVERIFY(browser->navigate(directory.path()));
    QTRY_VERIFY(browser->settleRestoration());
    auto *tree=qobject_cast<QTreeView *>(browser->activeView());
    QVERIFY(tree);
    QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),1);
    const QPersistentModelIndex branch=tree->model()->index(0,0,tree->rootIndex());
    tree->expand(branch);
    QTRY_COMPARE(tree->model()->rowCount(branch),1);
    QTRY_VERIFY(tree->isExpanded(branch));
    browser->selectIds({source});
    QTRY_COMPARE(browser->selectedIds(),QStringList{source});
    page.m_actions.value("link")->trigger();
    QCOMPARE(page.m_treePasteTarget,nested);
    // Drain Windows' posted own-copy notification, and exercise it even on
    // backends that only emit the change synchronously.
    QCoreApplication::processEvents();
    QVERIFY(QMetaObject::invokeMethod(QApplication::clipboard(),"dataChanged"));
    QCOMPARE(page.m_treePasteTarget,nested);
#ifdef Q_OS_LINUX
    QSignalSpy changes(FileOperations::instance(),&FileOperations::directoryContentsChanged);
#endif
    page.m_actions.value("paste")->trigger();
#ifdef Q_OS_LINUX
    // Xfce/KDE own collision UI after handoff; the receipt checks routing.
    QTRY_VERIFY_WITH_TIMEOUT(!changes.isEmpty(),15000);
    QCOMPARE(changes.last().at(1).toStringList(),QStringList{nested});
    changes.clear();
#else
    QTRY_COMPARE_WITH_TIMEOUT(QDir(nested).entryList(QDir::Files).size(),2,15000);
#endif
    QVERIFY(!QFileInfo::exists(directory.filePath("sample.txt")));
    browser->selectIds({source});
    page.m_actions.value("link")->trigger();
    browser->selectIds({nested});
    browser->selectIds({source});
    QVERIFY(page.m_treePasteTarget.isEmpty());
    page.m_actions.value("paste")->trigger();
#ifdef Q_OS_LINUX
    QTRY_VERIFY_WITH_TIMEOUT(!changes.isEmpty(),15000);
    QCOMPARE(changes.last().at(1).toStringList(),QStringList{directory.path()});
#else
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(directory.filePath("sample.txt")),15000);
#endif
    page.m_actions.value("link")->trigger();
    QCOMPARE(page.m_treePasteTarget,nested);
    auto *replacement=new QMimeData;
    replacement->setUrls({QUrl::fromLocalFile(source)});
    QApplication::clipboard()->setMimeData(replacement);
    QTRY_VERIFY(page.m_treePasteTarget.isEmpty());
}
