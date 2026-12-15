#pragma once
#include <QJsonDocument>

// Test-only timing of the existing transition. Values are inclusive event
// dispatch costs; nested resize/layout costs must not be added to timer costs.
inline void measureSidebarDetailed(PaintProfiler *profiler,TemplateWindow &window,FileBrowser *browser,QAction *toggle,bool night){
    auto *splitter=window.findChild<NavigationSplitter *>();QVERIFY(splitter&&browser&&toggle);
    auto *motion=splitter->findChild<QVariantAnimation *>("sidebarWidthTransition");QVERIFY(motion);
    splitter->enablePreferences();QVERIFY(motion->state()==QAbstractAnimation::Stopped);
    QMap<QString,qint64> eventNs;QMap<QString,int> eventCount;QVector<qint64> clicks,finishChains,finishDispatches,frameIntervals;
    QElapsedTimer frameClock,lastValue;QEventLoop *waiting=nullptr;bool tracking=false,finishedInTimer=false;int edges=0,marginChanges=0;QMap<QLayout *,int> margins;
    struct ObjectFrame {int resizes=0,layouts=0,paints=0,elevationTriggers=0,strengthChanges=0,viewportWidth=-1; qint64 resizeNs=0,layoutNs=0,paintNs=0,dirtyPixels=0;};
    const bool traceObjects=qEnvironmentVariableIsSet("FRAME_SIDEBAR_OBJECT_TRACE");int cycleNumber=0,paintEpoch=0;
    QMap<int,QMap<QString,ObjectFrame>> objectFrames;QHash<QObject *,qreal> elevationStrength;
    if(traceObjects)for(auto *elevation:window.findChildren<QObject *>("sharedSurfaceElevation"))if(auto *target=qobject_cast<QWidget *>(elevation->parent()))
        elevationStrength.insert(target,Surface::elevationOpacity(target)*Surface::elevationStrength(target)*Theme::surfaceShadowOpacity());
    const auto layouts=window.findChildren<QLayout *>();for(auto *layout:layouts)if(layout->property("pageEdgeGutter").isValid())margins.insert(layout,layout->contentsMargins().left());
    auto edge=QObject::connect(splitter,&NavigationSplitter::navigationEdgeChanged,&window,[&]{
        if(!tracking)return;++edges;for(auto it=margins.begin();it!=margins.end();++it){const auto left=it.key()->contentsMargins().left();if(left!=it.value()){++marginChanges;it.value()=left;}}
    });
    auto value=QObject::connect(motion,&QVariantAnimation::valueChanged,&window,[&](const QVariant &){if(tracking)lastValue.start();});
    auto finish=QObject::connect(motion,&QVariantAnimation::finished,&window,[&]{
        if(!tracking)return;if(lastValue.isValid())finishChains.append(lastValue.nsecsElapsed());finishedInTimer=true;if(waiting)waiting->quit();
    });
    const auto cleanup=qScopeGuard([&]{tracking=false;profiler->afterDispatch={};profiler->afterPaint={};QObject::disconnect(edge);QObject::disconnect(value);QObject::disconnect(finish);});
    profiler->afterDispatch=[&](QObject *object,QEvent *event,qint64 ns){
        if(!tracking)return;const auto type=event->type();
        if(type==QEvent::Timer||type==QEvent::Resize||type==QEvent::LayoutRequest){const auto kind=type==QEvent::Timer?QStringLiteral("timer"):type==QEvent::Resize?QStringLiteral("resize"):QStringLiteral("layout");
            eventNs[kind]+=ns;++eventCount[kind];if(type==QEvent::Timer&&finishedInTimer){finishDispatches.append(ns);finishedInTimer=false;}}
        if(!traceObjects)return;auto *widget=qobject_cast<QWidget *>(object);if(!widget||(&window!=widget&&!window.isAncestorOf(widget)))return;
        if(type==QEvent::Paint&&browser->activeView()&&object==browser->activeView()->viewport())++paintEpoch;
        const auto key=QString::fromLatin1(object->metaObject()->className())+':'+object->objectName()+'@'+QString::number(quintptr(object),16);
        auto &entry=objectFrames[cycleNumber*1000+paintEpoch][key];
        if(type==QEvent::Resize){++entry.resizes;entry.resizeNs+=ns;}
        else if(type==QEvent::LayoutRequest){++entry.layouts;entry.layoutNs+=ns;}
        else if(type==QEvent::Paint){++entry.paints;entry.paintNs+=ns;if(browser->activeView()&&object==browser->activeView()->viewport())entry.viewportWidth=widget->width();const auto region=static_cast<QPaintEvent *>(event)->region();for(const auto &rect:region)entry.dirtyPixels+=qint64(rect.width())*rect.height();}
        if((type==QEvent::Show||type==QEvent::Move||type==QEvent::Resize||type==QEvent::ParentChange||type==QEvent::ZOrderChange)&&
           widget->findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly)){
            ++entry.elevationTriggers;const auto strength=Surface::elevationOpacity(widget)*Surface::elevationStrength(widget)*Theme::surfaceShadowOpacity();
            if(elevationStrength.contains(widget)&&elevationStrength.value(widget)!=strength)++entry.strengthChanges;elevationStrength.insert(widget,strength);
        }
    };
    int previousWidth=-1;qint64 previousPaint=-1;
    profiler->afterPaint=[&](QObject *object){auto *view=browser->activeView();if(!tracking||!view||object!=view->viewport()||view->viewport()->width()==previousWidth)return;
        const auto now=frameClock.nsecsElapsed();if(previousPaint>=0)frameIntervals.append(now-previousPaint);previousPaint=now;previousWidth=view->viewport()->width();};
    ProcessStatsBackend cpu;cpu.sample(true,false,false);
    for(int cycle=0;cycle<6;++cycle){
        cycleNumber=cycle;paintEpoch=0;
        QEventLoop loop;QTimer deadline;deadline.setSingleShot(true);QObject::connect(&deadline,&QTimer::timeout,&loop,&QEventLoop::quit);waiting=&loop;
        previousWidth=browser->activeView()->viewport()->width();previousPaint=-1;lastValue.invalidate();frameClock.start();tracking=true;
        QElapsedTimer click;click.start();toggle->trigger();clicks.append(click.nsecsElapsed());deadline.start(5000);if(motion->state()==QAbstractAnimation::Running)loop.exec();
        tracking=false;waiting=nullptr;QVERIFY2(deadline.isActive(),"Sidebar transition did not finish");QCOMPARE(motion->state(),QAbstractAnimation::Stopped);
    }
    const auto cpuSample=cpu.sample(true,false,false).value("cpu");auto settings=RuntimePaths::settings();const auto saved=settings.value("navigation/sidebarVisible");
    settings.setValue("navigation/sidebarVisible",!saved.toBool());QElapsedTimer sync;sync.start();settings.sync();const auto syncNs=sync.nsecsElapsed();
    settings.setValue("navigation/sidebarVisible",saved);settings.sync();QVERIFY(settings.status()==QSettings::NoError);
    qInfo()<<"sidebar-detail"<<night<<"click-ns"<<clicks<<"finish-chain-ns"<<finishChains<<"finish-dispatch-ns"<<finishDispatches
           <<"events-ns"<<eventNs<<"event-count"<<eventCount<<"edge-callbacks"<<edges<<"margin-changes"<<marginChanges
           <<"viewport-frame-interval-ns"<<frameIntervals<<"standalone-settings-sync-ns"<<syncNs<<"cpu-percent"<<cpuSample;
    if(traceObjects)for(int cycle=0;cycle<6;++cycle){
        QMap<QString,QVariantList> objects;
        for(auto frame=objectFrames.lowerBound(cycle*1000);frame!=objectFrames.cend()&&frame.key()<(cycle+1)*1000;++frame)
            for(auto item=frame->cbegin();item!=frame->cend();++item){const auto &v=item.value();
                objects[item.key()].append(QVariantMap{{"epoch",frame.key()%1000},{"resizeCount",v.resizes},{"resizeNs",v.resizeNs},
                    {"layoutCount",v.layouts},{"layoutNs",v.layoutNs},{"paintCount",v.paints},{"paintNs",v.paintNs},
                    {"dirtyLogicalPixels",v.dirtyPixels},{"viewportWidth",v.viewportWidth},{"elevationTriggers",v.elevationTriggers},{"strengthChanges",v.strengthChanges}});
            }
        for(auto item=objects.cbegin();item!=objects.cend();++item){const QVariantMap record{{"night",night},{"cycle",cycle},{"object",item.key()},{"epochs",item.value()}};
            qInfo().noquote()<<"sidebar-cycle-object"<<QString::fromUtf8(QJsonDocument::fromVariant(record).toJson(QJsonDocument::Compact));}
    }
}
