#pragma once
#include <QString>
#include <functional>
class QWidget;
class AppMenu;
class FileBookmarks;
struct BookmarkMenuOptions {
    bool groups=true;
    bool emptyMessage=false;
    QWidget *dropDownAnchor=nullptr;
    QString currentLabel;
    int visibleRows=0;
    QWidget *inputAnchor=nullptr;
    bool aliases=true;
    std::function<void()> pasteAddress;
    std::function<void()> copyAddress;
    std::function<void(const QString &,bool)> openInNewTab;
};
AppMenu *showFileBookmarksMenu(QWidget *host,QWidget *anchor,std::function<void(const QString &,bool)> activate,
                              std::function<void(const QString &,bool)> openInNewWindow={},
                              std::function<void(const QString &)> bookmarkCurrent={},FileBookmarks *collection=nullptr,
                              BookmarkMenuOptions options={});
