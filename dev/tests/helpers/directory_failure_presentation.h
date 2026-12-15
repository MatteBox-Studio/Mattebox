#pragma once

inline void verifyFailedTreeDisclosureReportsOnce(){
  QTemporaryDir directory;QVERIFY(directory.isValid());QVERIFY(QDir(directory.path()).mkdir("child"));
  FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
  QVERIFY(browser.navigate(directory.path()));auto *files=browser.localFiles();QTRY_VERIFY(files->isDirectoryLoaded(directory.path()));
  browser.setMode(FileBrowser::Mode::Tree);auto *tree=qobject_cast<QTreeView *>(browser.activeView());QVERIFY(tree);
  QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),1);const auto child=tree->model()->index(0,0,tree->rootIndex());
  files->setWatchingEnabled(false);QVERIFY(QDir(directory.path()).rmdir("child"));tree->setExpanded(child,true);
  QPointer<QWidget> toast;QTRY_VERIFY((toast=browser.findChild<QWidget *>("sharedToastSurface"))&&toast->isVisible());
  const auto text=toast->findChild<QLabel *>("sharedToastText");QVERIFY(text);QVERIFY(!text->text().isEmpty());
  QTest::qWait(100);QCOMPARE(browser.findChildren<QWidget *>("sharedToastSurface").size(),1);QVERIFY(!toast->findChild<QLabel *>("sharedToastRepeat"));
}
inline void verifyDirectoryReceiptPreservesPathSpelling(){
#ifndef Q_OS_WIN
  QSKIP("Windows case-insensitive path identity");
#else
  class Cache final:public FileDirectoryModel { public:using FileDirectoryModel::applyDirectory;void requestDirectory(const QString &)override{} } cache;
  const QString path=QStringLiteral("C:/MixedCase/Folder");cache.setRootPath(path);
  QVariantMap receipt{{"ok",true},{"path",path.toLower()},{"presentationPathTrusted",false},
    {"entries",QVariantList{QVariantMap{{"name","Child"},{"folder",true}}}}};
  QVERIFY(cache.applyDirectory(path.toLower(),receipt));QCOMPARE(cache.rootPath(),path);
  QCOMPARE(cache.filePath(cache.index(path+QStringLiteral("/Child"))),path+QStringLiteral("/Child"));
  receipt.insert("presentationPathTrusted",true);receipt.insert("path",QStringLiteral("C:/MIXEDCASE/Folder"));
  QVERIFY(cache.applyDirectory(path,receipt));QCOMPARE(cache.rootPath(),QStringLiteral("C:/MIXEDCASE/Folder"));
#endif
}
inline void verifyPassiveAndExplicitDirectoryFailures(){
  QTemporaryDir directory;FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
  QVERIFY(browser.navigate(directory.path()));auto *files=browser.localFiles();QTRY_VERIFY(files->isDirectoryLoaded(directory.path()));
  const QString path=directory.path();const QVariantMap receipt{{"ok",false},{"path",path},{"stage","enumerate"},{"nativeStatus",53}};
  files->directoryReadFailed(path,receipt);QTest::qWait(50);QVERIFY(!browser.findChild<QWidget *>("sharedToastSurface"));
  emit files->directoryReadStarted(path);emit files->directoryReloaded(path,false,1);emit files->directoryReloadFailed(path,receipt,1);
  auto *toast=browser.findChild<QWidget *>("sharedToastSurface");QTRY_VERIFY(toast&&toast->isVisible());
  QCOMPARE(toast->findChild<QLabel *>("sharedToastText")->text(),FileLocations::readFailureMessage(path,receipt));
  emit files->directoryReadStarted(path);emit files->directoryReloaded(path,false,1);emit files->directoryReloadFailed(path,receipt,1);
  auto *repeat=toast->findChild<QLabel *>("sharedToastRepeat");QTRY_VERIFY(repeat);QCOMPARE(repeat->text(),QString("x 2"));
}
