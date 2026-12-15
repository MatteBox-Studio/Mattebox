#include "helpers/widget_test_entry.h"
#include "helpers/workspace_allocation_evidence.h"
#include "helpers/thumbnail_memory_evidence.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/controls/title_tab_bar.h"
#include "runtime/runtime_paths.h"
#include "runtime/performance_policy.h"
#include "runtime/native_lifecycle_backend.h"
#include "runtime/process_stats_backend.h"
#include "runtime/file_thumbnail_cache.h"
#include "runtime/update/update_controller.h"
#include "runtime/browser_hints.h"
#include "runtime/file_manager_channel.h"
#include "runtime/file_types.h"
#include "runtime/mime_classification_service.h"
#include "runtime/runtime_log.h"
#include "runtime/imported/crash_diagnostics.h"
#include "ui/windows/template_window.h"
#include "ui/windows/child_window_host.h"
#include "windowing/native_shadow_bitmap.h"
#include "windowing/window_services.h"
#include "windowing/title_bar.h"
#include "ui/controls/title_status.h"
#include "ui/controls/text_input.h"
#include "ui/controls/path_bar.h"
#include "ui/controls/file_tiles.h"
#include "ui/controls/tile_thumbnails.h"
#include "ui/controls/file_table.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/option_select.h"
#include "ui/controls/scale_slider.h"
#include "ui/controls/check_box.h"
#include "runtime/file_operations.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/side_navigation.h"
#include "ui/pages/files_page.h"
#include "ui/pages/component_library_page.h"
#include "ui/pages/layout_settings_page.h"
#include "ui/models/local_files.h"
#include "ui/models/local_file_snapshot.h"
#include "ui/models/system_file_icons.h"
#include "ui/models/file_model.h"
#include "ui/models/file_hierarchy.h"
#include "ui/delegates/file_delegate.h"
#include "ui/theme/pixel_paint.h"
#include "ui/theme/raster_icons.h"
#include "ui/theme/icons.h"
#include <QBuffer>
#include "ui/theme/theme_appearance.h"
#include <QAbstractItemView>
#include <QAbstractButton>
#include <QApplication>
#include <QAccessible>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListView>
#include <QMimeDatabase>
#include <QPixmapCache>
#include <QFontInfo>
#include <QPainter>
#include <QSaveFile>
#include <QScrollBar>
#include <QtMath>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTreeView>
#include <QVBoxLayout>
#include <QSemaphore>
#include <QSslSocket>
#include <QProcess>
#include <QTcpServer>
#include <QRawFont>
#include <QtGui/private/qrawfont_p.h>
#include <QtGui/private/qfontengine_p.h>
#include <atomic>
#include <thread>
#include <vector>
#include "ui/controls/entry_slide.h"
#include <QtTest>

class WorkspaceMemoryTests final:public QObject {
    Q_OBJECT
    QTemporaryDir m_root,m_files;
    QJsonArray m_samples;
    ProcessStatsBackend m_stats;
    void record(const QString &stage,int cycle=-1){
        auto values=m_stats.sample(false,true,false).value("memoryDetails").toMap();
        values.insert("stage",stage);values.insert("cycle",cycle);
        values.insert("widgetCount",QApplication::allWidgets().size());
        values.insert("thumbnailBytes",FileThumbnailCache::memoryBytes());
        values.insert("systemIconBytes",SystemFileIcons::instance()->cachedBytes());
        values.insert("materialRasterBytes",PixelPaint::materialCacheBytes());
        values.insert("uiGlyphBytes",RasterIcons::memoryBytes());
        values.insert("sharedArtworkBytes",RasterIcons::sharedImageBytes());
        values.insert("shadowCpuBytes",NativeShadowBitmap::liveBytes());
        values.insert("thumbnailSourceRasterBytes",MappedRaster::liveBytes(MappedRaster::Domain::ThumbnailSource));
        values.insert("pageRevealRasterBytes",MappedRaster::liveBytes(MappedRaster::Domain::PageReveal));
        values.insert("imagePreviewRasterBytes",MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview));
        values.insert("fieldScratchBytes",Theme::fieldRasterScratchBytes());
        qint64 fieldBytes=0;QSet<qint64> fieldKeys;
        const auto field=[&](const QImage &image){if(!image.isNull()&&!fieldKeys.contains(image.cacheKey())){
            fieldKeys.insert(image.cacheKey());fieldBytes+=image.sizeInBytes();}};
        auto *appearance=ThemeAppearance::instance();
        field(appearance->preciseBackground());field(appearance->preciseBackground(true));
        field(appearance->preciseSurface());field(appearance->preciseSurface(true));
        field(Theme::backgroundField.textureImage());field(Theme::surfaceField.textureImage());field(Theme::surfaceHorizontalField.textureImage());
        values.insert("sharedFieldSourceBytes",fieldBytes);
        values.insert("qtPixmapLimitKiB",QPixmapCache::cacheLimit());
        values.insert("accessibilityActive",QAccessible::isActive());
        if(qEnvironmentVariableIsSet("FRAME_MEMORY_ATTRIBUTION")&&
           (cycle<0||(stage=="pages"&&(cycle==0||cycle==11))||(cycle==0&&stage.startsWith("library_group_"))))
            values.insert("allocationEvidence",workspaceAllocationEvidence());
        m_samples.append(QJsonObject::fromVariantMap(values));
        qInfo().noquote()<<QJsonDocument(QJsonObject::fromVariantMap(values)).toJson(QJsonDocument::Compact);
    }
    static FileBrowser *browser(TemplateWindow &window){auto *page=window.findChild<FilesPage *>();return page?page->browser():nullptr;}
