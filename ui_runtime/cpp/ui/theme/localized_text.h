#pragma once
#include <QString>
class QApplication;
namespace UiText {
QString text(const QString &source);
QString notification(const QString &source,const QString &fallback);
void initialize(QApplication &application);
}
