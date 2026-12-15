#pragma once

inline void verifyDistinctComShellSources(){
#ifndef Q_OS_WIN
    QSKIP("Windows COM Shell source invocation");
#else
    QTemporaryDir root;QVERIFY(root.isValid());const auto folder=root.filePath("selected");QVERIFY(QDir().mkpath(folder));
    const QString clsidA="{527B3441-4346-4CD7-9015-425B90451761}",clsidB="{527B3442-4346-4CD7-9015-425B90451761}";
    const auto token=QUuid::createUuid().toString(QUuid::Id128),entryA="CRFTestA"+token,entryB="CRFTestB"+token;
    const auto keyA="Directory/shellex/ContextMenuHandlers/"+entryA,keyB="Directory/shellex/ContextMenuHandlers/"+entryB;
    const auto backKey="Directory/Background/shellex/ContextMenuHandlers/"+entryA;
    QSettings classes("HKEY_CURRENT_USER\\Software\\Classes",QSettings::NativeFormat);
    const auto classA="CLSID/"+clsidA,classB="CLSID/"+clsidB;
    const auto unusedClass=[](const QString &clsid){HKEY key=nullptr;const auto path=QStringLiteral("CLSID\\")+clsid;
        const auto status=RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(path.utf16()),0,KEY_READ,&key);
        if(status==ERROR_SUCCESS){RegCloseKey(key);return false;}return status==ERROR_FILE_NOT_FOUND||status==ERROR_PATH_NOT_FOUND;};
    QVERIFY(unusedClass(clsidA)&&unusedClass(clsidB));
    const auto oldA=qgetenv("CRF_SOURCE_FIXTURE_A"),oldB=qgetenv("CRF_SOURCE_FIXTURE_B"),oldSite=qgetenv("CRF_SOURCE_FIXTURE_SITE");
    const auto cleanup=qScopeGuard([&]{classes.remove(keyA);classes.remove(keyB);classes.remove(backKey);classes.remove(classA);classes.remove(classB);classes.sync();
        qputenv("CRF_SOURCE_FIXTURE_A",oldA);qputenv("CRF_SOURCE_FIXTURE_B",oldB);qputenv("CRF_SOURCE_FIXTURE_SITE",oldSite);});
    const auto library=QDir::toNativeSeparators(QDir(QCoreApplication::applicationDirPath()).filePath("ShellSourceFixture.dll"));QVERIFY(QFileInfo::exists(library));
    for(const auto &key:{classA,classB}){classes.setValue(key+"/InprocServer32/.",library);classes.setValue(key+"/InprocServer32/ThreadingModel","Apartment");}
    classes.setValue(keyA+"/.",clsidA);classes.setValue(keyB+"/.",clsidB);classes.setValue(backKey+"/.",clsidA);classes.sync();QCOMPARE(classes.status(),QSettings::NoError);
    const auto markerA=root.filePath("first.marker"),markerB=root.filePath("second.marker");qputenv("CRF_SOURCE_FIXTURE_A",markerA.toUtf8());qputenv("CRF_SOURCE_FIXTURE_B",markerB.toUtf8());
    const auto call=[](const QVariantMap &request){QProcess child;child.start(QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe"),{"--file-shell-host"});
        if(!child.waitForStarted(5000))return QVariantMap{};child.write(QJsonDocument::fromVariant(request).toJson(QJsonDocument::Compact));child.closeWriteChannel();
        if(!child.waitForFinished(15000)){child.kill();child.waitForFinished();return QVariantMap{};}return QJsonDocument::fromJson(child.readAllStandardOutput()).object().toVariantMap();};
    QVariantMap request{{"operation","sourceHandlers"},{"directory",root.path()},{"paths",QStringList{folder}},{"folders",QVariantList{true}}};
    const auto discovered=call(request);QVERIFY(discovered.value("ok").toBool());QVERIFY(!discovered.value("handlerScanComplete").toBool());
    QSet<QString> entries;for(const auto &value:discovered.value("handlers").toList())entries.insert(value.toMap().value("sourceEntry").toString());QVERIFY(entries.contains(entryA));QVERIFY(entries.contains(entryB));
    request.insert("operation","listSource");request.insert("sourceType","Directory");request.insert("sourceEntry",entryA);request.insert("sourceClsid",clsidA);
    const auto first=call(request);QVERIFY(first.value("ok").toBool());const auto rows=first.value("rows").toList();QCOMPARE(rows.size(),1);const auto row=rows.first().toMap();
    request.insert("sourceEntry",entryB);request.insert("sourceClsid",clsidB);const auto second=call(request);QVERIFY(second.value("ok").toBool());
    QCOMPARE(second.value("rows").toList().first().toMap().value("id"),row.value("id"));
    request.insert("operation","invokeSource");request.insert("id",row.value("id"));request.insert("expectedTitle",row.value("title"));
    request.insert("sourceClsid",clsidA);QVERIFY(!call(request).value("ok").toBool());QVERIFY(!QFileInfo::exists(markerA));QVERIFY(!QFileInfo::exists(markerB));
    request.insert("sourceEntry",entryA);QVERIFY(call(request).value("ok").toBool());QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(markerA),5000);QVERIFY(!QFileInfo::exists(markerB));
    request.insert("sourceEntry",entryB);request.insert("sourceClsid",clsidB);QVERIFY(call(request).value("ok").toBool());QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(markerB),5000);
    request.insert("expectedTitle","wrong");QVERIFY(!call(request).value("ok").toBool());
    qputenv("CRF_SOURCE_FIXTURE_SITE","1");request.insert("operation","listSource");request.insert("directory",folder);request.insert("paths",QStringList{});request.insert("folders",QVariantList{});
    request.insert("sourceType","Directory\\Background");request.insert("sourceEntry",entryA);request.insert("sourceClsid",clsidA);QVERIFY(call(request).value("ok").toBool());
#endif
}
