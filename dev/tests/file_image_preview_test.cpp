#include "runtime/file_image_preview.h"
#include "runtime/file_types.h"
#include "ui/controls/file_browser.h"
#include "ui/models/local_files.h"
#include "runtime/mapped_raster.h"
#include <QDataStream>
#include <QLockFile>
#include <QDir>
#include <QScopeGuard>
#include "runtime/file_png_stream.h"
#include "runtime/file_bmp_stream.h"
#include "runtime/file_stream_scale.h"
#include <QFile>
#include <QImage>
#include <QColorSpace>
#include <QImageWriter>
#include <QImageReader>
#include <QImageIOHandler>
#include <QThreadPool>
#include <QSemaphore>
#include <QRunnable>
#include <QTemporaryDir>
#include <QtTest>

class FileImagePreviewTests final : public QObject {
  Q_OBJECT
private slots:
  void streamScalerRetiresOnCancelAndReadFailure(){
    const QSize source(17,13),target(7,5);int calls=0;
    auto fail=[&](int,QRgb *row){++calls;if(calls==3)return false;std::fill_n(row,source.width(),qRgb(3,5,7));return true;};
    QVERIFY(FileStreamScale::read(source,target,QImage::Format_RGB32,fail,nullptr).isNull());QCOMPARE(calls,3);
    std::atomic_bool cancelled{true};calls=0;
    QVERIFY(FileStreamScale::read(source,target,QImage::Format_RGB32,fail,&cancelled).isNull());QCOMPARE(calls,0);
    cancelled.store(false);calls=0;
    auto cancel=[&](int,QRgb *row){++calls;std::fill_n(row,source.width(),qRgb(3,5,7));cancelled.store(true);return true;};
    QVERIFY(FileStreamScale::read(source,target,QImage::Format_RGB32,cancel,&cancelled).isNull());QCOMPARE(calls,1);
  }
  void adjacentImageUsesFullFileNameForMimeClassification(){
    if(!FileTypes::accepts(FileTypes::Images,"c.svg.gz",false)||FileTypes::accepts(FileTypes::Images,"b.gz",false))
      QSKIP("The active MIME provider does not distinguish compressed SVG names");
    QTemporaryDir temporary;QVERIFY(temporary.isValid());
    for(const auto name:{"a.png","b.gz","c.svg.gz"}){QFile file(temporary.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("fixture"),qint64(7));}
    FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(temporary.path()));
    QTRY_COMPARE(browser.localFiles()->rowCount(browser.localFiles()->index(temporary.path())),3);
    browser.sort(0,Qt::AscendingOrder);
    bool finished=false,okay=false;QString adjacent;
    browser.requestAdjacentImage(temporary.filePath("a.png"),1,this,[&](bool success,QString path){finished=true;okay=success;adjacent=std::move(path);});
    QTRY_VERIFY_WITH_TIMEOUT(finished,15000);QVERIFY(okay);QCOMPARE(adjacent,temporary.filePath("c.svg.gz"));
    finished=false;browser.requestAdjacentImage(temporary.filePath("c.svg.gz"),-1,this,[&](bool success,QString path){finished=true;okay=success;adjacent=std::move(path);});
    QTRY_VERIFY_WITH_TIMEOUT(finished,15000);QVERIFY(okay);QCOMPARE(adjacent,temporary.filePath("a.png"));
  }
  void pngRegionScalingMatchesQtSmoothFilter(){
    QTemporaryDir root;QVERIFY(root.isValid());
    const QSize size(9,7);QImage source(size,QImage::Format_ARGB32_Premultiplied);
    for(int y=0;y<size.height();++y)for(int x=0;x<size.width();++x)
      source.setPixel(x,y,qPremultiply(qRgba((x%2)*230,(y%2)*220,((x+y)%2)*210,80+(x*13+y*17)%176)));
    const auto path=root.filePath("smooth.png");QVERIFY(source.save(path));
    QImageReader reader(path);const auto decoded=reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);QVERIFY(!decoded.isNull());
    const QRect crop(1,1,7,5);
    for(const QSize target:{QSize(7,3),QSize(7,9),QSize(4,3),QSize(11,9)}){
      const auto expected=decoded.copy(crop).scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
      const auto actual=FilePngStream::readRegion(path,size,crop,target);
      QVERIFY(!actual.isNull());QCOMPARE(actual,expected);
    }
  }
  void pngRegionBackingScalingMatchesQtSmoothFilter(){
    QLockFile admission(QDir::temp().filePath("crf-image-preview-backing.lock"));
    if(!admission.tryLock(0))QSKIP("Another preview owns the machine-wide backing");
    admission.unlock();QTemporaryDir root;QVERIFY(root.isValid());
    QImage image(101,83,QImage::Format_ARGB32_Premultiplied);
    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
      image.setPixel(x,y,qPremultiply(qRgba((x*79)%256,(y*71)%256,((x+y)*61)%256,64+(x*3+y*7)%192)));
    const auto path=root.filePath("backed.png");QVERIFY(image.save(path));
    QImageReader reader(path);const auto decoded=reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);QVERIFY(!decoded.isNull());
    const auto cleanup=qScopeGuard([]{FilePngStream::selectRegionBackingSource({});});
    FilePngStream::selectRegionBackingSource(path);FilePngStream::prepareRegionBacking(path,image.size());
    if(admission.tryLock(0)){admission.unlock();QSKIP("PNG backing is unavailable");}
    const QRect crop(3,7,83,67);
    for(const QSize target:{QSize(39,31),QSize(100,31),QSize(39,99),QSize(100,99)}){
      const auto expected=decoded.copy(crop).scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
      QCOMPARE(FilePngStream::readRegion(path,image.size(),crop,target),expected);
    }
    FilePngStream::selectRegionBackingSource({});QVERIFY(admission.tryLock(0));admission.unlock();
  }
  void rejectedPngBackingTasksRetireImmediately(){
    QThreadPool pool;pool.setMaxThreadCount(1);QSemaphore started,release;
    pool.start(QRunnable::create([&]{started.release();release.acquire();}));
    const auto cleanup=qScopeGuard([&]{release.release();pool.waitForDone();});
    QVERIFY(started.tryAcquire(1,5000));
    struct Task final:QRunnable {
      explicit Task(std::atomic<int> &retired):retired(retired){}
      ~Task()override{++retired;}
      void run()override{}
      std::atomic<int> &retired;
    };
    std::atomic<int> retired{0};
    for(int i=0;i<1000;++i)QVERIFY(!FilePngStream::tryStartBacking(pool,new Task(retired)));
    QCOMPARE(retired.load(),1000);
  }
  void boundedBmpRegionsRespectRowOrderAndPadding(){
    QTemporaryDir root;QVERIFY(root.isValid());
    const QSize size(7,5);QImage source(size,QImage::Format_RGB32);
    for(int y=0;y<size.height();++y)for(int x=0;x<size.width();++x)source.setPixel(x,y,qRgb((x%2)*220+y*5,(y%2)*230+x*3,((x+y)%2)*220+y*5));
    for(int bits:{24,32})for(bool topDown:{false,true}){
      const auto path=root.filePath(QString("%1-%2.bmp").arg(bits).arg(topDown?"top":"bottom"));QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
      QDataStream out(&file);out.setByteOrder(QDataStream::LittleEndian);
      const int bytesPerPixel=bits/8;const quint32 stride=(size.width()*bytesPerPixel+3)&~3;
      out<<quint16(0x4d42)<<quint32(54+stride*size.height())<<quint32(0)<<quint32(54);
      out<<quint32(40)<<qint32(size.width())<<qint32(topDown?-size.height():size.height())<<quint16(1)<<quint16(bits);
      out<<quint32(0)<<quint32(stride*size.height())<<qint32(0)<<qint32(0)<<quint32(0)<<quint32(0);
      for(int row=0;row<size.height();++row){const int y=topDown?row:size.height()-1-row;
        for(int x=0;x<size.width();++x){const auto pixel=source.pixel(x,y);out<<quint8(qBlue(pixel))<<quint8(qGreen(pixel))<<quint8(qRed(pixel));if(bits==32)out<<quint8((x*47+y*29)&255);}
        for(int pad=size.width()*bytesPerPixel;pad<int(stride);++pad)out<<quint8(0);
      }
      file.close();const QRect crop(1,1,5,3);
      QCOMPARE(FileImagePreview::sourceSize(path),size);
      if(!topDown){QImageReader reader(path);const auto qt=reader.read();QVERIFY(!qt.isNull());
        for(int y=0;y<size.height();++y)for(int x=0;x<size.width();++x)QCOMPARE(qt.pixel(x,y),source.pixel(x,y));}
      // Record the existing vertical resampling discrepancy against Qt's
      // smooth scaler. Remove the expected failures when the streamed route
      // performs the same filtering with a bounded working set.
      for(const QSize target:{QSize(5,2),QSize(5,7)}){
        const auto expected=source.copy(crop).scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
        const auto scaled=FileBmpStream::readRegion(path,size,crop,target);
        QVERIFY(!scaled.isNull());
        QCOMPARE(scaled,expected);
      }
      const auto direct=FileBmpStream::readRegion(path,size,crop,crop.size());
      QCOMPARE(direct.size(),crop.size());
      for(int y=0;y<crop.height();++y)for(int x=0;x<crop.width();++x)
        QCOMPARE(direct.pixel(x,y),source.pixel(crop.x()+x,crop.y()+y));
      FileImagePreviewSession session;QImage actual;
      session.request(path,5,crop,[&](QImage image,QSize,QRect){actual=std::move(image);});
      QTRY_VERIFY_WITH_TIMEOUT(!actual.isNull(),10000);
      QCOMPARE(actual.size(),crop.size());QCOMPARE(actual.colorSpace(),QColorSpace(QColorSpace::SRgb));
      for(int y=0;y<crop.height();++y)for(int x=0;x<crop.width();++x)
        QCOMPARE(actual.pixel(x,y),source.pixel(crop.x()+x,crop.y()+y));
      session.cancel();
      std::atomic_bool cancelled{true};QVERIFY(FileBmpStream::readRegion(path,size,crop,crop.size(),&cancelled).isNull());
      QVERIFY(file.open(QIODevice::ReadWrite));QVERIFY(file.resize(60));file.close();
      QVERIFY(FileBmpStream::readRegion(path,size,crop,crop.size()).isNull());
    }
  }
  void pngRegionBackingRetiresOnSourceReplacement(){
    QLockFile probe(QDir::temp().filePath("crf-image-preview-backing.lock"));
    if(!probe.tryLock(0))QSKIP("Another preview owns the machine-wide backing");
    probe.unlock();
    const auto cleanup=qScopeGuard([]{FilePngStream::selectRegionBackingSource({});});
    QTemporaryDir root;QVERIFY(root.isValid());
    const auto first=root.filePath("first.png"),second=root.filePath("second.png");
    const QSize size(256,192);QImage image(size,QImage::Format_ARGB32);
    image.fill(QColor(70,90,110,150));QVERIFY(image.save(first));
    image.fill(QColor(180,30,50));QVERIFY(image.save(second));
    FilePngStream::selectRegionBackingSource(first);
    FilePngStream::prepareRegionBacking(first,size);
    QVERIFY2(!probe.tryLock(0),"The first backing was not created");
    FilePngStream::selectRegionBackingSource(second);
    QVERIFY2(probe.tryLock(0),"Replacing the source did not retire the first backing");
    probe.unlock();
    FilePngStream::prepareRegionBacking(second,size);
    QVERIFY2(!probe.tryLock(0),"The second backing could not acquire admission");
    const auto region=FilePngStream::readRegion(second,size,QRect(0,0,64,64),QSize(64,64));
    QVERIFY(!region.isNull());QCOMPARE(region.pixelColor(0,0),image.pixelColor(0,0));
    FilePngStream::selectRegionBackingSource({});
    QVERIFY2(probe.tryLock(0),"Clearing the source did not release admission");
    probe.unlock();
  }
  void streamingReceiverValidatesAndRetiresFragmentedReplies(){
    const auto initial=MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview);
    QImage source(3,2,QImage::Format_ARGB32_Premultiplied);source.fill(QColor(31,101,203,127));
    QByteArray reply;QDataStream stream(&reply,QIODevice::WriteOnly);
    stream<<quint32(0x43524631)<<quint32(3)<<quint32(2)<<quint32(30)<<quint32(20);
    QCOMPARE(FileImagePreview::replyHeader(source,QSize(30,20)),reply);
    QVERIFY(FileImagePreview::replyHeader(source,QSize()).isEmpty());
    QVERIFY(FileImagePreview::replyHeader(source.convertToFormat(QImage::Format_RGB32),QSize(30,20)).isEmpty());
    stream.writeRawData(reinterpret_cast<const char *>(source.constBits()),int(source.sizeInBytes()));
    {
      FileImagePreview::Receiver receiver;for(const auto byte:reply)QVERIFY(receiver.append(&byte,1));
      QSize size;auto image=receiver.finish(&size);QCOMPARE(size,QSize(30,20));QCOMPARE(image.size(),source.size());QCOMPARE(image.pixel(0,0),source.pixel(0,0));QCOMPARE(image.pixel(2,1),source.pixel(2,1));
    }
    QCOMPARE(MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview),initial);
    {FileImagePreview::Receiver receiver;QVERIFY(receiver.append(reply.constData(),reply.size()-1));QVERIFY(receiver.finish().isNull());}
    {FileImagePreview::Receiver receiver;QVERIFY(receiver.append(reply.constData(),reply.size()));QVERIFY(!receiver.append("x",1));QVERIFY(receiver.finish().isNull());}
    {FileImagePreview::Receiver receiver;auto bad=reply;bad[0]='x';QVERIFY(!receiver.append(bad.constData(),bad.size()));QVERIFY(receiver.finish().isNull());}
    {QByteArray oversized;QDataStream out(&oversized,QIODevice::WriteOnly);out<<quint32(0x43524631)<<quint32(16384)<<quint32(16384)<<quint32(1)<<quint32(1);FileImagePreview::Receiver receiver;QVERIFY(!receiver.append(oversized.constData(),oversized.size()));}
    QCOMPARE(MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview),initial);
  }
  void boundedRasterRepliesRejectMalformedDimensionsAndRetainExactAlpha(){
    const auto initialPreviewBytes=MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview);
    QImage source(3,2,QImage::Format_ARGB32_Premultiplied);source.fill(QColor(31,101,203,127));
    QByteArray reply;QDataStream stream(&reply,QIODevice::WriteOnly);
    stream<<quint32(0x43524631)<<quint32(3)<<quint32(2)<<quint32(30)<<quint32(20);
    stream.writeRawData(reinterpret_cast<const char *>(source.constBits()),int(source.sizeInBytes()));
    QSize sourceSize;auto decoded=FileImagePreview::fromReply(reply,&sourceSize);
    QCOMPARE(decoded.size(),source.size());QCOMPARE(sourceSize,QSize(30,20));
    QVERIFY(MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview)>initialPreviewBytes);
    QCOMPARE(decoded.pixel(0,0),source.pixel(0,0));QCOMPARE(decoded.pixel(2,1),source.pixel(2,1));
    decoded={};QCOMPARE(MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview),initialPreviewBytes);
    QVERIFY(FileImagePreview::fromReply(reply.chopped(1)).isNull());
    QVERIFY(FileImagePreview::fromReply(reply+'x').isNull());
    reply[0]='x';QVERIFY(FileImagePreview::fromReply(reply).isNull());
    QByteArray oversized;QDataStream invalid(&oversized,QIODevice::WriteOnly);
    invalid<<quint32(0x43524631)<<quint32(16384)<<quint32(16384)<<quint32(16384)<<quint32(16384);
    QVERIFY(FileImagePreview::fromReply(oversized).isNull());
  }
  void sessionReusesOneHelperAndRetiresItOnCancel(){
    QTemporaryDir root;QImage source(640,480,QImage::Format_ARGB32_Premultiplied);
    for(int y=0;y<source.height();++y){auto *pixels=reinterpret_cast<QRgb *>(source.scanLine(y));for(int x=0;x<source.width();++x)pixels[x]=qRgba(x%256,y%256,(x+y)%256,128+x%128);}
    const auto path=root.filePath("session.png");QVERIFY(source.save(path));
    FileImagePreviewSession session;QImage first,second;const QRect a(0,0,320,240),b(320,0,320,240);
    session.request(path,256,a,[&](QImage image,QSize size,QRect region){first=std::move(image);QCOMPARE(size,source.size());QCOMPARE(region,a);});
    QTRY_VERIFY_WITH_TIMEOUT(!first.isNull(),10000);const auto pid=session.helperProcessId();QVERIFY(pid>0);
    session.request(path,256,b,[&](QImage image,QSize size,QRect region){second=std::move(image);QCOMPARE(size,source.size());QCOMPARE(region,b);});
    QTRY_VERIFY_WITH_TIMEOUT(!second.isNull(),10000);QCOMPARE(session.helperProcessId(),pid);
    session.cancel();QCOMPARE(session.helperProcessId(),qint64(0));
  }
  void rapidSessionDemandPublishesRunningAndLatestRegions(){
    QTemporaryDir root;QImage source(2048,2048,QImage::Format_ARGB32_Premultiplied);
    for(int y=0;y<source.height();++y){auto *pixels=reinterpret_cast<QRgb *>(source.scanLine(y));for(int x=0;x<source.width();++x)pixels[x]=qRgb((x+y)%256,(2*x+y)%256,(x+3*y)%256);}
    const auto path=root.filePath("rapid.png");QVERIFY(source.save(path));
    FileImagePreviewSession session;QList<QRect> receipts;
    const QRect first(0,0,1024,1024),middle(1024,0,1024,1024),latest(0,1024,1024,1024);
    const auto receive=[&](QImage image,QSize size,QRect region){QVERIFY(!image.isNull());QCOMPARE(size,source.size());receipts.append(region);};
    session.request(path,1024,first,receive);QTRY_COMPARE_WITH_TIMEOUT(session.activeRequests(),1,10000);
    session.request(path,1024,middle,receive);session.request(path,1024,latest,receive);
    QTRY_VERIFY_WITH_TIMEOUT(receipts.contains(latest),30000);QCOMPARE(receipts,(QList<QRect>{first,latest}));
    const auto pid=session.helperProcessId();QVERIFY(pid>0);session.cancel();QCOMPARE(session.helperProcessId(),qint64(0));
  }
  void latestDecodeFailureCompletesItsDemand(){
    QTemporaryDir root;const auto path=root.filePath("broken.png");
    QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QVERIFY(file.write("not a png")>0);file.close();
    FileImagePreviewSession session;int receipts=0;QImage result;QRect completed;
    const QRect region(0,0,32,32);
    session.request(path,32,region,[&](QImage image,QSize,QRect value){++receipts;result=std::move(image);completed=value;});
    QTRY_COMPARE_WITH_TIMEOUT(receipts,1,10000);QVERIFY(result.isNull());QCOMPARE(completed,region);
    QImage source(64,64,QImage::Format_ARGB32_Premultiplied);source.fill(Qt::cyan);
    const auto validPath=root.filePath("valid.png");QVERIFY(source.save(validPath));
    session.request(validPath,32,region,[&](QImage image,QSize,QRect value){++receipts;result=std::move(image);completed=value;});
    QTRY_COMPARE_WITH_TIMEOUT(receipts,2,10000);QVERIFY(!result.isNull());QCOMPARE(completed,region);
    session.cancel();
  }
  void commonRasterFormatsUseTheSameRegionSession_data(){
    QTest::addColumn<QByteArray>("format");
    for(const auto &format:QList<QByteArray>{"png","jpg","bmp","tiff","webp"})
      QTest::newRow(format.constData())<<format;
  }
  void commonRasterFormatsUseTheSameRegionSession(){
    QFETCH(QByteArray,format);
    QVERIFY2(QImageWriter::supportedImageFormats().contains(format),format.constData());
    QTemporaryDir root;QImage source(1024,768,QImage::Format_ARGB32_Premultiplied);
    for(int y=0;y<source.height();++y){auto *pixels=reinterpret_cast<QRgb *>(source.scanLine(y));
      for(int x=0;x<source.width();++x)pixels[x]=qRgba(x%256,y%256,(x+y)%256,64+(x+y)%192);}
    const auto path=root.filePath("region."+QString::fromLatin1(format));
    QImageWriter writer(path,format);if(format=="jpg")writer.setQuality(90);
    QVERIFY2(writer.write(source),qPrintable(writer.errorString()));
    QImageReader capabilities(path);
    qInfo()<<format<<"scaled"<<capabilities.supportsOption(QImageIOHandler::ScaledSize)
           <<"clip"<<capabilities.supportsOption(QImageIOHandler::ClipRect)
           <<"scaledClip"<<capabilities.supportsOption(QImageIOHandler::ScaledClipRect);
    const QRect region(257,129,511,383);FileImagePreviewSession session;int receipts=0;QImage result;QSize dimensions;QRect completed;
    session.request(path,320,region,[&](QImage image,QSize size,QRect value){++receipts;result=std::move(image);dimensions=size;completed=value;});
    QTRY_COMPARE_WITH_TIMEOUT(receipts,1,15000);
    QVERIFY2(!result.isNull(),format.constData());QCOMPARE(dimensions,source.size());QCOMPARE(completed,region);
    QVERIFY(result.width()<=320&&result.height()<=320);
    if(format=="tiff"||format=="webp"){
      auto expected=QImageReader(path).read().copy(region).scaled(result.size(),Qt::IgnoreAspectRatio,Qt::SmoothTransformation)
        .convertToFormat(QImage::Format_ARGB32_Premultiplied);
      QCOMPARE(result.size(),expected.size());
      for(int y=0;y<result.height();++y)
        for(int x=0;x<result.width();++x)QCOMPARE(result.pixel(x,y),expected.pixel(x,y));
    }
    session.cancel();
  }
  void unsupportedRegionDecoderRejectsOversizedSource(){
    QTemporaryDir root;QImage source(1025,1024,QImage::Format_RGB32);source.fill(Qt::red);
    for(const auto &format:QList<QByteArray>{"tiff","webp"}){
      const auto path=root.filePath("large."+QString::fromLatin1(format));
      QVERIFY(QImageWriter(path,format).write(source));QImageReader reader(path);
      if(reader.supportsOption(QImageIOHandler::ClipRect))continue;
      FileImagePreviewSession session;int receipts=0;QImage result;
      session.request(path,128,QRect(0,0,128,128),[&](QImage image,QSize,QRect){result=std::move(image);++receipts;});
      QTRY_COMPARE_WITH_TIMEOUT(receipts,1,15000);QVERIFY(result.isNull());session.cancel();
    }
  }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FileImagePreviewTests)
#include "file_image_preview_test.moc"
