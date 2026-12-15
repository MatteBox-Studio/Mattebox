#include "ui/theme/symbol_definitions.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QTextStream>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if ((argc != 2 && argc != 3) || !QFontDatabase::families().contains("Segoe MDL2 Assets")) return 1;
    const QString root = QString::fromLocal8Bit(argv[1]);
    const QString selected = argc == 3 ? QString::fromLocal8Bit(argv[2]) : QString();
    QJsonArray entries;
    if (!selected.isEmpty()) {
        QFile previous(root+"/dev/config/symbol_assets.json");
        if (!previous.open(QIODevice::ReadOnly)) return 6;
        for (const auto entry : QJsonDocument::fromJson(previous.readAll()).object()["entries"].toArray())
            if (entry.toObject()["id"].toString() != selected) entries.append(entry);
    }
    bool exported = false;
    for (const QString variant : {QString("light"),QString("dark")}) {
        const QString directory = root + "/ui_runtime/resources/icons/ui/" + variant;
        if (!QDir().mkpath(directory)) return 2;
        for (const auto &definition : Icons::symbols) {
            if (!selected.isEmpty() && selected != QLatin1String(definition.id)) continue;
            QImage image(192,192,QImage::Format_ARGB32_Premultiplied); image.fill(Qt::transparent);
            {
                QPainter painter(&image); painter.scale(192./20.,192./20.);
                painter.setRenderHint(QPainter::Antialiasing);
                const QColor color(variant=="dark"?"#dedede":definition.codepoint?"#302f2e":"#455765");
                if (definition.codepoint) {
                    QFont font("Segoe MDL2 Assets"); font.setPixelSize(20); painter.setFont(font);
                    QPainterPath glyph;glyph.addText(QPointF(),font,QString(QChar(definition.codepoint)));
                    const QRectF ink=glyph.boundingRect();
                    if(ink.isEmpty())return 3;
                    const qreal scale=qMin(17./ink.width(),17./ink.height());
                    painter.translate(10,10);painter.scale(scale,scale);painter.translate(-ink.center());
                    painter.fillPath(glyph,color);
                } else if (QLatin1String(definition.id) == "eye-off") {
                    QFont font("Segoe MDL2 Assets");font.setPixelSize(20);painter.setFont(font);
                    painter.setPen(color);painter.drawText(QRectF(0,0,20,20),Qt::AlignCenter,QString(QChar(0xe890)));
                    painter.setPen(QPen(color,1.2,Qt::SolidLine,Qt::RoundCap));
                    painter.drawLine(QPointF(3,3),QPointF(17,17));
                } else if (QLatin1String(definition.id) == "settings") {
                    // Same solid three-knob silhouette, with the shared line-icon weight.
                    painter.setPen(QPen(color,1.35,Qt::SolidLine,Qt::RoundCap));
                    const qreal ys[]{4.8,10.,15.2},xs[]{6.,13.5,8.5};
                    for(int row=0;row<3;++row){
                        painter.drawLine(QPointF(2.,ys[row]),QPointF(18.,ys[row]));
                        painter.save();painter.setPen(Qt::NoPen);painter.setBrush(color);
                        painter.drawEllipse(QPointF(xs[row],ys[row]),1.65,1.65);painter.restore();
                    }
                } else if (QLatin1String(definition.id) == "console") {
                    painter.setPen(QPen(color,1.35,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                    painter.setBrush(Qt::NoBrush);painter.drawRoundedRect(QRectF(2.5,3,15,14),2,2);
                    painter.drawLine(QPointF(6,13),QPointF(6,10));
                    painter.drawLine(QPointF(10,13),QPointF(10,7));
                    painter.drawLine(QPointF(14,13),QPointF(14,9));
                } else if (QLatin1String(definition.id) == "apps") {
                    painter.setPen(Qt::NoPen);painter.setBrush(color);
                    for (int y=0;y<3;++y)for(int x=0;x<3;++x)
                        painter.drawEllipse(QPointF(3+x*7,3+y*7),1.8,1.8);
                } else return 7;
            }
            if(QLatin1String(definition.id)=="trash"){
                int left=image.width(),right=-1;
                for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)if(qAlpha(image.pixel(x,y))>8){left=qMin(left,x);right=qMax(right,x);}
                if(right<left)return 3;
                const int shift=qRound((image.width()-1-left-right)/2.);
                if(shift){QImage centered(image.size(),image.format());centered.fill(Qt::transparent);QPainter painter(&centered);painter.drawImage(shift,0,image);painter.end();image=std::move(centered);}
            }
            bool ink = false;
            for (int y=0;y<image.height();++y) for(int x=0;x<image.width();++x)
                ink |= qAlpha(image.pixel(x,y)) != 0;
            if (!ink) return 3;
            const QString path = directory + "/" + definition.id + ".png";
            if (!image.save(path)) return 4;
            exported = true;
            QFile file(path); if (!file.open(QIODevice::ReadOnly)) return 5;
            entries.append(QJsonObject{{"id",definition.id},{"variant",variant},
                {"codepoint",int(definition.codepoint)},
                {"sha256",QString::fromLatin1(QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256).toHex())}});
        }
    }
    if (!exported) return 7;
    QJsonObject sources;
    for (const QString path : {QString("dev/tools/icon_assets.cpp"),QString("ui_runtime/cpp/ui/theme/symbol_definitions.h")}) {
        QFile source(root+"/"+path);if(!source.open(QIODevice::ReadOnly))return 6;
        const auto normalized=source.readAll().replace("\r\n","\n");
        sources[path]=QString::fromLatin1(QCryptographicHash::hash(normalized,QCryptographicHash::Sha256).toHex());
    }
    QFile manifest(root+"/dev/config/symbol_assets.json");
    if(!manifest.open(QIODevice::WriteOnly))return 6;
    manifest.write(QJsonDocument(QJsonObject{{"source","Segoe MDL2 Assets and authored artwork; development export; font not distributed"},
        {"canvas",192},{"source_sha256",sources},{"entries",entries}}).toJson());
    return 0;
}
