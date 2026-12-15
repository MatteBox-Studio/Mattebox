#pragma once
#include <QString>
#include <QVariantList>
class ChangelogFormatter final {
public:
    QVariantList sections(const QString &text);
    QString html(const QString &text,qreal scale,bool alignProse=false);
};
