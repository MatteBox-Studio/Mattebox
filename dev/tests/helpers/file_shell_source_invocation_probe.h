#pragma once

inline void verifyStaticShellSourceInvocation(RuntimeSmokeInput &smoke){
#ifndef Q_OS_WIN
        QSKIP("Windows registry source invocation");
#else
        QTemporaryDir folder;QVERIFY(folder.isValid());const auto token=QUuid::createUuid().toString(QUuid::Id128);
        const auto extension=QStringLiteral(".crfsource")+token,verb=QStringLiteral("crfInspect")+token;
        const auto registry=extension+"/shell/"+verb,otherRegistry="SystemFileAssociations/"+extension+"/shell/"+verb;QSettings classes("HKEY_CURRENT_USER\\Software\\Classes",QSettings::NativeFormat);
        const auto cleanup=qScopeGuard([&]{classes.remove(extension);classes.remove("SystemFileAssociations/"+extension);classes.sync();});
        const auto input=folder.filePath("fixture"+extension),script=folder.filePath("fixture.cmd"),otherScript=folder.filePath("other.cmd"),receipt=folder.filePath("receipt.txt");
        QFile target(input);QVERIFY(target.open(QIODevice::WriteOnly));target.close();QFile batch(script);QVERIFY(batch.open(QIODevice::WriteOnly));
        QVERIFY(batch.write("@echo off\r\necho first>\"%~dp0receipt.txt\"\r\n")>0);batch.close();
        QFile secondBatch(otherScript);QVERIFY(secondBatch.open(QIODevice::WriteOnly));QVERIFY(secondBatch.write("@echo off\r\necho second>\"%~dp0receipt.txt\"\r\n")>0);secondBatch.close();
        wchar_t system[MAX_PATH]{};QVERIFY(GetSystemDirectoryW(system,MAX_PATH)>0);
        const auto command=QStringLiteral("\"")+QDir::toNativeSeparators(QDir(QString::fromWCharArray(system)).filePath("cmd.exe"))+QStringLiteral("\" /d /c \"")+
            QDir::toNativeSeparators(script)+QStringLiteral("\"");
        const auto otherCommand=QStringLiteral("\"")+QDir::toNativeSeparators(QDir(QString::fromWCharArray(system)).filePath("cmd.exe"))+QStringLiteral("\" /d /c \"")+QDir::toNativeSeparators(otherScript)+QStringLiteral("\"");
        classes.setValue(registry+"/.","Source fixture");classes.setValue(registry+"/command/.",command);
        classes.setValue(otherRegistry+"/.","Source fixture");classes.setValue(otherRegistry+"/command/.",otherCommand);classes.sync();QCOMPARE(classes.status(),QSettings::NoError);
        const auto source=ShellRegistrationCatalog::source(extension+"\\shell\\"+verb,{});
        QVariantMap request{{"operation","invokeStaticSource"},{"directory",folder.path()},{"paths",QStringList{input}},{"folders",QVariantList{false}},
            {"sourceType",extension},{"sourceVerb",verb},{"sourceId",source.value("sourceId")},
            {"commandDigest",QString::fromLatin1(QCryptographicHash::hash(command.toUtf8(),QCryptographicHash::Sha256).toHex())}};
        const auto invoke=[&](const QVariantMap &value){QProcess child;child.start(QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe"),{"--file-shell-host"});
            if(!child.waitForStarted(5000))return QVariantMap{};child.write(QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact));child.closeWriteChannel();
            if(!child.waitForFinished(15000)){child.kill();child.waitForFinished();return QVariantMap{};}return QJsonDocument::fromJson(child.readAllStandardOutput()).object().toVariantMap();};
        auto wrong=request;wrong.insert("commandDigest",QString(64,'0'));QVERIFY(!invoke(wrong).value("ok").toBool());
        wrong=request;wrong.insert("sourceId",QStringLiteral("HKCR\\unexpected"));QVERIFY(!invoke(wrong).value("ok").toBool());
        wrong=request;wrong.insert("sourceType",QStringLiteral(".other"));QVERIFY(!invoke(wrong).value("ok").toBool());
        classes.setValue(registry+"/AppliesTo",QStringLiteral("System.Kind:=document"));classes.sync();QVERIFY(!invoke(request).value("ok").toBool());
        classes.remove(registry+"/AppliesTo");classes.sync();QVERIFY(invoke(request).value("ok").toBool());QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(receipt),10000);
        QFile output(receipt);QVERIFY(output.open(QIODevice::ReadOnly));QVERIFY(output.readAll().contains("first"));output.close();QVERIFY(QFile::remove(receipt));
        auto other=request;const auto otherType=QStringLiteral("SystemFileAssociations\\")+extension;
        other.insert("sourceType",otherType);other.insert("sourceId",ShellRegistrationCatalog::source(otherType+"\\shell\\"+verb,{}).value("sourceId"));
        other.insert("commandDigest",QString::fromLatin1(QCryptographicHash::hash(otherCommand.toUtf8(),QCryptographicHash::Sha256).toHex()));
        QVERIFY(invoke(other).value("ok").toBool());QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(receipt),10000);
        QVERIFY(output.open(QIODevice::ReadOnly));QVERIFY(output.readAll().contains("second"));output.close();QVERIFY(QFile::remove(receipt));
        classes.remove("SystemFileAssociations/"+extension);classes.sync();
        FileShellCommands::setCatalogBackendForTesting({});const auto reset=qScopeGuard([]{FileShellCommands::setCatalogBackendForTesting({});});
        FilesPage page(nullptr,nullptr,true);page.resize(1000,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.browser()->navigate(folder.path()));QTRY_VERIFY(page.browser()->settleRestoration());
        auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);QTRY_VERIFY_WITH_TIMEOUT(shell->catalogueReady(),15000);
        const auto logical=FileShellCommands::commandId(verb,{},"Source fixture");const auto expected=QVariant(logical);
        QVariantMap choice;for(const auto &value:shell->choices(true))if(value.toMap().value("id")==expected)choice=value.toMap();
        QVERIFY(!choice.isEmpty());QVERIFY(shell->setChosen(choice,true));const auto unchoose=qScopeGuard([&]{shell->setChosen(choice,false);});
        page.browser()->selectIds({input});QTRY_COMPARE(page.browser()->selectedIds(),QStringList{input});auto *view=page.browser()->activeView();
        const auto row=view->selectionModel()->selectedRows(0).value(0);QVERIFY(row.isValid());const auto point=view->visualRect(row).center();
        MenuShowProbe probe;probe.owner=&page;probe.menuName="fileContextMenu";bool firstFrame=false;qApp->installEventFilter(&probe);
        const auto unwatch=qScopeGuard([&]{qApp->removeEventFilter(&probe);});
        probe.shown=[&](QMenu *menu){QAction *selected=nullptr;for(auto *action:menu->actions())if(action->property("menuRowId")==expected)selected=action;
            firstFrame=selected&&selected->isEnabled();if(!selected){QMetaObject::invokeMethod(menu,[menu]{menu->close();},Qt::QueuedConnection);return;}
            QMetaObject::invokeMethod(menu,[&smoke,menu,selected]{const auto p=menu->actionGeometry(selected).center();smoke.mouse(menu->windowHandle(),QEvent::MouseMove,p);
                smoke.mouse(menu->windowHandle(),QEvent::MouseButtonPress,p,Qt::LeftButton,Qt::LeftButton);smoke.mouse(menu->windowHandle(),QEvent::MouseButtonRelease,p,Qt::LeftButton,{});},Qt::QueuedConnection);};
        smoke.activate(page.windowHandle());const auto local=view->viewport()->mapTo(&page,point);smoke.mouse(page.windowHandle(),QEvent::MouseMove,local);
        smoke.mouse(page.windowHandle(),QEvent::MouseButtonPress,local,Qt::RightButton,Qt::RightButton);smoke.mouse(page.windowHandle(),QEvent::MouseButtonRelease,local,Qt::RightButton,{});
        QTRY_VERIFY_WITH_TIMEOUT(firstFrame,5000);QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(receipt),15000);
        QVERIFY(output.open(QIODevice::ReadOnly));QVERIFY(output.readAll().contains("first"));
#endif
    }
