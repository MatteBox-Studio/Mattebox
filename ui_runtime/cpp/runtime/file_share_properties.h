#pragma once
#include <QString>
#include <QVariantMap>

namespace FileShareProperties {
QVariantMap inspect(const QString &path);
QVariantMap update(const QString &path,const QVariantMap &request,bool allowElevation=true);
int elevatedMain(int argc,char **argv);
}
