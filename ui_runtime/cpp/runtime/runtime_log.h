#pragma once
#include <QString>
#include <QDateTime>

namespace RuntimeLog {
bool initialize(const QString &directory);
bool ownsPath(const QString &path);
void shutdown();
int pruneExpired(const QString &directory,const QDateTime &now=QDateTime::currentDateTimeUtc());
}
