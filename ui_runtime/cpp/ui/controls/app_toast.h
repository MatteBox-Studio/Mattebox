#pragma once
#include <QString>
class QWidget;

namespace AppToast {
enum class Level { Normal, Success, Warning, Error };
void show(QWidget *host,const QString &text,Level level=Level::Normal);
void showOrReplace(QWidget *host,const QString &key,const QString &text,Level level=Level::Normal);
void showAfter(QWidget *host,const QString &key,const QString &text,Level level,int delayMs);
bool replaceVisible(QWidget *host,const QString &key,const QString &text,Level level=Level::Normal);
void dismiss(QWidget *host,const QString &key);
}
