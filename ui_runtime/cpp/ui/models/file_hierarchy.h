#pragma once
#include <QCollator>
#include "file_model.h"
#include <QSortFilterProxyModel>
#include <QRegularExpression>
#include <QSet>
#include <memory>
#include <vector>
#include <limits>

// A lightweight identity projection; the flat source remains the only data owner.
class FileHierarchy final : public QAbstractItemModel {
public:
  explicit FileHierarchy(FileModel *source, QObject *parent = nullptr);
  QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
  QModelIndex parent(const QModelIndex &index) const override;
  int rowCount(const QModelIndex &parent = {}) const override;
  int columnCount(const QModelIndex & = {}) const override { return FileModel::ColumnCount; }
  QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
  Qt::ItemFlags flags(const QModelIndex &index) const override;
  bool setData(const QModelIndex &index, const QVariant &value, int role) override;
  QStringList mimeTypes() const override;
  QMimeData *mimeData(const QModelIndexList &indexes) const override;
  bool canDropMimeData(const QMimeData *, Qt::DropAction, int, int, const QModelIndex &) const override;
  bool dropMimeData(const QMimeData *, Qt::DropAction, int, int, const QModelIndex &) override;
  Qt::DropActions supportedDropActions() const override { return Qt::MoveAction | Qt::CopyAction; }
  QModelIndex indexForId(const QString &id, int column = FileModel::Name) const;
  FileModel *source() const { return m_source; }
private:
  struct Node { QString id; int row = 0, sourceRow = -1; Node *parent = nullptr; QList<Node *> children; };
  Node *node(const QModelIndex &index) const;
  void rebuild();
  FileModel *m_source;
  Node m_root;
  std::vector<std::unique_ptr<Node>> m_nodes;
  QHash<QString, Node *> m_ids;
};

class FileViewFilter : public QSortFilterProxyModel {
  Q_OBJECT
public:
  struct SortKey {QString name,path,value,extra;bool folder=false;qint64 bytes=0,modified=(std::numeric_limits<qint64>::min)();};
  explicit FileViewFilter(QObject *parent = nullptr);
  void setSourceModel(QAbstractItemModel *source) override;
  bool hasChildren(const QModelIndex &parent={}) const override;
  void sort(int column,Qt::SortOrder order=Qt::AscendingOrder)override;
  bool setQuery(const QString &query, bool regex = false);
  static bool isStarQuery(const QString &query){return query.trimmed()=="*";}
  bool setConstraints(int type, const QString &from, const QString &to);
  void setStarredOnly(bool enabled);
  void setSuppressedChildrenRoot(const QString &root);
  void setRootUnavailable(bool unavailable);
  void keepAncestors(const QSet<QString> &identities);
  bool matchesMetadata(const QVariantMap &row,const QString &directory,const QString &path,bool visibilityRules=true,const QVariant &media={})const;
  int compareKeys(const SortKey &left,const SortKey &right,int kind)const;
  QString error() const { return m_error; }
signals:
  void sortingApplied();
    void directoryReady(const QString &path);
protected:
  bool lessThan(const QModelIndex &, const QModelIndex &) const override;
  bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
private:
  bool matchesValues(const QString &name,bool folder,const QDate &date,bool starred,const QVariant &media={})const;
  QString m_query, m_error;
  QString m_suppressedChildrenRoot;
  QRegularExpression m_expression;
  bool m_regex = false, m_starredOnly = false;
  bool m_rootUnavailable=false,m_recursiveBeforeUnavailable=true;
  QSet<QString> m_ancestors;
  int m_type = 0;
  QDate m_from, m_to;
  QCollator m_collator;
  QMetaObject::Connection m_directoryLoaded;
};
