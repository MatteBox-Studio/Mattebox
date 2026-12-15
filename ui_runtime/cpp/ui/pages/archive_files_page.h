#pragma once
#include <QStringList>
#include <QSet>
#include <functional>
class AppMenu;
class QWidget;
namespace ArchiveFilesPage {
void addCommands(AppMenu *menu,QWidget *host,const QStringList &paths,const QSet<QString> &directories={});
void open(QWidget *host,const QString &path,const QString &format={});
void exportOffline(QWidget *host,const QString &product,std::function<void(const QString &)> reveal);
void extractNamed(QWidget *host,const QStringList &paths);
}
