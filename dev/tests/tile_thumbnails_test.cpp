#include "ui/controls/tile_thumbnails.h"
#include "ui/controls/file_tiles.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/file_startup_snapshot.h"
#include "ui/controls/scale_slider.h"
#include "ui/models/local_files.h"
#include "ui/models/file_model.h"
#include "ui/models/system_file_icons.h"
#include "ui/models/file_presentation_candidates.h"
#include "ui/models/file_hierarchy.h"
#include "ui/models/local_file_snapshot.h"
#include "runtime/runtime_paths.h"
#include "runtime/file_image_preview.h"
#include "runtime/file_png_stream.h"
#include "runtime/file_types.h"
#include "runtime/file_shell_commands.h"
#include "runtime/native_bitmap_image.h"
#include <QProcess>
#include <QIcon>
#include <QStandardPaths>
#include "ui/delegates/file_delegate.h"
#include "ui/theme/theme.h"
#include "runtime/process_stats_backend.h"
#include "runtime/resource_monitor.h"
#include "runtime/native_lifecycle_backend.h"
#include "helpers/thumbnail_memory_evidence.h"
#include "helpers/artwork_worker_block.h"
#include <QImage>
#include <QColorSpace>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QDataStream>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageIOHandler>
#include <QElapsedTimer>
#include <QScrollBar>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QDir>
#include <QStandardItemModel>
#include <QtTest>
#include <vector>
#include "ui/theme/icons.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <shellapi.h>
#ifdef small
#undef small
#endif
#endif
#include <QThreadPool>
#include <QSemaphore>
#include <QScopeGuard>
#include "runtime/file_thumbnail_cache.h"
#include "runtime/file_image_cache_store.h"
static QString shortcutArtworkKey(const QString &path){
#ifdef Q_OS_WIN
  return "item:"+LocalFiles::pathIdentity(path)+"|"+QIcon::themeName();
#else
  Q_UNUSED(path);return "type:url|"+QIcon::themeName();
#endif
}
class TileThumbnailsTests final : public QObject {
  Q_OBJECT
  static QString evidencePath(const QString &name) {
    const auto configured=qEnvironmentVariable("FRAME_THUMBNAIL_EVIDENCE_DIR");
    const auto directory=configured.isEmpty()?QCoreApplication::applicationDirPath()+"/tile-thumbnail-evidence":configured;
    QDir().mkpath(directory);return QDir(directory).filePath(name);
  }
private slots:
  void artworkCandidatesMatchSharedSortingAndFiltering(){
    LocalFiles source;QVariantList rows;const QString directory="C:/artwork-fixture";
    for(int i=0;i<180;++i){const auto name=QString("item-%1.lnk").arg(i,3,10,QChar('0'));
      rows.append(QVariantMap{{"name",name},{"path",directory+'/'+name},{"folder",i%11==0},{"hidden",false},{"bytes",i*17},{"modified",qint64(1700000000000LL+i*1000)}});}
    const auto sourceRows=LocalFileSnapshot::fromMetadata(&source,directory,rows);LocalFileSnapshot reference(sourceRows,&source,nullptr);
    for(int mode:{0,1,2})for(int column:{0,3})for(auto order:{Qt::AscendingOrder,Qt::DescendingOrder})for(bool anchored:{false,true})for(int type:{FileTypes::All,FileTypes::Files,FileTypes::Folders}){
      FilePresentationCandidates::Options options;options.directory=directory;options.viewport=QSize(420,300);options.mode=mode;options.zoom=100;
      options.sortColumn=column;options.sortOrder=order;options.query="item-";options.filterType=type;if(anchored)options.scrollIdentity=rows[80].toMap().value("path").toString();
      FileViewFilter sorted;sorted.setSourceModel(&reference);sorted.setQuery(options.query,false);sorted.setConstraints(type,{},{});sorted.sort(column,order);
      int anchor=0;bool foundAnchor=false;if(anchored)for(int row=0;row<sorted.rowCount();++row)if(sorted.index(row,0).data(FileModel::PathRole).toString()==options.scrollIdentity){anchor=row;foundAnchor=true;break;}
      const int columns=mode==2?qMax(1,FileTiles::columnsForWidth(options.viewport.width(),options.zoom)):1;
      const int height=mode==2?FileTiles::minimumCellForWidth(options.viewport.width(),options.zoom).height():Theme::dp(18);
      const int count=qBound(1,columns*(qMax(1,options.viewport.height()/qMax(1,height))+2),64);
      const int preceding=foundAnchor?qMin(count-1,qMax(1,columns-1)):0,start=qMax(0,anchor-preceding);
      QStringList expected;for(int row=start;row<sorted.rowCount()&&row<start+count;++row){const auto index=sorted.index(row,0);if(!index.data(FileModel::FolderRole).toBool())expected.append(index.data(FileModel::PathRole).toString());}
      QStringList actual;for(const auto &item:FilePresentationCandidates::select(&source,rows,options))actual.append(item.toMap().value("path").toString());
      QCOMPARE(actual,expected);
    }
  }
  void artworkCandidateSelectionReportsLargeDirectoryCost(){
    LocalFiles source;QVariantList rows;rows.reserve(10000);const QString directory="C:/artwork-fixture";
    for(int i=0;i<10000;++i){const auto name=QString("item-%1.lnk").arg(i,5,10,QChar('0'));
      rows.append(QVariantMap{{"name",name},{"folder",false},{"hidden",false},{"bytes",i},{"modified",qint64(1700000000000LL+i*1000)}});}
    FilePresentationCandidates::Options options;options.directory=directory;options.viewport=QSize(1000,700);options.mode=1;options.sortColumn=3;options.sortOrder=Qt::DescendingOrder;
    QList<qint64> timings;QVariantList selected;
    for(int i=0;i<7;++i){QElapsedTimer elapsed;elapsed.start();selected=FilePresentationCandidates::select(&source,rows,options);timings.append(elapsed.nsecsElapsed()/1000);}
    std::sort(timings.begin(),timings.end());qInfo()<<"artwork-candidate-10000-us"<<"median"<<timings[timings.size()/2]<<"max"<<timings.last()<<"selected"<<selected.size();
    QVERIFY(!selected.isEmpty());QVERIFY(selected.size()<=64);
  }
  void streamedPngMatchesQtPixelsAndRejectsIneligibleInputs(){
    QTemporaryDir root;QVERIFY(root.isValid());
    for(auto format:{QImage::Format_RGB32,QImage::Format_ARGB32})for(int factor:{2,4,8,16,32,64}){
      const QSize target=factor==32?QSize(128,64):factor==64?QSize(16,8):QSize(64,32),size(target.width()*factor,target.height()*factor);QImage source(size,QImage::Format_ARGB32);
      for(int y=0;y<size.height();++y){auto *row=reinterpret_cast<QRgb *>(source.scanLine(y));for(int x=0;x<size.width();++x)
        row[x]=qRgba((x*37+y*11)%256,(x*13+y*47)%256,(x*59+y*7)%256,format==QImage::Format_RGB32?255:(x*17+y*29)%256);}
      source=source.convertToFormat(format);
      const auto path=root.filePath(QString("%1-%2.png").arg(format==QImage::Format_RGB32?"rgb":"rgba").arg(factor));QVERIFY(source.save(path));
      QImageReader reader(path);const auto expected=reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
      const auto actual=FilePngStream::read(path,size,target);QVERIFY(!actual.isNull());QCOMPARE(actual,expected);
      QVERIFY(FilePngStream::read(path,size,QSize(target.width()-1,target.height())).isNull());
      std::atomic_bool cancelled{true};QVERIFY(FilePngStream::read(path,size,target,&cancelled).isNull());
      source.setColorSpace(QColorSpace(QColorSpace::SRgb));const auto tagged=root.filePath(QString("tagged-%1.png").arg(factor));QVERIFY(source.save(tagged));
      QVERIFY(FilePngStream::read(tagged,size,target).isNull());
    }
    const auto broken=root.filePath("broken.png");QFile file(broken);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("not a png"),qint64(9));file.close();
    QVERIFY(FilePngStream::read(broken,QSize(128,64),QSize(64,32)).isNull());
  }
  void suppliedPngStreamMatchesQtPixels(){
    const auto path=qEnvironmentVariable("FRAME_PNG_PROBE_PATH");if(path.isEmpty())QSKIP("Explicit PNG fixture required");
    QImageReader reader(path);reader.setAutoTransform(true);const auto size=reader.size();QVERIFY(size.isValid());
    for(int side:{64,128,512}){const auto target=size.scaled(side,side,Qt::KeepAspectRatio);const auto streamed=FilePngStream::read(path,size,target);QVERIFY(!streamed.isNull());
      QImageReader original(path);const auto expected=original.read().convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
      QCOMPARE(streamed,expected);}
  }
  void largePowerOfTwoPngMatchesQtWithoutAllocatingItsFullBand(){
    QTemporaryDir root;QVERIFY(root.isValid());
    for(int factor:{16,32,64,128,256})for(quint32 seed:{quint32(0x12345678),quint32(0x8badf00d)}){
      const QSize target(1048576/(factor*factor),3),size(target.width()*factor,target.height()*factor);
      QVERIFY(qint64(size.width())*factor*4>2*1024*1024);QImage source(size,QImage::Format_ARGB32);QVERIFY(!source.isNull());quint32 random=seed;
      for(int y=0;y<size.height();++y){auto *pixels=reinterpret_cast<QRgb *>(source.scanLine(y));for(int x=0;x<size.width();++x){
        random^=random<<13;random^=random>>17;random^=random<<5;pixels[x]=qRgba(random>>24,(random>>16)&255,(random>>8)&255,random&255);}}
      const auto path=root.filePath(QString("large-%1-%2.png").arg(factor).arg(seed));QVERIFY(source.save(path));
      const auto expected=source.convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
      const auto actual=FilePngStream::read(path,size,target);QVERIFY(!actual.isNull());QCOMPARE(actual,expected);
    }
  }
  void sourceRasterReusesQtDecodePixelsAndRetires_data(){
    QTest::addColumn<int>("format");
    QTest::newRow("rgb32")<<int(QImage::Format_RGB32);
    QTest::newRow("argb32")<<int(QImage::Format_ARGB32);
    QTest::newRow("rgba64")<<int(QImage::Format_RGBA64);
    QTest::newRow("gray8")<<int(QImage::Format_Grayscale8);
    QTest::newRow("gray16")<<int(QImage::Format_Grayscale16);
  }
  void sourceRasterReusesQtDecodePixelsAndRetires(){
    QFETCH(int,format);QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);
    QCOMPARE(TileThumbnails::activeSourceRasterBytes(),qint64(0));
    QTemporaryDir files;const auto path=files.filePath("source.png");
    QImage source(1024,768,QImage::Format(format));source.fill(QColor(18,97,156,99));
    source.setPixelColor(20,30,QColor(228,81,54,173));
    source.setPixelColor(1000,760,QColor(4,221,90,26));
    source.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    source.setText("source-owner","tile-source-raster");QVERIFY(source.save(path));source={};
    QImageReader referenceReader(path);referenceReader.setAutoTransform(true);
    const auto reference=referenceReader.read();QVERIFY(!reference.isNull());
    QImageReader reader(path);reader.setAutoTransform(true);
    auto storage=TileThumbnails::sourceRaster(reader.size(),reader.imageFormat());QVERIFY(!storage.isNull());
    const auto pixels=storage.constBits();const auto allocated=TileThumbnails::activeSourceRasterBytes();
    QVERIFY(allocated>=storage.sizeInBytes());QVERIFY(reader.read(&storage));
    QCOMPARE(storage.constBits(),pixels);QCOMPARE(storage,reference);
    QCOMPARE(storage.colorSpace(),reference.colorSpace());QCOMPARE(storage.textKeys(),reference.textKeys());
    auto alias=storage;storage={};QCOMPARE(TileThumbnails::activeSourceRasterBytes(),allocated);
    alias={};QCOMPARE(TileThumbnails::activeSourceRasterBytes(),qint64(0));
    for(int side:{64,128,256,512}){
      QImageReader ordinary(path);ordinary.setAutoTransform(true);
      ordinary.setScaledSize(ordinary.size().scaled(side,side,Qt::KeepAspectRatio));
      const auto expected=ordinary.read();QVERIFY(!expected.isNull());
      QImageReader supplied(path);supplied.setAutoTransform(true);
      auto image=TileThumbnails::sourceRaster(supplied.size(),supplied.imageFormat());QVERIFY(!image.isNull());
      supplied.setScaledSize(supplied.size().scaled(side,side,Qt::KeepAspectRatio));
      QVERIFY(supplied.read(&image));QCOMPARE(image,expected);
      QCOMPARE(image.colorSpace(),expected.colorSpace());
      QCOMPARE(image.devicePixelRatio(),expected.devicePixelRatio());
      QCOMPARE(image.dotsPerMeterX(),expected.dotsPerMeterX());
      QCOMPARE(image.dotsPerMeterY(),expected.dotsPerMeterY());
      QCOMPARE(TileThumbnails::activeSourceRasterBytes(),qint64(0));
    }
  }
  void sourceRasterHonorsAllocationLimitsAndLastAlias(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);
    QCOMPARE(TileThumbnails::activeSourceRasterBytes(),qint64(0));
    QVERIFY(TileThumbnails::sourceRaster({},QImage::Format_RGB32).isNull());
    QVERIFY(TileThumbnails::sourceRaster(QSize(1048577,1),QImage::Format_RGB32).isNull());
    QVERIFY(TileThumbnails::sourceRaster(QSize(1048576,1048576),QImage::Format_RGBA64).isNull());
    QVERIFY(TileThumbnails::sourceRaster(QSize(1024,768),QImage::Format_Invalid).isNull());
    const int previous=QImageReader::allocationLimit();
    const auto restore=qScopeGuard([previous]{QImageReader::setAllocationLimit(previous);});
    QImageReader::setAllocationLimit(1);
    QVERIFY(TileThumbnails::sourceRaster(QSize(1024,768),QImage::Format_RGB32).isNull());
    QImageReader::setAllocationLimit(8);
    auto first=TileThumbnails::sourceRaster(QSize(1024,768),QImage::Format_RGB32);QVERIFY(!first.isNull());
    first.fill(Qt::red);auto alias=first;const auto bytes=TileThumbnails::activeSourceRasterBytes();
    first.fill(Qt::blue);QCOMPARE(first.pixelColor(0,0),QColor(Qt::blue));
    QCOMPARE(alias.pixelColor(0,0),QColor(Qt::red));
    QCOMPARE(TileThumbnails::activeSourceRasterBytes(),bytes);
    alias={};QCOMPARE(TileThumbnails::activeSourceRasterBytes(),qint64(0));
  }
  void localRasterQueueCancelsWithoutBlockingCachedPresentation(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);
    QTemporaryDir root,files;QVERIFY(RuntimePaths::initialize(root.path(),false));
    const auto path=files.filePath("local.png");QImage source(64,64,QImage::Format_ARGB32);
    source.fill(QColor(24,88,132));QVERIFY(source.save(path));const QFileInfo info(path);
    const auto key=FileThumbnailCache::identity(path,info.size(),info.lastModified().toMSecsSinceEpoch());
    TileThumbnails cache;cache.beginVisibleSet(1);
    cache.request(path,info.size(),info.lastModified().toMSecsSinceEpoch(),64);
    QTRY_COMPARE_WITH_TIMEOUT(cache.runningJobs(),0,15000);
    QCOMPARE(FileThumbnailCache::memory(key).image.pixelColor(0,0),QColor(24,88,132));
    auto *pool=qApp->findChild<QThreadPool *>("tileRasterWorkers");QVERIFY(pool);
    QCOMPARE(pool->maxThreadCount(),TileThumbnails::MaximumLocalRasterJobs);
    QSemaphore entered,release;
    const auto retire=qScopeGuard([&]{release.release(TileThumbnails::MaximumLocalRasterJobs);pool->waitForDone(15000);});
    for(int i=0;i<TileThumbnails::MaximumLocalRasterJobs;++i)
      pool->start([&]{entered.release();release.acquire();});
    QVERIFY(entered.tryAcquire(TileThumbnails::MaximumLocalRasterJobs,5000));
    FileThumbnailCache::clearMemory();const auto decoded=cache.sourceDecodes();
    cache.request(path,info.size(),info.lastModified().toMSecsSinceEpoch(),64);
    QVERIFY(cache.runningJobs()>0);
    QObject owner;bool ready=false;
    TileThumbnails::prepareCachedPresentation(&owner,{},QString(),QString(),
      [](const QVariantList &){return QVariantList();},[&]{ready=true;});
    QTRY_VERIFY(ready);cache.clear();
    release.release(TileThumbnails::MaximumLocalRasterJobs);
    QTRY_COMPARE_WITH_TIMEOUT(cache.runningJobs(),0,15000);
    QCOMPARE(cache.sourceDecodes(),decoded);QVERIFY(FileThumbnailCache::memory(key).image.isNull());
  }
  void retainedPixelsAreRevalidatedAfterAnEqualSizeAndMtimeReplacement(){
    QTemporaryDir root,files;QVERIFY(RuntimePaths::initialize(root.path(),false));FileThumbnailCache::clearMemory();
    const auto path=files.filePath("retained.bmp");QImage source(8,8,QImage::Format_RGB32);source.fill(Qt::red);QVERIFY(source.save(path));
    const QFileInfo original(path);const auto modified=original.lastModified();const auto bytes=original.size();
    const auto key=FileThumbnailCache::identity(path,bytes,modified.toMSecsSinceEpoch());
    QImage old(128,128,QImage::Format_ARGB32);old.fill(Qt::red);QByteArray proof;QThreadPool pool;
    pool.start([&]{proof=FileThumbnailCache::persist(path,key,old,128);});QVERIFY(pool.waitForDone(10000));
    FileThumbnailCache::remember(key,old,128,FileThumbnailCache::Validation::Presentation,proof);
    QTest::qWait(20);source.fill(Qt::blue);QVERIFY(source.save(path));
    QFile edit(path);QVERIFY(edit.open(QIODevice::ReadWrite));QVERIFY(edit.setFileTime(modified,QFileDevice::FileModificationTime));edit.close();
    QCOMPARE(QFileInfo(path).size(),bytes);QCOMPARE(QFileInfo(path).lastModified(),modified);
    TileThumbnails cache;cache.beginVisibleSet(1);QCOMPARE(cache.request(path,bytes,modified.toMSecsSinceEpoch(),64).pixelColor(0,0),QColor(Qt::red));QCOMPARE(cache.runningJobs(),0);
    FileThumbnailCache::revalidatePresentation(files.path());cache.request(path,bytes,modified.toMSecsSinceEpoch(),64);
    QTRY_COMPARE_WITH_TIMEOUT(cache.runningJobs(),0,15000);
    QCOMPARE(cache.request(path,bytes,modified.toMSecsSinceEpoch(),64).pixelColor(0,0),QColor(Qt::blue));
    QCOMPARE(FileThumbnailCache::memory(key).validation,FileThumbnailCache::Validation::Verified);QCOMPARE(cache.sourceDecodes(),quint64(1));
  }
  void cachedPresentationRunsWhileEveryDecoderLaneIsOccupied(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QObject owner;bool ready=false;
    TileThumbnails::prepareCachedPresentation(&owner,{},QString(),QString(),[](const QVariantList &){return QVariantList();},[&]{ready=true;});QTRY_VERIFY(ready);
    auto *pool=qApp->findChild<QThreadPool *>("tileThumbnailWorkers");QVERIFY(pool);
    QSemaphore entered,release;
    const auto retire=qScopeGuard([&]{release.release(TileThumbnails::MaximumWorkerJobs);pool->waitForDone(10000);});
    for(int i=0;i<TileThumbnails::MaximumWorkerJobs;++i)pool->start([&]{entered.release();release.acquire();});
    QVERIFY(entered.tryAcquire(TileThumbnails::MaximumWorkerJobs,5000));ready=false;
    TileThumbnails::prepareCachedPresentation(&owner,{},QString(),QString(),[](const QVariantList &){return QVariantList();},[&]{ready=true;});
    QTRY_VERIFY_WITH_TIMEOUT(ready,1000);QCOMPARE(TileThumbnails::activeWorkerJobs(),0);
  }
  void cachedBrowserProcessProbe(){
    const auto root=qEnvironmentVariable("FRAME_FIRST_PAINT_ROOT");if(root.isEmpty())QSKIP("Owned cold-process presentation probe only");
    const auto path=qEnvironmentVariable("FRAME_FIRST_PAINT_IMAGE");QVERIFY(RuntimePaths::initialize(root,false));
    const QFileInfo info(path);const auto key=FileThumbnailCache::identity(path,info.size(),info.lastModified().toMSecsSinceEpoch());
    QVERIFY(FileThumbnailCache::memory(key).image.isNull());
    class PaintProbe:public QObject {
    public:QString path,key;QStringList missingPaths;qint64 firstMissingCache=0,firstMissingPrepared=0;int frames=0;bool missing=false;
      bool eventFilter(QObject *object,QEvent *event)override{
        if(event->type()!=QEvent::Paint)return false;
        auto *widget=qobject_cast<QWidget *>(object);if(!widget)return false;
        auto *view=qobject_cast<FileTiles *>(widget->parentWidget());if(!view||view->viewport()!=widget||!view->model())return false;
        bool present=false;for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){
          const auto index=view->model()->index(row,view->modelColumn(),view->rootIndex());
          if(!view->visualRect(index).intersects(widget->rect())||index.data(FileModel::FolderRole).toBool())continue;
          const auto itemPath=index.data(FileModel::PathRole).toString();
          const auto itemKey=FileThumbnailCache::identity(itemPath,index.data(FileModel::BytesRole).toLongLong(),index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch());
          if(FileThumbnailCache::memory(itemKey).image.isNull()){if(!missing){firstMissingCache=FileThumbnailCache::memoryBytes();firstMissingPrepared=FileThumbnailCache::preparedMemoryBytes(view->window());}missing=true;if(!missingPaths.contains(itemPath))missingPaths.append(itemPath);}
          present|=itemPath==path;
        }
        if(!present)return false;
        ++frames;missing|=FileThumbnailCache::memory(key).image.isNull();return false;
      }
    } probe;
    probe.path=path;probe.key=key;qApp->installEventFilter(&probe);
    const auto remove=qScopeGuard([&]{qApp->removeEventFilter(&probe);});
    FileBrowser::State state;state.directory=info.absolutePath();state.mode=FileBrowser::Mode::Tiles;state.tileZoom=400;state.scrollIdentity=qEnvironmentVariable("FRAME_FIRST_PAINT_ANCHOR");state.sortColumn=FileModel::Name;state.sortOrder=Qt::AscendingOrder;
    FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,&state);browser.resize(qEnvironmentVariableIntValue("FRAME_FIRST_PAINT_COUNT")>1?1800:1000,680);
    browser.setAttribute(Qt::WA_ShowWithoutActivating);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QTRY_VERIFY(browser.settleRestoration());QTRY_VERIFY(probe.frames>0);
    QVERIFY2(!probe.missing,qPrintable(QStringLiteral("missing=%1 first=%2 firstCache=%3 firstPrepared=%4 cacheBytes=%5 preparedBytes=%6").arg(probe.missingPaths.size()).arg(probe.missingPaths.value(0)).arg(probe.firstMissingCache).arg(probe.firstMissingPrepared).arg(FileThumbnailCache::memoryBytes()).arg(FileThumbnailCache::preparedMemoryBytes(&browser))));
    auto *tiles=qobject_cast<FileTiles *>(browser.activeView());QVERIFY(tiles);
    auto *previews=tiles->findChild<TileThumbnails *>();QVERIFY(previews);QCOMPARE(previews->sourceDecodes(),quint64(0));
    browser.setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(!qobject_cast<FileTiles *>(browser.activeView()));
    FileThumbnailCache::clearMemory();probe.missing=false;probe.missingPaths.clear();probe.firstMissingCache=0;probe.firstMissingPrepared=0;const int before=probe.frames;
    browser.setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(qobject_cast<FileTiles *>(browser.activeView()));
    QTRY_VERIFY(probe.frames>before);QVERIFY2(!probe.missing,qPrintable(QStringLiteral("mode missing=%1 first=%2 firstCache=%3 firstPrepared=%4 cacheBytes=%5 preparedBytes=%6").arg(probe.missingPaths.size()).arg(probe.missingPaths.value(0)).arg(probe.firstMissingCache).arg(probe.firstMissingPrepared).arg(FileThumbnailCache::memoryBytes()).arg(FileThumbnailCache::preparedMemoryBytes(&browser))));
    const auto other=QDir(info.absolutePath()).filePath("other");QVERIFY(browser.navigate(other));QTRY_COMPARE(browser.directory(),other);QTRY_COMPARE(browser.activeView()->rootIndex().data(FileModel::IdentityRole).toString(),other);
    FileThumbnailCache::clearMemory();probe.missing=false;probe.missingPaths.clear();probe.firstMissingCache=0;probe.firstMissingPrepared=0;const int after=probe.frames;QVERIFY(browser.navigate(info.absolutePath()));
    QTRY_COMPARE(browser.directory(),info.absolutePath());QTRY_VERIFY(probe.frames>after);QVERIFY2(!probe.missing,qPrintable(QStringLiteral("navigation missing=%1 first=%2 firstCache=%3 firstPrepared=%4 cacheBytes=%5 preparedBytes=%6").arg(probe.missingPaths.size()).arg(probe.missingPaths.value(0)).arg(probe.firstMissingCache).arg(probe.firstMissingPrepared).arg(FileThumbnailCache::memoryBytes()).arg(FileThumbnailCache::preparedMemoryBytes(&browser))));
    QCOMPARE(qobject_cast<FileTiles *>(browser.activeView())->findChild<TileThumbnails *>()->sourceDecodes(),quint64(0));
  }
  void cachedPicturesAreReadyBeforeFirstContentPaintAcrossRestartModeAndDirectory_data(){
    QTest::addColumn<int>("pictures");QTest::addColumn<bool>("native");
    QTest::newRow("single")<<1<<false;QTest::newRow("full-cache-boundary")<<32<<false;
    QTest::newRow("exr-middle-of-row-anchor")<<32<<true;
  }
  void cachedPicturesAreReadyBeforeFirstContentPaintAcrossRestartModeAndDirectory(){
    QFETCH(int,pictures);QFETCH(bool,native);
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QTemporaryDir root,files;
    QVERIFY(RuntimePaths::initialize(root.path(),false));QVERIFY(QDir(files.path()).mkdir("other"));
    const auto extension=native?QString(".exr"):QString(".png");const auto path=files.filePath("cached"+extension);
    QImage image(256,256,QImage::Format_ARGB32);image.fill(Qt::magenta);
    const auto source=QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../assets/exr/2by2.exr");
    QVERIFY(native?QFile::copy(source,path):image.save(path));
    const QFileInfo info(path);const auto key=FileThumbnailCache::identity(path,info.size(),info.lastModified().toMSecsSinceEpoch());
    QThreadPool pool;pool.start([&]{FileThumbnailCache::persist(path,key,image,1024);});QVERIFY(pool.waitForDone(10000));
    for(int i=1;i<pictures;++i){const auto other=files.filePath(QString("more%1").arg(i,3,10,QChar('0'))+extension);QVERIFY(native?QFile::copy(source,other):image.save(other));
      const QFileInfo otherInfo(other);const auto otherKey=FileThumbnailCache::identity(other,otherInfo.size(),otherInfo.lastModified().toMSecsSinceEpoch());
      pool.start([other,otherKey,image]{FileThumbnailCache::persist(other,otherKey,image,1024);});}
    QVERIFY(pool.waitForDone(15000));
    QProcess child;child.setProcessChannelMode(QProcess::MergedChannels);auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_FIRST_PAINT_ROOT",root.path());environment.insert("FRAME_FIRST_PAINT_IMAGE",path);environment.insert("FRAME_FIRST_PAINT_COUNT",QString::number(pictures));
    if(native)environment.insert("FRAME_FIRST_PAINT_ANCHOR",files.filePath("more002.exr"));
    child.setProcessEnvironment(environment);const auto report=root.filePath("cold-child.txt");child.start(QCoreApplication::applicationFilePath(),{"cachedBrowserProcessProbe","-o",report+",txt"});
    QVERIFY(child.waitForFinished(30000));auto output=child.readAllStandardOutput();QFile reportFile(report);if(reportFile.open(QIODevice::ReadOnly))output+=reportFile.readAll();
    qInfo("cold-presentation-child exit=%d status=%d output=%s",child.exitCode(),int(child.exitStatus()),output.constData());
    QVERIFY2(child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0,output.constData());
  }
  void queuedCompletionsDoNotPinRetiredRasters_data(){
    QTest::addColumn<bool>("native");
    QTest::newRow("local-png")<<false;QTest::newRow("native-exr")<<true;
  }
  void queuedCompletionsDoNotPinRetiredRasters(){
    QFETCH(bool,native);QTemporaryDir files;QVERIFY(files.isValid());
    const auto path=files.filePath(native?"queued.exr":"queued.png");
    if(native){
      const auto fixture=QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../assets/exr/2by2.exr");
      QVERIFY2(QFile::copy(fixture,path),qPrintable(fixture));
    }else {QImage source(64,64,QImage::Format_ARGB32);source.fill(Qt::blue);QVERIFY(source.save(path));}
    // Diagnostic eviction verifies ownership, not a low-memory acceptance sample.
    FileThumbnailCache::clearMemory();auto cache=std::make_unique<TileThumbnails>();
    const auto cleanup=qScopeGuard([&]{cache.reset();QCoreApplication::sendPostedEvents(qApp,QEvent::MetaCall);FileThumbnailCache::clearMemory();});
    cache->beginVisibleSet(1);QVERIFY(cache->request(path,1,1,64).isNull());
    if(native)QCoreApplication::sendPostedEvents(cache.get(),QEvent::MetaCall);
    auto *pool=qApp->findChild<QThreadPool *>(native?"tileThumbnailWorkers":"tileRasterWorkers");QVERIFY(pool);
    // Join only this owned worker; deliberately do not deliver GUI completions yet.
    QVERIFY(pool->waitForDone(10000));QVERIFY(cache->runningJobs()>0);
    const auto key=FileThumbnailCache::identity(path,1,1);
    QImage image=FileThumbnailCache::memory(key).image;QVERIFY(!image.isNull());
    const auto pixel=image.pixel(0,0);FileThumbnailCache::clearMemory();
    const bool detachedBeforeOwnerRetired=image.isDetached();cache.reset();
    const bool detachedAfterOwnerRetired=image.isDetached();
    QCoreApplication::sendPostedEvents(qApp,QEvent::MetaCall);
    QCOMPARE(TileThumbnails::activeWorkerJobs(),0);QVERIFY(image.isDetached());QCOMPARE(image.pixel(0,0),pixel);
    QVERIFY2(detachedBeforeOwnerRetired,"An unused queued completion retained an evicted preview raster");
    QVERIFY2(detachedAfterOwnerRetired,"A retired view left an unused raster pinned until GUI delivery");
  }
  void largeRasterFixtureChildProbe(){
    const auto path=qEnvironmentVariable("FRAME_RASTER_FIXTURE_OUTPUT");
    if(path.isEmpty())QSKIP("Owned fixture generator only");
    QImage source(4096,2048,QImage::Format_ARGB32);source.fill(QColor(20,101,203,127));
    QVERIFY(source.save(path));
    QImage smaller(800,800,QImage::Format_ARGB32);smaller.fill(QColor(20,101,203,127));
    QVERIFY(smaller.save(path+".small.png"));
  }
  void largeUnscaledRasterKeepsMainProcessTransientMemoryBoundedAndReusesPreview(){
    QTemporaryDir files;const auto path=files.filePath("large-alpha.png");
    QProcess generator;auto environment=QProcessEnvironment::systemEnvironment();
    environment.insert("FRAME_RASTER_FIXTURE_OUTPUT",path);generator.setProcessEnvironment(environment);
    generator.start(QCoreApplication::applicationFilePath(),{"largeRasterFixtureChildProbe","-o","-,txt"});
    QTRY_COMPARE_WITH_TIMEOUT(generator.state(),QProcess::NotRunning,30000);
    QVERIFY2(generator.exitStatus()==QProcess::NormalExit&&generator.exitCode()==0,generator.readAllStandardOutput().constData());
    QImageReader reader(path);QCOMPARE(reader.size(),QSize(4096,2048));QVERIFY(!reader.supportsOption(QImageIOHandler::ScaledSize));
    ProcessStatsBackend stats;const auto before=stats.sample(false,true,false).value("memoryDetails").toMap();
    ThumbnailMemoryEvidence peak(0);TileThumbnails cache;cache.beginVisibleSet(1);const QFileInfo file(path);
    cache.request(path,file.size(),1,1024);QTRY_COMPARE_WITH_TIMEOUT(cache.runningJobs(),0,15000);
    const auto image=cache.request(path,file.size(),1,1024);QCOMPARE(image.size(),QSize(1024,512));
    QImage expected(1,1,QImage::Format_ARGB32_Premultiplied);expected.fill(QColor(20,101,203,127));
    QCOMPARE(image.pixel(0,0),expected.pixel(0,0));QCOMPARE(image.pixel(1023,511),expected.pixel(0,0));
    const auto raster=image.cacheKey();cache.clear();QCOMPARE(cache.request(path,file.size(),1,256).cacheKey(),raster);
    QCOMPARE(cache.sourceDecodes(),quint64(1));QCOMPARE(cache.runningJobs(),0);
    const auto smaller=path+".small.png";const QFileInfo smallFile(smaller);cache.beginVisibleSet(1);
    cache.request(smaller,smallFile.size(),1,1024);QTRY_COMPARE_WITH_TIMEOUT(cache.runningJobs(),0,15000);
    QCOMPARE(cache.request(smaller,smallFile.size(),1,1024).size(),QSize(800,800));
    const auto report=evidencePath("large-raster-observed-peaks.json");QVERIFY(peak.write(report));
    QFile evidence(report);QVERIFY(evidence.open(QIODevice::ReadOnly));
    const auto maxima=QJsonDocument::fromJson(evidence.readAll()).object().value("observedMaxima").toObject();
    qInfo()<<"large-raster-before"<<before<<"observed-maxima"<<maxima;
    // The old GUI-worker full decode alone expanded this fixture to32MiB.
    // Admit the bounded final raster, IPC buffer, native codec and MIME startup.
    QVERIFY(maxima.value("ws_private").toDouble()-before.value("ws_private").toDouble()<=16.);
  }
  void persistentArtworkChildProbe(){
    const auto root=qEnvironmentVariable("FRAME_ICON_CACHE_PROBE_ROOT");
    if(root.isEmpty())QSKIP("Owned restart fixture only");
    QVERIFY(RuntimePaths::initialize(root,false));auto *icons=SystemFileIcons::instance();
    bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY(ready);
    QCOMPARE(icons->submittedJobs(),quint64(0));
    QVERIFY(!icons->request("@computer",true,64,false).isNull());
    QCOMPARE(icons->submittedJobs(),quint64(0));
  }
  void previewExitCacheProcessProbe(){
    const auto root=qEnvironmentVariable("FRAME_PREVIEW_EXIT_ROOT");if(root.isEmpty())QSKIP("Owned preview shutdown/restart probe only");
    QVERIFY(RuntimePaths::initialize(root,false));const auto files=qEnvironmentVariable("FRAME_PREVIEW_EXIT_FILES");
    if(qEnvironmentVariable("FRAME_PREVIEW_EXIT_MODE")=="write"){
      auto *pool=new QThreadPool(qApp);pool->setMaxThreadCount(1);
      for(int i=0;i<24;++i){const auto path=QDir(files).filePath(QString("%1.png").arg(i));const QFileInfo info(path);
        const auto key=FileThumbnailCache::identity(path,info.size(),info.lastModified().toMSecsSinceEpoch());
        QImage image(64,64,QImage::Format_ARGB32);image.fill(QColor::fromHsl(i*13,190,120));
        pool->start([path,key,image]{FileThumbnailCache::persist(path,key,image,64);});
      }
    }else {
      bool restored=true;QThreadPool pool;pool.start([&]{for(int i=0;i<24;++i){const auto path=QDir(files).filePath(QString("%1.png").arg(i));const QFileInfo info(path);
        const auto key=FileThumbnailCache::identity(path,info.size(),info.lastModified().toMSecsSinceEpoch());
        const auto cached=FileThumbnailCache::disk(path,key,64);restored&=!cached.image.isNull()&&cached.image.pixel(0,0)==QColor::fromHsl(i*13,190,120).rgba();
      }});QVERIFY(pool.waitForDone(15000));QVERIFY(restored);
    }
  }
  void previewPersistenceSurvivesImmediateShutdownAndColdRestart(){
    QTemporaryDir root,files;QImage image(64,64,QImage::Format_ARGB32);image.fill(Qt::red);
    for(int i=0;i<24;++i)QVERIFY(image.save(files.filePath(QString("%1.png").arg(i))));
    for(const auto &mode:{QString("write"),QString("read")}){
      QProcess child;child.setProcessChannelMode(QProcess::MergedChannels);auto env=QProcessEnvironment::systemEnvironment();
      env.insert("FRAME_PREVIEW_EXIT_ROOT",root.path());env.insert("FRAME_PREVIEW_EXIT_FILES",files.path());env.insert("FRAME_PREVIEW_EXIT_MODE",mode);child.setProcessEnvironment(env);
      const auto report=root.filePath(mode+".txt");child.start(QCoreApplication::applicationFilePath(),{"previewExitCacheProcessProbe","-o",report+",txt"});
      QVERIFY(child.waitForFinished(15000));QFile log(report);QVERIFY(log.open(QIODevice::ReadOnly));const auto output=log.readAll()+child.readAllStandardOutput();
      QVERIFY2(child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0,output.constData());
    }
  }
  void iconBurstCacheProcessProbe(){
    const auto root=qEnvironmentVariable("FRAME_ICON_BURST_ROOT");if(root.isEmpty())QSKIP("Owned icon-cache shutdown/restart probe only");
    QVERIFY(RuntimePaths::initialize(root,false));QIcon::setThemeName(qEnvironmentVariable("FRAME_ICON_BURST_THEME"));
    auto *icons=SystemFileIcons::instance();bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY(ready);
    if(qEnvironmentVariable("FRAME_ICON_BURST_MODE")=="write"){
      for(int i=0;i<24;++i){const auto kind=QString("type:cacheburst%1").arg(i),key=kind+'|'+QIcon::themeName();
        QImage image(64,64,QImage::Format_ARGB32);image.fill(QColor::fromHsl((i*13)%360,190,120));
        const int charge=qMax(1,int((image.sizeInBytes()+key.size()*2+128+1023)/1024));
        icons->m_cache.insert(key,new SystemFileIcons::Entry{image,64,icons->m_revision},charge);icons->persist(key,kind,image,64);
      }
      QCOMPARE(icons->m_diskWrites,2);QVERIFY(!icons->m_dirtyWrites.isEmpty());
      // Return immediately: QApplication shutdown must drain the queued values.
    }else {
      const auto submitted=icons->submittedJobs();
      for(int i=0;i<24;++i){const auto image=icons->request(QString("file.cacheburst%1").arg(i),false,64,false);
        QVERIFY2(!image.isNull(),qPrintable(QString("Lost persisted icon %1").arg(i)));
        QCOMPARE(image.pixel(0,0),QColor::fromHsl((i*13)%360,190,120).rgba());
      }
      QCOMPARE(icons->submittedJobs(),submitted);
    }
  }
  void burstArtworkPersistenceSurvivesImmediateShutdownAndColdRestart(){
    QTemporaryDir root;const auto theme=QIcon::themeName();
    for(const auto &mode:{QString("write"),QString("read")}){
      QProcess child;child.setProcessChannelMode(QProcess::MergedChannels);auto environment=QProcessEnvironment::systemEnvironment();
      environment.insert("FRAME_ICON_BURST_ROOT",root.path());environment.insert("FRAME_ICON_BURST_THEME",theme);environment.insert("FRAME_ICON_BURST_MODE",mode);child.setProcessEnvironment(environment);
      const auto report=root.filePath(mode+".txt");child.start(QCoreApplication::applicationFilePath(),{"iconBurstCacheProcessProbe","-o",report+",txt"});
      QVERIFY(child.waitForFinished(15000));QFile log(report);QVERIFY(log.open(QIODevice::ReadOnly));const auto output=log.readAll()+child.readAllStandardOutput();
      QVERIFY2(child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0,output.constData());
    }
  }
  void persistentArtworkIsAvailableBeforeTheFirstNativeRequestAfterRestart(){
    auto *icons=SystemFileIcons::instance();QTRY_COMPARE(icons->runningJobs(),0);
    QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
    bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY(ready);
    QTRY_VERIFY(!icons->request("@computer",true,64).isNull());QTRY_COMPARE(icons->runningJobs(),0);
    QProcess child;auto environment=QProcessEnvironment::systemEnvironment();
    environment.insert("FRAME_ICON_CACHE_PROBE_ROOT",root.path());child.setProcessEnvironment(environment);
    child.start(QCoreApplication::applicationFilePath(),{"persistentArtworkChildProbe","-o","-,txt"});
    QTRY_COMPARE_WITH_TIMEOUT(child.state(),QProcess::NotRunning,30000);
    QVERIFY2(child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0,child.readAllStandardOutput().constData());
  }
  void startupSnapshotWaitsForPersistedSystemArtwork_data(){
    QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
  }
  void startupSnapshotWaitsForPersistedSystemArtwork(){
    QFETCH(int,mode);QTemporaryDir root,files;QVERIFY(root.isValid()&&files.isValid());
    const auto previousRoot=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{if(QFileInfo(previousRoot).isDir())RuntimePaths::initialize(previousRoot,false);});
    QVERIFY(RuntimePaths::initialize(root.path(),false));const auto path=files.filePath("cached.json");
    QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("{}");file.close();
    FileBrowser::State saved;
    {
      FileBrowser original;original.resize(850,600);original.show();QVERIFY(QTest::qWaitForWindowExposed(&original));
      QVERIFY(original.navigate(files.path()));QTRY_VERIFY(original.settleRestoration());original.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(original.settleRestoration());
      const auto screen=FileStartupSnapshot::capture(original.localFiles(),original.activeView(),files.path(),original.state().tileZoom);
      saved=original.state();saved.rows=FileStartupSnapshot::decode(screen,files.path());QVERIFY(saved.rows&&saved.rows->startupPreview);
    }
    auto *icons=SystemFileIcons::instance();QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
    bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY(ready);
    const QString kind="type:json",key=kind+'|'+QIcon::themeName();QImage expected(256,256,QImage::Format_ARGB32_Premultiplied);expected.fill(QColor(19,127,211));
    const int charge=qMax(1,int((expected.sizeInBytes()+key.size()*2+128+1023)/1024));
    const auto contentStamp=QFileInfo(path).lastModified().toMSecsSinceEpoch();
    icons->m_cache.insert(key,new SystemFileIcons::Entry{expected,256,icons->m_revision,{},contentStamp},charge);icons->persist(key,kind,expected,256);
    QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);icons->m_cache.clear();icons->m_diskReady=false;
    ArtworkWorkerBlock workerBlock(qApp);
    QVERIFY(workerBlock.valid());
    bool workersBlocked=false;
    icons->whenCacheReady(this,[&]{
      workersBlocked=workerBlock.start();
    });
    FileBrowser restored(nullptr,nullptr,FileBrowser::Presentation::Browser,&saved);restored.resize(850,600);
    class FirstPaint final:public QObject {public:FileBrowser *browser=nullptr;QString path;bool seen=false;QImage image;
      bool eventFilter(QObject *object,QEvent *event)override{
        if(!seen&&event->type()==QEvent::Paint&&browser->activeView()&&object==browser->activeView()->viewport()){
          seen=true;image=SystemFileIcons::instance()->request(path,false,64,false);
        }return false;
      }
    } observer;observer.browser=&restored;observer.path=path;qApp->installEventFilter(&observer);
    const auto removeObserver=qScopeGuard([&]{qApp->removeEventFilter(&observer);});
    restored.show();QTRY_VERIFY_WITH_TIMEOUT(observer.seen,5000);QVERIFY(workersBlocked);QCOMPARE(observer.image,expected);
    workerBlock.release();QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);QVERIFY(!icons->request(path,false,64,false).isNull());
  }
  void perItemArtworkSurvivesMetadataReplacement(){
#ifndef Q_OS_WIN
    QSKIP("Windows per-item shell artwork");
#else
    QTemporaryDir files;QVERIFY(files.isValid());auto *icons=SystemFileIcons::instance();
    icons->ensurePersistentCache();QTRY_VERIFY_WITH_TIMEOUT(icons->cacheReady(),15000);
    for(const auto *name:{"sample.lnk","sample.url","sample.appref-ms","sample.library-ms","sample.search-ms","sample.ico","sample.icl","sample.cpl","sample.msc","sample.scr","sample.dll","sample.exe"}){
      const auto path=files.filePath(name);const auto kind=QString(name).endsWith(".exe")?"application:":"item:";
      const auto key=QString(kind)+LocalFiles::pathIdentity(path)+'|'+QIcon::themeName();
      QImage image(32,32,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::red);
      icons->m_cache.insert(key,new SystemFileIcons::Entry{image,64,icons->m_revision,{},111},5);
      QCOMPARE(icons->request(path,false,64,false,111),image);
      QVERIFY(icons->request(path,false,64,false,222).isNull());
      QVERIFY(icons->request(path.toUpper(),false,64,false,222).isNull());
      QVERIFY(icons->request(QDir::toNativeSeparators(path),false,64,false,222).isNull());
      QVERIFY(icons->request(files.filePath(QString("./")+name),false,64,false,222).isNull());
    }
#endif
  }
  void legacyPerItemArtworkCacheUsesTheSharedPathIdentity(){
#ifndef Q_OS_WIN
    QSKIP("Windows per-item shell artwork");
#else
    QTemporaryDir root,files;QVERIFY(root.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(root.path(),false));
    auto *icons=SystemFileIcons::instance();bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
    const auto path=files.filePath("old.lnk"),kind="item:"+path,key=kind+'|'+QIcon::themeName()+"|111";
    QImage image(64,64,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::red);bool saved=false;QThreadPool worker;
    worker.start([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),icons->m_diskStamp,image,64,{{"cacheKey",key},{"kind",kind}});});
    QVERIFY(worker.waitForDone(15000));QVERIFY(saved);icons->m_cache.clear();icons->m_diskReady=false;ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
    QCOMPARE(icons->request(path.toUpper(),false,64,false,111),image);QCOMPARE(icons->request(QDir::toNativeSeparators(path),false,64,false,111),image);
