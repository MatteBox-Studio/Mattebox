#pragma once

inline void verifyImagePropertiesGeometryAndSelections(){
    QTemporaryDir files;const auto first=files.filePath("first.png"),second=files.filePath("second.png"),different=files.filePath("different.png");
    QImage image(321,123,QImage::Format_RGB32);image.fill(Qt::blue);QVERIFY(image.save(first));QVERIFY(image.save(second));
    QImage other(17,29,QImage::Format_RGB32);other.fill(Qt::red);QVERIFY(other.save(different));
    QStringList exrs;const auto fixture=QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath("../../assets/exr/2by2.exr");
    for(int i=0;i<65;++i){const auto path=files.filePath(QString("image-%1.exr").arg(i));QVERIFY(QFile::copy(fixture,path));exrs.append(path);}
    QWidget host;host.resize(1000,800);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
    const QList<QStringList> selections{{first,second},{first,different},exrs};
    const QStringList expected{"321 x 123",QString::fromUtf16(u"\u5c3a\u5bf8\u4e0d\u4e00\u81f4"),"2 x 2"};
    for(int i=0;i<selections.size();++i){
      auto *page=new FilePropertiesPage;page->setPaths(selections[i]);auto *dimensions=page->findChild<QLabel *>("propertiesDimensions");QVERIFY(dimensions);QVERIFY(dimensions->isHidden());
      QTRY_VERIFY_WITH_TIMEOUT(!dimensions->isHidden(),10000);
      auto *dialog=AppDialog::content(&host,"Properties",page);auto *panel=dialog->findChild<QWidget *>("sharedDialogPanel");QVERIFY(panel);
      const auto firstGeometry=panel->geometry();QTRY_VERIFY_WITH_TIMEOUT(page->property("statisticsComplete").toBool(),15000);
      QCOMPARE(dimensions->text(),expected[i]);QCoreApplication::processEvents();QCOMPARE(panel->geometry(),firstGeometry);
      dialog->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }
  }
inline void verifyImagePropertiesCapabilityAndSelectionChange(){
    QVERIFY(!FilePropertyCapabilities::visible(u"newUnregisteredField",true));
    QVERIFY(FilePropertyCapabilities::visible(u"propertiesName"));QVERIFY(!FilePropertyCapabilities::visible(u"propertiesDimensions"));
    QTemporaryDir temporary;const auto path=temporary.filePath("image.png");
    QImage image(321,123,QImage::Format_RGB32);image.fill(Qt::blue);QVERIFY(image.save(path));
    FilePropertiesPage page;page.setPaths({path});
    auto *dimensions=page.findChild<QLabel *>("propertiesDimensions");QVERIFY(dimensions);
    QTRY_VERIFY_WITH_TIMEOUT(page.property("statisticsComplete").toBool(),10000);
    QCOMPARE(dimensions->text(),QString("321 x 123"));QVERIFY(!dimensions->isHidden());
    const auto plain=temporary.filePath("plain.txt");QFile plainFile(plain);QVERIFY(plainFile.open(QIODevice::WriteOnly));plainFile.write("text");plainFile.close();
    page.setPaths({plain});QVERIFY(dimensions->isHidden());
    QTRY_VERIFY_WITH_TIMEOUT(page.property("statisticsComplete").toBool(),10000);
    QVERIFY(dimensions->isHidden());
    page.setPaths({path,plain});
    QTRY_VERIFY_WITH_TIMEOUT(page.property("statisticsComplete").toBool(),10000);
    QVERIFY(dimensions->isHidden());
    page.setPaths({temporary.path()});QVERIFY(dimensions->isHidden());QTRY_VERIFY_WITH_TIMEOUT(page.property("statisticsComplete").toBool(),10000);
    QVERIFY(dimensions->isHidden());
    const auto folder=temporary.filePath("folder.png");QVERIFY(QDir().mkpath(folder));
    QVERIFY(QFile::copy(path,QDir(folder).filePath("inside.png")));
    page.setPaths({folder});QVERIFY(dimensions->isHidden());QTRY_VERIFY_WITH_TIMEOUT(page.property("statisticsComplete").toBool(),10000);
    QVERIFY(dimensions->isHidden());QVERIFY(dimensions->text().isEmpty());
    page.setPaths({path,folder});QVERIFY(dimensions->isHidden());QTRY_VERIFY_WITH_TIMEOUT(page.property("statisticsComplete").toBool(),10000);
    QVERIFY(dimensions->isHidden());QVERIFY(dimensions->text().isEmpty());
#ifndef Q_OS_WIN
    const auto folderLink=temporary.filePath("folder-link.png");QVERIFY(QFile::link(folder,folderLink));
    page.setPaths({folderLink});QVERIFY(dimensions->isHidden());QTRY_VERIFY_WITH_TIMEOUT(page.property("statisticsComplete").toBool(),10000);
    QVERIFY(dimensions->isHidden());
    const auto fileLink=temporary.filePath("file-link.png");QVERIFY(QFile::link(path,fileLink));
    page.setPaths({fileLink});QTRY_VERIFY_WITH_TIMEOUT(page.property("statisticsComplete").toBool(),10000);
    QCOMPARE(dimensions->text(),QString("321 x 123"));QVERIFY(!dimensions->isHidden());
#endif
    page.setPaths({path});QTRY_VERIFY_WITH_TIMEOUT(page.property("statisticsComplete").toBool(),10000);
    QCOMPARE(dimensions->text(),QString("321 x 123"));QVERIFY(!dimensions->isHidden());
  }
