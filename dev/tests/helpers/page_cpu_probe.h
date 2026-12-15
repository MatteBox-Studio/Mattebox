#pragma once
#include <ctime>

inline void measurePageCpuOnOwnedDesktop(){
    TemplateWindow window;
    window.resize(1080,680);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QElapsedTimer wall;
    wall.start();
    const auto cpuMs=[] {
#ifdef Q_OS_WIN
        FILETIME creation{}, exit{}, kernel{}, user{};
        if(!GetProcessTimes(GetCurrentProcess(),&creation,&exit,&kernel,&user))return -1.;
        const auto ticks=[](FILETIME value){return (quint64(value.dwHighDateTime)<<32)|value.dwLowDateTime;};
        return (ticks(kernel)+ticks(user))/10000.;
#else
        return double(std::clock())*1000./CLOCKS_PER_SEC;
#endif
    };
    const auto guiCpuMs=[] {
#ifdef Q_OS_WIN
        FILETIME creation{}, exit{}, kernel{}, user{};
        if(!GetThreadTimes(GetCurrentThread(),&creation,&exit,&kernel,&user))return -1.;
        const auto ticks=[](FILETIME value){return (quint64(value.dwHighDateTime)<<32)|value.dwLowDateTime;};
        return (ticks(kernel)+ticks(user))/10000.;
#elif defined(Q_OS_LINUX)
        timespec time{};
        if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&time)!=0)return -1.;
        return time.tv_sec*1000.+time.tv_nsec/1e6;
#else
        return -1.;
#endif
    };
    struct Page {const char *name;int index;};
    const Page pages[]={{"starfield",SideNavigation::ItemsPage},{"files",SideNavigation::FilesPage},
                        {"console",SideNavigation::ConsolePage},{"catalogue",SideNavigation::ComponentLibrary}};
    for(int pass=0;pass<2;++pass)for(const auto &page:pages){
        const double before=cpuMs();
        QVERIFY(before>=0.);
        const auto start=wall.nsecsElapsed();
        window.showPage(page.index);
        qInfo("page-cpu switch round=%d page=%s wall-ms=%.1f cpu-ms=%.1f",pass,page.name,
              (wall.nsecsElapsed()-start)/1e6,cpuMs()-before);
        double previous=before,peak=0.,sum=0.;
        double steadyGui=-1.,steadyProcess=-1.;
        auto previousWall=start;
        QStringList timeline;
        for(int sample=0;sample<40;++sample){
            QTest::qWait(250);
            const auto now=wall.nsecsElapsed();
            const double current=cpuMs(),ratio=100.*(current-previous)/((now-previousWall)/1e6);
            if(sample>=4){peak=qMax(peak,ratio);sum+=ratio;}
            timeline.append(QString::number(ratio,'f',1));
            if(sample==3){steadyGui=guiCpuMs();steadyProcess=current;}
            previous=current;previousWall=now;
        }
        qInfo().noquote()<<QString("page-cpu samples round=%1 page=%2 steady-peak-one-core=%3 steady-mean-one-core=%4 series=%5")
                          .arg(pass).arg(page.name).arg(peak,0,'f',1).arg(sum/36.,0,'f',1).arg(timeline.join(','));
        const double finalGui=guiCpuMs();
        if(steadyGui>=0.&&finalGui>=0.)
            qInfo("page-cpu attribution round=%d page=%s steady-process-ms=%.1f steady-gui-ms=%.1f",
                  pass,page.name,previous-steadyProcess,finalGui-steadyGui);
    }
}
