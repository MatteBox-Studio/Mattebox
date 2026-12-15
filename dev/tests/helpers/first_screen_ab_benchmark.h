#pragma once

#include "runtime/first_screen_profile.h"
#ifdef FRAME_FIRST_SCREEN_PROFILE
#include "runtime/background_process.h"
#include <QJsonDocument>
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <psapi.h>
#else
#include <unistd.h>
#endif

// OS resident pages, including only CRF's registered product helpers. This is
// sampled in a separate pass; it never runs inside the frame timing pass.
inline qint64 firstScreenProcessRss(qint64 pid){
#ifdef Q_OS_WIN
    const auto process=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,FALSE,DWORD(pid));
    if(!process)return -1;PROCESS_MEMORY_COUNTERS counters{};counters.cb=sizeof(counters);
    const bool ok=GetProcessMemoryInfo(process,&counters,sizeof(counters));CloseHandle(process);
    return ok?qint64(counters.WorkingSetSize):-1;
#elif defined(Q_OS_LINUX)
    QFile file(QStringLiteral("/proc/%1/statm").arg(pid));if(!file.open(QIODevice::ReadOnly))return -1;
    const auto fields=file.readAll().simplified().split(' ');bool ok=false;
    const auto pages=fields.size()>1?fields.at(1).toLongLong(&ok):-1;
    return ok?pages*qint64(sysconf(_SC_PAGESIZE)):-1;
#else
    Q_UNUSED(pid);return -1;
#endif
}
inline qint64 firstScreenTreeRss(){
    auto total=firstScreenProcessRss(QCoreApplication::applicationPid());if(total<0)return -1;
    for(const auto pid:BackgroundProcess::productHelperProcessIds()){
        const auto value=firstScreenProcessRss(pid);if(value<0)return -1;total+=value;
    }return total;
}
#endif

