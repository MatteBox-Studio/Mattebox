#pragma once
#include <QAbstractTableModel>
#include <QDateTime>

struct FileEntry {
  QString name;
  QString modified;
  QString localPath;
  qint64 bytes = 26843546;
  bool shared = true;
  QString id;
  QString parentId;
  bool folder = false;
  bool starred = false;
  QDateTime modifiedAt;
};

class FileModel final : public QAbstractTableModel {
public:
  enum Column { Selection, Name, Modified, Size, Sharing, ColumnCount };
  enum Role { SharedRole = Qt::UserRole + 1, PathRole, BytesRole,
              IdentityRole, ParentRole, FolderRole, StarredRole, ColumnKindRole, ModifiedTimeRole,
              VolumeTotalRole, VolumeAvailableRole, EntryVisibleRole, DeferredChildrenRole, MediaClassificationRole, ArtworkRole, SelectionIndicatorVisibleRole, ColumnWeightRole, ColumnMinimumWidthRole, ArtworkScaleRole, ArtworkShadowRole };
  explicit FileModel(QObject *parent = nullptr);
  int rowCount(const QModelIndex &parent = {}) const override;
  int columnCount(const QModelIndex &parent = {}) const override;
  QVariant data(const QModelIndex &index,
                int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation,
                      int role) const override;
  Qt::ItemFlags flags(const QModelIndex &index) const override;
  bool setData(const QModelIndex &index, const QVariant &value,
               int role) override;
  QStringList mimeTypes() const override;
  QMimeData *mimeData(const QModelIndexList &indexes) const override;
  bool canDropMimeData(const QMimeData *,Qt::DropAction,int,int,const QModelIndex &) const override;
  bool dropMimeData(const QMimeData *,Qt::DropAction,int,int,const QModelIndex &) override;
  Qt::DropActions supportedDropActions() const override {return Qt::MoveAction|Qt::CopyAction;}
  bool removeRows(int row, int count, const QModelIndex &parent = {}) override;
  FileEntry entry(int row) const;
  void append(FileEntry entry);
  void duplicate(int row);
  void toggleShared(int row);
  void toggleStarred(int row);
  int rowForId(const QString &id) const;
  bool transfer(const QStringList &ids, const QString &destination, bool copy);
  QString addFolder(const QString &name, const QString &parent = {});
  void appendBatch(QVector<FileEntry> entries);
  static QString formatSize(qint64 bytes);

private:
  bool planTransfer(const QStringList &ids,const QString &destination,QStringList &roots) const;
  QVector<FileEntry> m_entries;
  QString m_scope;
};