private slots:
  void windowsSystemTlsBackendRemainsAvailable(){
#ifndef Q_OS_WIN
    QSKIP("Windows TLS backend diagnostic");
#else
    if(!QFileInfo::exists(QDir(QCoreApplication::applicationDirPath()).filePath("tls/qschannelbackend.dll"))&&
       !qEnvironmentVariableIsSet("FRAME_REQUIRE_LOCAL_SCHANNEL"))QSKIP("Local Schannel plugin not deployed");
    QVERIFY(QSslSocket::availableBackends().contains(QStringLiteral("schannel")));
    QVERIFY(QSslSocket::setActiveBackend(QStringLiteral("schannel")));
    QVERIFY(QSslSocket::supportsSsl());
#endif
  }
  void windowsSystemTlsLoopbackHandshake(){
#ifndef Q_OS_WIN
    QSKIP("Windows TLS backend diagnostic");
#else
    const auto python=qEnvironmentVariable("FRAME_TLS_PYTHON");const auto cert=qEnvironmentVariable("FRAME_TLS_CERT");
    const auto key=qEnvironmentVariable("FRAME_TLS_KEY");
    if(python.isEmpty()||cert.isEmpty()||key.isEmpty())QSKIP("Explicit loopback TLS fixture required");
    QVERIFY(QSslSocket::setActiveBackend(QStringLiteral("schannel")));
    QProcess server;server.start(python,{"-u",QStringLiteral(FRAME_TLS_SERVER_FIXTURE),cert,key});
    QVERIFY(server.waitForStarted(10000));QVERIFY(server.waitForReadyRead(10000));
    bool valid=false;const auto port=server.readLine().trimmed().toUShort(&valid);QVERIFY(valid&&port);
    QSslSocket socket;socket.setPeerVerifyMode(QSslSocket::VerifyNone);
    socket.connectToHostEncrypted(QStringLiteral("127.0.0.1"),port);
    QVERIFY2(socket.waitForEncrypted(10000),qPrintable(socket.errorString()));
    QCOMPARE(socket.write("ping",4),qint64(4));QVERIFY(socket.waitForBytesWritten(10000));
    QVERIFY(socket.waitForReadyRead(10000));QCOMPARE(socket.readAll(),QByteArray("pong"));
    socket.disconnectFromHost();QVERIFY(server.waitForFinished(10000));QCOMPARE(server.exitCode(),0);
#endif
  }
  void directWriteKerningFirstDemandIsThreadSafe(){
#ifndef Q_OS_WIN
    QSKIP("DirectWrite diagnostic");
#else
    QFont font=Theme::font(37,QFont::DemiBold);font.setStyleStrategy(QFont::NoFontMerging);
    const auto raw=QRawFont::fromFont(font);QVERIFY(raw.isValid());auto *engine=QRawFontPrivate::get(raw)->fontEngine;
    QVERIFY(engine);QCOMPARE(engine->type(),QFontEngine::DirectWrite);
    if(qEnvironmentVariableIsSet("FRAME_EXPECT_LAZY_QTGUI"))QCOMPARE(engine->kerning_pairs.size(),0);
    const auto input=raw.glyphIndexesForString("AVATAR To Wa");QVERIFY(input.size()>2);
    QVector<glyph_t> glyphs;for(auto value:input)glyphs.append(value);
    std::atomic<bool> okay{true};std::vector<std::thread> threads;
    for(int worker=0;worker<8;++worker)threads.emplace_back([&]{for(int pass=0;pass<100;++pass){
      QVector<QFixed> advances(glyphs.size());QGlyphLayout layout;layout.glyphs=glyphs.data();layout.advances=advances.data();layout.numGlyphs=glyphs.size();
      engine->doKerning(&layout,{});if(pass==0){bool nonzero=false;for(auto value:advances)nonzero|=value.value()!=0;if(!nonzero)okay.store(false);}
    }});
    for(auto &thread:threads)thread.join();QVERIFY(okay.load());QVERIFY(!engine->kerning_pairs.isEmpty());
#endif
  }
  void linuxFreeTypeKerningLoadsOnDemand(){
#ifndef Q_OS_LINUX
    QSKIP("Linux FreeType diagnostic");
#else
    QFont font(QStringLiteral("DejaVu Sans"));font.setPixelSize(37);font.setStyleStrategy(QFont::NoFontMerging);
    const auto raw=QRawFont::fromFont(font);QVERIFY(raw.isValid());auto *engine=QRawFontPrivate::get(raw)->fontEngine;
    QVERIFY(engine);QCOMPARE(engine->type(),QFontEngine::Freetype);QCOMPARE(engine->kerning_pairs.size(),0);
    const auto values=raw.glyphIndexesForString("AVATAR To Wa");QVERIFY(values.size()>2);
    QVector<glyph_t> glyphs;for(auto value:values)glyphs.append(value);
    QVector<QFixed> advances(glyphs.size());QGlyphLayout layout;layout.glyphs=glyphs.data();layout.advances=advances.data();layout.numGlyphs=glyphs.size();
    engine->doKerning(&layout,{});QVERIFY(!engine->kerning_pairs.isEmpty());
#endif
  }
  void liveFontPixelsSurviveCacheMaintenance(){
    const auto paint=[](const QFont &font){
      QImage image(900,120,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::white);
      QPainter painter(&image);painter.setFont(font);painter.setPen(Qt::black);
      painter.drawText(image.rect(),Qt::AlignLeft|Qt::AlignVCenter,QString::fromUtf16(u"AVATAR fi \u6587\u4ef6\u8def\u5f84 \u0627\u0644\u0639\u0631\u0628\u064a\u0629"));
      return image;
    };
    QFont live=Theme::font(19,QFont::DemiBold);const auto before=paint(live);
    QList<QFont> retained;for(int size=8;size<80;++size){QFont font=Theme::font(size);paint(font);if(size%11==0)retained.append(font);}
    auto *cache=QFontCache::instance();QTimerEvent maintenance(0);QCoreApplication::sendEvent(cache,&maintenance);
    QCOMPARE(paint(live),before);for(const auto &font:retained)QVERIFY(!paint(font).isNull());
  }
  void scaleChurnAttribution(){
    if(!qEnvironmentVariableIsSet("FRAME_SCALE_MEMORY_EVIDENCE"))QSKIP("Explicit scale attribution only");
    const int original=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(original);});
    qputenv("FRAME_MEMORY_ATTRIBUTION","1");qputenv("FRAME_DIAG_HEAP_SUMMARY","1");
    TemplateWindow host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));host.showPage(SideNavigation::LayoutPage);
    QCoreApplication::processEvents();record("scale_cold");
    for(int cycle=0;cycle<3;++cycle){for(int value=85;value<=200;value+=5){Theme::setScalePercent(value);QCoreApplication::processEvents();}for(int value=200;value>=85;value-=5){Theme::setScalePercent(value);QCoreApplication::processEvents();}record("scale_cycle",cycle);}
    Theme::setScalePercent(original);QTest::qWait(1000);record("scale_idle_1s");QTest::qWait(30000);record("scale_idle_31s");
    if(qEnvironmentVariableIsSet("FRAME_SCALE_CACHE_ABLATION")){
      QPixmapCache::clear();record("scale_diagnostic_pixmap_clear");
      QFontCache::instance()->clear();record("scale_diagnostic_font_clear");
    }
  }
  void entrySlidesRetireAcrossMixedWindows(){
    record("entry_slide_cold");QList<QWidget *> hosts;const auto cleanup=qScopeGuard([&]{qDeleteAll(hosts);});
    {
      QWidget single;single.resize(600,400);QWidget panel(&single);panel.setGeometry(single.rect());QWidget content(&panel);content.setGeometry(panel.rect());
      single.show();QVERIFY(QTest::qWaitForWindowExposed(&single));
      for(int cycle=0;cycle<3;++cycle){
        {const auto frame=EntrySlide::capture(&content);QVERIFY(!frame.isNull());EntrySlide::start(&panel,&content,frame,content.mapTo(&single,QPoint()),panel.pos(),true,{});QTRY_VERIFY(!single.findChild<QWidget *>("sharedEntrySlide"));}
        record("entry_slide_single_settled",cycle);
      }
      single.hide();single.show();QVERIFY(QTest::qWaitForWindowExposed(&single));record("entry_slide_reentry");
    }
    for(const QSize size:{QSize(600,400),QSize(900,550)}){
      auto *host=new QWidget;host->resize(size);auto *panel=new QWidget(host);panel->setGeometry(host->rect());auto *content=new QWidget(panel);content->setGeometry(panel->rect());
      host->show();QVERIFY(QTest::qWaitForWindowExposed(host));hosts.append(host);
      const auto previous=EntrySlide::capture(content);QVERIFY(!previous.isNull());EntrySlide::start(panel,content,previous,content->mapTo(host,QPoint()),panel->pos(),true,{});
    }
    QCoreApplication::processEvents();record("entry_slide_active");
    for(auto *host:hosts){QVERIFY(host->findChild<QWidget *>("sharedEntrySlide"));host->hide();}
    for(auto *host:hosts)QTRY_VERIFY(!host->findChild<QWidget *>("sharedEntrySlide"));record("entry_slide_cancelled");
    qDeleteAll(hosts);hosts.clear();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);record("entry_slide_exit");
  }
  void realHomeImageTilesReleaseCachesAcrossPageCycles(){
    QTemporaryDir files;QImage image(320,160,QImage::Format_RGB32);image.fill(QColor(210,40,90));
    for(int i=0;i<120;++i)QVERIFY(image.save(files.filePath(QString::number(i)+".jpg"),"JPEG"));
    TemplateWindow host;host.resize(1100,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
    ThumbnailMemoryEvidence memory;QJsonArray samples;ProcessStatsBackend stats;int stableObjects=0;
    memory.mark("host_before",-1);
    for(int cycle=0;cycle<5;++cycle){
      memory.mark("enter_image_tiles",cycle);
      auto *browser=host.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));
      browser->setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(browser->settleRestoration());auto *view=dynamic_cast<FileTiles *>(browser->activeView());QVERIFY(view);
      QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),120);
      auto *cache=view->findChild<TileThumbnails *>();QVERIFY(cache);QPointer<TileThumbnails> retired(cache);
      view->verticalScrollBar()->setValue(cycle*view->viewport()->height());view->viewport()->update();
      const int physicalSide=qCeil(FileDelegate::tileMetrics(view->property("fileZoom").toInt()).artwork*view->devicePixelRatioF());
      const auto visibleImagesReady=[view,physicalSide]{
        for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){
          const auto index=view->model()->index(row,view->modelColumn(),view->rootIndex());
          if(view->visualRect(index).intersects(view->viewport()->rect())&&view->thumbnail(index,physicalSide).isNull())return false;
        }
        return true;
      };
      QTRY_VERIFY(visibleImagesReady());QTRY_COMPARE(cache->runningJobs(),0);
      QVERIFY(cache->cachedBytes()<=TileThumbnails::ByteLimit);
      memory.mark("host_images_ready",cycle);
      const auto count=host.findChildren<QObject *>().size();
      if(!cycle)stableObjects=count;else QVERIFY(count<=stableObjects+20);
      auto sample=stats.sample(false,true,false);sample.insert("cycle",cycle);sample.insert("objects",count);
      sample.insert("cacheBytes",cache->cachedBytes());samples.append(QJsonObject::fromVariantMap(sample));
      if(!cycle)QVERIFY(host.grab().save(QCoreApplication::applicationDirPath()+"/host-image-tiles.png"));
      host.showPage(2);QVERIFY(retired.isNull());QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);
      memory.mark("host_page_retired",cycle);host.showPage(0);
    }
    QFile result(QCoreApplication::applicationDirPath()+"/host-image-tiles-memory.json");QVERIFY(result.open(QIODevice::WriteOnly));
    result.write(QJsonDocument(samples).toJson());
    QVERIFY(memory.write(QCoreApplication::applicationDirPath()+"/host-image-tiles-lifecycle.json"));
  }

    void treeSizeHintUsesNormalZoomBeforeInitialization(){
        QWidget view;view.setProperty("fileViewKind","tree");
        QStyleOptionViewItem option;option.widget=&view;
        FileDelegate delegate;
        const auto tinyFontCount=[] {
            int count=0;
            for(const auto &entry:QFontCache::instance()->engineCache)
                if(entry.data&&entry.data->fontDef.pixelSize==1)++count;
            return count;
        };
        const int tinyBefore=tinyFontCount();
        const QSize before=delegate.sizeHint(option,{});
        QCOMPARE(tinyFontCount(),tinyBefore);
        view.setProperty("fileZoom",100);
        QCOMPARE(before,delegate.sizeHint(option,{}));
        view.setProperty("fileZoom",160);
        QVERIFY(delegate.sizeHint(option,{}).height()>before.height());
    }
    void diagnosticTileMimePrewarm(){
        const auto directory=qEnvironmentVariable("FRAME_MIME_PROBE_ROOT");
        const auto output=qEnvironmentVariable("FRAME_MIME_PROBE_OUTPUT");
        const auto variant=qEnvironmentVariable("FRAME_MIME_PROBE_VARIANT");
        if(directory.isEmpty()||output.isEmpty()||(variant!="warm"&&variant!="after"))
            QSKIP("Explicit directory, output and warm/after variant required");
        QVERIFY(QFileInfo(directory).isDir());m_samples={};qputenv("FRAME_DIAG_HEAP_SUMMARY","1");
        const auto checkpoint=[&](const QString &stage){
            record(stage);auto row=m_samples.last().toObject();
            row.insert("epochMs",QDateTime::currentMSecsSinceEpoch());m_samples.replace(m_samples.size()-1,row);
        };
        UpdateProtocol::UpdateController updates({});TemplateWindow host(nullptr,nullptr,&updates);
        host.resize(990,704);host.restoreNavigation();host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QTRY_VERIFY(browser(host));QTRY_VERIFY(browser(host)->settleRestoration());
        QVERIFY(browser(host)->navigate(directory));QTRY_VERIFY(browser(host)->settleRestoration());
        browser(host)->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser(host)->settleRestoration());
        QTest::qWait(1000);checkpoint("tree_before_probe");
        int firstCount=-1,repeatCount=-1;
        const auto probe=[&]{
            const QMimeDatabase database;
            return database.mimeTypesForFileName(QStringLiteral("crf-mime-diagnostic.unknown-probe-suffix")).size();
        };
        if(variant=="warm"){
            firstCount=probe();checkpoint("mime_first");repeatCount=probe();checkpoint("mime_repeat");
        }
        browser(host)->setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(browser(host)->settleRestoration());
        QTest::qWait(1000);checkpoint("tiles");
        browser(host)->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser(host)->settleRestoration());
        QTest::qWait(1000);checkpoint("tree_return");
        if(variant=="after"){
            firstCount=probe();checkpoint("mime_first");repeatCount=probe();checkpoint("mime_repeat");
        }
        QSaveFile file(output);QVERIFY(file.open(QIODevice::WriteOnly));
        const QJsonObject report{{"diagnosticOnly",true},{"variant",variant},{"directory",QDir(directory).absolutePath()},
            {"mimeStateBeforeFirstProbe","unknown"},{"firstMimeCount",firstCount},{"repeatMimeCount",repeatCount},
            {"samples",m_samples}};
        const auto json=QJsonDocument(report).toJson();QCOMPARE(file.write(json),json.size());QVERIFY(file.commit());
    }
    void mediaStagingHandlesMoreThanOneBatchAndRejectsStaleRows(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;
            void requestDirectory(const QString &path)override{markDirectoryPending(path);}
        };
        QTemporaryDir files;Cache cache;cache.setRootPath(files.path());QVariantList entries;
        for(int i=0;i<4101;++i)entries.append(QVariantMap{{"name",QString("entry-%1").arg(i)},{"folder",false}});
        QVERIFY(cache.applyDirectory(files.path(),{{"ok",true},{"entries",entries}}));
        auto revision=cache.mediaRevision();const auto parent=cache.index(files.path());
        QCOMPARE(cache.rowCount(parent),4101);
        for(int i=0;i<4101;++i)QVERIFY(cache.stageMedia(cache.index(i,0,parent),i%8,revision));
        QVERIFY(!cache.index(0,0,parent).data(FileModel::MediaClassificationRole).isValid());
        QVERIFY(cache.commitStagedMedia(revision));
        for(int i=0;i<4101;++i)QCOMPARE(cache.index(i,0,parent).data(FileModel::MediaClassificationRole).toInt(),i%8);
        revision=cache.mediaRevision();QVERIFY(cache.stageMedia(cache.index(0,0,parent),7,revision));
        entries.append(QVariantMap{{"name","new-entry"},{"folder",false}});
        QVERIFY(cache.applyDirectory(files.path(),{{"ok",true},{"entries",entries}}));
        QVERIFY(!cache.commitStagedMedia(revision));cache.clearStagedMedia();
        QCOMPARE(cache.index(0,0,parent).data(FileModel::MediaClassificationRole).toInt(),0);
    }
    void snapshotMediaStagingLeavesTheSharedRowsUnmodified(){
        QTemporaryDir files;LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
        QVariantList entries{QVariantMap{{"path",files.filePath("a.png")},{"name","a.png"},{"folder",false}}};
        const auto rows=LocalFileSnapshot::fromMetadata(&source,files.path(),entries);QVERIFY(rows);
        LocalFileSnapshot first(rows,&source,nullptr),second(rows,&source,nullptr);
        const auto index=first.index(0,0);QVERIFY(index.isValid());
        QVERIFY(first.stageMedia(index,1,first.mediaRevision()));
        QVERIFY(!index.data(FileModel::MediaClassificationRole).isValid());
        QVERIFY(first.commitStagedMedia(first.mediaRevision()));QCOMPARE(index.data(FileModel::MediaClassificationRole).toInt(),1);
        QVERIFY(!second.index(0,0).data(FileModel::MediaClassificationRole).isValid());
    }
    void directoryReceiptPublishesOnlyCompleteMediaFlags(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;
            void requestDirectory(const QString &path)override{markDirectoryPending(path);}
        };
        QTemporaryDir files;Cache cache;cache.setRootPath(files.path());
        const QVariantList entries{QVariantMap{{"name","a.png"},{"folder",false}},QVariantMap{{"name","folder"},{"folder",true}}};
        QVERIFY(cache.applyDirectory(files.path(),{{"ok",true},{"entries",entries},{"mediaClassification",QByteArray("\2\0",2)}}));
        const auto entry=cache.index(files.filePath("a.png"));QVERIFY(entry.isValid());
        QCOMPARE(entry.data(FileModel::MediaClassificationRole).toInt(),1);
        QVERIFY(!cache.applyDirectory(files.path(),{{"ok",true},{"entries",entries},{"mediaClassification",QByteArray(1,'\2')}}));
        QCOMPARE(entry.data(FileModel::MediaClassificationRole).toInt(),1);
        QVERIFY(!cache.applyDirectory(files.path(),{{"ok",true},{"entries",entries},{"mediaClassification",QByteArray("\0\0",2)}}));
        QCOMPARE(entry.data(FileModel::MediaClassificationRole).toInt(),1);
    }
    void largeDirectoryMediaFilterCommitsAfterAllBatches(){
        QTemporaryDir files;FileBrowser browser;browser.resize(800,600);browser.show();
        QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY_WITH_TIMEOUT(browser.settleRestoration(),15000);browser.setMode(FileBrowser::Mode::Details);
        QTRY_VERIFY_WITH_TIMEOUT(browser.settleRestoration(),15000);auto *local=browser.localFiles();QVERIFY(local);
        local->setWatchingEnabled(false);QVariantList entries;
        for(int i=0;i<4101;++i)entries.append(QVariantMap{{"name",QString("entry-%1.%2").arg(i).arg(i%2?"txt":"png")},{"folder",false}});
        local->adoptSearchEntries(files.path(),entries,true);
        auto *view=browser.activeView();QVERIFY(view);QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),4101);
        QVERIFY(browser.setConstraints(FileTypes::Images,{},{}));
        QCOMPARE(view->model()->rowCount(view->rootIndex()),4101);
        QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()),2051,60000);
    }
    void pendingSnapshotMediaFilterSurvivesRetirement(){
        QTemporaryDir files;LocalFiles source(nullptr,{},LocalFiles::ReadPolicy::ReceiptsOnly);
        const QVariantList entries{QVariantMap{{"path",files.filePath("a.png")},{"name","a.png"},{"folder",false}}};
        FileBrowser::State initial;initial.directory=files.path();initial.filterType=FileTypes::Images;
        initial.rows=LocalFileSnapshot::fromMetadata(&source,files.path(),entries);QVERIFY(initial.rows);
        FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,&initial,false);
        QCOMPARE(browser.retainedState().filterType,int(FileTypes::Images));
        QCOMPARE(browser.retirementState().filterType,int(FileTypes::Images));
    }
    void activeMediaFilterClassifiesDirectoryReceiptBeforePublishing(){
        QTemporaryDir files;QFile initial(files.filePath("first.png"));QVERIFY(initial.open(QIODevice::WriteOnly));initial.close();
        FileBrowser browser;browser.resize(800,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY_WITH_TIMEOUT(browser.settleRestoration(),15000);
        browser.setMode(FileBrowser::Mode::Details);QTRY_VERIFY_WITH_TIMEOUT(browser.settleRestoration(),15000);
        QPointer<QAbstractItemView> view=browser.activeView();QVERIFY(view);QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
        QVERIFY(browser.setConstraints(FileTypes::Images,{},{}));
        QTRY_COMPARE_WITH_TIMEOUT(browser.state().filterType,int(FileTypes::Images),60000);
        QVERIFY2(view&&browser.activeView()==view,"The active view was replaced during asynchronous filter preparation");
        view->setCurrentIndex(view->model()->index(0,0,view->rootIndex()));
        QVERIFY(view->currentIndex().isValid());
        QFile added(files.filePath("second.png"));QVERIFY(added.open(QIODevice::WriteOnly));added.close();
        browser.localFiles()->reloadDirectory(files.path(),true,true);
        QTRY_VERIFY_WITH_TIMEOUT(!view||browser.activeView()!=view||view->model()->rowCount(view->rootIndex())==2,60000);
        QVERIFY2(view&&browser.activeView()==view,"The active view was replaced during directory reconciliation");
        QCOMPARE(view->model()->rowCount(view->rootIndex()),2);
        for(int row=0;row<2;++row){const auto index=view->model()->index(row,0,view->rootIndex());
            QVERIFY(index.data(FileModel::MediaClassificationRole).isValid());QVERIFY(index.data(FileModel::MediaClassificationRole).toInt()&1);}
    }
    void renameMediaPreflightPreservesMutationOrderingAndDoesNotOccupyWorkers(){
        QTemporaryDir files,other;QFile original(files.filePath("a.txt"));QVERIFY(original.open(QIODevice::WriteOnly));QCOMPARE(original.write("old"),qint64(3));original.close();
        auto *operations=FileOperations::instance();QTRY_COMPARE_WITH_TIMEOUT(operations->pendingCount(),0,15000);
        QSignalSpy finished(operations,&FileOperations::finished);std::function<void()> completePreparation;
        const auto moved=std::make_shared<std::atomic_bool>(false);const auto before=original.fileName(),after=files.filePath("b.png");
        operations->runMutation({before},[before,after,moved]{moved->store(QFile::rename(before,after));},{},
          [&](std::function<void()> ready){completePreparation=std::move(ready);});
        QVERIFY(bool(completePreparation));const auto release=qScopeGuard([&]{if(completePreparation)completePreparation();});
        const FileCreation::Type type{"fixture","Fixture",{}, {},QByteArray("new"),false};
        const auto sameId=operations->create(type,files.path(),"a.txt");QVERIFY(sameId);
        const auto otherId=operations->create(type,other.path(),"independent.txt");QVERIFY(otherId);
        const auto completed=[&](quint64 id){for(const auto &row:finished)if(row[0].toULongLong()==id)return true;return false;};
        QTRY_VERIFY_WITH_TIMEOUT(completed(otherId),15000);QVERIFY(!completed(sameId));QVERIFY(!moved->load());
        auto ready=std::move(completePreparation);ready();QTRY_VERIFY_WITH_TIMEOUT(completed(sameId)&&moved->load(),15000);
        QVERIFY(QFileInfo::exists(files.filePath("b.png")));QVERIFY(QFileInfo::exists(files.filePath("a.txt")));
    }
    void mediaRenameCarriesVerifiedClassification(){
        QTemporaryDir files;QFile original(files.filePath("a.txt"));QVERIFY(original.open(QIODevice::WriteOnly));original.close();
        auto *service=MimeClassificationService::instance();QVERIFY(service);QObject consumer;service->retainMediaConsumer(&consumer);
        const auto release=qScopeGuard([&]{service->releaseMediaConsumer(&consumer);});
        auto *operations=FileOperations::instance();QTRY_COMPARE_WITH_TIMEOUT(operations->pendingCount(),0,15000);
        QSignalSpy finished(operations,&FileOperations::finished),renamed(operations,&FileOperations::renamed);
        QPair<int,quint64> receipt{-1,0};const auto connection=connect(operations,&FileOperations::renamed,this,[&](const QString &before,const QString &after){receipt=operations->renameMediaReceipt(before,after);});
        const auto disconnectReceipt=qScopeGuard([&]{disconnect(connection);});
        const auto id=operations->rename(original.fileName(),"b.png");QVERIFY(id);
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(),60000);QCOMPARE(finished.last().at(0).toULongLong(),id);QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(renamed.size(),1);QCOMPARE(receipt.first&1,1);QVERIFY(receipt.second>0);
        QCOMPARE(operations->renameMediaReceipt(files.filePath("a.txt"),files.filePath("b.png")).first,-1);
        QVERIFY(QFileInfo::exists(files.filePath("b.png")));
    }
    void queuedRenameMediaPreparationUsesReplacementProvider(){
        QTemporaryDir files;QFile original(files.filePath("a.txt"));QVERIFY(original.open(QIODevice::WriteOnly));original.close();
        auto *service=MimeClassificationService::instance();QVERIFY(service);QObject consumer;service->retainMediaConsumer(&consumer);
        const auto release=qScopeGuard([&]{service->releaseMediaConsumer(&consumer);});
        auto *operations=FileOperations::instance();QTRY_COMPARE_WITH_TIMEOUT(operations->pendingCount(),0,15000);
        QSignalSpy finished(operations,&FileOperations::finished),renamed(operations,&FileOperations::renamed);
        QPair<int,quint64> receipt{-2,0};const auto connection=connect(operations,&FileOperations::renamed,this,[&](const QString &before,const QString &after){receipt=operations->renameMediaReceipt(before,after);});
        const auto disconnectReceipt=qScopeGuard([&]{disconnect(connection);});
        const auto id=operations->rename(original.fileName(),"b.png");QVERIFY(id);service->invalidate();
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(),60000);QCOMPARE(finished.last().at(0).toULongLong(),id);QVERIFY(finished.last().at(1).toBool());
        QCOMPARE(renamed.size(),1);QCOMPARE(receipt.first&1,1);QVERIFY(receipt.second>0);QVERIFY(QFileInfo::exists(files.filePath("b.png")));
    }
    void mediaProviderChangeAfterDiskRenameStillPublishesSuccess(){
        QTemporaryDir files;QFile original(files.filePath("a.txt"));QVERIFY(original.open(QIODevice::WriteOnly));original.close();
        auto *service=MimeClassificationService::instance();QVERIFY(service);QObject consumer;service->retainMediaConsumer(&consumer);
        const auto release=qScopeGuard([&]{service->releaseMediaConsumer(&consumer);});
        auto *operations=FileOperations::instance();QTRY_COMPARE_WITH_TIMEOUT(operations->pendingCount(),0,15000);
        QSignalSpy finished(operations,&FileOperations::finished),renamed(operations,&FileOperations::renamed);bool invalidated=false;
        const auto invalidate=connect(operations,&FileOperations::historyChanged,this,[&]{if(!invalidated&&QFileInfo::exists(files.filePath("b.png"))){invalidated=true;service->invalidate();}});
        QPair<int,quint64> receipt{-2,0};const auto capture=connect(operations,&FileOperations::renamed,this,[&](const QString &before,const QString &after){receipt=operations->renameMediaReceipt(before,after);});
        const auto cleanup=qScopeGuard([&]{disconnect(invalidate);disconnect(capture);});
        const auto id=operations->rename(original.fileName(),"b.png");QVERIFY(id);
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(),60000);QCOMPARE(finished.last().at(0).toULongLong(),id);QVERIFY(finished.last().at(1).toBool());
        QVERIFY(invalidated);QCOMPARE(renamed.size(),1);QCOMPARE(receipt.first,-1);QVERIFY(QFileInfo::exists(files.filePath("b.png")));
    }
    void activeRootSurvivesNewerMissingParentReceipt(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;
            void requestDirectory(const QString &path)override{markDirectoryPending(path);}
        };
        QTemporaryDir files;const auto parent=files.filePath("Parent"),child=parent+"/Child";
        Cache cache;cache.setRootPath(parent);
        const QVariantMap empty{{"ok",true},{"entries",QVariantList{}},{"readGeneration",1}};
        QVERIFY(cache.applyDirectory(parent,empty));cache.setRootPath(child);
        QVERIFY(cache.applyDirectory(child,{{"ok",true},{"readGeneration",3},
            {"entries",QVariantList{QVariantMap{{"name","payload.txt"},{"folder",false}}}}}));
        QPersistentModelIndex active=cache.index(child),payload=cache.index(child+"/payload.txt");
        auto newer=empty;newer.insert("readGeneration",4);QVERIFY(cache.applyDirectory(parent,newer));
        QVERIFY(active.isValid());QVERIFY(payload.isValid());QCOMPARE(cache.rootPath(),child);
        cache.setRootPath(parent);QVERIFY(cache.applyDirectory(parent,newer));
        QVERIFY(!active.isValid());QVERIFY(!payload.isValid());
    }
    void completedOldLocationRetiresAfterLastWaiter(){
        QTemporaryDir directory;const auto oldRoot=directory.filePath("Old"),newRoot=directory.filePath("New");
        const auto expanded=QDir(newRoot).filePath("Expanded");
        QVERIFY(QDir().mkpath(oldRoot));QVERIFY(QDir().mkpath(expanded));
        for(const auto &path:{QDir(oldRoot).filePath("old.txt"),QDir(newRoot).filePath("current.txt"),QDir(expanded).filePath("child.txt")}){
            QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("content"),qint64(7));
        }
        std::function<void()> held;bool defer=true;
        LocalFiles::DirectoryAdmission admission;
        admission.deferReceipt=[&](const QString &path,std::function<void()> ready){
            if(!defer||LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(oldRoot))return false;
            held=std::move(ready);return true;
        };
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);model.watchDirectory(oldRoot);
        int completed=0;model.prepareLocation(oldRoot,&model,[&](QString accepted){QCOMPARE(accepted,oldRoot);++completed;});
        model.prepareLocation(oldRoot,&model,[&](QString accepted){QCOMPARE(accepted,oldRoot);++completed;});
        QTRY_VERIFY_WITH_TIMEOUT(bool(held),10000);
        model.watchDirectory(newRoot);model.prepareLocation(newRoot,&model);
        QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(newRoot),10000);
        model.prepareLocation(expanded,&model);QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(expanded),10000);
        model.watchDirectory(newRoot,{expanded});model.releaseUnreferencedDirectories({expanded},true);
        defer=false;auto deliver=std::move(held);deliver();QTRY_COMPARE(completed,2);
        QTRY_VERIFY(!model.index(QDir(oldRoot).filePath("old.txt")).isValid());
        QVERIFY(model.isDirectoryLoaded(newRoot));QVERIFY(model.index(QDir(newRoot).filePath("current.txt")).isValid());
        QVERIFY(model.index(QDir(expanded).filePath("child.txt")).isValid());
        QObject leaseOwner;const auto lease=model.retainSnapshotDirectories(oldRoot,{},&leaseOwner,false);QVERIFY(lease);
        model.prepareLocation(oldRoot,&model);QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(oldRoot),10000);
        model.releaseUnreferencedDirectories({expanded},true);QVERIFY(model.index(QDir(oldRoot).filePath("old.txt")).isValid());
        model.releaseSnapshotDirectories(lease);QTRY_VERIFY(!model.index(QDir(oldRoot).filePath("old.txt")).isValid());
        QVERIFY(model.isDirectoryLoaded(newRoot));QVERIFY(model.index(QDir(expanded).filePath("child.txt")).isValid());
        defer=true;model.prepareLocation(oldRoot,&model,[](QString){});QTRY_VERIFY_WITH_TIMEOUT(bool(held),10000);
        model.releaseUnreferencedDirectories({expanded},true);
        model.cancelLocationPreparation(oldRoot,&model);QVERIFY(!model.index(oldRoot).isValid());
        defer=false;deliver=std::move(held);deliver();QCoreApplication::processEvents();
        QVERIFY(!model.index(QDir(oldRoot).filePath("old.txt")).isValid());
        QVERIFY(model.index(QDir(expanded).filePath("child.txt")).isValid());
    }
    void preparedThumbnailsRetireWhenBudgetOwnerDiffersFromWorkerOwner(){
        FileThumbnailCache::clearMemory();FileThumbnailCache::setActiveMemoryBytes(0);
        record("prepared_lease_before");
        QObject workerOwner,budgetOwner;QVariantList rows;
        const auto oldLease=FileThumbnailCache::reservePreparedMemory(&budgetOwner,8*1024*1024);QVERIFY(oldLease);
        for(int i=0;i<24;++i){
            const auto path=m_files.filePath(QString("ownership-%1.png").arg(i));
            const auto key=FileThumbnailCache::identity(path,1,1);QImage image(256,256,QImage::Format_ARGB32_Premultiplied);image.fill(QColor(i*7,70,120));
            FileThumbnailCache::remember(key,image,256);
            rows.append(QVariantMap{{"path",path},{"bytes",1},{"modified",1},{"previewSide",256}});
        }
        QVERIFY(FileThumbnailCache::memoryBytes()>4*1024*1024);record("prepared_lease_loaded");bool ready=false;
        TileThumbnails::prepareCachedPresentation(&workerOwner,{},m_files.path(),{},[rows](const QVariantList &){return rows;},[&]{ready=true;},FileThumbnailCache::ReadPolicy::RetainedPresentation,&budgetOwner);
        QTRY_VERIFY_WITH_TIMEOUT(ready,10000);TileThumbnails::releaseCachedPresentation(&budgetOwner);
        QVERIFY2(FileThumbnailCache::memoryBytes()<=FileThumbnailCache::RetainedMemoryLimit,"Prepared thumbnail pixels outlived their budget owner");
        record("prepared_lease_released");
        const auto newLease=FileThumbnailCache::reservePreparedMemory(&budgetOwner,1024*1024);QVERIFY(newLease&&newLease!=oldLease);
        const auto lateKey=FileThumbnailCache::identity(m_files.filePath("late.png"),1,1);
        QImage late(256,256,QImage::Format_ARGB32_Premultiplied);late.fill(Qt::magenta);
        FileThumbnailCache::remember(lateKey,late,256,FileThumbnailCache::Validation::Presentation,{},&budgetOwner,oldLease);
        QCOMPARE(FileThumbnailCache::memory(lateKey).validation,FileThumbnailCache::Validation::NeedsVerification);
        TileThumbnails::releaseCachedPresentation(&budgetOwner);
        FileThumbnailCache::clearMemory();
        auto *destroyedOwner=new QObject;const auto destroyedLease=FileThumbnailCache::reservePreparedMemory(destroyedOwner,8*1024*1024);
        for(int i=0;i<20;++i){const auto key=FileThumbnailCache::identity(m_files.filePath(QString("destroyed-%1.png").arg(i)),1,1);
            QImage image(256,256,QImage::Format_ARGB32_Premultiplied);image.fill(QColor(i*8,30,90));
            FileThumbnailCache::remember(key,image,256,FileThumbnailCache::Validation::Presentation,{},destroyedOwner,destroyedLease);}
        QVERIFY(FileThumbnailCache::memoryBytes()>4*1024*1024);delete destroyedOwner;
        QVERIFY2(FileThumbnailCache::memoryBytes()<=FileThumbnailCache::RetainedMemoryLimit,"Destroying the prepared owner must retire its thumbnail lease");
        FileThumbnailCache::clearMemory();
    }
    void initTestCase(){
#ifdef Q_OS_WIN
        const QString crashCaptureDirectory=qEnvironmentVariable("FRAME_TEST_CRASH_CAPTURE_DIRECTORY");
        if(!crashCaptureDirectory.isEmpty())
            NativeDiagnostics::install(std::filesystem::path(crashCaptureDirectory.toStdWString()),"workspace-memory-test");
#endif
        QVERIFY(m_root.isValid());QVERIFY(m_files.isValid());QVERIFY(RuntimePaths::initialize(m_root.path(),false));
        RuntimePaths::settings().setValue("performance/autoTrimMemory",false);
        ThemeAppearance::instance()->initialize();
        if(qEnvironmentVariableIsSet("FRAME_MEMORY_ATTRIBUTION"))qputenv("FRAME_DIAG_HEAP_SUMMARY","1");
        else qunsetenv("FRAME_DIAG_HEAP_SUMMARY");
        QVERIFY(!PerformancePolicy::instance()->autoTrim());
        for(int i=0;i<32;++i){
            QImage image(256,256,QImage::Format_RGB32);
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)image.setPixel(x,y,qRgb((x+i*7)%256,(y+i*11)%256,(x+y+i*13)%256));
            QVERIFY(image.save(m_files.filePath(QString("image-%1.png").arg(i))));
        }
        for(int i=0;i<48;++i){QVERIFY(QDir(m_files.path()).mkdir(QString("folder-%1").arg(i)));QFile file(m_files.filePath(QString("file-%1.txt").arg(i)));QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("fixture"),7);}
        const QVariantMap initial{{"schema",1},{"directory",m_files.path()},{"mode",0}};
        QVERIFY(RuntimePaths::setUserData("fileBrowser/location",initial));
    }
    void warmPageViewAndChildChurnWithoutHotMemoryTrimming(){
        const bool singleWindow=qEnvironmentVariableIntValue("FRAME_MEMORY_SINGLE_WINDOW")>0;
        std::unique_ptr<ThumbnailMemoryEvidence> peaks;
        if(qEnvironmentVariableIsSet("FRAME_MEMORY_CONTINUOUS"))peaks=std::make_unique<ThumbnailMemoryEvidence>(0);
        record("before_window");UpdateProtocol::UpdateController updates({});
        auto ownedHost=std::make_unique<TemplateWindow>(nullptr,nullptr,&updates);auto &host=*ownedHost;
        host.resize(990,704);host.restoreNavigation();host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QTRY_VERIFY(browser(host));QTRY_VERIFY(browser(host)->settleRestoration());QCOMPARE(browser(host)->directory(),m_files.path());
        QTest::qWait(1000);record("first_files");
        if(qEnvironmentVariableIsSet("FRAME_MEMORY_ATTRIBUTION")){
            QTest::qWait(32000);record("cold_idle_workers_expired");
        }
        const int requestedCycles=qEnvironmentVariableIntValue("FRAME_MEMORY_CHURN_CYCLES");
        const int churnCycles=requestedCycles>0?qBound(1,requestedCycles,12):12;
        for(int cycle=0;cycle<churnCycles;++cycle){
            QList<int> viewModes{1,2,0};
            if(qEnvironmentVariableIsSet("FRAME_MEMORY_VIEW_PROBE_MODE")){
                const int mode=qEnvironmentVariableIntValue("FRAME_MEMORY_VIEW_PROBE_MODE");QVERIFY(mode==1||mode==2);viewModes={mode,0};
                if(qEnvironmentVariableIsSet("FRAME_MEMORY_KEEP_PROBE_MODE"))viewModes={mode};
            }
            if(!qEnvironmentVariableIsSet("FRAME_MEMORY_SKIP_VIEW_CHURN"))for(int mode:viewModes){
                browser(host)->setMode(FileBrowser::Mode(mode));QCoreApplication::processEvents();QTest::qWait(30);
                if(mode==int(FileBrowser::Mode::Tree)&&qEnvironmentVariableIsSet("FRAME_MEMORY_EXPAND_TREE")){
                    auto *tree=qobject_cast<QTreeView *>(browser(host)->activeView());QVERIFY(tree);
                    const auto root=tree->rootIndex();
                    for(int row=0;row<qMin(8,tree->model()->rowCount(root));++row)
                        tree->expand(tree->model()->index(row,0,root));
                    QTest::qWait(1000);
                }
                if(!cycle&&qEnvironmentVariableIsSet("FRAME_MEMORY_ATTRIBUTION"))
                    record(QString("first_view_mode_%1").arg(mode));
            }
            record("views",cycle);
            if(!qEnvironmentVariableIsSet("FRAME_MEMORY_SKIP_TAB_CHURN")){
            auto *tabs=WindowFolderTabs::forBrowser(browser(host));QVERIFY(tabs);
            for(int index=0;index<4;++index)QVERIFY(tabs->open(m_files.filePath(QString("folder-%1").arg(index))));
            QCOMPARE(host.findChildren<FileBrowser *>().size(),1);
            auto *header=tabs->bar();const auto hover=header->tabRect(0).center();QMouseEvent hoverEvent(QEvent::MouseMove,hover,header->mapToGlobal(hover),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(header,&hoverEvent);
            QVERIFY(header->closeByMiddle());QVERIFY(!header->findChild<QAbstractButton *>("folderTabClose")->isVisible());QCOMPARE(header->geometryBytes(),0);record("folder_tabs_active",cycle);
            if(!cycle){
                header->setLocked(false);QTest::mousePress(header,Qt::LeftButton,Qt::NoModifier,hover);
                const QPoint outside(hover.x(),header->height()+50);QMouseEvent drag(QEvent::MouseMove,outside,header->mapToGlobal(outside),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(header,&drag);
                QVERIFY(header->findChild<QWidget *>("sharedFileDragPreview"));record("folder_tab_preview_peak",cycle);
                QTest::keyClick(header,Qt::Key_Escape);QTest::mouseRelease(header,Qt::LeftButton,Qt::NoModifier,outside);QVERIFY(!header->findChild<QWidget *>("sharedFileDragPreview"));header->setLocked(true);record("folder_tab_preview_retired",cycle);
            }
            // Retained rows are metadata in the window's shared LRU. They
            // must never keep an inactive browser, live model or watcher.
            QVERIFY(tabs->decodedSnapshotBytes()<=4*1024*1024);
            QCOMPARE(host.findChildren<FileBrowser *>().size(),1);
            QCOMPARE(browser(host)->findChildren<LocalFiles *>().size(),1);
            for(int index=0;index<tabs->count();++index){
                const auto state=tabs->stateAt(index);
                if(state.rows)QVERIFY(LocalFileSnapshot::completeForPresentation(state.rows,state.directory,state.expanded));
            }
            tabs->activate(0);while(tabs->count()>1)tabs->close(tabs->count()-1);
            QCOMPARE(tabs->count(),1);QCoreApplication::processEvents();QCOMPARE(header->geometryBytes(),0);record("folder_tabs_retired",cycle);
            }else record("folder_tabs_retired",cycle);
            if(!qEnvironmentVariableIsSet("FRAME_MEMORY_SKIP_PAGE_CHURN"))for(int page:{int(SideNavigation::LayoutPage),int(SideNavigation::AboutPage),int(SideNavigation::ComponentLibrary),int(SideNavigation::ItemsPage),int(SideNavigation::FilesPage)}){
                host.showPage(page);QCoreApplication::processEvents();QTest::qWait(30);
                if(!cycle&&qEnvironmentVariableIsSet("FRAME_MEMORY_ATTRIBUTION"))
                    record(QString("first_page_%1").arg(page));
                if(!cycle&&page==SideNavigation::ItemsPage&&qEnvironmentVariableIsSet("FRAME_MEMORY_ATTRIBUTION")){
                    auto *continueAction=host.findChild<QAction *>("itemsStarfieldContinue");QVERIFY(continueAction);
                    host.activateWindow();QVERIFY(QTest::qWaitForWindowActive(&host));
                    continueAction->trigger();
                    QTRY_VERIFY_WITH_TIMEOUT(!host.findChild<QWidget *>("itemsStarfieldOverlay"),5000);
                    record("first_items_after_warp");
                }
                if(page==SideNavigation::ComponentLibrary&&(cycle==0||cycle==churnCycles-1)){
                    auto *library=host.findChild<ComponentLibraryPage *>();QVERIFY(library);
                    for(int group=0;group<ComponentLibraryPage::categories().size();++group){
                        library->setCurrentCategory(group);QCoreApplication::processEvents();QTest::qWait(30);
                        record(QString("library_group_%1").arg(group),cycle);
                    }
                }
            }
            QTRY_VERIFY(browser(host));QTRY_VERIFY(browser(host)->settleRestoration());record("pages",cycle);
            if(singleWindow)for(auto *top:QApplication::topLevelWidgets())
                if(auto *frame=qobject_cast<FramelessWindow *>(top);frame&&frame->isVisible())QCOMPARE(frame,&host);
            if(!singleWindow){
                auto *children=ChildWindowHost::forOwner(&host);FileBrowser::State state;state.directory=m_files.path();
                QPointer<FramelessWindow> child=children->open("memory-owned-child","Memory fixture",[state]{return new FilesPage(nullptr,nullptr,true,FilesPage::Presentation::Browser,&state,false);},QSize(820,640));
                QVERIFY(child);QVERIFY(QTest::qWaitForWindowExposed(child));QTest::qWait(30);record("child_open",cycle);
                child->close();QTRY_VERIFY(child.isNull());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);record("child_closed",cycle);
            }
            QVERIFY(!PerformancePolicy::instance()->autoTrim());
        }
        QTest::qWait(1000);record("idle_one_second");
        if(!singleWindow){
            QList<QPointer<FramelessWindow>> windows;
            auto *children=ChildWindowHost::forOwner(&host);
            const auto sharedField=ThemeAppearance::instance()->preciseBackground().cacheKey();
            for(int n=0;n<3;++n){
                const QSize sizes[]={QSize(820,640),QSize(680,790),QSize(1100,430)};
                FileBrowser::State state;state.directory=m_files.path();
                auto *child=children->open(QString("memory-concurrent-%1").arg(n),"Memory fixture",
                    [state]{return new FilesPage(nullptr,nullptr,true,FilesPage::Presentation::Browser,&state,false);},sizes[n]);
                QVERIFY(child);windows.append(child);QVERIFY(QTest::qWaitForWindowExposed(child));
                auto *childBrowser=child->findChild<FileBrowser *>();QVERIFY(childBrowser);auto *childTabs=WindowFolderTabs::forBrowser(childBrowser);QVERIFY(childTabs->open(m_files.filePath("folder-0")));QVERIFY(childTabs->open(m_files.filePath("folder-1")));
                QTest::qWait(100);record("concurrent_child_open",n);
            }
            record("three_concurrent_children");
            QCOMPARE(ThemeAppearance::instance()->preciseBackground().cacheKey(),sharedField);
            QVERIFY(Theme::fieldRasterScratchBytes()<=128*16*12+2*128*128*8);
            for(auto child:windows){child->close();QTRY_VERIFY(child.isNull());}
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);record("concurrent_children_closed");
        }
        const int requestedIdleSeconds=qEnvironmentVariableIntValue("FRAME_MEMORY_IDLE_SECONDS");
        const bool idleCacheAblation=qEnvironmentVariableIsSet("FRAME_MEMORY_IDLE_CACHE_ABLATION");
        if(qEnvironmentVariableIsSet("FRAME_MEMORY_ATTRIBUTION")||requestedIdleSeconds>0){
            QTest::qWait(qMax(1,requestedIdleSeconds>0?requestedIdleSeconds:32)*1000);
            record("idle_workers_expired");
            if(idleCacheAblation){
                record("diagnostic_idle_before_cache_ablation");
                QPixmapCache::clear();record("diagnostic_idle_after_pixmap_cache_ablation");
                QFontCache::instance()->clear();record("diagnostic_idle_after_font_cache_ablation");
            }
            if(qEnvironmentVariableIsSet("FRAME_MEMORY_ALLOCATOR_ABLATION")){
                record("diagnostic_before_allocator_compaction");
                NativeLifecycle::compactAllocator();
                record("diagnostic_after_allocator_compaction");
            }
        }
        if(!idleCacheAblation){
            auto *images=browser(host);QVERIFY(images);images->setMode(FileBrowser::Mode::Tiles);images->setConstraints(4,{},{});
            QTRY_VERIFY(FileThumbnailCache::memoryBytes()>0);record("image_view_warm");
            auto *view=images->activeView();const auto first=view->model()->index(0,0,view->rootIndex());QVERIFY(first.isValid());
            const auto key=FileThumbnailCache::identity(first.data(FileModel::IdentityRole).toString(),first.data(FileModel::BytesRole).toLongLong(),first.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch());
            QTRY_VERIFY(!FileThumbnailCache::memory(key).image.isNull());QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);
            const auto raster=FileThumbnailCache::memory(key).image.cacheKey();
            for(int cycle=0;cycle<12;++cycle){
                images->setMode(FileBrowser::Mode::Details);QCoreApplication::processEvents();
                images->setMode(FileBrowser::Mode::Tiles);QCoreApplication::processEvents();QTest::qWait(30);
                QCOMPARE(FileThumbnailCache::memory(key).image.cacheKey(),raster);record("cached_image_reentry",cycle);
            }
        }
        const bool cacheAblation=qEnvironmentVariableIsSet("FRAME_MEMORY_CACHE_ABLATION");
        if(cacheAblation){
            QVERIFY(singleWindow);QVERIFY(qEnvironmentVariableIsSet("FRAME_MEMORY_ATTRIBUTION"));
            // Owned diagnostic process only. Never use these samples as normal
            // performance results or clear the application's caches in product.
            record("diagnostic_before_qt_cache_ablation");
            QPixmapCache::clear();record("diagnostic_after_pixmap_cache_ablation");
            QFontCache::instance()->clear();record("diagnostic_after_font_cache_ablation");
        }
        host.hide();QCoreApplication::processEvents();record("hidden");
        const QPointer<TemplateWindow> retiredHost=ownedHost.get();ownedHost.reset();
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QVERIFY(retiredHost.isNull());QTRY_COMPARE(NativeShadowBitmap::liveBytes(),qint64(0));
        record("after_window_destroyed");
        auto path=qEnvironmentVariable("FRAME_WORKSPACE_MEMORY_REPORT");
        if(path.isEmpty())path=QStringLiteral(FRAME_MEMORY_OUTPUT)+"/workspace-memory.json";
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));QSaveFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
        if(peaks)QVERIFY(peaks->write(QFileInfo(path).dir().filePath("observed-peaks.json")));
        const QJsonObject report{{"autoHotMemoryTrim",false},{"singleMainWindowOnly",singleWindow},{"diagnosticCacheAblation",cacheAblation||idleCacheAblation},{"units","MiB except byte counters"},
            {"peakSemantics","OS checkpoint samples, not a continuous peak"},{"samples",m_samples}};
        const auto bytes=QJsonDocument(report).toJson();QCOMPARE(file.write(bytes),bytes.size());QVERIFY(file.commit());
    }
    void diagnosticComponentAblation(){
        const auto mode=qEnvironmentVariable("FRAME_COMPONENT_ABLATION");
        if(mode.isEmpty())QSKIP("Explicit diagnostic ablation only; not normal memory acceptance");
        const auto root=qEnvironmentVariable("FRAME_COMPONENT_ABLATION_OUTPUT");
        QVERIFY(!root.isEmpty());QVERIFY(QDir().mkpath(root));
        record("component_before_window");
        bool runtimeLogStarted=false;
        const auto stopRuntimeLog=qScopeGuard([&]{if(runtimeLogStarted)RuntimeLog::shutdown();});
        std::unique_ptr<QWidget> owned;
        if(mode=="plain")owned=std::make_unique<QWidget>();
        else if(mode=="titlebar"){
            auto frame=std::make_unique<QWidget>();
            auto *title=new TitleBar(frame.get());title->setGeometry(0,0,1236,Theme::chromeHeight());
            owned=std::move(frame);
        }else if(mode=="frame"||mode=="frame-system"){
            if(mode=="frame-system")qputenv("FRAMELESS_FORCE_SYSTEM_CHROME","1");
            owned=std::make_unique<FramelessWindow>();
        }
        else if(mode=="bare-list"||mode=="empty-tiles"||mode=="text-tiles"||mode=="image-tiles"||mode.startsWith("control-")||mode.startsWith("font-")||mode=="page-layout"){
            auto frame=std::make_unique<FramelessWindow>();
            if(mode=="bare-list")frame->setContent(new QListView);
            else if(mode=="empty-tiles"||mode=="text-tiles"||mode=="image-tiles"){
                auto *model=new FileModel(frame.get());
                const int count=mode=="text-tiles"?80:mode=="image-tiles"?32:0;
                for(int index=0;index<count;++index){
                    const bool image=mode=="image-tiles";
                    FileEntry entry;entry.id=QString::number(index);entry.name=image?QString("image-%1.png").arg(index):QString("file-%1.txt").arg(index);
                    entry.localPath=image?m_files.filePath(entry.name):m_files.filePath(QString("file-%1.txt").arg(index%48));
                    entry.bytes=image?QFileInfo(entry.localPath).size():7;entry.modifiedAt=QFileInfo(entry.localPath).lastModified();
                    model->append(std::move(entry));
                }
                frame->setContent(new FileTiles(model));
            }
            else if(mode=="control-option"){
                auto *control=new OptionSelect;control->addItems({"One","Two","Three"});frame->setContent(control);
            }else if(mode=="control-slider")frame->setContent(new ScaleSlider);
            else if(mode=="control-check")frame->setContent(new CheckBox("Check"));
            else if(mode=="control-file-table"||mode=="control-file-tree"||
                    mode=="control-file-tiles"||mode=="control-file-browser"){
                auto *content=new QWidget;
                auto *layout=new QVBoxLayout(content);layout->setContentsMargins(0,0,0,0);
                auto *model=new FileModel(content);
                const auto folder=model->addFolder("CRoundedFrame");
                FileEntry child{"README.md","Just now",{},256,false};child.parentId=folder;model->append(child);
                QWidget *control=nullptr;
                if(mode=="control-file-table")control=new FileTable(model,content);
                else if(mode=="control-file-browser")control=new FileBrowser(model,content);
                else {
                    auto *projection=new FileHierarchy(model,content);
                    control=mode=="control-file-tree"?static_cast<QWidget *>(new FileTree(projection,content))
                                                     :static_cast<QWidget *>(new FileTiles(projection,content));
                }
                layout->addWidget(control);frame->setContent(content);
            }
            else if(mode.startsWith("font-")){
                auto *label=new QLabel("CRoundedFrame");auto font=Theme::font(26,QFont::DemiBold);
                if(mode=="font-latin")font=Theme::latinFont(26,QFont::DemiBold);
                label->setFont(font);frame->setContent(label);
            }
            else frame->setContent(new LayoutSettingsPage);
            owned=std::move(frame);
        }
        else if(mode=="fileops"||mode=="localmodel"||mode=="textinput"||mode=="pathbar"){
            auto frame=std::make_unique<FramelessWindow>();
            if(mode=="fileops")FileOperations::instance();
            else if(mode=="localmodel")new LocalFiles(frame.get());
            else if(mode=="textinput")frame->setContent(new TextInput);
            else frame->setContent(new PathBar);
            owned=std::move(frame);
        }
        else if(mode=="browser"||mode=="sample-browser"){
            auto frame=std::make_unique<FramelessWindow>();
            frame->setContent(new FilesPage(nullptr,nullptr,mode=="browser",FilesPage::Presentation::Browser));
            owned=std::move(frame);
        }else {
            auto frame=std::make_unique<TemplateWindow>();
            if(mode.startsWith("page-probe-")){
                bool okay=false;const int page=mode.mid(QString("page-probe-").size()).toInt(&okay);
                QVERIFY(okay&&page>SideNavigation::FilesPage&&page<SideNavigation::PageCount);
                frame->setProperty("diagnosticPageProbe",page);
            }
            else if(mode=="shell")frame->setPresentationActive(false);
            else if(mode=="template-services"||mode=="template-services-no-performance"||
                    mode=="template-services-no-update"||mode=="template-services-no-channel"||
                    mode=="template-services-no-log"){
                if(mode!="template-services-no-log"){
                    runtimeLogStarted=RuntimeLog::initialize(RuntimePaths::logDirectory());
                    QVERIFY(runtimeLogStarted);
                }
                if(mode!="template-services-no-channel"){
                    auto *channel=new FileManagerChannel(RuntimePaths::applicationRoot(),frame.get());
                    QVERIFY(channel->listen());
                }
                BrowserHints::instance();
                if(mode!="template-services-no-update")UpdateProtocol::UpdateController::instance();
                if(mode!="template-services-no-performance")PerformancePolicy::instance()->start();
            }
            else if(mode=="template-performance")PerformancePolicy::instance()->start();
            else if(mode=="template-update")UpdateProtocol::UpdateController::instance();
            else if(mode=="template-hints")BrowserHints::instance();
            else if(mode=="template-channel"){
                auto *channel=new FileManagerChannel(RuntimePaths::applicationRoot(),frame.get());
                QVERIFY(channel->listen());
            }else if(mode=="template-log"){
                runtimeLogStarted=RuntimeLog::initialize(RuntimePaths::logDirectory());
                QVERIFY(runtimeLogStarted);
            }
            owned=std::move(frame);
        }
        auto *host=owned.get();host->resize(1236,880);host->show();
        QVERIFY(QTest::qWaitForWindowExposed(host));QTest::qWait(3000);
        const auto checkpoint=[&](const QString &stage){
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            record(stage);
            if(!qEnvironmentVariableIsSet("FRAME_COMPONENT_NO_CAPTURE")){
                auto image=host->grab();QVERIFY(image.save(QDir(root).filePath(mode+"-"+stage+".png")));
            }
        };
        checkpoint("component_complete");
        if(auto *frame=dynamic_cast<TemplateWindow *>(host)){
            if(frame->property("diagnosticPageProbe").isValid()){
                const int page=frame->property("diagnosticPageProbe").toInt();
                frame->showPage(page);QCoreApplication::processEvents();QTest::qWait(1000);
                if(page==SideNavigation::ComponentLibrary&&qEnvironmentVariableIsSet("FRAME_COMPONENT_PAGE_EXHAUSTIVE")){
                    auto *library=frame->findChild<ComponentLibraryPage *>();QVERIFY(library);
                    bool limitOkay=false;
                    const int requestedLimit=qEnvironmentVariableIntValue("FRAME_COMPONENT_PAGE_GROUP_LIMIT",&limitOkay);
                    const int lastGroup=limitOkay?qBound(0,requestedLimit,ComponentLibraryPage::categories().size()-1)
                                                 :ComponentLibraryPage::categories().size()-1;
                    for(int group=0;group<=lastGroup;++group){
                        library->setCurrentCategory(group);QCoreApplication::processEvents();QTest::qWait(30);
                    }
                }
                checkpoint("component_page_active");
                frame->showPage(SideNavigation::FilesPage);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
                QTest::qWait(32000);checkpoint("component_page_returned_idle");
                if(qEnvironmentVariableIsSet("FRAME_COMPONENT_PAGE_CACHE_ABLATION")){
                    QPixmapCache::clear();checkpoint("component_page_after_pixmap_cache");
                    QFontCache::instance()->clear();checkpoint("component_page_after_font_cache");
                }
            }
            frame->setPresentationActive(false);QTest::qWait(1500);
            checkpoint("component_page_retired");
            delete frame->findChild<TitleStatus *>();QTest::qWait(1500);
            checkpoint("component_status_retired");
            frame->setContent(nullptr);
            QTest::qWait(1500);checkpoint("component_shell_retired");
        }else if((mode.startsWith("control-")||mode.startsWith("font-")||mode=="page-layout")&&qobject_cast<FramelessWindow *>(host)){
            qobject_cast<FramelessWindow *>(host)->setContent(nullptr);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            QTest::qWait(32000);checkpoint("component_content_retired");
        }
        if(auto *frame=qobject_cast<FramelessWindow *>(host)){
            WindowServices::instance()->shadows.destroyNativeShadow(frame->windowHandle());
            record("component_shadow_retired");
        }
        owned.reset();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        record("component_window_destroyed");
        QSaveFile output(QDir(root).filePath(mode+".json"));QVERIFY(output.open(QIODevice::WriteOnly));
        const auto bytes=QJsonDocument(QJsonObject{{"diagnosticComponentAblation",true},{"mode",mode},{"samples",m_samples}}).toJson();
        QCOMPARE(output.write(bytes),bytes.size());QVERIFY(output.commit());
    }
    void windowsPrimaryFontFallbackMatchesExplicitPixels(){
#ifndef Q_OS_WIN
        QSKIP("Windows DirectWrite fallback comparison");
#else
        const auto render=[](const QFont &font,const QString &text){
            QImage image(720,120,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            QPainter painter(&image);painter.setRenderHint(QPainter::TextAntialiasing);
            painter.setPen(Qt::black);painter.setFont(font);painter.drawText(image.rect(),Qt::AlignLeft|Qt::AlignVCenter,text);
            return image;
        };
        bool scriptFallbackDiffers=false;
        for(const auto weight:{QFont::Normal,QFont::DemiBold})for(const int pixels:{13,26}){
            const auto explicitFallback=Theme::font(pixels,weight);
            auto systemFallback=explicitFallback;systemFallback.setFamilies({explicitFallback.families().constFirst()});
            auto latinOnly=Theme::latinFont(pixels,weight);
            const QStringList samples{"CRoundedFrame",QString::fromUtf16(u"\u4e2d\u6587\u5b57\u4f53\u56de\u9000"),QString::fromUtf16(u"CRF \u4e2d\u6587 0123")};
            for(int sample=0;sample<samples.size();++sample){
                const auto actual=render(systemFallback,samples[sample]),expected=render(explicitFallback,samples[sample]);
                if(sample==0)QCOMPARE(actual,expected);
                else scriptFallbackDiffers|=actual!=expected;
            }
            QCOMPARE(render(latinOnly,samples.constFirst()),render(explicitFallback,samples.constFirst()));
        }
        QVERIFY(scriptFallbackDiffers);
#endif
    }
    void directCjkFontCannotReplaceFallbackAcrossScaleMatrix(){
        const auto previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        const auto render=[](const QFont &font,const QString &text,qreal dpr){
            QImage image(qRound(720*dpr),qRound(120*dpr),QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
            QPainter painter(&image);painter.setRenderHint(QPainter::TextAntialiasing);
            painter.setPen(Qt::black);painter.setFont(font);
            painter.drawText(QRectF(0,0,720,120),Qt::AlignLeft|Qt::AlignVCenter,text);
            return image;
        };
        struct Sample {const char16_t *text;int pixels;QFont::Weight weight;};
        const Sample samples[]{
            {u"\u767b\u5f55\u670d\u52a1\u5668",30,QFont::DemiBold},
            {u"\u7ec4\u4ef6\u5e93",16,QFont::DemiBold},
            {u"\u6309\u94ae\u4e0e\u53d8\u4f53",13,QFont::Normal},
            {u"\u6587\u4ef6\u8868\u683c\u4e0e\u5706\u5f62\u884c\u9009\u62e9",13,QFont::Normal},
            {u"\u4e2d\u6587\u6807\u9898",14,QFont::DemiBold},
            {u"\u989c\u8272\u9009\u62e9",20,QFont::Normal},
        };
        int mismatches=0;
        for(const int scale:{85,100,110,125,150,200}){
            Theme::setScalePercent(scale);
            for(const auto &sample:samples){
                const auto fallback=Theme::font(sample.pixels,sample.weight);
                auto direct=fallback;
#ifdef Q_OS_WIN
                direct.setFamilies({QStringLiteral("Microsoft YaHei UI")});
#else
                direct.setFamilies({QStringLiteral("Noto Sans CJK SC")});
#endif
                direct.setStyleStrategy(QFont::NoFontMerging);
                QCOMPARE(direct.families().size(),1);
                const auto title=QString::fromUtf16(sample.text);
                for(const qreal dpr:{1.,1.25,1.5,2.}){
                    const auto directPixels=render(direct,title,dpr),fallbackPixels=render(fallback,title,dpr);
                    if(directPixels!=fallbackPixels){++mismatches;qInfo()<<"cjk-direct-pixel-mismatch"<<title<<sample.pixels<<sample.weight<<scale<<dpr;}
                }
            }
        }
#ifndef Q_OS_WIN
        if(!mismatches)QSKIP("This host renders the direct CJK candidate identically; Windows fallback rejection is not portable evidence");
#endif
        QVERIFY(mismatches>0);
    }
    void nativeMenuArtworkAccountsForEncodedKeys(){
#if !defined(Q_OS_WIN) && !defined(Q_OS_LINUX)
        QSKIP("Native memory sampling is required on the shipped Windows/Linux platforms");
#endif
        const auto encoded=[](int number){
            QImage image(128,128,QImage::Format_ARGB32);quint32 random=quint32(number+100)*1234567+3;
            for(int y=0;y<image.height();++y){auto *row=reinterpret_cast<QRgb *>(image.scanLine(y));
                for(int x=0;x<image.width();++x){random^=random<<13;random^=random>>17;random^=random<<5;row[x]=random&0xffffffU;}}
            image.setPixel(64,64,qRgb(number%256,127,192));
            QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);
            if(!image.save(&buffer,"PNG"))return QString();return QString::fromLatin1(png.toBase64());
        };
        const auto warm=encoded(1000);QVERIFY(!warm.isEmpty());
        const auto warmIcon=Icons::nativeMenuIcon({{"icon",warm}});QVERIFY(!warmIcon.pixmap(16,16).isNull());
        m_stats.sample(false,true,false);
        const auto before=m_stats.sample(false,true,false).value("memoryDetails").toMap().value("private",-1.).toDouble();
        QVERIFY(before>=0);
        for(int number=0;number<96;++number){
            const auto payload=encoded(number);QVERIFY(!payload.isEmpty());QVERIFY(payload.size()<=90000);
            const auto first=Icons::nativeMenuIcon({{"icon",payload}});
            const auto again=Icons::nativeMenuIcon({{"icon",payload}});
            QVERIFY(!first.isNull());QVERIFY(!again.isNull());
            const auto firstPixels=first.pixmap(16,16).toImage(),againPixels=again.pixmap(16,16).toImage();
            QCOMPARE(firstPixels,againPixels);
            QCOMPARE(firstPixels.pixelColor(0,0),QColor(number%256,127,192));
        }
        const auto after=m_stats.sample(false,true,false).value("memoryDetails").toMap().value("private",-1.).toDouble();
        QVERIFY(Icons::nativeMenuIconCacheBytes()<=2*1024*1024);
        QVERIFY(after>=0);qInfo()<<"native-menu encoded-key memory delta MiB"<<after-before;
        QVERIFY2(after-before<4.,"Encoded artwork keys escaped the existing 2MiB LRU charge (4MiB process-delta allowance includes codec/allocator scratch)");
    }
    void fractionalFontsKeepTheirPixelsWithoutOversizedProbeEngines(){
        const auto previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,110,125,150,200})for(auto weight:{QFont::Normal,QFont::Medium,QFont::Bold}){
            Theme::setScalePercent(scale);
            for(qreal pixels:{12.,12.25,13.5,15.}){
                QSet<QFontEngine *> before;
                for(const auto &entry:QFontCache::instance()->engineCache)before.insert(entry.data);
                const auto actual=Theme::fontF(pixels,weight);
                const QFontMetricsF metrics(actual);
                QVERIFY(metrics.height()>0);
                for(const auto &entry:QFontCache::instance()->engineCache)
                    if(entry.data&&!before.contains(entry.data))
                        QVERIFY2(entry.data->fontDef.pixelSize<=qMax(qreal(Theme::dp(12)),pixels*Theme::scaleFactor())+1,
                            "Fractional text conversion admitted an unrelated oversized font engine");
                auto reference=Theme::font(100,weight);
                const auto ratio=QFontInfo(reference).pointSizeF()/reference.pixelSize();
                reference.setPointSizeF(qMax(1.,pixels*Theme::scaleFactor())*ratio);
                reference.setHintingPreference(Theme::font(12).hintingPreference());
                QVERIFY(qAbs(actual.pointSizeF()-reference.pointSizeF())<1e-9);
                const auto paint=[](const QFont &font,qreal dpr){
                    QImage image(qRound(480*dpr),qRound(100*dpr),QImage::Format_ARGB32_Premultiplied);
                    image.setDevicePixelRatio(dpr);image.fill(Qt::white);
                    QPainter painter(&image);painter.setFont(font);painter.setPen(Qt::black);
                    painter.drawText(QPointF(7.25,55.5),QString::fromUtf16(u"File 0123 Aa - \u6587\u4ef6\u5939"));
                    painter.end();return image;
                };
                for(qreal dpr:{1.,1.25,1.5,2.})
                    QCOMPARE(paint(actual,dpr),paint(reference,dpr));
            }
        }
    }
};
FRAME_WIDGET_TEST_MAIN(WorkspaceMemoryTests)
#include "workspace_memory_test.moc"
