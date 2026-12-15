#pragma once

namespace PropertyFirstFrameProbe {
inline void run(){
    QTemporaryDir temporary;QVERIFY(temporary.isValid());
    const auto imagePath=temporary.filePath("photo.png"),directoryPath=temporary.filePath("folder.png");
    QImage image(37,19,QImage::Format_RGB32);image.fill(Qt::blue);QVERIFY(image.save(imagePath));
    QVERIFY(QDir().mkpath(directoryPath));
    FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
    auto *browser=page.browser();QVERIFY(browser->navigate(temporary.path()));
    QTRY_VERIFY(browser->settleRestoration());
    QTRY_VERIFY(browser->localFiles()->index(imagePath).isValid());
    QTRY_VERIFY(browser->localFiles()->index(directoryPath).isValid());
    QTRY_VERIFY(browser->localFiles()->cachedEntryMetadata(browser->localFiles()->index(imagePath)).value("regularFile").toBool());
    QVERIFY(!browser->localFiles()->cachedEntryMetadata(browser->localFiles()->index(directoryPath)).value("regularFile").toBool());
    auto *action=page.findChild<QAction *>("propertiesAction");QVERIFY(action);
    browser->selectIds({imagePath});QVERIFY(action->isEnabled());action->trigger();
    auto *dialog=page.findChild<AppDialog *>();QVERIFY(dialog);
    auto *dimensions=dialog->findChild<QLabel *>("propertiesDimensions");QVERIFY(dimensions);QVERIFY(!dimensions->isHidden());
    auto *panel=dialog->findChild<QWidget *>("sharedDialogPanel");QVERIFY(panel);const auto first=panel->geometry();
    auto *properties=dialog->findChild<QWidget *>("filePropertiesPage");QVERIFY(properties);
    QTRY_VERIFY_WITH_TIMEOUT(properties->property("statisticsComplete").toBool(),10000);
    QCOMPARE(dimensions->text(),QString("37 x 19"));QCOMPARE(panel->geometry(),first);
    dialog->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QTRY_VERIFY(!page.findChild<AppDialog *>());
    browser->selectIds({directoryPath});QVERIFY(action->isEnabled());action->trigger();
    dialog=page.findChild<AppDialog *>();QVERIFY(dialog);dimensions=dialog->findChild<QLabel *>("propertiesDimensions");QVERIFY(dimensions);QVERIFY(dimensions->isHidden());
    properties=dialog->findChild<QWidget *>("filePropertiesPage");QVERIFY(properties);
    QTRY_VERIFY_WITH_TIMEOUT(properties->property("statisticsComplete").toBool(),10000);QVERIFY(dimensions->isHidden());
    dialog->close();
}
}
