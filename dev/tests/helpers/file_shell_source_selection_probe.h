#pragma once

inline void verifySourceSelectionAndPreAdmission(){
#ifndef Q_OS_WIN
    QSKIP("Windows registry source admission");
#else
    QTemporaryDir root;QVERIFY(root.isValid());auto gate=std::make_shared<QSemaphore>();auto calls=std::make_shared<std::atomic_int>(0);
    const QString title="Scoped source fixture",verb="crfScopedFixture",extension=".crfscoped";
    const auto logical=FileShellCommands::commandId(verb,{},title);auto source=ShellRegistrationCatalog::source(extension+"\\shell\\"+verb,{},logical);
    source.insert("sourceType",extension);source.insert("sourceVerb",verb);source.insert("commandDigest",QString(64,'a'));
    auto alternate=ShellRegistrationCatalog::source("SystemFileAssociations\\"+extension+"\\shell\\"+verb,{},logical);
    alternate.insert("sourceType","SystemFileAssociations\\"+extension);alternate.insert("sourceVerb",verb);alternate.insert("commandDigest",QString(64,'a'));
    const auto catalog=QVariantList{QVariantMap{{"id",logical},{"title",title},{"verb",verb},{"icon","fixture-artwork"},{"commonChoice",true},{"sources",QVariantList{source,alternate}}}};
    FileShellCommands::setCatalogBackendForTesting([catalog,gate,calls](QVariantMap,const auto &,auto){
        const int count=++*calls;if(count==1)return QVariantMap{{"ok",true},{"catalog",catalog}};
        gate->acquire();auto updated=catalog;auto row=updated.first().toMap();auto sources=row.value("sources").toList();auto source=sources.first().toMap();
        source.insert("commandDigest",QString(64,'b'));sources[0]=source;auto alternate=sources[1].toMap();alternate.insert("commandDigest",QString(64,'b'));sources[1]=alternate;
        row.insert("sources",sources);row.insert("icon","updated-artwork");updated[0]=row;return QVariantMap{{"ok",true},{"catalog",updated}};
    });
    const auto reset=qScopeGuard([gate]{gate->release(4);FileShellCommands::setCatalogBackendForTesting({});});
    FileShellCommands warmer;QTRY_VERIFY_WITH_TIMEOUT(warmer.catalogueReady(),15000);
    FileShellCommands owner(nullptr,[](QVariantMap,const auto &,auto frame){
        const QVariantMap other{{"id",QStringLiteral("native-other")},{"title",QStringLiteral("Native other")},{"contextAdmitted",true},{"enabled",true}};
        frame(QVariantMap{{"ok",true},{"phase","root"},{"rows",QVariantList{other}}});return QVariantMap{{"ok",true},{"rows",QVariantList{other}}};
    });
    QVariantMap choice;int count=0;for(const auto &value:owner.choices())if(value.toMap().value("id")==logical){choice=value.toMap();++count;}QCOMPARE(count,1);
    QVERIFY(!choice.isEmpty());QVERIFY(owner.setChosen(choice,true));const auto retire=qScopeGuard([&]{owner.setChosen(choice,false);});
    const auto target=root.filePath("example"+extension);owner.setContext(root.path(),{target},{false});QVERIFY(!owner.ready());
    bool offered=false;for(const auto &value:owner.chosenRows())offered|=value.toMap().value("id")==logical&&value.toMap().value("staticSource").toMap()==alternate;QVERIFY(offered);
    QTRY_VERIFY_WITH_TIMEOUT(owner.ready(),15000);
    for(const auto &value:owner.chosenRows())QVERIFY(value.toMap().value("id")!=logical);
    owner.setContext(root.path(),{root.filePath("example.other")},{false});
    for(const auto &value:owner.chosenRows())QVERIFY(value.toMap().value("id")!=logical);
    // The same saved logical choice on a different, positively admitted
    // selection must survive both the root stage and the completed lookup.
    int reads=0;
    FileShellCommands positive(nullptr,[&](QVariantMap,const auto &,auto frame){
        ++reads;
        const QVariantList rows{QVariantMap{{"id",logical},{"title",title},{"verb",verb},{"contextAdmitted",true},{"enabled",true}}};
        frame(QVariantMap{{"ok",true},{"phase","root"},{"rows",rows}});
        return QVariantMap{{"ok",true},{"rows",rows}};
    });
    const QString admittedPath=root.filePath("second"+extension);
    positive.setContext(root.path(),{admittedPath},{false});
    QTRY_VERIFY_WITH_TIMEOUT(positive.ready(),15000);
    for(int i=0;i<3;++i){
        positive.setContext(root.path(),{admittedPath},{false});
        bool found=false;for(const auto &value:positive.chosenRows())if(value.toMap().value("id")==logical){found=true;QCOMPARE(value.toMap().value("icon").toString(),QStringLiteral("fixture-artwork"));}
        QVERIFY(found);
    }
    QCOMPARE(reads,1);
    owner.setContext(root.path(),{target},{false});SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(calls->load()>=2,15000);
    for(const auto &value:owner.chosenRows())QVERIFY(value.toMap().value("id")!=logical);
    gate->release(4);QTRY_VERIFY_WITH_TIMEOUT(!warmer.catalogueLoading(),15000);
    for(const auto &value:owner.chosenRows())QVERIFY(value.toMap().value("id")!=logical);
#endif
}

inline void verifyOwnerlessAssociationInvalidation(){
#ifndef Q_OS_WIN
    QSKIP("Windows Shell association notification");
#else
    auto calls=std::make_shared<std::atomic_int>(0);
    FileShellCommands::setCatalogBackendForTesting([calls](QVariantMap,const auto &,auto){++*calls;return QVariantMap{{"ok",true},{"catalog",QVariantList{}}};});
    const auto reset=qScopeGuard([]{FileShellCommands::setCatalogBackendForTesting({});});HWND watcher=nullptr;
    {FileShellCommands first;QTRY_VERIFY_WITH_TIMEOUT(first.catalogueReady(),15000);
     watcher=FindWindowExW(HWND_MESSAGE,nullptr,L"CRoundedFrame.ShellAssociationObserver",nullptr);QVERIFY(watcher);}
    QCOMPARE(FindWindowExW(HWND_MESSAGE,nullptr,L"CRoundedFrame.ShellAssociationObserver",nullptr),watcher);
    SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);FileShellCommands second;
    QTRY_VERIFY_WITH_TIMEOUT(calls->load()>=2,15000);QTRY_VERIFY_WITH_TIMEOUT(second.catalogueReady()&&!second.catalogueLoading(),15000);
    QCOMPARE(FindWindowExW(HWND_MESSAGE,nullptr,L"CRoundedFrame.ShellAssociationObserver",nullptr),watcher);
#endif
}
