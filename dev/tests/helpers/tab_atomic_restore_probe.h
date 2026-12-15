#pragma once
#include <QAbstractButton>
#include "ui/controls/selectable_label.h"

using TabRestoreReceiptHook=decltype(LocalFiles::DirectoryAdmission::deferReceipt);
using InstallTabRestoreReceiptHook=std::function<void(LocalFiles *,TabRestoreReceiptHook)>;

inline void verifyColdTreePaint(const InstallTabRestoreReceiptHook &install){
    QTemporaryDir files;
    QDir root(files.path());
    QVERIFY(root.mkpath("Target/Branch/Child"));
    QVERIFY(root.mkdir("Source"));
    QFile item(root.filePath("Target/Branch/Child/item.txt"));
    QVERIFY(item.open(QIODevice::WriteOnly));
    item.close();
    FileBrowser browser;
    browser.resize(900,650);
    browser.show();
    QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(root.filePath("Source")));
    QTRY_VERIFY(browser.settleRestoration());
    browser.setMode(FileBrowser::Mode::Tree);
    auto *model=browser.localFiles();
    const auto target=root.filePath("Target"),branch=root.filePath("Target/Branch"),child=root.filePath("Target/Branch/Child");
    std::function<void()> held;
    install(model,[child,&held](const QString &path,std::function<void()> resume){
        if(LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(child)||held)return false;
        held=std::move(resume);
        return true;
    });
    auto state=browser.newTabState(target);
    state.mode=FileBrowser::Mode::Tree;
    state.expanded={branch,child};
    QObject activation;
    browser.prepareTabState(state,&activation,[&](FileBrowser::TabPreparation prepared){
        QCOMPARE(prepared,FileBrowser::TabPreparation::Ready);
        QCOMPARE(browser.restoreState(state),FileBrowser::StateRestore::Committed);
    });
    QTRY_VERIFY(bool(held));
    auto *tree=qobject_cast<FileTree *>(browser.activeView());
    QVERIFY(tree);
    QVERIFY(model->isDirectoryLoaded(branch));
    QVERIFY(browser.treeRowsAwaitingRestoration());
    const auto waiting=tree->viewport()->grab();
    QVERIFY(!waiting.isNull());
    QCOMPARE(tree->model()->rowCount(tree->rootIndex()),0);
    held();
    QTRY_VERIFY(browser.settleRestoration());
    const auto leaf=projectionProbeIndex(tree,child);
    QVERIFY(leaf.isValid());
    QVERIFY(tree->isExpanded(leaf));
    QCOMPARE(tree->model()->rowCount(leaf),1);
    QCOMPARE(leaf.data(FileModel::IdentityRole).toString(),child);
}

