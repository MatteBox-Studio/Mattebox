#pragma once

inline void verifyShellContextLru(){
    QTemporaryDir root;QVERIFY(root.isValid());
    const auto backend=[](QVariantMap request,const auto &,auto frame){
        const auto title=QFileInfo(request.value("paths").toStringList().value(0)).fileName();
        const QVariantList rows{QVariantMap{{"id",FileShellCommands::commandId("lru-"+title,{},title)},{"title",title},{"verb","lru-"+title}}};
        frame({{"ok",true},{"phase","root"},{"rows",rows}});return QVariantMap{{"ok",true},{"rows",rows}};
    };
    FileShellCommands commands(nullptr,backend);
    for(int i=0;i<8;++i){commands.setContext(root.path(),{root.filePath(QString("item-%1").arg(i))});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),5000);}
    commands.setContext(root.path(),{root.filePath("item-0")});QVERIFY(commands.rootReady());
    commands.setContext(root.path(),{root.filePath("item-8")});QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),5000);
    commands.setContext(root.path(),{root.filePath("item-0")});QVERIFY(commands.rootReady());
    commands.setContext(root.path(),{root.filePath("item-1")});QVERIFY(!commands.rootReady());QTRY_VERIFY_WITH_TIMEOUT(commands.ready(),5000);
}