#endif
  }
  void cachedTypeArtworkIgnoresIndividualFileStamps(){
    auto *icons=SystemFileIcons::instance();bool cacheReady=false;icons->whenCacheReady(this,[&]{cacheReady=true;});QTRY_VERIFY_WITH_TIMEOUT(cacheReady,15000);
    const QString key="type:png|"+QIcon::themeName();QImage image(128,128,QImage::Format_ARGB32);image.fill(Qt::red);
    icons->m_cache.insert(key,new SystemFileIcons::Entry{image,128,icons->m_revision,{},123},65);const auto before=icons->submittedJobs();bool ready=false;
    icons->preparePresentation({QVariantMap{{"path","a.png"},{"modified",1},{"side",64}},QVariantMap{{"path","b.png"},{"modified",2},{"side",128}}},this,[]{return true;},[&]{ready=true;});
    QVERIFY(ready);QCOMPARE(icons->submittedJobs(),before);icons->m_cache.remove(key);
  }
  void visibleShortcutArtworkPublishesOneAtomicBatch(){QTemporaryDir root,files;QVERIFY(root.isValid()&&files.isValid());const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(root.path(),false));auto *icons=SystemFileIcons::instance();bool cacheReady=false;icons->whenCacheReady(this,[&]{cacheReady=true;});QTRY_VERIFY_WITH_TIMEOUT(cacheReady,15000);QVariantList items;QStringList paths;for(int i=0;i<24;++i){const auto path=files.filePath(QString("Item-%1.url").arg(i));QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QVERIFY(file.write("[InternetShortcut]\nURL=https://example.invalid/\n")>0);file.close();paths.append(path);items.append(QVariantMap{{"path",path},{"modified",QFileInfo(path).lastModified().toMSecsSinceEpoch()},{"side",64}});}QVariantMap first,second;QThreadPool session;session.setMaxThreadCount(1);session.start([&]{const QVariantList request{QVariantMap{{"path",paths.first()},{"kind","item:"+LocalFiles::pathIdentity(paths.first())},{"side",64}}};const auto cancel=std::make_shared<std::atomic_bool>(false);first=FileShellCommands::readArtworkBatchInWorker(request,cancel);second=FileShellCommands::readArtworkBatchInWorker(request,cancel);});QVERIFY(session.waitForDone(15000));QVERIFY(first.value("ok").toBool()&&second.value("ok").toBool());QVERIFY(first.value("helperPid").toLongLong()>0);QCOMPARE(second.value("helperPid"),first.value("helperPid"));QSignalSpy changed(icons,&SystemFileIcons::changed);bool ready=false;icons->preparePresentation(items,this,[]{return true;},[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);QCOMPARE(changed.count(),1);for(const auto &path:paths)QVERIFY(!icons->request(path,false,64,false,QFileInfo(path).lastModified().toMSecsSinceEpoch()).isNull());QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);icons->m_cache.clear();changed.clear();ready=false;icons->preparePresentation(items,this,[]{return true;},[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);QCOMPARE(changed.count(),1);for(const auto &path:paths){const auto key=shortcutArtworkKey(path);const auto *entry=icons->m_cache.object(key);QVERIFY(entry);QCOMPARE(entry->persistedStamp,icons->m_diskStamp);}}
  void firstFrameRestoresPerFileShortcutIcons_data(){
    QTest::addColumn<int>("mode");QTest::addColumn<bool>("retained");
    for(int mode=0;mode<3;++mode)for(bool retained:{false,true})QTest::newRow(qPrintable(QString("mode-%1-retained-%2").arg(mode).arg(retained)))<<mode<<retained;
  }
  void firstFrameWaitsForUncachedShortcutArtwork_data(){firstFrameRestoresPerFileShortcutIcons_data();}
  void firstFrameWaitsForUncachedShortcutArtwork(){
#ifndef Q_OS_WIN
    QSKIP("Windows per-file Shell shortcut artwork");
#else
    QFETCH(int,mode);QFETCH(bool,retained);QTemporaryDir root,files;const auto previousRoot=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{if(QFileInfo(previousRoot).isDir())RuntimePaths::initialize(previousRoot,false);});QVERIFY(RuntimePaths::initialize(root.path(),false));
    const auto init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(init)||init==RPC_E_CHANGED_MODE);const auto uninitialize=qScopeGuard([&]{if(SUCCEEDED(init))CoUninitialize();});
    const auto path=files.filePath("uncached.lnk"),native=QDir::toNativeSeparators(path),target=QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    IShellLinkW *link=nullptr;QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
    QVERIFY(SUCCEEDED(link->SetPath(reinterpret_cast<LPCWSTR>(target.utf16()))));IPersistFile *persist=nullptr;QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));
    QVERIFY(SUCCEEDED(persist->Save(reinterpret_cast<LPCOLESTR>(native.utf16()),TRUE)));persist->Release();link->Release();
    FileBrowser::State saved;
    {FileBrowser browser;browser.resize(850,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
      browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());
      saved=browser.state();saved.rows=FileStartupSnapshot::decode(FileStartupSnapshot::capture(browser.localFiles(),browser.activeView(),files.path(),saved.tileZoom),files.path());QVERIFY(saved.rows);}
    auto *icons=SystemFileIcons::instance();QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);bool cleared=false;QThreadPool pool;
    pool.start([&]{cleared=FileImageCacheStore::clear(FileImageCacheStore::Domain::Icons);});QVERIFY(pool.waitForDone(15000));QVERIFY(cleared);
    icons->m_cache.clear();icons->m_diskReady=false;if(!retained)saved.rows.reset();
    FileBrowser restored(nullptr,nullptr,FileBrowser::Presentation::Browser,&saved);restored.resize(850,600);
    class FirstRow final:public QObject {public:FileBrowser *browser=nullptr;QString path;bool seen=false,ready=false;
      bool eventFilter(QObject *object,QEvent *event)override{
        if(seen||event->type()!=QEvent::Paint||!browser->activeView()||object!=browser->activeView()->viewport())return false;
        auto *view=browser->activeView();for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){const auto index=view->model()->index(row,0,view->rootIndex());
          if(index.data(FileModel::PathRole).toString()!=path||!view->visualRect(index).intersects(view->viewport()->rect()))continue;
          seen=true;const auto stamp=index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch();ready=!SystemFileIcons::instance()->request(path,false,64,false,stamp).isNull();break;
        }return false;
      }
    } observer;observer.browser=&restored;observer.path=path;qApp->installEventFilter(&observer);const auto remove=qScopeGuard([&]{qApp->removeEventFilter(&observer);});
    restored.show();QTRY_VERIFY_WITH_TIMEOUT(observer.seen,30000);QVERIFY2(observer.ready,"The first populated frame used fallback while native shortcut artwork was available");
