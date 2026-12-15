#pragma once
#include <QSize>
#include <QString>
#include <QVariantList>
#include <QModelIndex>
#include <QSet>
#include <QByteArray>
#include <Qt>
class LocalFiles;
class QAbstractItemModel;

namespace FilePresentationCandidates {
struct Options {
    QString directory,query,scrollIdentity,dateFrom,dateTo;
    QSize viewport;
    QByteArray media;
    int mode=0,zoom=100,sortColumn=-1,filterType=0;
    Qt::SortOrder sortOrder=Qt::AscendingOrder;
    bool regex=false,starredOnly=false;
};
QVariantList select(LocalFiles *source,const QVariantList &rows,const Options &options);
QVariantList selectVisibleTree(QAbstractItemModel *model,const QModelIndex &root,const QModelIndex &anchor,
                               const QSet<QString> &expanded,int viewportHeight);
}
