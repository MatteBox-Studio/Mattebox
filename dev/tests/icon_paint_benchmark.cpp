#include "ui/theme/icons.h"
#include "ui/theme/symbol_definitions.h"
#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFontDatabase>
#include <QImageReader>
#include <QPainter>
#include <QPixmapCache>
#include <QTextStream>
#include <algorithm>
#include <array>

static void originalPaint(QPainter &p,const QRectF &rect,const QString &name){
    if(name=="check"){Icons::paint(p,rect,name,Qt::black);return;}
    p.save();p.translate(rect.center());
    const qreal scale=qMin(rect.width(),rect.height())/20.;p.scale(scale,scale);
    p.setRenderHint(QPainter::Antialiasing);
    QFont font("Segoe MDL2 Assets");font.setPixelSize(20);p.setFont(font);p.setPen(Qt::black);
    for(const auto &definition:Icons::symbols)if(name==QLatin1String(definition.id))
        p.drawText(QRectF(-10,-10,20,20),Qt::AlignCenter,QString(QChar(definition.codepoint)));
    p.restore();
}

template<class F> static double medianNs(F work, int count) {
    std::array<double, 7> samples;
    for (auto &sample : samples) {
        QElapsedTimer timer; timer.start();
        for (int i = 0; i < count; ++i) work();
        sample = double(timer.nsecsElapsed()) / count;
    }
    std::sort(samples.begin(), samples.end());
    return samples[3];
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (argc < 2 || argc > 3) return 1;
    const bool bitmapOnly = argc == 3 && QString::fromLocal8Bit(argv[2]) == "--bitmap-only";
    if (!bitmapOnly && !QFontDatabase::families().contains("Segoe MDL2 Assets")) return 2;
    const QString directory = QString::fromLocal8Bit(argv[1]);
    QDir().mkpath(directory);
    QFile output(directory + (bitmapOnly ? "/icon-benchmark-bitmap-only.txt" : "/icon-benchmark.txt"));
    if (!output.open(QIODevice::WriteOnly)) return 3;
    QTextStream report(&output);
    report << "Qt " << qVersion() << " platform " << QGuiApplication::platformName()
           << " median_of_7 ns_per_icon; CPU paint only; no presentation latency\n"
           << "file reads are OS-cache-warm, not physical cold disk\n";
    for (const QString &name : {QString("share"), QString("duplicate"), QString("folder"), QString("check")}) {
        const QString path = directory + "/" + name + ".png";
        QImage source(192, 192, QImage::Format_ARGB32_Premultiplied);
        source.fill(Qt::transparent);
        if (!bitmapOnly) {
            QPainter painter(&source); originalPaint(painter, QRectF(0, 0, 192, 192), name);
        } else source = QImage(path);
        if (source.isNull()) return 4;
        int inkPixels = 0;
        for (int y = 0; y < source.height(); ++y)
            for (int x = 0; x < source.width(); ++x)
                inkPixels += qAlpha(source.pixel(x, y)) != 0;
        if (!inkPixels) return 8;
        QImage matte(source.size(), source.format()); matte.fill(Qt::white);
        { QPainter painter(&matte); painter.drawImage(0, 0, source); }
        if (!matte.save(directory + "/" + name + "-matte.png")) return 9;
        if (!bitmapOnly && !source.save(path)) return 4;
        QFile file(path); if (!file.open(QIODevice::ReadOnly)) return 5;
        const QByteArray encoded = file.readAll(); file.close();
        qint64 readBytes = 0;
        const auto read = medianNs([&] { QFile input(path); input.open(QIODevice::ReadOnly); readBytes += input.readAll().size(); }, 100);
        for (qreal dpr : {1., 1.5, 2.}) {
            const int pixels = qRound(22 * dpr);
            QImage decoded;
            const auto decode = medianNs([&] {
                QBuffer buffer; buffer.setData(encoded); buffer.open(QIODevice::ReadOnly);
                QImageReader reader(&buffer, "png"); reader.setScaledSize(QSize(pixels, pixels));
                decoded = reader.read();
            }, 100);
            if (decoded.isNull()) return 6;
            QPixmap bitmap = QPixmap::fromImage(decoded); bitmap.setDevicePixelRatio(dpr);
            QPixmapCache::insert("icon-benchmark", bitmap);
            QImage target(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
            target.setDevicePixelRatio(dpr); target.fill(Qt::white);
            QPainter painter(&target);
            const QRectF rect(0, 0, 22, 22);
            if (!bitmapOnly)
                for (int i = 0; i < 100; ++i) originalPaint(painter, rect, name);
            const auto direct = bitmapOnly ? -1. : medianNs([&] { originalPaint(painter, rect, name); }, 10000);
            const auto runtime = bitmapOnly && name!="check" ? -1. : medianNs([&] { Icons::paint(painter,rect,name,Qt::black); },10000);
            const auto cached = medianNs([&] {
                QPixmap value; QPixmapCache::find("icon-benchmark", &value);
                painter.drawPixmap(rect, value, QRectF(0, 0, pixels, pixels));
            }, 10000);
            report << name << " dpr=" << dpr << " png_bytes=" << encoded.size()
                   << " decoded_bytes=" << decoded.sizeInBytes() << " warm_file_read_ns=" << read
                   << " decode_scale_ns=" << decode << " direct_ns=" << direct
                   << " shared_cache_draw_ns=" << cached << " runtime_ns=" << runtime << '\n';
        }
        if (!readBytes) return 7;
    }
    QPixmapCache::remove("icon-benchmark");
    return 0;
}