inline void runFirstScreenScrollAbBenchmark(){
#ifndef FRAME_FIRST_SCREEN_PROFILE
    QSKIP("Explicit first-screen diagnostic build required");
#else
    QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
    for(int i=0;i<1000;++i){QFile file(root.filePath(QString("Target/item-%1.txt").arg(i,4,10,QChar('0'))));QVERIFY(file.open(QIODevice::WriteOnly));file.write("sample");}
    TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);const auto directory=root.filePath("Target");QVERIFY(browser->navigate(directory));
    QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(directory),20000);
    auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(root.filePath("Other")));
    QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,10000);tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,10000);
    QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(directory),10000);
    QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),20000);
    const auto cleanup=qScopeGuard([]{FirstScreenProfile::enabled=false;FirstScreenProfile::abCounting=false;FirstScreenProfile::suppressActiveCapture=false;});
    FirstScreenProfile::enabled=false;FirstScreenProfile::reset();FirstScreenProfile::samples.squeeze();
    class Frames final:public QObject {
    public:QElapsedTimer clock;QVector<qint64> intervals;qint64 last=-1;int paints=0;
        bool eventFilter(QObject *,QEvent *e)override{if(e->type()==QEvent::Paint){const auto now=clock.nsecsElapsed();if(last>=0)intervals.append(now-last);last=now;++paints;}return false;}
    } frames;frames.intervals.reserve(512);
    const auto count=[](FirstScreenProfile::Kind kind){return FirstScreenProfile::abCounts[static_cast<int>(kind)];};
    for(int mode=0;mode<3;++mode){
        browser->setMode(static_cast<FileBrowser::Mode>(mode));QTRY_VERIFY_WITH_TIMEOUT(browser->activeView()&&browser->settleRestoration(),10000);
        auto *view=browser->activeView();QVERIFY(view);QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()),1000,20000);
        auto *bar=view->verticalScrollBar();QVERIFY(bar);QTRY_VERIFY_WITH_TIMEOUT(bar->maximum()>0,10000);
        const auto wheel=[&](int delta){const auto pos=view->viewport()->rect().center();QWheelEvent event(pos,view->viewport()->mapToGlobal(pos),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(view->viewport(),&event);};
        // ABBA reverses order across rounds without changing directory, view or gesture.
        for(int round=0;round<4;++round){
            const bool capture=round==0||round==3;
            FirstScreenProfile::suppressActiveCapture=false;bar->setValue(0);QTest::qWait(200);
            frames.intervals.clear();frames.last=-1;frames.paints=0;view->viewport()->installEventFilter(&frames);
            FirstScreenProfile::resetAb();FirstScreenProfile::suppressActiveCapture=!capture;FirstScreenProfile::abCounting=true;
            frames.clock.start();const auto cpuStart=FirstScreenProfile::threadCpuNs();const auto start=bar->value();int maxVisited=start;
            for(int step=0;step<90;++step){wheel(step<45?-120:120);QTest::qWait(16);maxVisited=qMax(maxVisited,bar->value());}
            QTest::qWait(80);const auto elapsed=frames.clock.nsecsElapsed(),cpuEnd=FirstScreenProfile::threadCpuNs();
            FirstScreenProfile::abCounting=false;view->viewport()->removeEventFilter(&frames);
            QVERIFY2(frames.paints>5&&maxVisited>start,"Actual viewport paints and scroll are required");
            QVERIFY2(count(FirstScreenProfile::Kind::Ready)>0,"Browser and benchmark must share diagnostic state");
            if(capture){QVERIFY(count(FirstScreenProfile::Kind::Capture)>0);QVERIFY(count(FirstScreenProfile::Kind::Encode)>0);}
            else {QVERIFY(count(FirstScreenProfile::Kind::Suppressed)>0);QCOMPARE(count(FirstScreenProfile::Kind::Capture),quint64(0));}
            const auto captures=count(FirstScreenProfile::Kind::Capture),encodes=count(FirstScreenProfile::Kind::Encode),suppressed=count(FirstScreenProfile::Kind::Suppressed);
            auto intervals=frames.intervals;std::sort(intervals.begin(),intervals.end());QVERIFY(!intervals.isEmpty());
            const auto p95=intervals.at((intervals.size()*95+99)/100-1),maximum=intervals.last();
            // A separate replay measures sampled process-tree RSS without perturbing timing.
            FirstScreenProfile::suppressActiveCapture=false;bar->setValue(0);QTest::qWait(200);
            FirstScreenProfile::suppressActiveCapture=!capture;const auto baseline=firstScreenTreeRss();auto peak=baseline;
            for(int step=0;step<90;++step){wheel(step<45?-120:120);QTest::qWait(16);if(step%10==0){const auto rss=firstScreenTreeRss();if(rss<0)peak=-1;else if(peak>=0)peak=qMax(peak,rss);}}
            QTest::qWait(200);const auto settled=firstScreenTreeRss();
            const QVariantMap report{{"mode",mode},{"round",round},{"captureEnabled",capture},{"items",1000},{"wheelEvents",90},
                {"paints",frames.paints},{"frameP95Ns",p95},{"frameMaxNs",maximum},{"wallNs",elapsed},
                {"guiCpuNs",cpuStart>=0&&cpuEnd>=0?cpuEnd-cpuStart:-1},{"captures",QVariant::fromValue(captures)},
                {"encodes",QVariant::fromValue(encodes)},{"suppressed",QVariant::fromValue(suppressed)},
                {"rssMetric","sampled sum of main and registered CRF helper resident bytes; shared pages can be counted twice"},
                {"rssBaselineBytes",baseline},{"rssPeakSampleBytes",peak},{"rssSettledBytes",settled}};
            qInfo().noquote()<<"first-screen-scroll-ab"<<QString::fromUtf8(QJsonDocument::fromVariant(report).toJson(QJsonDocument::Compact));
        }
    }
#endif
}
