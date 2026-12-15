#include "file_hierarchy.h"
#include "../../runtime/file_types.h"
#include "local_files.h"
#include "runtime/file_bookmarks.h"
#include <QCollator>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlwapi.h>
#endif
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QUuid>

FileHierarchy::FileHierarchy(FileModel *source, QObject *parent)
    : QAbstractItemModel(parent), m_source(source) {
  setObjectName("fileHierarchy"); setProperty("fileNameColumn", FileModel::Name);
  const auto reset = [this] { rebuild(); endResetModel(); };
  connect(source, &QAbstractItemModel::rowsAboutToBeInserted, this, [this] { beginResetModel(); });
  connect(source, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this] { beginResetModel(); });
  connect(source, &QAbstractItemModel::modelAboutToBeReset, this, [this] { beginResetModel(); });
  connect(source, &QAbstractItemModel::rowsInserted, this, reset);
  connect(source, &QAbstractItemModel::rowsRemoved, this, reset);
  connect(source, &QAbstractItemModel::modelReset, this, reset);
  connect(source, &QAbstractItemModel::dataChanged, this,
      [this](const QModelIndex &first, const QModelIndex &last, const QList<int> &roles) {
    for (int row = first.row(); row <= last.row(); ++row) {
      const auto id = m_source->entry(row).id;
      emit dataChanged(indexForId(id, 0), indexForId(id, FileModel::ColumnCount - 1), roles);
    }
  });
  rebuild();
}
void FileHierarchy::rebuild() {
  m_root.children.clear(); m_nodes.clear(); m_ids.clear();
  for (int row = 0; row < m_source->rowCount(); ++row) {
    auto item = std::make_unique<Node>(); item->id = m_source->entry(row).id; item->sourceRow = row;
    m_ids.insert(item->id, item.get()); m_nodes.push_back(std::move(item));
  }
  for (auto &item : m_nodes) {
    auto *parent = m_ids.value(m_source->entry(item->sourceRow).parentId, &m_root);
    // Invalid imported hierarchies must not create an unreachable or cyclic tree.
    QSet<Node *> seen{item.get()}; auto *ancestor = parent;
    while (ancestor != &m_root) {
      if (seen.contains(ancestor)) { parent = &m_root; break; }
      seen.insert(ancestor);
      ancestor = m_ids.value(m_source->entry(ancestor->sourceRow).parentId, &m_root);
    }
    if (parent != &m_root && !m_source->entry(parent->sourceRow).folder) parent = &m_root;
    item->parent = parent; item->row = parent->children.size(); parent->children.append(item.get());
  }
}
FileHierarchy::Node *FileHierarchy::node(const QModelIndex &index) const {
  return index.isValid() ? static_cast<Node *>(index.internalPointer()) : const_cast<Node *>(&m_root);
}
QModelIndex FileHierarchy::index(int row, int column, const QModelIndex &parent) const {
  if (row < 0 || column < 0 || column >= columnCount() || (parent.isValid() && parent.column() != 0)) return {};
  auto *p = node(parent);
  return row < p->children.size() ? createIndex(row, column, p->children[row]) : QModelIndex();
}
QModelIndex FileHierarchy::parent(const QModelIndex &index) const {
  if (!index.isValid()) return {};
  auto *p = node(index)->parent;
  return p && p != &m_root ? createIndex(p->row, 0, p) : QModelIndex();
}
int FileHierarchy::rowCount(const QModelIndex &parent) const {
  return parent.isValid() && parent.column() != 0 ? 0 : node(parent)->children.size();
}
QVariant FileHierarchy::data(const QModelIndex &index, int role) const {
  return index.isValid() ? m_source->data(m_source->index(node(index)->sourceRow, index.column()), role) : QVariant();
}
QVariant FileHierarchy::headerData(int section, Qt::Orientation orientation, int role) const {
  return m_source->headerData(section, orientation, role);
}
Qt::ItemFlags FileHierarchy::flags(const QModelIndex &index) const {
  if (!index.isValid()) return Qt::ItemIsDropEnabled;
  auto result = m_source->flags(m_source->index(node(index)->sourceRow, index.column())) | Qt::ItemIsDragEnabled;
  if (index.data(FileModel::FolderRole).toBool()) {result &= ~Qt::ItemNeverHasChildren;result |= Qt::ItemIsDropEnabled;}
  return result;
}
bool FileHierarchy::setData(const QModelIndex &index, const QVariant &value, int role) {
  return index.isValid() && m_source->setData(m_source->index(node(index)->sourceRow, index.column()), value, role);
}
QModelIndex FileHierarchy::indexForId(const QString &id, int column) const {
  auto *item = m_ids.value(id); return item ? createIndex(item->row, column, item) : QModelIndex();
}
QStringList FileHierarchy::mimeTypes() const { return m_source->mimeTypes(); }
QMimeData *FileHierarchy::mimeData(const QModelIndexList &indexes) const {
  QModelIndexList sourceIndexes;
  for (const auto &index : indexes) {
    if(index.isValid())sourceIndexes.append(m_source->index(node(index)->sourceRow,index.column()));
  }
  return m_source->mimeData(sourceIndexes);
}
bool FileHierarchy::canDropMimeData(const QMimeData *data, Qt::DropAction action, int, int, const QModelIndex &parent) const {
  return m_source->canDropMimeData(data,action,-1,-1,parent.isValid()?m_source->index(node(parent)->sourceRow,0):QModelIndex());
}
bool FileHierarchy::dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column, const QModelIndex &parent) {
  if (!canDropMimeData(data, action, row, column, parent)) return false;
  return m_source->dropMimeData(data,action,row,column,parent.isValid()?m_source->index(node(parent)->sourceRow,0):QModelIndex());
}
FileViewFilter::FileViewFilter(QObject *parent) : QSortFilterProxyModel(parent) {
  m_collator.setNumericMode(true);m_collator.setCaseSensitivity(Qt::CaseInsensitive);
  setRecursiveFilteringEnabled(true); setDynamicSortFilter(true);
}
bool FileViewFilter::hasChildren(const QModelIndex &parent)const{
  if(parent.isValid()&&parent.column()!=0)return false;
  // A retained/lazy hierarchy can know a branch exists without keeping its
  // child rows alive. Qt's default proxy otherwise erases that information.
  if(parent.isValid()&&mapToSource(parent).data(FileModel::DeferredChildrenRole).toBool())return true;
  return QSortFilterProxyModel::hasChildren(parent);
}
void FileViewFilter::setSourceModel(QAbstractItemModel *source){
  const auto name=source?source->property("fileNameColumn"):QVariant();
  setProperty("fileNameColumn",name.isValid()?name:QVariant(FileModel::Name));
  if(sourceModel()==source)return;
  disconnect(m_directoryLoaded);QSortFilterProxyModel::setSourceModel(source);
  if(auto *local=qobject_cast<LocalFiles *>(source))
    m_directoryLoaded=connect(local,&FileDirectoryModel::directoryLoaded,this,[this](const QString &path){invalidateFilter();emit directoryReady(path);});
}
bool FileViewFilter::setQuery(const QString &query, bool regex) {
  QRegularExpression expression(query, QRegularExpression::CaseInsensitiveOption);
  if (regex && !expression.isValid()) { m_error = expression.errorString(); return false; }
  m_query = query; m_regex = regex; m_expression = expression; m_error.clear(); invalidateFilter(); return true;
}
bool FileViewFilter::setConstraints(int type, const QString &from, const QString &to) {
  const auto start = QDate::fromString(from, Qt::ISODate), end = QDate::fromString(to, Qt::ISODate);
  if (type < 0 || type >= FileTypes::Count || (!from.isEmpty() && !start.isValid()) || (!to.isEmpty() && !end.isValid()) ||
      (start.isValid() && end.isValid() && start > end)) { m_error = "Invalid date range (yyyy-MM-dd)"; return false; }
  m_type = type; m_from = start; m_to = end; m_error.clear(); invalidateFilter(); return true;
}
void FileViewFilter::setStarredOnly(bool enabled) { m_starredOnly = enabled; invalidateFilter(); }
void FileViewFilter::setSuppressedChildrenRoot(const QString &root){const auto value=LocalFiles::pathIdentity(root);if(value==m_suppressedChildrenRoot)return;m_suppressedChildrenRoot=value;invalidateFilter();}
void FileViewFilter::keepAncestors(const QSet<QString> &identities) {
  QSet<QString> normalized;
  for(const auto &identity:identities)
    normalized.insert(qobject_cast<LocalFiles *>(sourceModel())?LocalFiles::pathIdentity(identity):identity);
  if(m_ancestors!=normalized){m_ancestors=normalized;invalidateFilter();}
}
bool FileViewFilter::matchesValues(const QString &name,bool folder,const QDate &date,bool starred,const QVariant &media)const{
  const int mask=m_type==FileTypes::Images?1:m_type==FileTypes::Videos?2:m_type==FileTypes::Audio?4:0;
  const bool accepted=mask&&!folder&&media.isValid()?bool(media.toInt()&mask):FileTypes::accepts(m_type,name,folder);
  if(!accepted||(date.isValid()&&((m_from.isValid()&&date<m_from)||(m_to.isValid()&&date>m_to))))return false;
  return (!m_starredOnly||starred)&&(m_regex?m_expression.match(name).hasMatch():name.contains(m_query,Qt::CaseInsensitive));
}
bool FileViewFilter::matchesMetadata(const QVariantMap &row,const QString &directory,const QString &path,bool visibilityRules,const QVariant &media)const{
  const auto name=LocalFiles::displayMetadata(row,0);const bool folder=row.value("folder").toBool();
  if(visibilityRules&&!LocalFiles::entryVisible(directory,row.value("name").toString(),folder,row.value("hidden").toBool()))return false;
  QDate date;if(m_from.isValid()||m_to.isValid()){const auto stamp=row.value("modified").toLongLong();if(stamp)date=QDateTime::fromMSecsSinceEpoch(stamp).date();}
  return matchesValues(name,folder,date,m_starredOnly&&FileBookmarks::instance()->isStarred(path),media);
}
bool FileViewFilter::filterAcceptsRow(int row, const QModelIndex &parent) const {
  // Recursive filtering can otherwise re-admit a rejected top-level volume
  // when any descendant matches. An unavailable target has no visible rows.
  if(m_rootUnavailable)return false;
  if(!m_suppressedChildrenRoot.isEmpty()&&parent.isValid()){
    const auto identity=LocalFiles::pathIdentity(parent.data(FileModel::IdentityRole).toString());
    if(identity==m_suppressedChildrenRoot||identity.startsWith(m_suppressedChildrenRoot.endsWith('/')?m_suppressedChildrenRoot:m_suppressedChildrenRoot+'/'))return false;
  }
  if(sourceModel()->property("fileMatchedRows").toBool())return true;
  const auto index = sourceModel()->index(row, sourceModel()->property("fileNameColumn").isValid() ? sourceModel()->property("fileNameColumn").toInt() : FileModel::Name, parent);
  const auto name = index.data().toString();
  // Recursive search cannot re-admit descendants of a hidden branch. Explicit
  // navigation ancestors remain traversable, just as Qt's native model allows.
  const auto isAncestor=[this](const QModelIndex &entry){
    const auto identity=entry.data(FileModel::IdentityRole).toString();
    return m_ancestors.contains(qobject_cast<LocalFiles *>(sourceModel())?LocalFiles::pathIdentity(identity):identity);
  };
  for(auto entry=index;entry.isValid();entry=entry.parent()){
    if(isAncestor(entry))break;
    const auto visible=entry.data(FileModel::EntryVisibleRole);if(visible.isValid()&&!visible.toBool())return false;
  }
  if (isAncestor(index)) return true;
  // Qt gathers large directories in multiple batches. Publish a directory only
  // after its completion signal, so sorting/painting never exposes partial rows.
  if(auto *local=qobject_cast<LocalFiles *>(sourceModel());local&&parent.isValid()&&!local->isDirectoryLoaded(local->filePath(parent)))return false;
  const auto date = m_from.isValid()||m_to.isValid()?index.data(FileModel::ModifiedTimeRole).toDateTime().date():QDate();
  const bool folder = index.data(FileModel::FolderRole).toBool();
  return matchesValues(name,folder,date,m_starredOnly&&index.data(FileModel::StarredRole).toBool(),index.data(FileModel::MediaClassificationRole));
}
void FileViewFilter::setRootUnavailable(bool unavailable){
  if(m_rootUnavailable==unavailable)return;
  if(unavailable)m_recursiveBeforeUnavailable=isRecursiveFilteringEnabled();
  m_rootUnavailable=unavailable;setRecursiveFilteringEnabled(unavailable?false:m_recursiveBeforeUnavailable);invalidateFilter();
}
namespace {
struct CachedSortAccess {
  const FileViewFilter::SortKey &key;
  bool folder()const{return key.folder;}qint64 bytes()const{return key.bytes;}qint64 modified()const{return key.modified;}
  QString name()const{return key.name;}QString path()const{return key.path;}QString value()const{return key.value;}QString extra()const{return key.extra;}
};
struct ModelSortAccess {
  QModelIndex index;int nameColumn,extraColumn;
  bool folder()const{return index.data(FileModel::FolderRole).toBool();}qint64 bytes()const{return index.data(FileModel::BytesRole).toLongLong();}
  qint64 modified()const{const auto value=index.data(FileModel::ModifiedTimeRole).toDateTime();return value.isValid()?value.toMSecsSinceEpoch():(std::numeric_limits<qint64>::min)();}
  QString name()const{return index.siblingAtColumn(nameColumn).data().toString();}QString path()const{return index.data(FileModel::IdentityRole).toString();}
  QString value()const{return index.data().toString();}QString extra()const{return extraColumn<0?QString():index.siblingAtColumn(extraColumn).data().toString();}
};
template<class Access> int compareSortAccess(const Access &left,const Access &right,int kind,const QCollator &collator){
  int comparison=0;
  const auto compareName=[&collator](const QString &a,const QString &b){
#ifdef Q_OS_WIN
    return StrCmpLogicalW(reinterpret_cast<LPCWSTR>(a.utf16()),reinterpret_cast<LPCWSTR>(b.utf16()));
#else
    return collator.compare(a,b);
#endif
  };
  if(kind==FileModel::Name){
    const bool a=left.folder(),b=right.folder();if(a!=b)return a?-1:1;
    if(!a)comparison=collator.compare(left.extra(),right.extra());
    if(!comparison)comparison=compareName(left.value(),right.value());
  }else if(kind==FileModel::Size){
    const auto a=left.bytes(),b=right.bytes();comparison=a<b?-1:a>b?1:0;
  }else if(kind==FileModel::Modified){
    const auto a=left.modified(),b=right.modified();comparison=a<b?-1:a>b?1:0;
  }else comparison=collator.compare(left.value(),right.value());
  // Equal primary keys must not retain an unrelated previous sort order.
  // This also orders same-type folders at every parent, not just leaf rows.
  if(!comparison){
    comparison=compareName(left.name(),right.name());
  }
  if(!comparison)comparison=QString::compare(left.path(),right.path());
  return comparison;
}
}
int FileViewFilter::compareKeys(const SortKey &left,const SortKey &right,int kind)const{
  return compareSortAccess(CachedSortAccess{left},CachedSortAccess{right},kind,m_collator);
}
bool FileViewFilter::lessThan(const QModelIndex &left,const QModelIndex &right)const{
  const int kind=left.data(FileModel::ColumnKindRole).toInt();const int nameColumn=sourceModel()->property("fileNameColumn").isValid()?sourceModel()->property("fileNameColumn").toInt():FileModel::Name;
  int extraColumn=-1;if(kind==FileModel::Name)for(int column=0;column<sourceModel()->columnCount(left.parent());++column)
    if(sourceModel()->headerData(column,Qt::Horizontal,FileModel::ColumnKindRole).toInt()==-1){extraColumn=column;break;}
  return compareSortAccess(ModelSortAccess{left,nameColumn,extraColumn},ModelSortAccess{right,nameColumn,extraColumn},kind,m_collator)<0;
}
void FileViewFilter::sort(int column,Qt::SortOrder order){
  const bool changed=sortColumn()!=column||sortOrder()!=order;
  setProperty("fileSortInProgress",true);QSortFilterProxyModel::sort(column,order);setProperty("fileSortInProgress",false);
  if(changed)emit sortingApplied();
}
