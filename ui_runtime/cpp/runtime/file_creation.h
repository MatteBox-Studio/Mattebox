#pragma once
#include <QByteArray>
#include <QString>
#include <QVector>

namespace FileCreation {
struct Type {
    QString id,label,suffix,source;
    QByteArray data;
    bool folder=false;
};
QVector<Type> defaults();
QVector<Type> discover(const QString &templateRoot={});
QString create(const Type &,const QString &directory,const QString &name);
}