#endif
  }
  void inspectUserShortcutArtworkCache(){
#ifndef Q_OS_WIN
    QSKIP("Windows shortcut cache diagnostic");
#else
    const auto root=qEnvironmentVariable("FRAME_ICON_INSPECT_ROOT"),directory=qEnvironmentVariable("FRAME_ICON_INSPECT_DIRECTORY");
    if(root.isEmpty()||directory.isEmpty())QSKIP("Explicit read-only cache diagnostic only");
    QVERIFY(RuntimePaths::initialize(root,false));auto *icons=SystemFileIcons::instance();bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
    const auto names=QDir(directory).entryList({"*.lnk"},QDir::AllEntries|QDir::NoDotAndDotDot);int total=0,hits=0,older=0,caseOnly=0,absent=0;
    for(const auto &name:names){const auto path=QDir::fromNativeSeparators(QDir(directory).filePath(name));const auto native=QDir::toNativeSeparators(path);WIN32_FILE_ATTRIBUTE_DATA data{};
      if(!GetFileAttributesExW(reinterpret_cast<LPCWSTR>(native.utf16()),GetFileExInfoStandard,&data)||(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))continue;
      const quint64 ticks=(quint64(data.ftLastWriteTime.dwHighDateTime)<<32)|data.ftLastWriteTime.dwLowDateTime;
      const qint64 stamp=qint64(ticks/10000)-11644473600000LL;++total;
      if(!icons->request(path,false,64,false,stamp).isNull()){++hits;continue;}
      const auto prefix="item:"+path+'|'+QIcon::themeName()+'|',exact=prefix+QString::number(stamp);bool foundOlder=false,foundCase=false;
      for(const auto &key:icons->m_cache.keys()){foundOlder|=key.startsWith(prefix);foundCase|=key.compare(exact,Qt::CaseInsensitive)==0;}
      if(foundCase)++caseOnly;else if(foundOlder)++older;else ++absent;
    }
    QHash<QByteArray,FileImageCacheStore::IndexEntry> disk;QThreadPool pool;pool.start([&]{disk=FileImageCacheStore::index(FileImageCacheStore::Domain::Icons);});QVERIFY(pool.waitForDone(15000));int current=0;for(const auto &entry:disk)current+=entry.stamp==icons->m_diskStamp;
    qInfo()<<"shortcut-cache-diagnostic"<<"entries"<<total<<"hits"<<hits<<"case-only"<<caseOnly<<"older"<<older<<"absent"<<absent<<"cache-bytes"<<icons->cachedBytes()<<"disk-records"<<disk.size()<<"current-records"<<current<<"theme"<<QIcon::themeName();
#endif
  }
  void firstFrameOfRealShortcutDirectory(){
#ifndef Q_OS_WIN
    QSKIP("Windows Shell shortcut artwork");
#else
    const auto directory=qEnvironmentVariable("FRAME_ICON_INSPECT_DIRECTORY");if(directory.isEmpty())QSKIP("Explicit read-only directory diagnostic only");
    QTemporaryDir root;const auto previousRoot=RuntimePaths::applicationRoot(),requestedRoot=qEnvironmentVariable("FRAME_ICON_INSPECT_ROOT");const auto restore=qScopeGuard([&]{if(QFileInfo(previousRoot).isDir())RuntimePaths::initialize(previousRoot,false);});
    QVERIFY(RuntimePaths::initialize(requestedRoot.isEmpty()?root.path():requestedRoot,false));FileBrowser::State saved;saved.directory=QDir::fromNativeSeparators(directory);saved.mode=FileBrowser::Mode::Tree;
    FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,&saved);browser.resize(950,900);
    class Frame final:public QObject {public:FileBrowser *browser=nullptr;int count=0,missing=0;bool seen=false;
      bool eventFilter(QObject *object,QEvent *event)override{
        if(seen||event->type()!=QEvent::Paint||!browser->activeView()||object!=browser->activeView()->viewport())return false;
        auto *view=browser->activeView();if(!browser->localFiles()->isDirectoryLoaded(browser->directory()))return false;
        for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){const auto index=view->model()->index(row,0,view->rootIndex());const auto path=index.data(FileModel::PathRole).toString();
          if(!path.endsWith(".lnk",Qt::CaseInsensitive)||!view->visualRect(index).intersects(view->viewport()->rect()))continue;
          ++count;const auto stamp=index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch();if(SystemFileIcons::instance()->request(path,false,64,false,stamp).isNull())++missing;
        }
        if(count)seen=true;return false;
      }
    } frame;frame.browser=&browser;qApp->installEventFilter(&frame);const auto remove=qScopeGuard([&]{qApp->removeEventFilter(&frame);});
    browser.show();QTRY_VERIFY_WITH_TIMEOUT(frame.seen,60000);qInfo()<<"real-shortcut-first-frame"<<"visible"<<frame.count<<"missing"<<frame.missing;QCOMPARE(frame.missing,0);QTRY_COMPARE_WITH_TIMEOUT(SystemFileIcons::instance()->runningJobs(),0,15000);
