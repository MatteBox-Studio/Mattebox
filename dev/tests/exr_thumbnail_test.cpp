#include "runtime/file_exr_thumbnail.h"
#include "runtime/file_native_image.h"
#include "runtime/file_types.h"
#include "runtime/file_thumbnail_cache.h"
#include "ui/controls/tile_thumbnails.h"
#include "ui/controls/file_tiles.h"
#include "ui/models/file_model.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QFile>
#include <QtEndian>
#include <QElapsedTimer>
#include <QTimer>
#include <QScrollBar>
#include <QtCore/qfloat16.h>
#include <cstring>
#include <array>
#include <filesystem>

namespace {
void integer(QByteArray &data,quint32 value){const auto little=qToLittleEndian(value);data.append(reinterpret_cast<const char *>(&little),4);}
void offset(QByteArray &data,quint64 value){const auto little=qToLittleEndian(value);data.append(reinterpret_cast<const char *>(&little),8);}
void real(QByteArray &data,float value){quint32 bits;std::memcpy(&bits,&value,4);integer(data,bits);}
void attribute(QByteArray &data,const char *name,const char *type,const QByteArray &value){
  data.append(name).append('\0').append(type).append('\0');integer(data,quint32(value.size()));data.append(value);
}
// Independent minimal OpenEXR serializer: fixed-offset RGB FLOAT scanline data.
// It does not call the decoder library's writer or conversion implementation.
QByteArray fixture(int width,int height,bool zip,const QByteArray &prefix={},
                   const QByteArray &colorSpace={},std::array<float,3> rgb={{4,0,0}},float alpha=-1,bool gradient=false,bool half=false){
  QByteArray header;integer(header,20000630);integer(header,2);QByteArray channels;
  const QList<QByteArray> names=alpha<0?QList<QByteArray>{"B","G","R"}:QList<QByteArray>{"A","B","G","R"};
  for(const auto &name:names){
    channels.append(prefix+name).append('\0');integer(channels,half?1:2);
    channels.append(QByteArray(4,'\0'));integer(channels,1);integer(channels,1);
  }
  channels.append('\0');attribute(header,"channels","chlist",channels);
  if(!colorSpace.isEmpty())attribute(header,"colorInteropID","string",colorSpace);
  attribute(header,"compression","compression",QByteArray(1,zip?'\3':'\0'));
  QByteArray window;integer(window,quint32(-3));integer(window,7);integer(window,width-4);integer(window,height+6);
  attribute(header,"dataWindow","box2i",window);attribute(header,"displayWindow","box2i",window);
  attribute(header,"lineOrder","lineOrder",QByteArray(1,'\0'));
  QByteArray one;real(one,1);attribute(header,"pixelAspectRatio","float",one);attribute(header,"screenWindowWidth","float",one);
  attribute(header,"screenWindowCenter","v2f",QByteArray(8,'\0'));header.append('\0');
  const int rows=zip?16:1,blocks=(height+rows-1)/rows;
  QList<QByteArray> chunks;
  for(int block=0;block<blocks;++block){
    QByteArray raw;
    for(int y=0;y<qMin(rows,height-block*rows);++y)for(const auto &name:names)for(int x=0;x<width;++x){
      float sample=name=="A"?alpha:name=="R"?rgb[0]:name=="G"?rgb[1]:rgb[2];
      if(gradient&&name!="A")sample+=((block*rows+y)%17)*.03125f;
      if(half){const qfloat16 value(sample);quint16 bits;std::memcpy(&bits,&value,2);const auto little=qToLittleEndian(bits);raw.append(reinterpret_cast<const char *>(&little),2);}
      else real(raw,sample);
    }
    QByteArray packed=raw;
    if(zip){
      QByteArray reordered(raw.size(),Qt::Uninitialized);const int half=(raw.size()+1)/2;
      for(int i=0;i<raw.size();++i)reordered[i/2+(i%2?half:0)]=raw[i];
      uchar previous=uchar(reordered[0]);
      for(int i=1;i<reordered.size();++i){const uchar current=uchar(reordered[i]);reordered[i]=char(current-previous+128);previous=current;}
      const auto compressed=qCompress(reordered,6).mid(4);if(compressed.size()<packed.size())packed=compressed;
    }
    QByteArray chunk;integer(chunk,7+block*rows);integer(chunk,quint32(packed.size()));chunk.append(packed);chunks.append(chunk);
  }
  QByteArray result=header;quint64 position=quint64(header.size())+quint64(blocks)*8;
  for(const auto &chunk:chunks){offset(result,position);position+=quint64(chunk.size());}
  for(const auto &chunk:chunks)result.append(chunk);
  return result;
}
QString save(QTemporaryDir &directory,const QByteArray &data,const QString &name="image.exr"){
  const auto path=directory.filePath(name);QFile file(path);if(!file.open(QIODevice::WriteOnly)||file.write(data)!=data.size())return {};return path;
}
}
class ExrThumbnailTests final:public QObject {
  Q_OBJECT
private slots:
  void nativePreviewRegionMatchesFullResolutionAndPreservesAlpha(){
    QTemporaryDir directory;QVERIFY(directory.isValid());
    const auto exr=save(directory,fixture(320,128,true,{}, {},{{.125f,.25f,.5f}},.5f,true),"region.exr");
    const QRect region(73,29,113,57);
    const auto full=FileNativeImage::preview(exr,320);
    const auto part=FileNativeImage::previewRegion(exr,region,320);
    QCOMPARE(part.size(),region.size());QCOMPARE(part,full.copy(region));
    QVERIFY(part.pixelColor(20,20).alpha()>0&&part.pixelColor(20,20).alpha()<255);
    QVERIFY(FileNativeImage::previewRegion(exr,QRect(-1,0,10,10),100).isNull());
    QByteArray hdr="#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 128 +X 320\n";
    for(int y=0;y<128;++y)for(int x=0;x<320;++x){hdr.append(char(8+x%200));hdr.append(char(16+y));hdr.append(char(32));hdr.append(char(128));}
    const auto path=save(directory,hdr,"region.hdr");
    const auto hdrFull=FileNativeImage::preview(path,320);
    const auto hdrPart=FileNativeImage::previewRegion(path,region,320);
    QCOMPARE(hdrPart.size(),region.size());QCOMPARE(hdrPart,hdrFull.copy(region));
    const auto tailMissing=save(directory,hdr.chopped(320*4*10),"region-tail.hdr");
    QCOMPARE(FileNativeImage::previewRegion(tailMissing,region,320),hdrPart);
    QVERIFY(FileNativeImage::preview(tailMissing,320).isNull());
    QVERIFY(FileNativeImage::previewRegion(path,QRect(300,0,30,20),100).isNull());
  }
  void nativePreviewDemandExceedsThumbnailWithoutChangingAlphaOrMapping(){
    QTemporaryDir directory;QVERIFY(directory.isValid());
    const auto exr=save(directory,fixture(1024,512,true,{}, {},{{.125f,.25f,.5f}},.5f),"adaptive.exr");
    const auto small=FileNativeImage::thumbnail(exr,256);
    const auto detail=FileNativeImage::preview(exr,768);
    QCOMPARE(small.size(),QSize(256,128));QCOMPARE(detail.size(),QSize(768,384));
    QCOMPARE(detail.pixel(400,200),small.pixel(100,50));
    QVERIFY(detail.pixelColor(400,200).alpha()>0&&detail.pixelColor(400,200).alpha()<255);
    QVERIFY(FileNativeImage::thumbnail(exr,768).isNull());
    QVERIFY(FileNativeImage::preview(exr,16385).isNull());
    const auto capped=FileNativeImage::previewSize(QSize(65535,65535),16384);
    QVERIFY(qint64(capped.width())*capped.height()<=16*1024*1024);
    QByteArray hdr="#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 512 +X 1024\n";
    const QByteArray pixel=QByteArray::fromHex("20408080");
    for(int row=0;row<512;++row)for(int col=0;col<1024;++col)hdr.append(pixel);
    const auto path=save(directory,hdr,"adaptive.hdr");
    const auto hdrSmall=FileNativeImage::thumbnail(path,256);
    const auto hdrDetail=FileNativeImage::preview(path,768);
    QCOMPARE(hdrDetail.size(),QSize(768,384));
    QCOMPARE(hdrDetail.pixel(400,200),hdrSmall.pixel(100,50));
    QVERIFY(FileNativeImage::thumbnail(path,768).isNull());
    const auto broken=save(directory,hdr.chopped(1),"broken-preview.hdr");
    QVERIFY(FileNativeImage::preview(broken,768).isNull());
  }
  void sparseChunkDiscoveryDoesNotReadTheSourceTwice(){
    QTemporaryDir directory;QVERIFY(directory.isValid());
    const auto data=fixture(2048,256,false);const auto path=save(directory,data);QVERIFY(!path.isEmpty());
    QVariantMap diagnostics;const auto image=fileExrThumbnail(path,256,&diagnostics);
    QCOMPARE(image.size(),QSize(256,32));QVERIFY(image.pixelColor(128,16).red()>0);
    const auto bytes=diagnostics.value("sourceBytesRead").toLongLong();
    QVERIFY2(bytes>0&&bytes<=data.size()+1024*1024,qPrintable(QString("source bytes read: %1, source size: %2").arg(bytes).arg(data.size())));
  }
  void radianceOrientationsAndTruncatedPayloadsShareTheNativeImageOwner(){
    QTemporaryDir directory;QImage reference;
    for(bool rows:{true,false})for(bool forward:{true,false})for(bool columns:{true,false}){
      const int width=16,height=8,lines=rows?height:width,length=rows?width:height;
      QByteArray raw="#?RADIANCE\nPRIMARIES=0 0 0 0 0 0 0 0\nFORMAT=32-bit_rle_rgbe\n\n";
      raw.append(forward?(rows?'-':'+'):(rows?'+':'-')).append(rows?'Y':'X').append(' ').append(QByteArray::number(lines)).append(' ')
          .append(columns?(rows?'+':'-'):(rows?'-':'+')).append(rows?'X':'Y').append(' ').append(QByteArray::number(length)).append('\n');
      for(int line=0;line<lines;++line){raw.append(char(2)).append(char(2)).append(char(length>>8)).append(char(length&255));
        for(int channel=0;channel<4;++channel){raw.append(char(length));for(int col=0;col<length;++col){
          const int a=forward?line:lines-1-line,b=columns?col:length-1-col,x=rows?b:a,y=rows?a:b;
          raw.append(char(channel==0?8+x*4:channel==1?16+y*8:channel==2?32:128));
        }}
      }
      const auto path=save(directory,raw,"oriented.hdr");QCOMPARE(FileNativeImage::size(path),QSize(width,height));
      const auto image=FileNativeImage::thumbnail(path,256);QVERIFY(!image.isNull());
      if(reference.isNull())reference=image;else QCOMPARE(image,reference);
      const auto broken=save(directory,raw.left(raw.size()-1),"broken.hdr");QVERIFY(FileNativeImage::thumbnail(broken,256).isNull());
    }
    const auto exr=save(directory,fixture(1,1,false,{}, {},{{8.f/256,16.f/256,32.f/256}}),"reference.exr");
    QCOMPARE(reference.pixel(0,0),fileExrThumbnail(exr,256).pixel(0,0));
    const auto flat=save(directory,QByteArray("#?RGBE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 7\n")+QByteArray::fromHex("8000008001010106"),"flat.hdr");
    const auto image=FileNativeImage::thumbnail(flat,256);QCOMPARE(image.size(),QSize(7,1));QCOMPARE(image.pixel(0,0),image.pixel(6,0));
    QVERIFY(FileTypes::nativeImageReader("environment.HDR"));QVERIFY(FileTypes::accepts(FileTypes::Images,"environment.hdr",false));
  }
  void realRadiance4k8kPreviewsStreamAndUseTheSharedTileCache(){
    const QDir directory(QStringLiteral(FRAME_RADIANCE_REAL_SAMPLES));
    if(!directory.exists())QSKIP("Explicit public Radiance fixture directory is absent");
    for(const auto &name:{QString("000-kloppenheim_06_4k.hdr"),QString("001-kloppenheim_06_8k.hdr")}){
      const auto path=directory.filePath(name);QVERIFY(QFileInfo::exists(path));
      QCOMPARE(FileNativeImage::size(path),name.contains("8k")?QSize(8192,4096):QSize(4096,2048));
      QVariantMap metrics;QElapsedTimer clock;clock.start();const auto image=FileNativeImage::thumbnail(path,256,&metrics);
      QCOMPARE(image.size(),QSize(256,128));QVERIFY(metrics.value("scratchBytes").toLongLong()<640*1024);
      QVERIFY(image.pixelColor(128,64).alpha()==255);qInfo()<<"radiance-stream"<<name<<clock.elapsed()<<metrics;
      const QFileInfo info(path);TileThumbnails cache;int heartbeats=0;QTimer heartbeat;heartbeat.setInterval(10);connect(&heartbeat,&QTimer::timeout,this,[&]{++heartbeats;});heartbeat.start();
      cache.request(path,info.size(),info.lastModified().toMSecsSinceEpoch(),256);
      const auto ready=[&]{return !cache.request(path,info.size(),info.lastModified().toMSecsSinceEpoch(),256).isNull();};
      QTRY_VERIFY_WITH_TIMEOUT(ready(),30000);QTRY_COMPARE_WITH_TIMEOUT(cache.runningJobs(),0,10000);
      const auto decoded=cache.sourceDecodes();QVERIFY(!cache.request(path,info.size(),info.lastModified().toMSecsSinceEpoch(),256).isNull());
      QCOMPARE(cache.sourceDecodes(),decoded);QVERIFY(heartbeats>0);qInfo()<<"radiance-tile"<<name<<"heartbeats"<<heartbeats<<"decoded"<<decoded;
      cache.clear();QCOMPARE(cache.cachedBytes(),qint64(0));
    }
  }
  void realRadianceFolderReclaimsHiddenDemandAndReusesPersistedPreviews(){
    const auto previousTrace=qgetenv("FRAME_THUMBNAIL_CACHE_TRACE");qputenv("FRAME_THUMBNAIL_CACHE_TRACE","1");
    const auto restoreTrace=qScopeGuard([&]{if(previousTrace.isNull())qunsetenv("FRAME_THUMBNAIL_CACHE_TRACE");else qputenv("FRAME_THUMBNAIL_CACHE_TRACE",previousTrace);});
    const QDir directory(QStringLiteral(FRAME_RADIANCE_REAL_SAMPLES));
    const auto files=directory.entryInfoList({"*.hdr"},QDir::Files,QDir::Name);
    if(files.isEmpty())QSKIP("Explicit public Radiance fixture directory is absent");
    QCOMPARE(files.size(),128);FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));QList<FileEntry> entries;
    for(const auto &file:files){FileEntry entry;entry.id=file.absoluteFilePath();entry.name=file.fileName();entry.localPath=file.absoluteFilePath();entry.bytes=file.size();entry.modifiedAt=file.lastModified();entries.append(entry);}
    model.appendBatch(entries);FileTiles view(&model);view.resize(760,420);view.setZoom(60);view.setAttribute(Qt::WA_ShowWithoutActivating);
    int heartbeats=0;QTimer heartbeat;heartbeat.setInterval(10);connect(&heartbeat,&QTimer::timeout,this,[&]{++heartbeats;});heartbeat.start();
    view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));auto *cache=view.findChild<TileThumbnails *>();QVERIFY(cache);
    const auto ready=[&]{int visible=0;for(int row=0;row<model.rowCount();++row){const auto index=model.index(row,view.modelColumn());
      if(!view.visualRect(index).intersects(view.viewport()->rect()))continue;++visible;if(view.thumbnail(index,128).isNull())return false;
    }return visible>0;};
    // WSL fixtures live on the Windows-mounted source volume. Whole-file RGBE
    // streaming there measures provider throughput as well as decoding; retain
    // the same 128-file/visible-demand workload and report its elapsed time.
    const int providerDeadline=120000;
    QElapsedTimer clock;clock.start();QTRY_VERIFY_WITH_TIMEOUT(ready(),providerDeadline);
    const auto first=cache->sourceDecodes();QVERIFY(first>0&&first<128);QVERIFY(heartbeats>0);
    qInfo()<<"radiance-folder-first-visible-ms"<<clock.elapsed()<<"decoded"<<first<<"gui-heartbeats"<<heartbeats;
    view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum());QTRY_VERIFY_WITH_TIMEOUT(ready(),providerDeadline);
    const auto fullQuality=[&]{for(int row=0;row<model.rowCount();++row){const auto index=model.index(row,view.modelColumn());
      if(!view.visualRect(index).intersects(view.viewport()->rect()))continue;
      const auto key=FileThumbnailCache::identity(index.data(FileModel::PathRole).toString(),index.data(FileModel::BytesRole).toLongLong(),index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch());
      view.thumbnail(index,128);if(FileThumbnailCache::memory(key).attemptedSide<128)return false;
    }return true;};
    QTRY_VERIFY_WITH_TIMEOUT(fullQuality(),providerDeadline);
    QTRY_COMPARE_WITH_TIMEOUT(cache->runningJobs(),0,providerDeadline);QVERIFY(cache->cachedBytes()<=TileThumbnails::ByteLimit);
    view.hide();QTRY_COMPARE_WITH_TIMEOUT(cache->runningJobs(),0,10000);QCOMPARE(cache->cachedBytes(),qint64(0));
    const auto decoded=cache->sourceDecodes(),helpers=cache->nativeHelperStarts();
    // Cold-process cache replay simulation, not a normal memory-trimming path.
    for(int cycle=0;cycle<3;++cycle){FileThumbnailCache::clearMemory();view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTRY_VERIFY_WITH_TIMEOUT(ready(),15000);QTRY_COMPARE_WITH_TIMEOUT(cache->runningJobs(),0,10000);
    QCOMPARE(cache->sourceDecodes(),decoded);QCOMPARE(cache->nativeHelperStarts(),helpers);view.hide();}
  }
  void sampledRowWindowsMatchTheFullRasterWithoutChangingPixels(){
    for(bool zip:{false,true})for(bool half:{false,true})for(const auto size:{QSize(96,65),QSize(19,67),QSize(129,1),QSize(1,129)}){
      QTemporaryDir directory;
      const auto path=save(directory,fixture(size.width(),size.height(),zip,"beauty.",{},{{.125f,.25f,.5f}},.5f,true,half));
      const auto full=fileExrThumbnail(path,256);QCOMPARE(full.size(),size);
      for(int side:{1,7,16,32}){
        const auto small=fileExrThumbnail(path,side);QVERIFY(!small.isNull());
        for(int y=0;y<small.height();++y)for(int x=0;x<small.width();++x){
          const int sx=int(qint64(2*x+1)*size.width()/(2*small.width()));
          const int sy=int(qint64(2*y+1)*size.height()/(2*small.height()));
          QCOMPARE(small.pixel(x,y),full.pixel(sx,sy));
        }
      }
    }
  }
  void halfPlanesUseHalfTheScratchAndKeepTheFloatReferencePixels(){
    QTemporaryDir directory;
    for(bool zip:{false,true}){
      const auto values=std::array<float,3>{.125f,.25f,.5f};
      const auto floats=save(directory,fixture(257,65,zip,"beauty.",{},values,.5f,true,false),"float.exr");
      const auto halves=save(directory,fixture(257,65,zip,"beauty.",{},values,.5f,true,true),"half.exr");
      QVariantMap floatMetrics,halfMetrics;
      const auto expected=fileExrThumbnail(floats,61,&floatMetrics);
      const auto actual=fileExrThumbnail(halves,61,&halfMetrics);
      QVERIFY(!expected.isNull());QCOMPARE(actual,expected);
      const auto halfBytes=halfMetrics.value("peakPlaneCapacityBytes").toLongLong();
      QVERIFY(halfBytes>0);QCOMPARE(2*halfBytes,floatMetrics.value("peakPlaneCapacityBytes").toLongLong());
    }
  }
  void imageDimensionsReadHeadersWithoutDecodingPixelChunks(){
    QTemporaryDir directory;
    for(bool zip:{false,true}){
      const auto bytes=fixture(129,65,zip);
      const auto path=save(directory,bytes);
      QCOMPARE(fileExrImageSize(path),QSize(129,65));
      // Pixel damage must not force a complete raster decode for properties.
      const auto damaged=save(directory,bytes.left(bytes.size()-17),"damaged.exr");
      QCOMPARE(fileExrImageSize(damaged),QSize(129,65));
    }
    const auto bad=save(directory,QByteArray("not an exr"),"bad.exr");
    QVERIFY(!fileExrImageSize(bad).isValid());
  }
  void scanlineRgbZipHdrAndLayerNamesUseTheSameDecoder(){
    for(bool zip:{false,true})for(const auto &layer:{QByteArray(),QByteArray("beauty.")}){
      QTemporaryDir directory;const auto path=save(directory,fixture(64,32,zip,layer));QVERIFY(!path.isEmpty());
      const auto image=fileExrThumbnail(path,32);QCOMPARE(image.size(),QSize(32,16));
      const auto color=image.pixelColor(16,8);QVERIFY(color.red()>240);QCOMPARE(color.green(),0);QCOMPARE(color.blue(),0);
    }
  }
  void frozenRealHalfTiledAndHtJ2kFixturesDecode(){
    for(const auto *name:{"2by2.exr","2by2_htj2k32.exr","tiled_half_1x1_alpha.exr"}){
      QVariantMap diagnostics;const auto image=fileExrThumbnail(QStringLiteral(FRAME_EXR_FIXTURES)+name,64,&diagnostics);
      if(image.isNull())qWarning()<<name<<diagnostics;
      QVERIFY2(!image.isNull(),name);QVERIFY(image.width()<=64&&image.height()<=64);
    }
  }
  void malformedTiledPackedSizeIsRejectedByTheOfficialDecoder(){
    // This upstream TinyEXR fixture stores 139 compressed bytes for a two-byte
    // tile instead of falling back to the EXR format's verbatim representation.
    QVariantMap diagnostics;
    const auto image=fileExrThumbnail(QStringLiteral(FRAME_EXR_FIXTURES)+"tiled_htj2k256.exr",64,&diagnostics);
    QVERIFY(image.isNull());
    QVERIFY(diagnostics.value("code").toInt()!=0);
    QVERIFY(diagnostics.value("message").toString().contains("invalid packed size"));
  }
  void officialDwaaAndDwabV1AndV2FilesDecode(){
    for(const auto *name:{"comp_dwaa_v1.exr","comp_dwaa_v2.exr","comp_dwab_v1.exr","comp_dwab_v2.exr"}){
      const auto image=fileExrThumbnail(QStringLiteral(FRAME_EXR_FIXTURES)+name,256);
      QVERIFY2(!image.isNull(),name);QVERIFY(image.width()<=256&&image.height()<=256);
    }
  }
  void colorMetadataAndPremultipliedAlphaHaveExplicitDisplaySemantics(){
    QTemporaryDir directory;
    for(const auto &id:{QByteArray(),QByteArray("lin_rec709_scene"),QByteArray("lin_ap1_scene"),QByteArray("lin_ap0_scene")}){
      const auto path=save(directory,fixture(8,4,true,{},id));QVariantMap diagnostics;
      const auto image=fileExrThumbnail(path,64,&diagnostics);QVERIFY(!image.isNull());
      QCOMPARE(diagnostics.value("assumedLinearRec709").toBool(),id.isEmpty());
      QCOMPARE(diagnostics.value("sourceColorSpace").toString(),id.isEmpty()?QString("unidentified"):QString::fromUtf8(id));
      QCOMPARE(diagnostics.value("targetColorSpace").toString(),QString("sRGB"));
      QCOMPARE(diagnostics.value("displayMapping").toString(),QString("highlight-shoulder"));
    }
    const auto path=save(directory,fixture(4,2,false,{},"lin_rec709_scene",{{.25f,.25f,.25f}},.5f));
    const auto pixel=fileExrThumbnail(path,64).pixelColor(1,1);
    QCOMPARE(pixel.alpha(),128);QVERIFY(pixel.red()>195&&pixel.red()<215);QVERIFY(qAbs(pixel.red()-pixel.green())<=1);
  }
  void downloadedEnvironmentMapsReachTheRealTileView(){
    QDir samples(QStringLiteral(FRAME_EXR_REAL_SAMPLES));const auto files=samples.entryInfoList({"*.exr"},QDir::Files);
    if(files.isEmpty())QSKIP("No explicitly downloaded environment-map fixtures");
    FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));
    for(const auto &file:files){FileEntry entry;entry.id=file.absoluteFilePath();entry.name=file.fileName();entry.localPath=file.absoluteFilePath();entry.bytes=file.size();entry.modifiedAt=file.lastModified();model.appendBatch({entry});}
    FileTiles view(&model);view.resize(760,380);view.setZoom(400);view.setAttribute(Qt::WA_ShowWithoutActivating);view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    for(int row=0;row<model.rowCount();++row){const auto index=model.index(row,FileModel::Name);QTRY_VERIFY_WITH_TIMEOUT(!view.thumbnail(index,256).isNull(),10000);}
    const auto directory=qEnvironmentVariable("WIDGETS_APPEARANCE_CAPTURE");
    if(!directory.isEmpty()){QDir().mkpath(directory);QVERIFY(view.grab().save(directory+"/exr-real-tile-view.png"));}
    auto *cache=view.findChild<TileThumbnails *>();QVERIFY(cache);QVERIFY(cache->cachedBytes()<=TileThumbnails::ByteLimit);
    view.hide();QTRY_COMPARE(cache->runningJobs(),0);QCOMPARE(cache->cachedBytes(),qint64(0));
  }
  void largeHdrFolderAdmitsOnlyVisibleFilesAndReclaimsOnHide(){
    const QDir samples(QStringLiteral(FRAME_EXR_REAL_SAMPLES));const auto files=samples.entryInfoList({"*.exr"},QDir::Files);
    if(files.isEmpty())QSKIP("No explicitly downloaded HDR environment maps");
    QTemporaryDir directory;QList<QString> masters;
    for(int i=0;i<files.size();++i){const auto path=directory.filePath(QString("master-%1.exr").arg(i));QVERIFY(QFile::copy(files[i].absoluteFilePath(),path));masters.append(path);}
    FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));QList<FileEntry> entries;
    for(int row=0;row<10000;++row){
      const auto path=directory.filePath(QString("environment-%1.exr").arg(row,5,10,QChar('0')));
      if(row<96){std::error_code error;std::filesystem::create_hard_link(std::filesystem::u8path(masters[row%masters.size()].toUtf8().constData()),std::filesystem::u8path(path.toUtf8().constData()),error);if(error)QVERIFY(QFile::copy(masters[row%masters.size()],path));}
      FileEntry entry;entry.id=path;entry.name=QFileInfo(path).fileName();entry.localPath=path;entries.append(entry);
    }
    model.appendBatch(entries);FileTiles view(&model);view.resize(760,420);view.setZoom(60);view.setAttribute(Qt::WA_ShowWithoutActivating);
    QElapsedTimer timer;timer.start();view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
    QList<QModelIndex> visible;
    for(int row=0;row<200;++row){const auto index=model.index(row,FileModel::Name);if(view.visualRect(index).intersects(view.viewport()->rect()))visible.append(index);}
    QVERIFY(!visible.isEmpty());QVERIFY(visible.size()<96);
    const auto ready=[&]{for(const auto &index:visible)if(view.thumbnail(index,64).isNull())return false;return true;};
    int heartbeats=0;QTimer heartbeat;heartbeat.setInterval(10);connect(&heartbeat,&QTimer::timeout,this,[&]{++heartbeats;});heartbeat.start();
    QTRY_VERIFY_WITH_TIMEOUT(ready(),15000);const auto elapsed=timer.elapsed();QVERIFY(heartbeats>0);
    auto *cache=view.findChild<TileThumbnails *>();QVERIFY(cache);QVERIFY(cache->cachedBytes()<=TileThumbnails::ByteLimit);
    QVERIFY(cache->submittedJobs()<=quint64(visible.size()+2));
    const auto helpers=cache->property("nativeHelperStarts");
    qInfo()<<"hdr-folder inventory"<<model.rowCount()<<"visible"<<visible.size()<<"decoded"<<cache->completedJobs()<<"helpers"<<(helpers.isValid()?helpers.toULongLong():cache->submittedJobs())<<"all-visible-ms"<<elapsed<<"cache-bytes"<<cache->cachedBytes();
    view.hide();QTRY_COMPARE_WITH_TIMEOUT(cache->runningJobs(),0,5000);QCOMPARE(cache->cachedBytes(),qint64(0));
    const auto decoded=cache->sourceDecodes(),started=cache->nativeHelperStarts();
    // Simulate a cold process raster cache while retaining the committed disk
    // previews. Returning to a large HDR folder must not decode its sources again.
    FileThumbnailCache::clearMemory();view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTRY_VERIFY_WITH_TIMEOUT(ready(),15000);QTRY_COMPARE_WITH_TIMEOUT(cache->runningJobs(),0,5000);
    QCOMPARE(cache->sourceDecodes(),decoded);QCOMPARE(cache->nativeHelperStarts(),started);
    qInfo()<<"hdr-folder-return source-decodes"<<cache->sourceDecodes()<<"helpers"<<cache->nativeHelperStarts()<<"gui-heartbeats"<<heartbeats;
    view.hide();QCOMPARE(cache->cachedBytes(),qint64(0));
  }
  void extremeAspectRatioRetainsOneVisiblePixel(){
    QTemporaryDir directory;const auto path=save(directory,fixture(1,8192,true));
    const auto image=fileExrThumbnail(path,64);QCOMPARE(image.size(),QSize(1,64));
  }
  void corruptAndOversizedOutputRequestsFailClosed(){
    QTemporaryDir directory;const auto bytes=fixture(4,2,false);
    for(const auto &bad:{QByteArray("not an exr"),bytes.left(bytes.size()-5)}){
      const auto path=save(directory,bad);QVERIFY(fileExrThumbnail(path,64).isNull());
    }
    const auto path=save(directory,bytes);QVERIFY(fileExrThumbnail(path,0).isNull());QVERIFY(fileExrThumbnail(path,1024).isNull());
  }
  void largeExrUsesTheExistingHelperAndBoundedCache(){
    QVERIFY(FileTypes::accepts(FileTypes::Images,"image.EXR",false));
    QTemporaryDir directory;const auto path=save(directory,fixture(8192,4096,true));QVERIFY(!path.isEmpty());
    TileThumbnails cache;cache.beginVisibleSet(1);QElapsedTimer timer;timer.start();cache.request(path,1,1,256);
    QTRY_COMPARE_WITH_TIMEOUT(cache.runningJobs(),0,10000);
    const auto image=cache.request(path,1,1,256);QVERIFY(!image.isNull());QCOMPARE(image.size(),QSize(256,128));
    QVERIFY(image.pixelColor(128,64).red()>240);QVERIFY(cache.cachedBytes()<=TileThumbnails::ByteLimit);
    QCOMPARE(cache.submittedJobs(),quint64(1));qInfo()<<"large-exr-helper-ms"<<timer.elapsed();
    cache.clear();QCOMPARE(cache.cachedBytes(),qint64(0));
  }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(ExrThumbnailTests)
#include "exr_thumbnail_test.moc"
