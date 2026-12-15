#pragma once
#include "ui/theme/raster_icons.h"

inline void verifyMenuGlyphInkFitsTheSameSlot(){
    for(bool dark:{false,true})for(int extent:{14,18,23,32}){
        for(const auto *name:{"restore","link","star"}){
            const auto raster=RasterIcons::symbol(name,dark,extent,Qt::white,nullptr,true);
            QCOMPARE(raster.size(),QSize(extent,extent));
            const auto ink=Icons::visibleArtwork(raster.toImage()).size();
            QVERIFY(qMax(ink.width(),ink.height())>=extent-1);
            QVERIFY(ink.width()<=extent&&ink.height()<=extent);
        }
    }
}

// Exercise both address presentations through the actual context-menu events.
inline void verifyAddressBookmarkMenus(){
    QTemporaryDir files,preferences;QVERIFY(files.isValid());QVERIFY(preferences.isValid());
    const auto originalRoot=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(originalRoot,false);});
    QVERIFY(RuntimePaths::initialize(preferences.path(),false));
    auto *store=FileBookmarks::instance();QVERIFY(store->userGroups().isEmpty());
    QStandardItemModel model;model.setProperty("fileNameColumn",0);
    auto *folder=new QStandardItem("first");folder->setData(files.filePath("first"),FileModel::IdentityRole);model.appendRow(folder);
    PathBar bar;bar.resize(800,45);bar.setPath(&model,{folder->index()},"Computer");bar.show();QVERIFY(QTest::qWaitForWindowExposed(&bar));
    auto *button=bar.findChild<QAbstractButton *>("pathSegment-"+files.filePath("first"));QVERIFY(button);
    QContextMenuEvent segmentEvent(QContextMenuEvent::Mouse,button->rect().center(),button->mapToGlobal(button->rect().center()));
    QApplication::sendEvent(button,&segmentEvent);
    auto *segment=bar.findChild<QMenu *>("breadcrumbContextMenu");QVERIFY(segment);
    auto *first=segment->findChild<QAction *>("addressBarAddBookmark");QVERIFY(first);QCOMPARE(first->property("glyph").toString(),QString("star"));QVERIFY(!first->icon().isNull());first->trigger();
    QVERIFY(store->contains(files.filePath("first")));segment->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    QVERIFY(store->addGroup("Second group"));QVERIFY(!store->userGroups().isEmpty());
    const auto groupId=store->userGroups().last().toMap().value("id").toString();
    bar.setAddress(files.filePath("second"));bar.setEditing(true);
    if(auto *addressMenu=bar.findChild<QMenu *>("addressBookmarksMenu"))addressMenu->close();
    auto *editor=bar.editor();QContextMenuEvent editEvent(QContextMenuEvent::Mouse,editor->rect().center(),editor->mapToGlobal(editor->rect().center()));
    QApplication::sendEvent(editor,&editEvent);
    auto *context=editor->findChild<QMenu *>("textInputContextMenu");QVERIFY(context);
    auto *groups=context->findChild<QMenu *>("addressBarBookmarkDestinations");QVERIFY(groups);
    QCOMPARE(groups->menuAction()->property("glyph").toString(),QString("star"));QVERIFY(!groups->menuAction()->icon().isNull());
    QAction *destination=nullptr;for(auto *action:groups->actions())if(action->property("menuRowId").toString()==groupId)destination=action;
    QVERIFY(destination);auto *groupCommand=destination->findChild<QAction *>();QVERIFY(groupCommand);QCOMPARE(groupCommand->property("glyph").toString(),QString("folder-artwork"));QVERIFY(!groupCommand->icon().isNull());destination->trigger();QVERIFY(store->contains(files.filePath("second")));
}

inline void verifyBreadcrumbContextCommandsUseTheClickedDirectoryAndRetire(){

        QStandardItemModel model;model.setProperty("fileNameColumn",0);
        auto *drive=new QStandardItem("Drive");drive->setData("c:/",FileModel::IdentityRole);model.appendRow(drive);
        auto *folder=new QStandardItem("project");folder->setData("c:/project",FileModel::IdentityRole);drive->appendRow(folder);
        PathBar bar;bar.resize(800,45);bar.setPath(&model,{drive->index(),folder->index()},"Computer");bar.show();QVERIFY(QTest::qWaitForWindowExposed(&bar));
        QSignalSpy opened(&bar,&PathBar::openInNewWindowRequested),navigated(&bar,&PathBar::navigateRequested);
        QSignalSpy system(&bar,&PathBar::openInSystemFileManagerRequested);
        QVERIFY(!bar.findChild<QMenu *>("breadcrumbContextMenu"));
        for(const auto &path:QStringList{QString(),"c:/","c:/project"}){
            auto *button=bar.findChild<QAbstractButton *>("pathSegment-"+path);QVERIFY(button);
            QContextMenuEvent event(QContextMenuEvent::Mouse,button->rect().center(),button->mapToGlobal(button->rect().center()));QApplication::sendEvent(button,&event);
            QPointer<AppMenu> menu=static_cast<AppMenu *>(bar.findChild<QMenu *>("breadcrumbContextMenu"));QVERIFY(menu);QVERIFY(menu->isVisible());
            const auto rows=menu->rowOrder();
            QCOMPARE(rows.value(0),QString("breadcrumbOpenInNewWindow"));
            if(!path.isEmpty())QCOMPARE(rows.value(1),QString("breadcrumbCopyPath"));
            QCOMPARE(rows.value(path.isEmpty()?1:2),QString("breadcrumbOpenInSystemFileManager"));
            auto *systemCommand=menu->findChild<QAction *>("breadcrumbOpenInSystemFileManager");QVERIFY(systemCommand);
            systemCommand->trigger();QCOMPARE(system.last().first().toString(),path);
            auto *command=menu->findChild<QAction *>("breadcrumbOpenInNewWindow");QVERIFY(command);command->trigger();
            QCOMPARE(opened.last().first().toString(),path);QVERIFY(opened.last()[1].toBool());QCOMPARE(navigated.size(),0);
            menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(!menu);
        }
        QCOMPARE(opened.size(),3);
    }
