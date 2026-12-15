#pragma once
#include <QString>
namespace UpdateVersions {
bool isValid(const QString &);
int compareApplicationVersions(const QString &candidate,const QString &current);
bool applicationVersionAtLeast(const QString &current,const QString &minimum);
bool isMajorVersionUpgrade(const QString &candidate,const QString &current);
}
