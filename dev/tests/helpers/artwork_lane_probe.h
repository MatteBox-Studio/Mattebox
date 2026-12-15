inline void SystemFileIconsTests::independentArtworkLanesRemainResponsive(){
    QTemporaryDir root,files;QVERIFY(root.isValid()&&files.isValid());
    const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();RuntimePaths::initialize(previous,false);});
    QVERIFY(RuntimePaths::initialize(root.path(),false));auto *icons=SystemFileIcons::instance();
    bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
    QTRY_COMPARE_WITH_TIMEOUT(icons->m_cacheWorkers->activeThreadCount(),0,15000);
    const auto path=files.filePath("cached.exe");const auto kind="application:"+LocalFiles::pathIdentity(path);
    const auto key=kind+'|'+QIcon::themeName();const auto stamp=QCryptographicHash::hash(QByteArray("CRF.SystemArtwork.v3|")+QSysInfo::kernelVersion().toUtf8()+'|'+QT_VERSION_STR+'|'+QIcon::themeName().toUtf8(),QCryptographicHash::Sha256);
    const auto digest=QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256);
    QImage expected(64,64,QImage::Format_ARGB32_Premultiplied);expected.fill(QColor(63,17,241));bool saved=false;
    QThreadPool writer;writer.start([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,digest,stamp,expected,64,{{"cacheKey",key},{"kind",kind},{"contentStamp",111}});});
    QVERIFY(writer.waitForDone(15000));QVERIFY(saved);
    QSemaphore entered,resume;bool held=false;const auto release=qScopeGuard([&]{if(held)resume.release();icons->m_workers->waitForDone(15000);icons->m_cacheWorkers->waitForDone(15000);});
    icons->m_workers->start([&]{entered.release();resume.acquire();});held=true;QVERIFY(entered.tryAcquire(1,10000));
    icons->request(path,false,64,true,111);QTRY_COMPARE_WITH_TIMEOUT(icons->request(path,false,64,false,111),expected,15000);
    resume.release();held=false;QVERIFY(icons->m_workers->waitForDone(15000));
    icons->m_cacheWorkers->start([&]{entered.release();resume.acquire();});held=true;QVERIFY(entered.tryAcquire(1,10000));
    const auto uncached=files.filePath("uncached.unique_lane_probe");const auto submitted=icons->submittedJobs();icons->request(uncached,false,64,true,123);
    QTRY_VERIFY_WITH_TIMEOUT(icons->submittedJobs()>submitted,5000);
    QVERIFY(icons->m_artworkFlightCount>0);QTRY_COMPARE_WITH_TIMEOUT(icons->m_artworkFlightCount,0,15000);
    resume.release();held=false;
}
inline void SystemFileIconsTests::saturatedArtworkAdmissionIsRetryableAndNeverSignalsReady(){
    QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();RuntimePaths::initialize(previous,false);});
    SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));auto *icons=SystemFileIcons::instance();
    bool warmed=false;icons->whenCacheReady(this,[&]{warmed=true;});QTRY_VERIFY_WITH_TIMEOUT(warmed,15000);
    QSemaphore entered,resume;bool held=true;icons->m_cacheWorkers->start([&]{entered.release();resume.acquire();});
    const auto release=qScopeGuard([&]{if(held)resume.release();icons->m_cacheWorkers->waitForDone(15000);});QVERIFY(entered.tryAcquire(1,10000));
    QObject owner;QVariantList first,second,third;
    for(int i=0;i<129;++i){const QVariantMap item{{"path",root.filePath(QString("item-%1.exe").arg(i))},{"side",64},{"modified",1}};
        if(i<64)first.append(item);else if(i<128)second.append(item);else third.append(item);}
    bool firstReady=false,secondReady=false,thirdReady=false;
    QVERIFY(icons->preparePresentation(first,&owner,[]{return true;},[&]{firstReady=true;},true));
    QVERIFY(icons->preparePresentation(second,&owner,[]{return true;},[&]{secondReady=true;},true));
    QCOMPARE(icons->m_artworkFlightCount,128);
    QVERIFY(!icons->preparePresentation(third,&owner,[]{return true;},[&]{thirdReady=true;},true));
    QVERIFY(!thirdReady);QCOMPARE(icons->m_artworkFlightCount,128);
    resume.release();held=false;QTRY_VERIFY_WITH_TIMEOUT(firstReady&&secondReady,15000);
    QVERIFY(icons->preparePresentation(third,&owner,[]{return true;},[&]{thirdReady=true;},true));
    QTRY_VERIFY_WITH_TIMEOUT(thirdReady,15000);
}
inline void SystemFileIconsTests::batchOwnerSurvivesOtherViewRetirement(){
    QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();RuntimePaths::initialize(previous,false);});
    SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));auto *icons=SystemFileIcons::instance();
    bool warmed=false;icons->whenCacheReady(this,[&]{warmed=true;});QTRY_VERIFY_WITH_TIMEOUT(warmed,15000);
    QSemaphore entered,resume;bool held=true;icons->m_cacheWorkers->start([&]{entered.release();resume.acquire();});
    const auto release=qScopeGuard([&]{if(held)resume.release();icons->m_cacheWorkers->waitForDone(15000);});QVERIFY(entered.tryAcquire(1,10000));
    QObject batchOwner,firstView,secondView;const auto path=root.filePath("shared.exe");const auto key="application:"+LocalFiles::pathIdentity(path)+'|'+QIcon::themeName();
    const QVariantMap item{{"path",path},{"side",64},{"modified",1}};bool ready=false;
    QVERIFY(icons->preparePresentation({item},&batchOwner,[]{return true;},[&]{ready=true;},true));
    QVERIFY(icons->m_artworkFlights.contains(key));const auto flight=icons->m_artworkFlights.value(key).first();QVERIFY(flight->owners.contains(&batchOwner));
    icons->request(path,false,64,true,1,&firstView);icons->request(path,false,64,true,1,&secondView);
    icons->setVisibleWanted(&firstView,{item});icons->setVisibleWanted(&secondView,{item});
    icons->setVisibleWanted(&firstView,{});icons->setVisibleWanted(&secondView,{});QVERIFY(!flight->canceled.load());
    resume.release();held=false;QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
}
inline void SystemFileIconsTests::visibleWorkBeyondPrefetchSliceIsNotCancelled(){
    QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();RuntimePaths::initialize(previous,false);});
    SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));auto *icons=SystemFileIcons::instance();
    bool warmed=false;icons->whenCacheReady(this,[&]{warmed=true;});QTRY_VERIFY_WITH_TIMEOUT(warmed,15000);
    QSemaphore entered,resume;bool held=true;for(auto *pool:{icons->m_workers,icons->m_cacheWorkers})pool->start([&]{entered.release();resume.acquire();});
    const auto release=qScopeGuard([&]{if(held)resume.release(2);icons->m_workers->waitForDone(15000);icons->m_cacheWorkers->waitForDone(15000);});QVERIFY(entered.tryAcquire(2,10000));
    QObject view;QVariantList wanted;for(int i=0;i<65;++i)wanted.append(QVariantMap{{"path",root.filePath(QString("item-%1.exe").arg(i))},{"folder",false},{"side",64},{"modified",1}});
    const auto last=wanted.last().toMap().value("path").toString();const auto key="application:"+LocalFiles::pathIdentity(last)+'|'+QIcon::themeName();
    icons->request(last,false,64,true,1,&view);QVERIFY(icons->m_artworkFlights.contains(key));const auto flight=icons->m_artworkFlights.value(key).first();
    icons->setVisibleWanted(&view,wanted);QVERIFY(!flight->canceled.load());QVERIFY(flight->owners.contains(&view));
    auto replacement=wanted.last().toMap();replacement.insert("modified",2);wanted.last()=replacement;
    icons->setVisibleWanted(&view,wanted);QVERIFY(flight->canceled.load());
    icons->setVisibleWanted(&view,{});resume.release(2);held=false;
}
