#include "ui/controls/tile_thumbnails.h"
#include <QImage>
#include <QColorSpace>
#include <QFile>
#include <QImageReader>
#include <QImageIOHandler>
#include <QPainter>
#include <QTemporaryDir>
#include <QtTest>

class ImageDecodeTests final:public QObject {
  Q_OBJECT
private slots:
  void jpegScaledRasterKeepsQtPixelsAndRetires(){
    QTRY_COMPARE(TileThumbnails::activeWorkerJobs(),0);
    QCOMPARE(TileThumbnails::activeSourceRasterBytes(),qint64(0));
    QTemporaryDir files;
    for(const auto size:{QSize(4096,2048),QSize(4097,2049)}){
      const auto path=files.filePath(QString::number(size.width())+".jpg");
      QImage source(size,QImage::Format_RGB32);source.fill(QColor(18,97,156));
      {QPainter painter(&source);painter.fillRect(QRect(100,200,700,500),QColor(230,70,30));}
      QVERIFY(source.save(path,"JPEG",90));source={};
      if(size.width()==4097){
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));auto bytes=file.readAll();file.close();
        QVERIFY(bytes.startsWith(QByteArray::fromHex("ffd8")));
        bytes.insert(2,QByteArray::fromHex("ffe1002245786966000049492a0008000000010012010300010000000600000000000000"));
        QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(file.write(bytes),qint64(bytes.size()));file.close();
      }
      for(int side:{64,128,256}){
        QImageReader ordinary(path);ordinary.setAutoTransform(true);
        const auto target=ordinary.size().scaled(side,side,Qt::KeepAspectRatio);
        if(size.width()==4097)QVERIFY(ordinary.transformation()!=QImageIOHandler::TransformationNone);
        ordinary.setScaledSize(target);const auto expected=ordinary.read();QVERIFY(!expected.isNull());
        QImageReader supplied(path);supplied.setAutoTransform(true);
        auto image=TileThumbnails::jpegScaledRaster(supplied.size(),target,supplied.imageFormat());QVERIFY(!image.isNull());
        QVERIFY(TileThumbnails::activeSourceRasterBytes()>0);supplied.setScaledSize(target);
        QVERIFY(supplied.read(&image));QCOMPARE(image,expected);QCOMPARE(image.colorSpace(),expected.colorSpace());
        QCOMPARE(image.devicePixelRatio(),expected.devicePixelRatio());QCOMPARE(image.textKeys(),expected.textKeys());
        QCOMPARE(TileThumbnails::activeSourceRasterBytes(),qint64(0));
      }
    }
    QVERIFY(TileThumbnails::jpegScaledRaster(QSize(4096,2048),QSize(1024,512),QImage::Format_RGB32).isNull());
    QVERIFY(TileThumbnails::jpegScaledRaster(QSize(4096,2048),QSize(64,32),QImage::Format_Grayscale8).isNull());
  }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(ImageDecodeTests)
#include "image_decode_test.moc"