inline void verifyRefreshWithDeletedSavedBranches(const InstallTabRestoreReceiptHook &install){
    QTemporaryDir files;
    QVERIFY(files.isValid());
    QDir root(files.path());
    QVERIFY(root.mkpath("Target/Live"));
    QVERIFY(root.mkdir("Other"));
    const auto target=root.filePath("Target"), live=root.filePath("Target/Live");
    const auto missing=root.filePath("Target/Removed"), child=QDir(missing).filePath("logs");
    QFile item(QDir(target).filePath("item.txt")), nested(QDir(live).filePath("nested.txt"));
    QVERIFY(item.open(QIODevice::WriteOnly));item.close();
    QVERIFY(nested.open(QIODevice::WriteOnly));nested.close();

    for(const bool switchAway:{false,true}){
        int missingReceipts=0;
        std::function<void()> heldMissing;
        FileBrowser browser;
        browser.resize(900,650);
        browser.show();
        QVERIFY(QTest::qWaitForWindowExposed(&browser));
        auto *model=browser.localFiles();
        model->setWatchingEnabled(false);
        bool hold=true;
        install(model,[&](const QString &path,std::function<void()> resume){
            if(LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(missing))return false;
            if(!hold){++missingReceipts;return false;}
            if(heldMissing)return false;
            heldMissing=std::move(resume);
            return true;
        });
        auto state=browser.newTabState(target);
        state.mode=FileBrowser::Mode::Tree;
        state.expanded={live,missing,child};
        state.scrollIdentity=item.fileName();
        state.selection={item.fileName()};
        QObject activation;
        browser.prepareTabState(state,&activation,[&](FileBrowser::TabPreparation prepared){
            QCOMPARE(prepared,FileBrowser::TabPreparation::Ready);
            QCOMPARE(browser.restoreState(state),FileBrowser::StateRestore::Committed);
        });
        QTRY_VERIFY(bool(heldMissing));
        QVERIFY(browser.treeRowsAwaitingRestoration());
        auto *status=browser.findChild<SelectableLabel *>("browserStatus");
        QVERIFY(status);
        const auto reading=QString::fromUtf16(u"\u6b63\u5728\u8bfb\u53d6\u6b64\u4f4d\u7f6e");
        QCOMPARE(status->text(),reading);
        QSignalSpy refresh(model,&LocalFiles::directoryReloaded);
        auto *action=browser.findChild<QAction *>("browserRefresh");
        QVERIFY(action);
        QAbstractButton *button=nullptr;
        for(auto *candidate:browser.findChildren<QAbstractButton *>())
            if(candidate->toolTip()==action->toolTip())button=candidate;
        QVERIFY(button);
        QTest::mouseClick(button,Qt::LeftButton);
        const auto refreshed=[&]{
            return std::any_of(refresh.cbegin(),refresh.cend(),[&](const auto &args){
                return LocalFiles::pathIdentity(args[0].toString())==LocalFiles::pathIdentity(target)&&args[1].toBool()&&args[2].toInt()>0;
            });
        };
        const auto successVisible=[&]{
            for(auto *label:browser.findChildren<QLabel *>("sharedToastText"))
                if(label->isVisible()&&label->text()==QString::fromUtf16(u"\u5237\u65b0\u6210\u529f"))return true;
            return false;
        };
        QTRY_VERIFY(refreshed());
        QVERIFY(browser.treeRowsAwaitingRestoration());
        QCOMPARE(status->text(),reading);
        if(auto *view=browser.activeView())QCOMPARE(view->model()->rowCount(view->rootIndex()),0);
        QVERIFY(!successVisible());
        if(switchAway){
            QCOMPARE(browser.restoreState(browser.newTabState(root.filePath("Other"))),FileBrowser::StateRestore::Committed);
            QTRY_VERIFY(browser.settleRestoration());
        }
        hold=false;
        heldMissing();
        QTRY_VERIFY(!browser.treeRowsAwaitingRestoration());
        QVERIFY(status->text()!=reading);
        if(switchAway){
            QCOMPARE(LocalFiles::pathIdentity(browser.directory()),LocalFiles::pathIdentity(root.filePath("Other")));
            QVERIFY(!successVisible());
        }else{
            auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
            QVERIFY(projectionProbeIndex(tree,item.fileName()).isValid());
            QVERIFY(tree->isExpanded(projectionProbeIndex(tree,live)));
            QVERIFY(projectionProbeIndex(tree,nested.fileName()).isValid());
            QVERIFY(!projectionProbeIndex(tree,missing).isValid());
            QVERIFY(browser.selectedIds().contains(item.fileName()));
            QTRY_VERIFY(successVisible());
            QCOMPARE(missingReceipts,1);
        }
        QTRY_VERIFY(!model->directoryPending(missing)&&!model->directoryPending(child));
    }
}

inline void verifyRetainedTreeMetadataCommit(){
    QTemporaryDir files;
    LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
    source.setRootPath(files.path());
    const auto name=QStringLiteral("entry.txt");
    const auto path=files.filePath(name);
    const auto row=[&](qint64 modified){return QVariantMap{{"name",name},{"folder",false},{"modified",modified}};};
    source.adoptSearchEntries(files.path(),{row(100000)},true);
    const auto before=LocalFileSnapshot::capture(&source,files.path(),{});
    QVERIFY(before);
    LocalFileSnapshot snapshot(before,&source,nullptr);
    const auto timestamp=[&]{return snapshot.indexForPath(path).data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch();};
    QCOMPARE(timestamp(),qint64(100000));
    source.adoptSearchEntries(files.path(),{row(300000)},true);
    QCOMPARE(timestamp(),qint64(100000));
    const auto after=LocalFileSnapshot::capture(&source,files.path(),{});
    QVERIFY(after);
    snapshot.replaceRows(after);
    QCOMPARE(timestamp(),qint64(300000));
}
