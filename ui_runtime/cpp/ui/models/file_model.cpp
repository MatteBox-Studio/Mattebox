#include "file_model.h"
#include "../theme/localized_text.h"
#include "generated_application_info.h"
#include <QUuid>
#include <QSet>
#include <QLocale>
#include <QMimeData>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>

FileModel::FileModel(QObject *parent) : QAbstractTableModel(parent) {
  m_scope=QUuid::createUuid().toString();setProperty("fileNameColumn",Name);
  const QString prefix = QString::fromLatin1(ApplicationInfo::product) + "-" +
                         QString::fromLatin1(ApplicationInfo::version);
  m_entries = {{prefix + "-portable-win64.zip", "Yesterday", {}},
               {prefix + "-portable-linux64.zip", "Yesterday", {}},
               {prefix + "-source.zip", "About an hour ago", {}}};
  for (auto &entry : m_entries) entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
}
int FileModel::rowCount(const QModelIndex &parent) const {
  return parent.isValid() ? 0 : m_entries.size();
}
int FileModel::columnCount(const QModelIndex &parent) const {
  return parent.isValid() ? 0 : ColumnCount;
}
QString FileModel::formatSize(qint64 bytes) {
  return QLocale().formattedDataSize(qMax<qint64>(0,bytes));
}
QVariant FileModel::data(const QModelIndex &index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size())
    return {};
  const auto &e = m_entries[index.row()];
  if (role == SharedRole)
    return e.shared;
  if (role == PathRole)
    return e.localPath;
  if (role == BytesRole)
    return e.bytes;
  if (role == IdentityRole) return e.id;
  if (role == ParentRole) return e.parentId;
  if (role == FolderRole) return e.folder;
  if (role == StarredRole) return e.starred;
  if (role == ColumnKindRole) return index.column();
  if (role == ModifiedTimeRole) return e.modifiedAt;
  if (role == Qt::ToolTipRole)
    return e.name;
  if (role != Qt::DisplayRole && role != Qt::EditRole &&
      role != Qt::AccessibleTextRole)
    return {};
  switch (index.column()) {
  case Name:
    return e.name;
  case Modified:
    return UiText::text(e.modified);
  case Size:
    return e.folder ? QString() : formatSize(e.bytes);
  case Sharing:
    return UiText::text(e.shared ? "Shared" : "Private");
  default:
    return {};
  }
}
QVariant FileModel::headerData(int section, Qt::Orientation orientation,
                               int role) const {
  if (role == ColumnKindRole) return section;
  if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
    return {};
  return UiText::text(QStringList({"", "Name", "Modified", "File size", "Sharing"})
      .value(section));
}
Qt::ItemFlags FileModel::flags(const QModelIndex &index) const {
  auto result = QAbstractTableModel::flags(index);
  if(!index.isValid())return result|Qt::ItemIsDropEnabled;
  result|=Qt::ItemIsDragEnabled;
  if(index.data(FolderRole).toBool())result|=Qt::ItemIsDropEnabled;
  if (index.isValid() && index.column() == Name)
    result |= Qt::ItemIsEditable;
  return result;
}
bool FileModel::setData(const QModelIndex &index, const QVariant &value,
                        int role) {
  if (!index.isValid() || index.row() >= m_entries.size() ||
      index.column() != Name || role != Qt::EditRole ||
      value.toString().trimmed().isEmpty())
    return false;
  m_entries[index.row()].name = value.toString();
  emit dataChanged(
      index, index,
      {Qt::DisplayRole, Qt::EditRole, Qt::ToolTipRole, Qt::AccessibleTextRole});
  return true;
}
bool FileModel::removeRows(int row, int count, const QModelIndex &parent) {
  if (parent.isValid() || row < 0 || count < 1 ||
      row + count > m_entries.size())
    return false;
  QSet<QString> removed;
  for (int i = row; i < row + count; ++i) removed.insert(m_entries[i].id);
  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto &entry : m_entries)
      if (removed.contains(entry.parentId) && !removed.contains(entry.id)) {
        removed.insert(entry.id); changed = true;
      }
  }
  if (removed.size() != count) {
    beginResetModel();
    m_entries.removeIf([&](const FileEntry &entry) { return removed.contains(entry.id); });
    endResetModel();
    return true;
  }
  beginRemoveRows({}, row, row + count - 1);
  m_entries.remove(row, count);
  endRemoveRows();
  return true;
}
FileEntry FileModel::entry(int row) const {
  return row >= 0 && row < m_entries.size() ? m_entries[row] : FileEntry{};
}
void FileModel::append(FileEntry e) {
  appendBatch({std::move(e)});
}
void FileModel::duplicate(int row) {
  if (row < 0 || row >= m_entries.size())
    return;
  transfer({m_entries[row].id}, m_entries[row].parentId, true);
}
void FileModel::toggleShared(int row) {
  if (row < 0 || row >= m_entries.size())
    return;
  m_entries[row].shared = !m_entries[row].shared;
  emit dataChanged(index(row, Sharing), index(row, Sharing),
                   {Qt::DisplayRole, SharedRole});
}
void FileModel::toggleStarred(int row) {
  if (row < 0 || row >= m_entries.size()) return;
  m_entries[row].starred = !m_entries[row].starred;
  emit dataChanged(index(row, 0), index(row, ColumnCount - 1), {StarredRole});
}
int FileModel::rowForId(const QString &id) const {
  for (int row = 0; row < m_entries.size(); ++row)
    if (m_entries[row].id == id) return row;
  return -1;
}
QString FileModel::addFolder(const QString &name, const QString &parent) {
  if (name.trimmed().isEmpty() || (!parent.isEmpty() &&
      (rowForId(parent) < 0 || !entry(rowForId(parent)).folder))) return {};
  FileEntry folder{name.trimmed(), "Just now", {}, 0, false};
  folder.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  folder.parentId = parent; folder.folder = true;
  const auto id = folder.id; append(std::move(folder)); return id;
}
void FileModel::appendBatch(QVector<FileEntry> entries) {
  if (entries.isEmpty()) return;
  QSet<QString> known;
  for (const auto &entry : m_entries) known.insert(entry.id);
  for (auto &entry : entries) {
    if (entry.id.isEmpty() || known.contains(entry.id))
      entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    known.insert(entry.id);
  }
  beginInsertRows({}, m_entries.size(), m_entries.size() + entries.size() - 1);
  m_entries.append(entries); endInsertRows();
}
bool FileModel::planTransfer(const QStringList &ids,const QString &destination,QStringList &roots) const {
  if (ids.isEmpty() || (!destination.isEmpty() &&
      (rowForId(destination) < 0 || !entry(rowForId(destination)).folder))) return false;
  QSet<QString> selected(ids.begin(), ids.end());
  for (const auto &id : ids) if (rowForId(id) < 0) return false;
  QString cursor = destination;
  QSet<QString> visited;
  while (!cursor.isEmpty()) {
    if (selected.contains(cursor) || visited.contains(cursor)) return false;
    visited.insert(cursor); cursor = entry(rowForId(cursor)).parentId;
  }
  for (const auto &id : ids) {
    cursor = entry(rowForId(id)).parentId;
    bool nested = false;
    visited.clear();
    while (!cursor.isEmpty()) {
      if(visited.contains(cursor))return false;
      visited.insert(cursor);
      if (selected.contains(cursor)) { nested = true; break; }
      cursor = entry(rowForId(cursor)).parentId;
    }
    if (!nested && !roots.contains(id)) roots.append(id);
  }
  return !roots.isEmpty();
}
bool FileModel::transfer(const QStringList &ids,const QString &destination,bool copy){
  QStringList roots;if(!planTransfer(ids,destination,roots))return false;
  if (!copy) {
    bool changed = false;
    for (const auto &id : roots) if (entry(rowForId(id)).parentId != destination) changed = true;
    if (!changed) return false;
    beginResetModel();
    for (const auto &id : roots) m_entries[rowForId(id)].parentId = destination;
    endResetModel(); return true;
  }
  QHash<QString, QString> replacements;
  for (const auto &id : roots) replacements.insert(id, QUuid::createUuid().toString(QUuid::WithoutBraces));
  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto &entry : m_entries)
      if (replacements.contains(entry.parentId) && !replacements.contains(entry.id)) {
        replacements.insert(entry.id, QUuid::createUuid().toString(QUuid::WithoutBraces)); changed = true;
      }
  }
  QVector<FileEntry> copies;
  for (const auto &entry : m_entries) if (replacements.contains(entry.id)) {
    auto duplicate = entry;
    duplicate.id = replacements.value(entry.id);
    duplicate.parentId = roots.contains(entry.id) ? destination : replacements.value(entry.parentId);
    if (roots.contains(entry.id)) duplicate.name = UiText::text("Copy of ") + duplicate.name;
    copies.append(std::move(duplicate));
  }
  appendBatch(std::move(copies)); return true;
}
QStringList FileModel::mimeTypes() const {return {"application/x-frame-file-identities"};}
QMimeData *FileModel::mimeData(const QModelIndexList &indexes) const {
  QJsonArray ids;QSet<QString> seen;
  for(const auto &index:indexes){const auto id=index.data(IdentityRole).toString();if(!id.isEmpty()&&!seen.contains(id)){ids.append(id);seen.insert(id);}}
  auto *data=new QMimeData;data->setData(mimeTypes().first(),QJsonDocument(QJsonObject{{"scope",m_scope},{"ids",ids}}).toJson(QJsonDocument::Compact));return data;
}
bool FileModel::canDropMimeData(const QMimeData *data,Qt::DropAction action,int,int,const QModelIndex &parent) const {
  const auto object=QJsonDocument::fromJson(data->data(mimeTypes().first())).object();
  if((action!=Qt::MoveAction&&action!=Qt::CopyAction)||object.value("scope").toString()!=m_scope||
     object.value("ids").toArray().isEmpty()||(parent.isValid()&&!parent.data(FolderRole).toBool()))return false;
  QStringList ids;const auto destination=parent.data(IdentityRole).toString();
  for(const auto &id:object.value("ids").toArray()){
    ids.append(id.toString());
  }
  QStringList roots;if(!planTransfer(ids,destination,roots))return false;
  if(action==Qt::CopyAction)return true;
  for(const auto &id:roots)if(entry(rowForId(id)).parentId!=destination)return true;
  return false;
}
bool FileModel::dropMimeData(const QMimeData *data,Qt::DropAction action,int row,int column,const QModelIndex &parent){
  if(!canDropMimeData(data,action,row,column,parent))return false;
  QStringList ids;for(const auto &id:QJsonDocument::fromJson(data->data(mimeTypes().first())).object().value("ids").toArray())ids.append(id.toString());
  return transfer(ids,parent.data(IdentityRole).toString(),action==Qt::CopyAction);
}