#endif
  }
  void firstFrameRestoresPerFileShortcutIcons(){
#ifndef Q_OS_WIN
    QSKIP("Windows per-file Shell shortcut artwork");
#else
    QFETCH(int,mode);QFETCH(bool,retained);QTemporaryDir root,files;QVERIFY(root.isValid()&&files.isValid());
    const auto previousRoot=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{if(QFileInfo(previousRoot).isDir())RuntimePaths::initialize(previousRoot,false);});
    QVERIFY(RuntimePaths::initialize(root.path(),false));QHash<QString,QImage> expected;QHash<QString,qint64> stamps;
    const auto init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(init)||init==RPC_E_CHANGED_MODE);
    const auto uninitialize=qScopeGuard([&]{if(SUCCEEDED(init))CoUninitialize();});
    for(int i=0;i<3;++i){const auto path=files.filePath(QString("link-%1.lnk").arg(i));const auto native=QDir::toNativeSeparators(path);
      IShellLinkW *link=nullptr;QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
      const auto target=QDir::toNativeSeparators(QCoreApplication::applicationFilePath());QVERIFY(SUCCEEDED(link->SetPath(reinterpret_cast<LPCWSTR>(target.utf16()))));
      IPersistFile *persist=nullptr;QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));QVERIFY(SUCCEEDED(persist->Save(reinterpret_cast<LPCOLESTR>(native.utf16()),TRUE)));
      persist->Release();link->Release();expected.insert(path,{});}
    FileBrowser::State saved;
    {FileBrowser browser;browser.resize(850,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
      browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());
      const auto screen=FileStartupSnapshot::capture(browser.localFiles(),browser.activeView(),files.path(),browser.state().tileZoom);
      saved=browser.state();saved.rows=FileStartupSnapshot::decode(screen,files.path());QVERIFY(saved.rows&&saved.rows->startupPreview);
      for(auto it=expected.cbegin();it!=expected.cend();++it){const auto index=browser.localFiles()->index(it.key());QVERIFY(index.isValid());
        stamps.insert(it.key(),index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch());QVERIFY(stamps.value(it.key())!=0);}}
    auto *icons=SystemFileIcons::instance();QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY(ready);
    for(auto it=expected.begin();it!=expected.end();++it){
      const auto kind="item:"+LocalFiles::pathIdentity(it.key()),key=kind+'|'+QIcon::themeName();
      const auto image=icons->request(it.key(),false,64,false,stamps.value(it.key()));QVERIFY(!image.isNull());it.value()=image;
      const int charge=qMax(1,int((image.sizeInBytes()+key.size()*2+128+1023)/1024));
      icons->m_cache.insert(key,new SystemFileIcons::Entry{image,64,icons->m_revision,{},stamps.value(it.key())},charge);icons->persist(key,kind,image,64);
    }
    QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);icons->m_cache.clear();icons->m_diskReady=false;
    bool loaded=false;icons->whenCacheReady(this,[&]{loaded=true;});QTRY_VERIFY_WITH_TIMEOUT(loaded,15000);
    for(auto it=expected.begin();it!=expected.end();++it){it.value()=icons->request(it.key(),false,64,false,stamps.value(it.key()));QVERIFY(!it.value().isNull());}
    icons->m_cache.clear();icons->m_diskReady=false;icons->m_warming=true;if(!retained)saved.rows.reset();
    bool simulated=true;const auto releaseSimulated=qScopeGuard([&]{if(simulated){icons->m_warming=false;icons->ensurePersistentCache();}});
    FileBrowser restored(nullptr,nullptr,FileBrowser::Presentation::Browser,&saved);restored.resize(850,600);
    class FirstRows final:public QObject {public:FileBrowser *browser=nullptr;QHash<QString,QImage> expected;QHash<QString,QImage> images;bool seen=false,ready=false;
      bool eventFilter(QObject *object,QEvent *event)override{
        if(seen||event->type()!=QEvent::Paint||!browser->activeView()||object!=browser->activeView()->viewport())return false;
        auto *view=browser->activeView();int count=0;bool all=true;
        for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){const auto index=view->model()->index(row,0,view->rootIndex());
          const auto path=index.data(FileModel::PathRole).toString();if(!expected.contains(path)||!view->visualRect(index).intersects(view->viewport()->rect()))continue;
          ++count;const auto stamp=index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch();const auto image=SystemFileIcons::instance()->request(path,false,64,false,stamp);
          images.insert(path,image);all&=!image.isNull()&&image==expected.value(path);
        }
        if(count==expected.size()){seen=true;ready=all;}return false;
      }
    } observer;observer.browser=&restored;observer.expected=expected;qApp->installEventFilter(&observer);const auto remove=qScopeGuard([&]{qApp->removeEventFilter(&observer);});
    restored.show();QTest::qWait(50);QVERIFY2(!observer.seen,"A populated frame was admitted while the icon cache was still loading");
    simulated=false;icons->m_warming=false;icons->ensurePersistentCache();QTRY_VERIFY_WITH_TIMEOUT(observer.seen,15000);
    QVERIFY2(observer.ready,"Visible cached shortcut artwork was missing or changed at the first populated frame");
    QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
    for(auto it=observer.images.cbegin();it!=observer.images.cend();++it){
      const auto normalize=[](const QImage &image){return image.scaled(32,32,Qt::KeepAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);};
      const auto current=icons->request(it.key(),false,64,false,stamps.value(it.key()));
      if(normalize(it.value())!=normalize(current)){const auto key="item:"+LocalFiles::pathIdentity(it.key())+'|'+QIcon::themeName();const auto *entry=icons->m_cache.object(key);
        qInfo()<<"shortcut-artwork-transition"<<"before"<<it.value().size()<<"after"<<current.size()<<"cache-side"<<(entry?entry->side:0)<<"matching-stamp"<<(entry&&entry->contentStamp==stamps.value(it.key()));}
      QCOMPARE(normalize(it.value()),normalize(current));
    }
