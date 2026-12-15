#pragma once

#include "runtime/first_screen_profile.h"
#include "runtime/process_stats_backend.h"
#include "runtime/folder_tab_cache.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/file_startup_snapshot.h"
#include "ui/models/file_model.h"
#include "ui/models/local_files.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"
#include <QtTest>
#include <QAbstractItemView>
#include <QApplication>
#include <QFile>
#include <QJsonDocument>
#include <QScrollBar>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <algorithm>

inline void runFirstScreenScrollBenchmark(){
#ifndef FRAME_FIRST_SCREEN_PROFILE
    QSKIP("Explicit first-screen diagnostic build required");
#else
    QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
    for(int i=0;i<1000;++i){QFile file(root.filePath(QString("Target/item-%1.txt").arg(i,4,10,QChar('0'))));QVERIFY(file.open(QIODevice::WriteOnly));file.write("sample");}
    TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);const auto directory=root.filePath("Target");QVERIFY(browser->navigate(directory));
    QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(directory),20000);
    auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);
    tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,10000);QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(directory),10000);
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),20000);
    class Frames final:public QObject {
    public:QElapsedTimer clock;QVector<qint64> intervals;qint64 last=-1;int paints=0;
        bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Paint){const auto now=clock.nsecsElapsed();if(last>=0)intervals.append(now-last);last=now;++paints;}return false;}
    } frames;
    const auto cleanup=qScopeGuard([&]{FirstScreenProfile::enabled=false;});
    FirstScreenProfile::reset();FirstScreenProfile::enabled=true;
    QVERIFY(!FileStartupSnapshot::encodeTabSnapshot(QVariantMap{{"probe",QStringLiteral("codec")}}).isEmpty());
    FirstScreenProfile::enabled=false;
    int directEncode=0,directCompress=0;for(const auto &sample:std::as_const(FirstScreenProfile::samples)){
        directEncode+=sample.kind==FirstScreenProfile::Kind::Encode;directCompress+=sample.kind==FirstScreenProfile::Kind::Compress;}
    QCOMPARE(directEncode,1);QCOMPARE(directCompress,1);FirstScreenProfile::reset();
    for(int mode=0;mode<3;++mode){
        browser->setMode(static_cast<FileBrowser::Mode>(mode));QTRY_VERIFY_WITH_TIMEOUT(browser->activeView()&&browser->settleRestoration(),10000);
        auto *view=browser->activeView();QVERIFY(view);QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()),1000,20000);
        auto *bar=view->verticalScrollBar();QVERIFY(bar);QTRY_VERIFY_WITH_TIMEOUT(bar->maximum()>0,10000);bar->setValue(0);QTest::qWait(100);
        const auto wheel=[&](int delta){const auto pos=view->viewport()->rect().center();QWheelEvent event(pos,view->viewport()->mapToGlobal(pos),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(view->viewport(),&event);};
        // Measure process memory in a separate pass before diagnostic samples
        // are allocated, so their buffers are not mistaken for product memory.
        ProcessStatsBackend memory;const auto baseline=memory.sample(false,true,false).value("memory").toDouble();double peak=baseline;
        for(int step=0;step<60;++step){wheel(step<30?-120:120);QTest::qWait(16);if(step%10==0)peak=qMax(peak,memory.sample(false,true,false).value("memory").toDouble());}
        QTest::qWait(500);const auto settled=memory.sample(false,true,false).value("memory").toDouble();bar->setValue(0);QTest::qWait(100);
        frames.intervals.clear();frames.last=-1;frames.paints=0;view->viewport()->installEventFilter(&frames);
        FirstScreenProfile::reset();FirstScreenProfile::enabled=true;frames.clock.start();const auto start=bar->value();int maxVisited=start,maxStoredBytes=0;
        for(int step=0;step<90;++step){wheel(step<45?-120:120);QTest::qWait(16);maxVisited=qMax(maxVisited,bar->value());maxStoredBytes=qMax(maxStoredBytes,int(tabs->stateAt(tabs->currentIndex()).tabPresentation.size()));}
        QTest::qWait(80);FirstScreenProfile::enabled=false;view->viewport()->removeEventFilter(&frames);QVERIFY(!FirstScreenProfile::overflow);
        QVERIFY2(frames.paints>5,"Actual viewport paints are required");QVERIFY2(maxVisited>start,"The view must actually scroll");
        QVariantMap groups;
        const auto name=[](FirstScreenProfile::Kind kind)->const char *{switch(kind){
            case FirstScreenProfile::Kind::Ready:return "ready";case FirstScreenProfile::Kind::Signal:return "requests";case FirstScreenProfile::Kind::Coalesced:return "coalesced";
            case FirstScreenProfile::Kind::Followup:return "followup";case FirstScreenProfile::Kind::Queue:return "queue";case FirstScreenProfile::Kind::State:return "state";
            case FirstScreenProfile::Kind::Capture:return "capture";case FirstScreenProfile::Kind::Encode:return "encode";case FirstScreenProfile::Kind::Serialize:return "serialize";case FirstScreenProfile::Kind::Compress:return "compress";}return "unknown";};
        QVariantList samples;
        for(const auto &sample:std::as_const(FirstScreenProfile::samples)){const auto key=QString::fromLatin1(name(sample.kind));auto value=groups.value(key).toMap();
            value["count"]=value.value("count").toInt()+1;value["totalNs"]=value.value("totalNs").toLongLong()+sample.ns;
            value["maxNs"]=qMax(value.value("maxNs").toLongLong(),sample.ns);value["totalCpuNs"]=value.value("totalCpuNs").toLongLong()+qMax(qint64(0),sample.cpuNs);
            value["maxBytes"]=qMax(value.value("maxBytes").toLongLong(),sample.bytes);groups.insert(key,value);
            samples.append(QVariantList{key,QVariant::fromValue(sample.epoch),sample.ns,sample.cpuNs,sample.bytes});}
        QVERIFY2(groups.value("capture").toMap().value("count").toInt()>0,"The benchmark must exercise actual queued first-screen capture");
        QVERIFY2(groups.value("ready").toMap().value("count").toInt()>0,"The browser paint source must share the test thread's profiling state");
        QVERIFY2(groups.value("queue").toMap().value("count").toInt()>0,"The queued tab owner must share the test thread's profiling state");
        QVERIFY2(groups.value("encode").toMap().value("count").toInt()>0,"The real tab owner must use the instrumented encoder");
        QVERIFY2(groups.value("compress").toMap().value("count").toInt()>0,"The benchmark must exercise actual compression");
        QVariantList intervals;for(const auto value:frames.intervals)intervals.append(value);
        const QVariantMap report{{"mode",mode},{"items",1000},{"wheelEvents",90},{"paintCount",frames.paints},{"frameIntervalsNs",intervals},
            {"profile",groups},{"samples",samples},{"maxStoredPresentationBytes",maxStoredBytes},{"profileRetainedBytes",qint64(FirstScreenProfile::samples.capacity())*qint64(sizeof(FirstScreenProfile::Sample))},
            {"memorySamplingPass",QVariantMap{{"metric","process-tree private resident MiB (sampled)"},{"baselineMiB",baseline},{"peakMiB",peak},{"settledMiB",settled}}}};
        qInfo().noquote()<<"first-screen-scroll-benchmark"<<QString::fromUtf8(QJsonDocument::fromVariant(report).toJson(QJsonDocument::Compact));
        FirstScreenProfile::reset();FirstScreenProfile::samples.squeeze();
    }
#endif
}