#endif
  }
  void nativeSuppliedVideoUsesTheSharedCacheWithoutIdleOrZoomFallback(){
    const auto path=qEnvironmentVariable("FRAME_VIDEO_PROBE_PATH");if(path.isEmpty())QSKIP("No supplied video fixture");
    const QFileInfo info(path);QVERIFY(info.isFile());FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));FileEntry entry;
    entry.id="video";entry.name=info.fileName();entry.localPath=path;entry.bytes=info.size();entry.modifiedAt=info.lastModified();model.appendBatch({entry});
    FileTiles view(&model);view.resize(640,420);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));const auto index=model.index(0,FileModel::Name);
    QTRY_VERIFY_WITH_TIMEOUT(!view.thumbnail(index,256).isNull(),10000);
    for(int zoom=60;zoom<=200;zoom+=7){view.setZoom(zoom);model.dataChanged(index,index,{FileModel::SharedRole});QCoreApplication::processEvents();QVERIFY(!view.thumbnail(index,128).isNull());}
    QVERIFY(view.grab().save(evidencePath("native-video.png")));auto *cache=view.findChild<TileThumbnails *>();QVERIFY(cache);QVERIFY(cache->cachedBytes()<=TileThumbnails::ByteLimit);QTRY_COMPARE(cache->runningJobs(),0);
  }
  void slowVideoJobsLeaveAWorkerSlotForImages(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QTemporaryDir files;
    const auto video=files.filePath("broken.mp4"),photo=files.filePath("photo.png");QFile clip(video);QVERIFY(clip.open(QIODevice::WriteOnly));clip.write("not a video");clip.close();
    QImage image(64,64,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(photo));TileThumbnails first,second,third;
    first.request(video,1,1,64);second.request(video,1,1,64);QCOMPARE(first.submittedJobs(),quint64(1));QCOMPARE(second.submittedJobs(),quint64(0));
    third.request(photo,1,1,64);QCOMPARE(third.submittedJobs(),quint64(1));QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QVERIFY(!third.request(photo,1,1,64).isNull());
  }
  void unrelatedMetadataAndProjectionResetKeepLoadedArtwork(){
    QTemporaryDir dir;const auto path=dir.filePath("kept.png");QImage source(128,64,QImage::Format_RGB32);source.fill(Qt::red);QVERIFY(source.save(path));
    class Metadata final:public QStandardItemModel {public:Metadata():QStandardItemModel(1,1){} void resetProjection(){beginResetModel();endResetModel();}} model;
    model.setProperty("fileNameColumn",0);const auto index=model.index(0,0);model.setData(index,"kept.png");model.setData(index,path,FileModel::PathRole);model.setData(index,"kept",FileModel::IdentityRole);
    FileTiles view(&model);view.resize(600,400);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTRY_VERIFY(!view.thumbnail(index,128).isNull());const auto retained=view.thumbnail(index,128).cacheKey();
    for(int i=0;i<20;++i){model.setData(index,bool(i%2),FileModel::SharedRole);QCOMPARE(view.thumbnail(index,128).cacheKey(),retained);}
    model.resetProjection();QCoreApplication::processEvents();
    QCOMPARE(view.thumbnail(model.index(0,0),128).cacheKey(),retained);
  }
  void reflowRetainsMoreThanTheIdleBudgetUntilVisibleDemandIsReestablished(){
    QTemporaryDir directory;TileThumbnails cache;cache.beginVisibleSet(48);
    QStringList paths;
    for(int i=0;i<48;++i){
      const auto path=directory.filePath(QString("image-%1.png").arg(i));paths.append(path);
      QImage image(128,128,QImage::Format_ARGB32_Premultiplied);image.fill(QColor::fromRgb(i,30,60));
      FileThumbnailCache::remember(FileThumbnailCache::identity(path,1,1),image,128);
      QVERIFY(!cache.request(path,1,1,128).isNull());
    }
    QVERIFY(FileThumbnailCache::memoryBytes()>FileThumbnailCache::RetainedMemoryLimit);
    cache.beginVisibleSet(48,true);
    for(const auto &path:paths)QVERIFY2(!cache.request(path,1,1,128).isNull(),qPrintable(path));
    cache.finishVisibleSet();QCOMPARE(cache.submittedJobs(),quint64(0));
    cache.clear();QCOMPARE(cache.m_transitionReserved,0);
  }
  void modelResetRetainsVisibleThumbnailsUntilRepaint(){
    QTemporaryDir directory;
    class Metadata final:public QStandardItemModel {public:Metadata():QStandardItemModel(48,1){} void resetProjection(){beginResetModel();endResetModel();}} model;
    model.setProperty("fileNameColumn",0);
    for(int i=0;i<48;++i){const auto index=model.index(i,0);const auto path=directory.filePath(QString("image-%1.png").arg(i));
      model.setData(index,QString("image-%1.png").arg(i));model.setData(index,path,FileModel::PathRole);
      model.setData(index,1,FileModel::BytesRole);model.setData(index,QDateTime::fromMSecsSinceEpoch(1),FileModel::ModifiedTimeRole);
    }
    FileTiles view(&model);view.resize(1300,900);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto *cache=view.findChild<TileThumbnails *>();QVERIFY(cache);cache->clear();cache->beginVisibleSet(48);
    for(int i=0;i<48;++i){const auto path=model.index(i,0).data(FileModel::PathRole).toString();
      QImage image(128,128,QImage::Format_ARGB32_Premultiplied);image.fill(QColor::fromRgb(i,30,60));
      FileThumbnailCache::remember(FileThumbnailCache::identity(path,1,1),image,128);QVERIFY(!cache->request(path,1,1,128).isNull());
    }
    QVERIFY(FileThumbnailCache::memoryBytes()>FileThumbnailCache::RetainedMemoryLimit);
    model.resetProjection();
    for(int i=0;i<48;++i){const auto path=model.index(i,0).data(FileModel::PathRole).toString();
      QVERIFY2(!FileThumbnailCache::memory(FileThumbnailCache::identity(path,1,1)).image.isNull(),qPrintable(path));
    }
    view.viewport()->repaint();
  }
  void reflowKeepsOtherWindowsVisibleDemandWithinTheSharedBudget(){
    QTemporaryDir directory;TileThumbnails first,second;first.beginVisibleSet(40);second.beginVisibleSet(40);
    QStringList firstPaths,secondPaths;
    for(int i=0;i<80;++i){const auto path=directory.filePath(QString("window-%1.png").arg(i));
      QImage image(128,128,QImage::Format_ARGB32_Premultiplied);image.fill(QColor::fromRgb(i,20,60));
      FileThumbnailCache::remember(FileThumbnailCache::identity(path,1,1),image,128);
      auto &owner=i<40?first:second;(i<40?firstPaths:secondPaths).append(path);QVERIFY(!owner.request(path,1,1,128).isNull());
    }
    first.beginVisibleSet(40,true);
    for(const auto &path:firstPaths)QVERIFY2(!first.request(path,1,1,128).isNull(),qPrintable(path));
    for(const auto &path:secondPaths)QVERIFY2(!second.request(path,1,1,128).isNull(),qPrintable(path));
    first.finishVisibleSet();QVERIFY(FileThumbnailCache::memoryBytes()<=FileThumbnailCache::ActiveMemoryLimit);
  }
  void zoomSliderKeepsMultipleDecodedTilesVisibleAtEveryFrame(){
    QTemporaryDir directory;FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));QList<FileEntry> entries;
    QHash<QString,QColor> colors;
    for(int i=0;i<60;++i){const auto path=directory.filePath(QString("image-%1.png").arg(i,3,10,QChar('0')));
      const QColor color(80+i,40+i,130);QImage image(256,256,QImage::Format_RGB32);image.fill(color);QVERIFY(image.save(path));
      const QFileInfo info(path);FileEntry entry;entry.id=path;entry.name=info.fileName();entry.localPath=path;entry.bytes=info.size();entry.modifiedAt=info.lastModified();entries.append(entry);colors.insert(path,color);
    }
    model.appendBatch(entries);FileBrowser browser(&model);browser.resize(1300,900);browser.setMode(FileBrowser::Mode::Tiles);browser.show();
    QVERIFY(QTest::qWaitForWindowExposed(&browser));auto *view=qobject_cast<FileTiles *>(browser.activeView());QVERIFY(view);
    auto *slider=browser.findChild<ScaleSlider *>("browserZoom");QVERIFY(slider);slider->setValue(100);
    auto *cache=view->findChild<TileThumbnails *>();QVERIFY(cache);QTRY_COMPARE_WITH_TIMEOUT(cache->runningJobs(),0,30000);
    cache->clear();cache->beginVisibleSet(entries.size());
    for(const auto &entry:entries){QImage image(128,128,QImage::Format_ARGB32_Premultiplied);image.fill(colors.value(entry.localPath));
      const auto modified=entry.modifiedAt.toMSecsSinceEpoch();FileThumbnailCache::remember(FileThumbnailCache::identity(entry.localPath,entry.bytes,modified),image,128);
      QVERIFY(!cache->request(entry.localPath,entry.bytes,modified,128).isNull());
    }
    const auto visibleReady=[&]{int count=0;for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){
      const auto index=view->model()->index(row,view->modelColumn(),view->rootIndex());
      if(!view->visualRect(index).intersects(view->viewport()->rect()))continue;++count;if(view->thumbnail(index,128).isNull())return false;
      const auto key=FileThumbnailCache::identity(index.data(FileModel::PathRole).toString(),index.data(FileModel::BytesRole).toLongLong(),index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch());
      if(FileThumbnailCache::memory(key).attemptedSide<128)return false;
    }return count>=30;};
    QTRY_VERIFY_WITH_TIMEOUT(visibleReady(),30000);QVERIFY(FileThumbnailCache::memoryBytes()>FileThumbnailCache::RetainedMemoryLimit);
    for(int zoom=100;zoom<=145;++zoom){slider->setValue(zoom);QImage frame(view->size()*view->devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);
      frame.setDevicePixelRatio(view->devicePixelRatioF());view->render(&frame);int checked=0;
      for(int row=0;row<view->model()->rowCount(view->rootIndex())&&checked<24;++row){const auto index=view->model()->index(row,view->modelColumn(),view->rootIndex());
        const auto body=FileDelegate::itemContentRect(view,index);const auto metrics=FileDelegate::tileMetrics(zoom);
        const QPoint point(body.center().x(),body.top()+metrics.padding+metrics.artwork/2);
        if(!view->viewport()->rect().contains(point))continue;const auto path=index.data(FileModel::PathRole).toString();
        const auto image=view->thumbnail(index,128);QVERIFY2(!image.isNull(),qPrintable(QString("%1 zoom=%2 memory=%3 prepared=%4 cached=%5").arg(path).arg(zoom).arg(FileThumbnailCache::memoryBytes()).arg(FileThumbnailCache::preparedMemoryBytes(cache)).arg(cache->cachedBytes())));
        const auto local=view->viewport()->mapTo(view,point);const auto physical=QPoint(qRound(local.x()*frame.devicePixelRatio()),qRound(local.y()*frame.devicePixelRatio()));
        if(frame.pixelColor(physical)!=colors.value(path)){frame.save(evidencePath("zoom-slider-mismatch.png"));qWarning()<<"zoom-frame-mismatch"<<zoom<<path<<point<<view->visualRect(index)<<body<<metrics.artwork<<image.size();}
        QCOMPARE(frame.pixelColor(physical),colors.value(path));++checked;
      }QVERIFY(checked>=10);
    }
  }
  void nativeStockArtworkLoadsAsynchronouslyAndWarmRequestsAreImmediate(){
    auto *icons=SystemFileIcons::instance();
#ifdef Q_OS_WIN
    const QString drive=qEnvironmentVariable("SystemDrive")+'/';
#else
    const QString drive="/";
#endif
    for(const auto &path:QStringList{"@computer",drive}){
      icons->request(path,true,64);QTRY_COMPARE(icons->runningJobs(),0);
      const auto ready=icons->request(path,true,64);
#ifdef Q_OS_WIN
      QVERIFY(!ready.isNull());
#else
      if(QIcon::hasThemeIcon(path=="@computer"?"computer":"drive-harddisk"))QVERIFY(!ready.isNull());
#endif
      const auto count=icons->submittedJobs();QCOMPARE(icons->request(path,true,64).cacheKey(),ready.cacheKey());QCOMPARE(icons->submittedJobs(),count);
    }
  }
  void quickAccessLocationsLoadInTheHelperAndKeepTheirWarmArtwork(){
    auto *icons=SystemFileIcons::instance();
    const QList<QPair<QStandardPaths::StandardLocation,QString>> locations={
      {QStandardPaths::DownloadLocation,"folder-download"},{QStandardPaths::DocumentsLocation,"folder-documents"},
      {QStandardPaths::PicturesLocation,"folder-pictures"},{QStandardPaths::MoviesLocation,"folder-videos"},
      {QStandardPaths::MusicLocation,"folder-music"},{QStandardPaths::DesktopLocation,"user-desktop"}};
    for(const auto &location:locations){
      const auto path=QStandardPaths::writableLocation(location.first);QVERIFY(!path.isEmpty());
#ifndef Q_OS_WIN
      if(!QIcon::hasThemeIcon(location.second))continue;
#endif
      QTRY_VERIFY2(!icons->request(path,true,64).isNull(),qPrintable(path));
      const auto jobs=icons->submittedJobs();QVERIFY(!icons->request(path,true,64).isNull());QCOMPARE(icons->submittedJobs(),jobs);
    }
    QVERIFY(icons->request("ordinary-folder",true,64).isNull());
  }
  void nativeDriveArtworkHasNoUnusedVerticalCanvasBias(){
#ifdef Q_OS_WIN
    const auto path=qEnvironmentVariable("SystemDrive")+'/';
#else
    const QString path="/";
#endif
    auto *icons=SystemFileIcons::instance();icons->request(path,true,64);QTRY_COMPARE(icons->runningJobs(),0);const auto image=icons->request(path,true,64);
    if(image.isNull())QSKIP("Desktop theme has no drive artwork");
    QRect ink;for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)if(image.pixelColor(x,y).alpha()>20)ink|=QRect(x,y,1,1);
    QVERIFY(!ink.isEmpty());qInfo()<<"native-drive-canvas"<<image.size()<<"visible-ink"<<ink;
    QVERIFY(qAbs(QRectF(ink).center().y()-QRectF(image.rect()).center().y())<=1.0);
  }
  void foldersAndArchivesNeverScheduleSystemArtwork(){
    auto *icons=SystemFileIcons::instance();QTRY_COMPARE(icons->runningJobs(),0);const auto before=icons->submittedJobs();
    for(int side:{64,128,256}){
      QVERIFY(icons->request("ordinary-folder",true,side).isNull());
      for(const auto &name:QStringList{"one.zip","two.7z","three.rar","four.tar.gz","five.xz","six.wim"})QVERIFY(icons->request(name,false,side).isNull());
    }
    QCOMPARE(icons->submittedJobs(),before);
  }
  void systemAssociationArtworkIsBoundedAndNeverDisplacesTextFallback(){
    auto *icons=SystemFileIcons::instance();QTRY_COMPARE(icons->runningJobs(),0);
    const auto before=icons->submittedJobs();
    for(const auto &name:QStringList{"one.txt",".gitignore",".gitattributes",".gitmodules",".editorconfig","notes.log"})
      QVERIFY2(icons->request(name,false,64).isNull(),qPrintable(name));
    QCOMPARE(icons->submittedJobs(),before);
    for(int i=0;i<2000;++i)QVERIFY(icons->request(QString("unseen.ext%1").arg(i),false,64,false).isNull());QCOMPARE(icons->submittedJobs(),before);
    icons->request("@computer",true,64);QTRY_COMPARE(icons->runningJobs(),0);const auto first=icons->request("@computer",true,64);
#ifdef Q_OS_WIN
    QVERIFY2(!first.isNull(),"Native computer stock artwork must resolve without a shell extension");
#else
    if(QIcon::hasThemeIcon("computer"))QVERIFY(!first.isNull());
#endif
    const auto warmed=icons->submittedJobs();icons->request("@computer",true,64);QCOMPARE(icons->submittedJobs(),warmed);
    const auto scaling=icons->request("@computer",true,256);if(!first.isNull())QCOMPARE(scaling.cacheKey(),first.cacheKey());QTRY_COMPARE(icons->runningJobs(),0);
    const auto large=icons->request("@computer",true,256);icons->invalidate();const auto retained=icons->request("@computer",true,256);if(!large.isNull())QCOMPARE(retained.cacheKey(),large.cacheKey());QTRY_COMPARE(icons->runningJobs(),0);
    const auto queued=icons->submittedJobs();for(int i=0;i<2000;++i)icons->request(QString("visible.ext%1").arg(i),false,64);
    QVERIFY(icons->runningJobs()<=2);QVERIFY(icons->submittedJobs()<=queued+2);QTRY_COMPARE(icons->runningJobs(),0);QVERIFY(icons->cachedBytes()<=SystemFileIcons::ByteLimit);
  }
  void executableResourceArtworkDoesNotRequireAnAssociationIcon(){
#ifdef Q_OS_WIN
    auto *icons=SystemFileIcons::instance();QTRY_COMPARE(icons->runningJobs(),0);
    const auto path=qEnvironmentVariable("FRAME_EXECUTABLE_ICON_PROBE_PATH",QDir(QCoreApplication::applicationDirPath()).filePath("CRoundedFrame.exe"));
    QTRY_VERIFY_WITH_TIMEOUT(!icons->request(path,false,64).isNull(),15000);
    QTRY_COMPARE(icons->runningJobs(),0);const auto submitted=icons->submittedJobs();
    QVERIFY(!icons->request(path,false,64).isNull());QCOMPARE(icons->submittedJobs(),submitted);
#else
    QSKIP("Windows PE data resource extraction");
#endif
  }
  void nativeBitmapConversionPreservesAlphaAndOpaqueBlack(){
#ifdef Q_OS_WIN
    BITMAPINFO format{};format.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);format.bmiHeader.biWidth=2;
    format.bmiHeader.biHeight=-2;format.bmiHeader.biPlanes=1;format.bmiHeader.biBitCount=32;format.bmiHeader.biCompression=BI_RGB;
    void *bits=nullptr;HDC screen=GetDC(nullptr);QVERIFY(screen);
    HBITMAP bitmap=CreateDIBSection(screen,&format,DIB_RGB_COLORS,&bits,nullptr,0);ReleaseDC(nullptr,screen);
    QVERIFY(bitmap&&bits);const auto release=qScopeGuard([&]{DeleteObject(bitmap);});
    auto *pixels=static_cast<QRgb *>(bits);pixels[0]=qRgba(0,0,0,255);pixels[1]=qRgba(32,16,8,128);pixels[2]=0;pixels[3]=qRgba(255,255,255,255);
    const auto image=NativeBitmapImage::fromHandle(bitmap,2);QCOMPARE(image.size(),QSize(2,2));
    QCOMPARE(image.pixelColor(0,0),QColor(0,0,0,255));QCOMPARE(image.pixelColor(0,1).alpha(),0);
    QCOMPARE(image.pixelColor(1,1),QColor(255,255,255,255));
#else
    QSKIP("Windows native bitmap alpha");
#endif
  }
  void shellInstanceArtworkDoesNotGainABlackCanvas(){
#ifdef Q_OS_WIN
    const auto system=QDir(qEnvironmentVariable("SystemRoot")).filePath("System32");
    QString path=QDir(system).filePath("appverifUI.dll");if(!QFileInfo::exists(path))path=QDir(system).filePath("version.dll");
    QVERIFY(QFileInfo::exists(path));auto *icons=SystemFileIcons::instance();QTRY_COMPARE(icons->runningJobs(),0);
    QTRY_VERIFY_WITH_TIMEOUT(!icons->request(path,false,64).isNull(),15000);QTRY_COMPARE(icons->runningJobs(),0);
    const auto image=icons->request(path,false,64).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    bool transparent=false,opaque=false;
    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){transparent|=qAlpha(image.pixel(x,y))==0;opaque|=qAlpha(image.pixel(x,y))==255;}
    QVERIFY(transparent);QVERIFY(opaque);
#else
    QSKIP("Windows shell instance artwork");
#endif
  }
  void desktopShortcutUsesItsOwnShellArtworkWithoutExplorerWarmup(){
#ifdef Q_OS_WIN
    QTemporaryDir directory;auto *icons=SystemFileIcons::instance();QTRY_COMPARE(icons->runningJobs(),0);
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);const auto release=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
    const auto target=QDir(QCoreApplication::applicationDirPath()).filePath("CRoundedFrame.exe"),path=directory.filePath("Application.lnk");
    IShellLinkW *link=nullptr;QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
    const auto freeLink=qScopeGuard([&]{link->Release();});const auto nativeTarget=QDir::toNativeSeparators(target),nativePath=QDir::toNativeSeparators(path);
    QVERIFY(SUCCEEDED(link->SetPath(reinterpret_cast<LPCWSTR>(nativeTarget.utf16()))));QVERIFY(SUCCEEDED(link->SetIconLocation(reinterpret_cast<LPCWSTR>(nativeTarget.utf16()),0)));
    IPersistFile *persist=nullptr;QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));const auto freePersist=qScopeGuard([&]{persist->Release();});
    QVERIFY(SUCCEEDED(persist->Save(reinterpret_cast<LPCWSTR>(nativePath.utf16()),TRUE)));
    QTRY_VERIFY_WITH_TIMEOUT(!icons->request(path,false,64).isNull(),15000);QTRY_COMPARE(icons->runningJobs(),0);
    const auto actual=icons->request(path,false,64);IShellItemImageFactory *factory=nullptr;
    QVERIFY(SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(nativePath.utf16()),nullptr,IID_PPV_ARGS(&factory))));const auto freeFactory=qScopeGuard([&]{factory->Release();});
    HBITMAP bitmap=nullptr;QVERIFY(SUCCEEDED(factory->GetImage(SIZE{64,64},SIIGBF_ICONONLY|SIIGBF_BIGGERSIZEOK,&bitmap)));QVERIFY(bitmap);
    auto expected=NativeBitmapImage::fromHandle(bitmap,256);DeleteObject(bitmap);
    if(expected.width()>64||expected.height()>64)expected=expected.scaled(64,64,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    expected=Icons::visibleArtwork(expected);
    const auto actualPixels=actual.convertToFormat(QImage::Format_ARGB32_Premultiplied),expectedPixels=expected.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QCOMPARE(actualPixels.size(),expectedPixels.size());int alphaDifferences=0;quint64 colorDifference=0;
    for(int y=0;y<actualPixels.height();++y)for(int x=0;x<actualPixels.width();++x){
        const auto a=actualPixels.pixel(x,y),b=expectedPixels.pixel(x,y);alphaDifferences+=qAlpha(a)!=qAlpha(b);
        colorDifference+=qAbs(qRed(a)-qRed(b))+qAbs(qGreen(a)-qGreen(b))+qAbs(qBlue(a)-qBlue(b));
    }
    const int pixels=actualPixels.width()*actualPixels.height();QVERIFY(alphaDifferences<=qMax(1,pixels/100));QVERIFY(colorDifference<=quint64(pixels)*36);
    const auto submitted=icons->submittedJobs();QVERIFY(!icons->request(path,false,64).isNull());QCOMPARE(icons->submittedJobs(),submitted);
    QVERIFY(icons->cachedBytes()<=SystemFileIcons::ByteLimit);
#else
    QSKIP("Windows Shell links; no target execution is performed");
#endif
  }
  void structuredTextKeepsItsNativeAssociationArtwork(){
    auto *icons=SystemFileIcons::instance();QTRY_COMPARE(icons->runningJobs(),0);
    for(const auto &name:QStringList{"index.html","run.cmd","script.py","README.md","document.pdf","script.ps1","settings.reg","script.sh","run.bat","script.vbs","script.js","script.wsf","install.msi","shortcut.lnk"}){
      const auto before=icons->submittedJobs();const auto initial=icons->request(name,false,64);
      QVERIFY2(!initial.isNull()||icons->submittedJobs()==before+1,qPrintable(name));
#ifdef Q_OS_WIN
      if(name=="run.cmd"){QTRY_COMPARE(icons->runningJobs(),0);QVERIFY(!icons->request(name,false,64).isNull());}
#endif
      QVERIFY(icons->submittedJobs()<=before+1);QTRY_COMPARE(icons->runningJobs(),0);
      const auto warmed=icons->request(name,false,64);const auto submitted=icons->submittedJobs();
      QCOMPARE(icons->request(name,false,64).cacheKey(),warmed.cacheKey());QCOMPARE(icons->submittedJobs(),submitted);
    }
  }
  void suppliedLargeImageUsesBoundedNativeFallback(){
    const auto path=qEnvironmentVariable("FRAME_LARGE_IMAGE_PROBE_PATH");
    if(path.isEmpty())QSKIP("No supplied large image fixture");
    QImageReader reader(path);const auto dimensions=reader.size();
    QVERIFY(qint64(dimensions.width())*dimensions.height()>16*1024*1024);
    TileThumbnails cache;cache.beginVisibleSet(1);
    cache.request(path,1,1,512);QTRY_COMPARE_WITH_TIMEOUT(cache.runningJobs(),0,10000);
    const auto image=cache.request(path,1,1,512);QVERIFY(!image.isNull());
    QVERIFY(image.width()<=256&&image.height()<=256);
    QVERIFY(cache.cachedBytes()<=TileThumbnails::ByteLimit);
    QVERIFY(image.save(evidencePath("large-image-fallback.png")));
  }
  void variableTileLayoutKeepsMarqueeWorkBoundedByVisibleItems(){
    class CountedModel:public QStandardItemModel {
    public:mutable int reads=0;
      QVariant data(const QModelIndex &index,int role=Qt::DisplayRole)const override{++reads;return QStandardItemModel::data(index,role);}
    } model;
    model.setProperty("fileNameColumn",0);model.setColumnCount(1);
    for(int row=0;row<10000;++row){auto *item=new QStandardItem(QString::number(row)+".txt");
      item->setData(QString::number(row),FileModel::IdentityRole);item->setData(false,FileModel::FolderRole);model.appendRow(item);}
    FileTiles view(&model);view.setZoom(FileDelegate::TileMinimumZoom);view.resize(1200,800);
    view.setAttribute(Qt::WA_ShowWithoutActivating);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
    QVERIFY(!view.gridSize().isValid());model.reads=0;
    const auto visible=view.visibleIndexes(view.viewport()->rect());
    QVERIFY(!visible.isEmpty());QVERIFY(visible.size()<300);QVERIFY(model.reads<3000);
    QTest::mousePress(view.viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(1,1));model.reads=0;
    const QPoint point(view.viewport()->width()-5,view.viewport()->height()-5);
    QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(view.viewport()->mapToGlobal(point)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QElapsedTimer clock;clock.start();QCoreApplication::sendEvent(view.viewport(),&move);
    const auto elapsed=clock.elapsed();const int reads=model.reads;
    QTest::mouseRelease(view.viewport(),Qt::LeftButton,Qt::NoModifier,point);
    QVERIFY2(reads<10000,"A variable grid must never fall back to scanning every viewport pixel");
    QVERIFY2(elapsed<1000,"One visible marquee update blocked the GUI");
    QVERIFY(!view.selectionModel()->selectedIndexes().isEmpty());
    qInfo("tile-marquee visible=%lld model_reads=%d elapsed_ms=%lld",qint64(visible.size()),reads,elapsed);
  }
  void viewportReflowRetainsRunningDecodeButRetiresSupersededDemand(){
    TileThumbnails cache;const auto active=cache.m_nativeCancel;
    cache.m_nativeQueued.insert("old",{"old","old.exr",1,256});cache.m_nativeOrder.append("old");
    for(int i=0;i<100;++i)cache.beginVisibleSet(20,true);
    QVERIFY(!active->load());QVERIFY(cache.m_nativeQueued.isEmpty());QVERIFY(cache.m_nativeOrder.isEmpty());
    cache.beginVisibleSet(20);QVERIFY(active->load());const auto replacement=cache.m_nativeCancel;
    cache.clear();QVERIFY(replacement->load());
  }
  void exactTileLabelReuseInvalidatesWithItsVisibleOwner(){
    QStandardItemModel model;model.setProperty("fileNameColumn",0);model.appendRow(new QStandardItem("x"));
    FileTiles view(&model);view.resize(600,400);view.setAttribute(Qt::WA_ShowWithoutActivating);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
    const auto index=model.index(0,0);
    for(int zoom:{60,200,400}){
      view.setZoom(zoom);
      for(const auto &name:{QString("x"),QString(80,'W'),QString()}){
        model.setData(index,name);QCoreApplication::processEvents();
        QCOMPARE(view.labelHeight(index),FileDelegate::tileLabelHeight(name,zoom));
        QCOMPARE(view.cellSize(index),FileDelegate::tileCellSize(name,zoom));
      }
    }
    view.hide();model.setData(index,QString(100,'W'));view.show();QCoreApplication::processEvents();
    QCOMPARE(view.labelHeight(index),FileDelegate::tileLabelHeight(QString(100,'W'),400));
    model.clear();model.appendRow(new QStandardItem("short"));QCoreApplication::processEvents();
    QCOMPARE(view.labelHeight(model.index(0,0)),FileDelegate::tileLabelHeight("short",400));
  }
  void repeatedResizeReportsSameStateLayoutCost(){
    class CountingModel:public QStandardItemModel {public:mutable quint64 reads=0;
      QVariant data(const QModelIndex &index,int role=Qt::DisplayRole)const override {
        if(role==Qt::DisplayRole)++reads;return QStandardItemModel::data(index,role);
      }
    } model;
    model.setProperty("fileNameColumn",0);
    for(int i=0;i<2048;++i)model.appendRow(new QStandardItem(QString("panorama-long-name-%1.exr").arg(i)));
    FileTiles view(&model);view.setZoom(200);view.resize(900,700);view.setAttribute(Qt::WA_ShowWithoutActivating);view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));QCoreApplication::processEvents();
    ProcessStatsBackend stats;
    for(int round=0;round<4;++round){
      model.reads=0;QElapsedTimer clock;clock.start();
      for(int step=0;step<120;++step){view.resize(900+(step<60?step:119-step)*4,700);QCoreApplication::processEvents();}
      const auto elapsed=clock.elapsed();const auto reads=model.reads;
      view.resize(900,700);QTest::qWait(100);
      qInfo()<<"same-state-tile-resize"<<round<<"elapsed_ms"<<elapsed<<"label_reads"<<reads<<"memory"<<stats.sample(false,true,false).value("memoryDetails");
    }
  }
  void actualTileColumnsFillTheViewportThroughoutResize_data(){
    QTest::addColumn<int>("zoom");QTest::addColumn<int>("scale");QTest::addColumn<bool>("wrapped");
    for(int zoom:{60,100,200,400})for(int scale:{85,125,200})for(bool wrapped:{false,true})
      QTest::newRow(qPrintable(QString("zoom%1-scale%2-label%3").arg(zoom).arg(scale).arg(wrapped)))<<zoom<<scale<<wrapped;
  }
  void actualTileColumnsFillTheViewportThroughoutResize(){
    QFETCH(int,zoom);QFETCH(int,scale);QFETCH(bool,wrapped);const int previous=Theme::scalePercent();
    const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});Theme::setScalePercent(scale);
    FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));QVector<FileEntry> rows;
    for(int i=0;i<120;++i){FileEntry row;row.id=QString::number(i);row.name=(wrapped?QString(80,'W'):QString("photo-"))+QString::number(i)+".txt";rows.append(row);}model.appendBatch(rows);
    FileTiles view(&model);view.setZoom(zoom);view.resize(900,700);view.setAttribute(Qt::WA_ShowWithoutActivating);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
    const int minimum=FileDelegate::tileMetrics(zoom).item.width();
    for(int step=0;step<50;++step){
      const int width=step<=24?6*minimum-12+step:6*minimum+12-(step-25);
      view.resize(width,700);QCoreApplication::processEvents();
      const int actualWidth=view.viewport()->width(),expected=qMax(1,(actualWidth-1)/minimum);
      const auto first=view.visualRect(model.index(0,FileModel::Name));int columns=0,last=0;
      for(int row=0;row<20;++row){const auto rectangle=view.visualRect(model.index(row,FileModel::Name));
        if(rectangle.top()!=first.top())break;++columns;last=rectangle.right();}
      qInfo("tile-columns outer=%d viewport=%d cell=%d min=%d expected=%d actual=%d right=%d",width,actualWidth,view.property("fileTileCellWidth").toInt(),minimum,expected,columns,last);
      QCOMPARE(columns,expected);QVERIFY(actualWidth-last<=columns+1);
    }
  }
  void projectedFooterFindsTheSameBottomRowWithoutScanningTheWholeViewport(){
    FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));
    QVector<FileEntry> rows;
    for(int i=0;i<150;++i){
      FileEntry row;row.id=QString::number(i);
      row.name=(i%3?QString("short"):QString(90,'W'))+row.id+".txt";
      rows.append(row);
    }
    model.appendBatch(rows);
    FileTiles view(&model);view.resize(700,430);view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    for(int zoom:{60,100,180})for(int width:{423,641,902}){
      view.setZoom(zoom);view.resize(width,430);QCoreApplication::processEvents();
      auto *bar=view.verticalScrollBar();
      for(int value:{0,1,bar->maximum()/3,bar->maximum()/2,bar->maximum()}){
        bar->setValue(value);QCoreApplication::processEvents();
        QModelIndex expected;
        for(const auto &candidate:view.visibleIndexes(view.viewport()->rect())){
          const auto top=view.visualRect(candidate).top();
          if(!expected.isValid()||top>view.visualRect(expected).top()||
             (top==view.visualRect(expected).top()&&candidate.row()<expected.row()))expected=candidate;
        }
        QCOMPARE(view.lastVisibleRowIndex(),expected);
      }
    }
  }
  void tileColumnsTightenTheirSpacingBeforeLeavingAnUnusedColumn(){
    for(int zoom:{60,100,200,400}){
      const auto metrics=FileDelegate::tileMetrics(zoom);const int minimum=metrics.item.width();
      const int width=6*minimum+1;
      QVERIFY(width<6*metrics.grid.width());
      const auto cell=FileTiles::minimumCellForWidth(width,zoom);QCOMPARE(width/cell.width(),6);
      QCOMPARE(cell.width(),minimum);QVERIFY(cell.width()>=metrics.artwork+2*metrics.padding);
      const auto below=FileTiles::minimumCellForWidth(width-1,zoom);QCOMPARE((width-1)/below.width(),5);
      for(int w=width;w<width+minimum;++w){const auto current=FileTiles::minimumCellForWidth(w,zoom);
        const int columns=w/current.width();QCOMPARE(columns,6);QVERIFY(w-columns*current.width()<=columns);}
    }
  }
  void tileRowsUseActualLabelHeightAndScaleTheirFreeSpace(){
    int previousGap=0;
    for(int zoom=FileDelegate::TileMinimumZoom;zoom<=FileDelegate::TileMaximumZoom;zoom+=10){
      const auto metrics=FileDelegate::tileMetrics(zoom);
      const int fontHeight=QFontMetrics(metrics.font).height();
      const auto cell=FileDelegate::tileCellSize("x",zoom);
      const int body=metrics.artwork+2*metrics.padding+metrics.gap+fontHeight;
      const int gap=cell.height()-body;
      QVERIFY(gap>=6);QVERIFY(gap>=previousGap-1);previousGap=gap;
      QVERIFY2(gap*2<=metrics.grid.height()-body+2,"Free row spacing must be approximately halved");
      const auto wrapped=FileDelegate::tileCellSize(QString(150,'W'),zoom);
      QVERIFY(wrapped.height()>=metrics.artwork+2*metrics.padding+metrics.gap+2*fontHeight);
      QCOMPARE(wrapped.width(),cell.width());
    }
  }
  void minimumTileGridKeepsCompactSharedHitGeometry(){
    const auto small=FileDelegate::tileMetrics(FileDelegate::TileMinimumZoom);
    const auto oldMax=FileDelegate::tileMetrics(200);
    QVERIFY(small.grid.width()>small.item.width());
    QVERIFY(small.grid.height()>small.item.height());
    QVERIFY(small.grid.width()-small.item.width()<oldMax.grid.width()-oldMax.item.width());
    QVERIFY(small.grid.height()-small.item.height()<oldMax.grid.height()-oldMax.item.height());
  }
  void largeTileZoomUsesSharperImagesWithoutGrowingTheCache(){
    const auto old=FileDelegate::tileMetrics(200),large=FileDelegate::tileMetrics(FileDelegate::TileMaximumZoom);
    QVERIFY(qAbs(large.artwork-old.artwork*2)<=1);QCOMPARE(large.font,old.font);QCOMPARE(large.check,old.check);
    QTemporaryDir dir;const auto path=dir.filePath("large.png");QImage image(2048,1024,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(path));
    TileThumbnails cache;cache.beginVisibleSet(1);cache.request(path,1,1,1024);QTRY_COMPARE(cache.runningJobs(),0);
    const auto sharper=cache.request(path,1,1,1024);QCOMPARE(sharper.width(),1024);QCOMPARE(sharper.height(),512);QVERIFY(cache.cachedBytes()<=TileThumbnails::ByteLimit);QVERIFY(TileThumbnails::activeWorkerJobs()<=TileThumbnails::MaximumWorkerJobs);
    cache.clear();QCOMPARE(cache.cachedBytes(),qint64(0));
  }
  void visibleTileKeepsItsImageAtEveryZoomFrame(){
    QTemporaryDir dir;const auto path=dir.filePath("zoom.png");
    QImage source(512,256,QImage::Format_RGB32);source.fill(Qt::red);QVERIFY(source.save(path));
    FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));FileEntry entry;entry.id="photo";entry.name="zoom.png";entry.localPath=path;model.appendBatch({entry});
    FileTiles view(&model);view.resize(600,420);view.setAttribute(Qt::WA_ShowWithoutActivating);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
    const auto index=model.index(0,FileModel::Name);auto *cache=view.findChild<TileThumbnails *>();QVERIFY(cache);
    QTRY_VERIFY(!view.thumbnail(index,128).isNull());
    for(int zoom=FileDelegate::TileMinimumZoom;zoom<=FileDelegate::TileMaximumZoom;++zoom){
      view.setZoom(zoom);QImage frame(view.size()*view.devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);
      frame.setDevicePixelRatio(view.devicePixelRatioF());view.render(&frame);
      const auto body=FileDelegate::itemContentRect(&view,index);const auto metrics=FileDelegate::tileMetrics(zoom);
      const auto center=view.viewport()->mapTo(&view,QPoint(body.center().x(),body.top()+metrics.padding+metrics.artwork/2));
      QCOMPARE(frame.pixelColor(QPoint(qRound(center.x()*frame.devicePixelRatio()),qRound(center.y()*frame.devicePixelRatio()))),QColor(Qt::red));
      QVERIFY(cache->cachedBytes()<=TileThumbnails::ByteLimit);QVERIFY(TileThumbnails::activeWorkerJobs()<=TileThumbnails::MaximumWorkerJobs);
    }
    view.hide();QTRY_COMPARE(cache->runningJobs(),0);QCOMPARE(cache->cachedBytes(),qint64(0));
  }
  void loadedImageRemainsAvailableDuringZoom(){
    QTemporaryDir dir;const auto path=dir.filePath("zoom.png");
    QImage source(512,256,QImage::Format_RGB32);source.fill(Qt::red);QVERIFY(source.save(path));
    TileThumbnails cache;cache.request(path,1,1,64);QTRY_COMPARE(cache.runningJobs(),0);
    QVERIFY(!cache.request(path,1,1,64).isNull());
    for(int side=65;side<=256;++side){
      cache.beginVisibleSet();const auto image=cache.request(path,1,1,side);
      QVERIFY2(!image.isNull(),"A loaded thumbnail must be painted while a sharper size is decoded");
      QCOMPARE(image.pixelColor(0,0),QColor(Qt::red));
    }
    QTRY_COMPARE(cache.runningJobs(),0);cache.request(path,1,1,256);QTRY_COMPARE(cache.runningJobs(),0);
    QVERIFY(!cache.request(path,1,1,256).isNull());
    const auto jobs=cache.submittedJobs();
    for(int side=256;side>=1;--side)QVERIFY(!cache.request(path,1,1,side).isNull());
    QCOMPARE(cache.submittedJobs(),jobs);QVERIFY(cache.cachedBytes()<=TileThumbnails::ByteLimit);
    QVERIFY(cache.request(path,2,2,256).isNull());
    cache.clear();QTRY_COMPARE(cache.runningJobs(),0);QCOMPARE(cache.cachedBytes(),qint64(0));
  }
  void ownersShareOneGlobalBudgetAndDoNotQueueOffscreenDemand() {
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QTemporaryDir dir;
    const auto path=dir.filePath("image.png");
    QImage source(256,128,QImage::Format_RGB32);source.fill(Qt::blue);QVERIFY(source.save(path));
    TileThumbnails first,waiting;first.request(path,1,1,64);
    const int limit=TileThumbnails::workerLimit();
    std::vector<std::unique_ptr<TileThumbnails>> peers;
    for(int i=1;i<limit;++i){
      const auto other=dir.filePath(QString("other-%1.png").arg(i));QVERIFY(QFile::copy(path,other));
      peers.push_back(std::make_unique<TileThumbnails>());peers.back()->request(other,1,1,64);
    }
    QCOMPARE(TileThumbnails::activeWorkerJobs(),limit);
    const auto queued=dir.filePath("queued.png");QVERIFY(QFile::copy(path,queued));
    for(int i=0;i<1000;++i)waiting.request(queued,1,1,64);
    QCOMPARE(waiting.submittedJobs(),quint64(0));QCOMPARE(waiting.runningJobs(),0);
    QCOMPARE(TileThumbnails::activeWorkerJobs(),limit);
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);
    waiting.request(queued,1,1,64);QCOMPARE(waiting.submittedJobs(),quint64(1));
    QTRY_COMPARE(waiting.completedJobs(),quint64(1));
    QVERIFY(!waiting.request(queued,1,1,64).isNull());
  }
  void adaptiveBudgetReservesCpuAndMemoryAndRecovers(){
    const auto limit=TileThumbnails::concurrencyForResources;
    QCOMPARE(limit(1,12000,12000,16384,-1,0),4);
    QCOMPARE(limit(4,12000,12000,16384,-1,0),4);
    QCOMPARE(limit(16,12000,12000,16384,-1,0),15);
    QCOMPARE(limit(64,60000,60000,65536,-1,0),36);
    QCOMPARE(limit(16,1500,12000,16384,-1,0),0);
    QCOMPARE(limit(16,12000,1024,16384,-1,0),0);
    QCOMPARE(limit(16,12000,12000,16384,0.,0),4);
    QCOMPARE(limit(16,12000,12000,16384,.25,2),5);
    QCOMPARE(limit(16,-1,-1,-1,-1,0),4);
    QCOMPARE(limit(16,12000,12000,16384,.5,8),15);
    TileThumbnails::BudgetState state;
    QVERIFY(state.accept(2,36));QVERIFY(state.accept(4,0));
    QVERIFY(!state.accept(3,36));QCOMPARE(state.limit,0);
    QVERIFY(!state.accept(4,8));QCOMPARE(state.limit,0);
    QVERIFY(state.accept(5,8));QCOMPARE(state.limit,8);
  }
  void pausedDemandResumesFromResourceEventsWithoutPointerOrPaint(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);
    QCoreApplication::sendPostedEvents(qApp,QEvent::MetaCall);
    const auto memory=NativeLifecycle::systemMemory();
    if(!TileThumbnails::concurrencyForResources(QThread::idealThreadCount(),memory.value("availableMb",-1).toDouble(),
        memory.value("availableCommitMb",-1).toDouble(),memory.value("totalMb",-1).toDouble()))
      QSKIP("Host is genuinely under memory pressure; no recovery can be asserted");
    auto *monitor=ResourceMonitor::instance();const bool wasSampling=monitor->samplingActive();
    const auto before=TileThumbnails::workerBudget();
    TileThumbnails::acceptWorkerBudget(before.sequence+1,0);
    QTest::qWait(300);QCOMPARE(TileThumbnails::workerLimit(),0);
    QTemporaryDir files;TileThumbnails cache;
    const auto restore=qScopeGuard([&]{cache.clear();if(!TileThumbnails::workerLimit())
      TileThumbnails::acceptWorkerBudget(TileThumbnails::workerBudget().sequence+1,TileThumbnails::MinimumWorkerJobs);});
    const auto fixture=QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../assets/exr/2by2.exr");
    const auto path=files.filePath("resume.exr");QVERIFY(QFile::copy(fixture,path));
    cache.beginVisibleSet(1);cache.request(path,1,1,64);
    QCoreApplication::sendPostedEvents(&cache,QEvent::MetaCall);
    QCOMPARE(cache.submittedJobs(),quint64(0));QVERIFY(monitor->samplingActive());
    QTRY_COMPARE_WITH_TIMEOUT(cache.completedJobs(),quint64(1),15000);
    QTRY_COMPARE(cache.runningJobs(),0);QVERIFY(!cache.request(path,1,1,64).isNull());
    cache.clear();if(!wasSampling)QVERIFY(!monitor->samplingActive());
  }
  void unavailableCacheClaimsRetainNativeDemandWithoutSpinning(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QTemporaryDir files;
    QStringList claims;for(int i=0;i<64;++i){const auto key=QString("occupied-test-%1").arg(i);QVERIFY(FileThumbnailCache::claim(key));claims.append(key);}
    const auto cleanup=qScopeGuard([&]{for(const auto &key:claims)FileThumbnailCache::release(key);});
    const auto fixture=QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../assets/exr/2by2.exr");
    const auto path=files.filePath("claim.exr");QVERIFY(QFile::copy(fixture,path));
    TileThumbnails cache;cache.beginVisibleSet(1);cache.request(path,1,1,64);
    QElapsedTimer elapsed;elapsed.start();QCoreApplication::sendPostedEvents(&cache,QEvent::MetaCall);
    QVERIFY(elapsed.elapsed()<1000);QCOMPARE(cache.submittedJobs(),quint64(0));
    QCOMPARE(cache.m_nativeQueued.size(),1);QCOMPARE(TileThumbnails::activeWorkerJobs(),0);
    for(const auto &key:claims)FileThumbnailCache::release(key);claims.clear();
    TileThumbnails::wakeOwners();QTRY_COMPARE_WITH_TIMEOUT(cache.completedJobs(),quint64(1),10000);
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QVERIFY(!cache.request(path,1,1,64).isNull());
  }
  void smallNativeDemandUsesAvailableParallelSlots(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QTemporaryDir files;
    TileThumbnails cache;cache.beginVisibleSet(4);
    const auto fixture=QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../assets/exr/2by2.exr");
    for(int i=0;i<4;++i){const auto path=files.filePath(QString("small-%1.exr").arg(i));
      QVERIFY(QFile::copy(fixture,path));cache.request(path,1,1,64);}
    QCoreApplication::sendPostedEvents(&cache,QEvent::MetaCall);
    QVERIFY(cache.runningJobs()>=qMin(2,TileThumbnails::workerLimit()));
    QTRY_COMPARE_WITH_TIMEOUT(cache.runningJobs(),0,10000);
    QCOMPARE(cache.completedJobs(),quint64(4));
    QCOMPARE(cache.nativeHelperStarts(),quint64(1));
  }
  void nativeHdrBatchNeverQueuesASecondWaveBehindItsHelperTimeout(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QTemporaryDir files;
    TileThumbnails cache;cache.beginVisibleSet(8);
    const auto fixture=QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../assets/exr/2by2.exr");
    for(int i=0;i<8;++i){const auto path=files.filePath(QString("bounded-%1.exr").arg(i));
      QVERIFY(QFile::copy(fixture,path));cache.request(path,1,1,64);}
    QCoreApplication::sendPostedEvents(&cache,QEvent::MetaCall);
    QTRY_COMPARE_WITH_TIMEOUT(cache.completedJobs(),quint64(8),15000);
    QTRY_COMPARE(cache.runningJobs(),0);
    QCOMPARE(cache.nativeHelperStarts(),quint64(2));
  }
  void largeNativeBatchReusesOneHelperWithoutParallelDecodes(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QTemporaryDir files;
    TileThumbnails cache;cache.beginVisibleSet(4);
    const auto fixture=QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("../assets/exr/2by2.exr");
    for(int i=0;i<4;++i){const auto path=files.filePath(QString("large-%1.exr").arg(i));
      QVERIFY(QFile::copy(fixture,path));cache.request(path,TileThumbnails::LargeNativeSourceBytes+1,1,64);}
    QCoreApplication::sendPostedEvents(&cache,QEvent::MetaCall);
    QCOMPARE(TileThumbnails::activeWorkerJobs(),1);
    QTRY_COMPARE_WITH_TIMEOUT(cache.completedJobs(),quint64(4),15000);
    QTRY_COMPARE(cache.runningJobs(),0);QCOMPARE(cache.nativeHelperStarts(),quint64(1));
  }
  void nativeThumbnailDeadlineTracksBoundedSourceIo(){
    QCOMPARE(FileShellCommands::thumbnailDeadlineMs(0),5000);
    QCOMPARE(FileShellCommands::thumbnailDeadlineMs(8*1024*1024),6000);
    QCOMPARE(FileShellCommands::thumbnailDeadlineMs(70LL*1024*1024),14000);
    QCOMPARE(FileShellCommands::thumbnailDeadlineMs(1024LL*1024*1024),15000);
  }
  void failedNativeDemandSurvivesPixelLruPressureForItsLiveView(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);QTemporaryDir files;
    const auto path=files.filePath("invalid.exr");QFile invalid(path);QVERIFY(invalid.open(QIODevice::WriteOnly));
    invalid.write("not-an-exr");invalid.close();
    TileThumbnails cache;cache.beginVisibleSet(1);cache.request(path,10,1,64);
    QTRY_COMPARE_WITH_TIMEOUT(cache.completedJobs(),quint64(1),10000);
    QTRY_COMPARE(cache.runningJobs(),0);const auto submitted=cache.submittedJobs();
    for(int i=0;i<96;++i){QImage pixels(256,256,QImage::Format_ARGB32_Premultiplied);pixels.fill(QColor::fromRgb(i,1,2));
      FileThumbnailCache::remember(QString("pressure-%1").arg(i),pixels,256);}
    QVERIFY(cache.request(path,10,1,64).isNull());
    QCoreApplication::sendPostedEvents(&cache,QEvent::MetaCall);
    QCOMPARE(cache.submittedJobs(),submitted);QCOMPARE(cache.runningJobs(),0);
  }
  void jpegDecodePreservesAspectAndCachesExactlyOnce() {
    QTemporaryDir dir;
    const auto path=dir.filePath("photo.jpg");
    QImage source(2400,1200,QImage::Format_RGB32);source.fill(Qt::red);
    QVERIFY2(source.save(path,"JPEG"),"The shipped JPEG image plugin must be available");
    source=QImage();
    TileThumbnails cache;
    QVERIFY(cache.request(path,1,1,128).isNull());
    QCOMPARE(cache.submittedJobs(),quint64(1));
    QCOMPARE(cache.completedJobs(),quint64(0));
    QTRY_COMPARE(cache.completedJobs(),quint64(1));
    const auto image=cache.request(path,1,1,128);
    QCOMPARE(image.size(),QSize(128,64));
    QVERIFY(image.pixelColor(0,0).red()>240);
    for(int i=0;i<1000;++i)QVERIFY(!cache.request(path,1,1,128).isNull());
    QCOMPARE(cache.submittedJobs(),quint64(1));
    QVERIFY(cache.decodeNanoseconds()>0);
    qInfo("JPEG decode_ns=%lld cache_charge_bytes=%lld submitted=%llu completed=%llu",
        cache.decodeNanoseconds(),cache.cachedBytes(),cache.submittedJobs(),cache.completedJobs());
  }
  void oversizedRasterAndEncodedFileAreRejectedAndNegativelyCached() {
    QTemporaryDir dir;
    const auto path=dir.filePath("oversized.bmp");
    QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
    QDataStream out(&file);out.setByteOrder(QDataStream::LittleEndian);
    out<<quint16(0x4d42)<<quint32(867000054u)<<quint16(0)<<quint16(0)<<quint32(54)
       <<quint32(40)<<qint32(17000)<<qint32(17000)<<quint16(1)<<quint16(24)
       <<quint32(0)<<quint32(867000000u)<<qint32(0)<<qint32(0)<<quint32(0)<<quint32(0);
    file.close();
    QImageReader probe(path);
    QVERIFY(!probe.size().isValid()||probe.size()==QSize(17000,17000));
    QVERIFY(!probe.supportsOption(QImageIOHandler::ScaledSize));
    TileThumbnails cache;
    cache.request(path,1,1,128);QTRY_COMPARE(cache.completedJobs(),quint64(1));
    QVERIFY(cache.request(path,1,1,128).isNull());
    QCOMPARE(cache.submittedJobs(),quint64(1));
    QVERIFY(cache.cachedBytes()<=1024);
    const auto large=dir.filePath("large.png");
    QFile encoded(large);QVERIFY(encoded.open(QIODevice::WriteOnly));
    QVERIFY(encoded.resize(64*1024*1024+1));encoded.close();
    cache.request(large,1,1,128);QTRY_COMPARE(cache.completedJobs(),quint64(2));
    QVERIFY(cache.request(large,1,1,128).isNull());
    QCOMPARE(cache.submittedJobs(),quint64(2));
    QVERIFY(cache.cachedBytes()<=2048);
  }
  void tenThousandTilesAdmitOnlyVisibleWorkAndRetireRepeatedly() {
    QTemporaryDir dir;
    QImage source(96,64,QImage::Format_RGB32);source.fill(Qt::green);
    for(int i=0;i<64;++i)QVERIFY(source.save(dir.filePath(QString::number(i)+".png")));
    QVector<FileEntry> entries;entries.reserve(10000);
    for(int i=0;i<10000;++i) {
      FileEntry entry;entry.id=QString::number(i);entry.name=QString::number(i%64)+".png";
      entry.localPath=dir.filePath(entry.name);entries.append(entry);
    }
    FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));
    model.appendBatch(entries);entries.clear();entries.squeeze();
    QCOMPARE(model.rowCount(),10000);
    QCOMPARE(model.index(0,FileModel::Name).data(FileModel::PathRole).toString(),dir.filePath("0.png"));
    ThumbnailMemoryEvidence lifecycleMemory;
    lifecycleMemory.mark("before_view",-1);
    ProcessStatsBackend stats;
    const auto memory=[&stats](const char *stage,int cycle) {
      auto sample=stats.sample(false,true,false).value("memoryDetails").toMap();
      sample.insert("stage",QString::fromLatin1(stage));sample.insert("cycle",cycle);
      qInfo().noquote()<<"thumbnail_process_memory_mib"<<QJsonDocument(QJsonObject::fromVariantMap(sample)).toJson(QJsonDocument::Compact);
    };
    memory("before_view",-1);
    QPointer<TileThumbnails> retired;
    {
    FileTiles view(&model);view.resize(640,480);view.setAttribute(Qt::WA_ShowWithoutActivating);
    auto *cache=view.findChild<TileThumbnails *>();QVERIFY(cache);
    retired=cache;
    qint64 peakCache=0;int peakWorkers=0;qint64 renderNs=0;
    QImage frame(view.size()*view.devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);
    frame.setDevicePixelRatio(view.devicePixelRatioF());
    for(int cycle=0;cycle<8;++cycle) {
      lifecycleMemory.mark("show_scroll_render",cycle);
      view.show();view.verticalScrollBar()->setValue(cycle*400);
      QElapsedTimer timer;timer.start();view.render(&frame);renderNs+=timer.nsecsElapsed();
      memory("after_render_sample_not_peak",cycle);
      peakWorkers=qMax(peakWorkers,TileThumbnails::activeWorkerJobs());
      QVERIFY(TileThumbnails::activeWorkerJobs()<=TileThumbnails::MaximumWorkerJobs);
      const auto submitted=cache->submittedJobs();
      QVERIFY(view.thumbnail(model.index(9999,FileModel::Name),128).isNull());
      QCOMPARE(cache->submittedJobs(),submitted);
      QModelIndexList visible;
      for(int row=0;row<model.rowCount();++row) {
        const auto index=model.index(row,FileModel::Name);
        if(view.visualRect(index).intersects(view.viewport()->rect()))visible.append(index);
      }
      QVERIFY(!visible.isEmpty());
      const int physicalSide=qCeil(FileDelegate::tileMetrics(view.property("fileZoom").toInt()).artwork*view.devicePixelRatioF());
      const auto allVisibleReady=[&] {
        bool ready=true;
        for(const auto &index:visible)if(view.thumbnail(index,physicalSide).isNull())ready=false;
        return ready&&cache->runningJobs()==0;
      };
      QTRY_VERIFY(allVisibleReady());
      if(cycle==0||cycle==7) {
        view.render(&frame);
        QVERIFY(frame.save(evidencePath(QString("inventory-cycle-%1.png").arg(cycle))));
      }
      lifecycleMemory.mark("visible_result",cycle);
      memory("visible_result",cycle);
      peakCache=qMax(peakCache,cache->cachedBytes());
      QVERIFY(peakCache<=TileThumbnails::ByteLimit);
      view.hide();QCOMPARE(cache->cachedBytes(),qint64(0));
      QTRY_COMPARE(cache->runningJobs(),0);
      QCOMPARE(cache->cachedBytes(),qint64(0));
      QCOMPARE(cache->submittedJobs(),cache->completedJobs());
      QVERIFY(cache->submittedJobs()<=quint64((cycle+1)*64));
      memory("hidden_drained",cycle);
      lifecycleMemory.mark("hidden_drained",cycle);
    }
    qInfo("inventory=10000 cycles=8 peak_workers=%d peak_cache_charge_bytes=%lld render_total_ns=%lld decode_total_ns=%lld submitted=%llu completed=%llu",
        peakWorkers,peakCache,renderNs,cache->decodeNanoseconds(),cache->submittedJobs(),cache->completedJobs());
    }
    QVERIFY(retired.isNull());
    memory("after_view_destroyed",8);
    lifecycleMemory.mark("after_view_destroyed",8);
    const auto report=evidencePath("lifecycle-memory.json");
    QVERIFY(lifecycleMemory.write(report));qInfo().noquote()<<"thumbnail_os_memory_evidence"<<report;
  }
  void hiddenTilesDoNotDecodeAndHideReleasesResults() {
    QTemporaryDir dir;
    const auto path=dir.filePath("image.png");
    QImage image(64,32,QImage::Format_RGB32);image.fill(Qt::red);QVERIFY(image.save(path));
    FileModel model;
    QVERIFY(model.removeRows(0,model.rowCount()));
    for(int i=0;i<500;++i) {
      FileEntry entry;entry.id=QString::number(i);entry.name="image.png";entry.localPath=path;
      model.append(entry);
    }
    FileTiles view(&model);view.resize(400,300);
    QCOMPARE(model.rowCount(),500);
    const auto first=model.index(0,FileModel::Name);
    QCOMPARE(first.data(FileModel::PathRole).toString(),path);
    QVERIFY(!first.data(FileModel::FolderRole).toBool());
    auto *cache=view.findChild<TileThumbnails *>();QVERIFY(cache);
    QVERIFY(view.thumbnail(model.index(0,FileModel::Name),64).isNull());
    QCOMPARE(cache->runningJobs(),0);
    view.setAttribute(Qt::WA_ShowWithoutActivating);view.show();
    QVERIFY(view.isVisible());
    QVERIFY(view.visualRect(first).intersects(view.viewport()->rect()));
    QTRY_VERIFY(cache->cachedBytes()>0);
    const int physicalSide=qCeil(FileDelegate::tileMetrics(view.property("fileZoom").toInt()).artwork*view.devicePixelRatioF());
    QTRY_VERIFY(!view.thumbnail(first,physicalSide).isNull());
    QImage painted(view.size()*view.devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);
    painted.setDevicePixelRatio(view.devicePixelRatioF());painted.fill(Qt::transparent);
    view.render(&painted);
    const auto screenshot=evidencePath("visible-thumbnail.png");
    QVERIFY(painted.save(screenshot));qInfo().noquote()<<"thumbnail_render_screenshot"<<screenshot;
    const auto body=FileDelegate::itemContentRect(&view,model.index(0,FileModel::Name));
    const auto metrics=FileDelegate::tileMetrics(100);
    const auto center=view.viewport()->mapTo(&view,QPoint(body.center().x(),body.top()+metrics.padding+metrics.artwork/2));
    QCOMPARE(painted.pixelColor(QPoint(qRound(center.x()*painted.devicePixelRatio()),qRound(center.y()*painted.devicePixelRatio()))),QColor(Qt::red));
    QVERIFY(view.thumbnail(model.index(499,FileModel::Name),64).isNull());
    view.hide();
    QCOMPARE(cache->cachedBytes(),qint64(0));
    QTRY_COMPARE(cache->runningJobs(),0);
    QCOMPARE(cache->cachedBytes(),qint64(0));
  }
  void localDecodeIsAsyncBoundedAndRetires() {
    QTemporaryDir dir;
    const auto path=dir.filePath("image.png");
    QImage source(640,320,QImage::Format_RGB32);source.fill(Qt::red);
    QVERIFY(source.save(path));
    TileThumbnails cache;
    QSignalSpy changed(&cache,&TileThumbnails::changed);
    QVERIFY(cache.request(path,1,1,64).isNull());
    QTRY_VERIFY(!changed.isEmpty());
    const auto image=cache.request(path,1,1,64);
    QCOMPARE(image.size(),QSize(64,32));
    QCOMPARE(image.pixelColor(0,0),QColor(Qt::red));
    QVERIFY(cache.cachedBytes()<=TileThumbnails::ByteLimit);
    cache.clear();
    QCOMPARE(cache.cachedBytes(),qint64(0));
  }
  void rejectsNetworkAndNonImages() {
    TileThumbnails cache;
    QVERIFY(cache.request("https://example.org/a.png",0,0,64).isNull());
    QVERIFY(cache.request("//server/share/a.png",0,0,64).isNull());
    QVERIFY(cache.request("/tmp/a.txt",0,0,64).isNull());
    QCOMPARE(cache.runningJobs(),0);
  }
  void invalidationAndFailureAreBounded() {
    QTemporaryDir dir;
    TileThumbnails cache;
    const auto path=dir.filePath("missing.png");
    cache.request(path,1,1,64);
    QTRY_COMPARE(cache.runningJobs(),0);
    QSignalSpy changed(&cache,&TileThumbnails::changed);
    cache.request(path,1,1,64);
    QCOMPARE(cache.runningJobs(),0);
    QVERIFY(changed.isEmpty());
    QImage image(32,32,QImage::Format_RGB32);image.fill(Qt::green);QVERIFY(image.save(path));
    cache.request(path,2,2,64);
    QTRY_VERIFY(!changed.isEmpty());
    QVERIFY(!cache.request(path,2,2,64).isNull());
    for(int i=0;i<1000;++i)cache.request(dir.filePath(QString::number(i)+".png"),0,0,64);
    QVERIFY(cache.runningJobs()<=TileThumbnails::MaximumWorkerJobs);
    cache.clear();
    QTRY_COMPARE(cache.runningJobs(),0);
    QCOMPARE(cache.cachedBytes(),qint64(0));
  }
  void retiringInFlightWorkNeverRepopulatesCache() {
    QTemporaryDir dir;
    const auto path=dir.filePath("image.png");
    QImage image(512,512,QImage::Format_RGB32);image.fill(Qt::blue);QVERIFY(image.save(path));
    TileThumbnails cache;
    cache.request(path,1,1,256);
    cache.beginVisibleSet();
    QTRY_COMPARE(cache.runningJobs(),0);
    QCOMPARE(cache.cachedBytes(),qint64(0));
    auto *retired=new TileThumbnails;
    retired->request(path,1,1,256);
    delete retired;
    cache.request(path,2,2,256);
    QSignalSpy changed(&cache,&TileThumbnails::changed);
    QTRY_VERIFY(!changed.isEmpty());
    QTRY_COMPARE(cache.runningJobs(),0);
  }
  void lastThumbnailOwnerRetiresTheSharedMemoryLru(){
    FileThumbnailCache::clearMemory();
    const auto key=QStringLiteral("retirement");QImage image(256,256,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::green);
    auto *first=new TileThumbnails;auto *second=new TileThumbnails;
    FileThumbnailCache::remember(key,image,256);QVERIFY(FileThumbnailCache::memoryBytes()>0);
    delete first;QVERIFY(FileThumbnailCache::memoryBytes()>0);
    delete second;QCOMPARE(FileThumbnailCache::memoryBytes(),qint64(0));
  }
  void retainedPresentationFloorFollowsLiveOwners(){
    FileThumbnailCache::clearMemory();QObject first,second;QImage image(256,256,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::cyan);QStringList secondKeys;
    for(int i=0;i<24;++i){
      const auto path=QString("C:/presentation/%1/item-%2.png").arg(i<12?"first":"second").arg(i);
      const auto key=FileThumbnailCache::identity(path,1,1);if(i>=12)secondKeys.append(key);
      FileThumbnailCache::remember(key,image,256,FileThumbnailCache::Validation::Presentation,{},i<12?&first:&second);
    }
    QVERIFY(FileThumbnailCache::memoryBytes()>FileThumbnailCache::RetainedMemoryLimit);
    TileThumbnails::releaseCachedPresentation(&first);QVERIFY(FileThumbnailCache::memoryBytes()>FileThumbnailCache::RetainedMemoryLimit);
    QVERIFY(!FileThumbnailCache::memory(secondKeys.constLast()).image.isNull());
    TileThumbnails::releaseCachedPresentation(&second);
    QVERIFY(FileThumbnailCache::memoryBytes()<=FileThumbnailCache::RetainedMemoryLimit);
  }
  void directoryVerificationRetiresOnlyItsPresentationLease(){
    FileThumbnailCache::clearMemory();QObject first,second;QImage image(256,256,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::green);QString firstKey,secondKey;
    for(int i=0;i<48;++i){
      const bool one=i<24;const auto directory=one?QStringLiteral("C:/verified"):QStringLiteral("C:/other");
      const auto key=FileThumbnailCache::identity(directory+QString("/item-%1.png").arg(i),1,1);
      if(one)firstKey=key;else secondKey=key;
      FileThumbnailCache::remember(key,image,256,FileThumbnailCache::Validation::Presentation,{},one?&first:&second);
    }
    FileThumbnailCache::revalidatePresentation(QStringLiteral("C:/verified"));
    QCOMPARE(FileThumbnailCache::memory(firstKey).validation,FileThumbnailCache::Validation::NeedsVerification);
    QCOMPARE(FileThumbnailCache::memory(secondKey).validation,FileThumbnailCache::Validation::Presentation);
    QVERIFY(FileThumbnailCache::memoryBytes()>FileThumbnailCache::RetainedMemoryLimit);
    TileThumbnails::releaseCachedPresentation(&second);QVERIFY(FileThumbnailCache::memoryBytes()<=FileThumbnailCache::RetainedMemoryLimit);
  }
  void viewReplacementKeepsPixelsUntilTheLastWorkspaceRetires(){
    FileThumbnailCache::clearMemory();
    auto first=std::make_unique<QObject>();auto second=std::make_unique<QObject>();
    TileThumbnails::retainWorkspace(first.get());TileThumbnails::retainWorkspace(first.get());
    TileThumbnails::retainWorkspace(second.get());
    auto view=std::make_unique<TileThumbnails>();
    QImage image(128,128,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::cyan);
    const auto key=QStringLiteral("workspace-retirement");FileThumbnailCache::remember(key,image,128);
    const auto pixels=FileThumbnailCache::memory(key).image.cacheKey();
    for(int cycle=0;cycle<12;++cycle){
      view.reset();QCOMPARE(FileThumbnailCache::memory(key).image.cacheKey(),pixels);
      view=std::make_unique<TileThumbnails>();
    }
    view.reset();first.reset();QCOMPARE(FileThumbnailCache::memory(key).image.cacheKey(),pixels);
    second.reset();QCOMPARE(FileThumbnailCache::memoryBytes(),qint64(0));
  }
  void visibleBudgetDoesNotThrashWhenCapacityIsExceeded() {
    QTemporaryDir dir;
    TileThumbnails cache;
    QImage source(256,256,QImage::Format_RGB32);source.fill(Qt::blue);
    int loaded=0;
    const int cost=FileThumbnailCache::entryCostKiB(FileThumbnailCache::identity(dir.filePath("0.png"),1,1),source.sizeInBytes());
    const int capacity=int(TileThumbnails::ByteLimit/1024)/cost;
    for(int i=0;i<capacity+10;++i) {
      const auto path=dir.filePath(QString::number(i)+".png");QVERIFY(source.save(path));
      cache.request(path,1,1,256);
      QTRY_COMPARE(cache.runningJobs(),0);
      if(!cache.request(path,1,1,256).isNull())++loaded;
      QVERIFY(cache.cachedBytes()<=TileThumbnails::ByteLimit);
      QVERIFY(FileThumbnailCache::memoryBytes()<=FileThumbnailCache::ActiveMemoryLimit);
    }
    QCOMPARE(loaded,int(TileThumbnails::ByteLimit/1024)/cost);
    const auto first=dir.filePath("0.png");
    QVERIFY(!cache.request(first,1,1,256).isNull());
    QCOMPARE(cache.runningJobs(),0);
    cache.beginVisibleSet();
    QVERIFY(FileThumbnailCache::memoryBytes()<=FileThumbnailCache::RetainedMemoryLimit);
    const auto newest=dir.filePath(QString::number(capacity+9)+".png");
    cache.request(newest,1,1,256);
    QTRY_COMPARE(cache.runningJobs(),0);
    QVERIFY(!cache.request(newest,1,1,256).isNull());
    QVERIFY(cache.cachedBytes()<=TileThumbnails::ByteLimit);
    cache.beginVisibleSet();
    QVERIFY(FileThumbnailCache::memoryBytes()<=FileThumbnailCache::RetainedMemoryLimit);
  }
  void shutdownRejectsLateArtworkInvalidation(){auto *icons=SystemFileIcons::instance();icons->shutdown();const auto submitted=icons->submittedJobs();icons->invalidate();QCOMPARE(icons->submittedJobs(),submitted);QVERIFY(icons->m_shuttingDown);QVERIFY(!icons->m_nativeFilterInstalled);}
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(TileThumbnailsTests)
#include "tile_thumbnails_test.moc"
