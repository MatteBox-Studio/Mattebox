#include "file_browser.h"
#include "../models/file_hierarchy.h"
#include "../models/local_files.h"
#include "../models/file_star_results.h"
#include "file_table.h"
#include "text_input.h"
#include "selectable_label.h"
#include "../theme/localized_text.h"
#include "runtime/file_types.h"
#include "runtime/mime_classification_service.h"
#include "../models/local_file_snapshot.h"
#include <QAction>
#include <QRegularExpression>
#include <QSignalBlocker>

namespace {
// One transaction holds only a bounded batch of names and model indexes.
// Staged values remain invisible until all sources and provider generations
// have been verified. A model change fails the transaction without publishing.
class MediaFilterPreparation final:public QObject {
public:
  using Done=std::function<void(bool,bool)>;
  MediaFilterPreparation(FileDirectoryModel *directory,LocalFileSnapshot *snapshot,QObject *parent,Done done)
      :QObject(parent),m_service(MimeClassificationService::instance()),m_done(std::move(done)){
    if(directory)m_sources.append({directory,directory->mediaRevision(),{}});
    if(snapshot)m_sources.append({snapshot,snapshot->mediaRevision(),{}});
    for(auto &source:m_sources){clear(source);source.stack.append({{},0});}
  }
  ~MediaFilterPreparation()override{for(auto &source:m_sources)clear(source);}
  void start(){next();}
private:
  struct Frame {QPersistentModelIndex parent;int row=0;};
  struct Source {QPointer<QAbstractItemModel> model;quint64 revision=0;QList<Frame> stack;};
  static quint64 revision(const Source &source){
    if(auto *model=qobject_cast<FileDirectoryModel *>(source.model.data()))return model->mediaRevision();
    if(auto *model=dynamic_cast<LocalFileSnapshot *>(source.model.data()))return model->mediaRevision();return 0;
  }
  static void clear(Source &source){
    if(auto *model=qobject_cast<FileDirectoryModel *>(source.model.data()))model->clearStagedMedia();
    else if(auto *model=dynamic_cast<LocalFileSnapshot *>(source.model.data()))model->clearStagedMedia();
  }
  static bool stage(Source &source,const QModelIndex &index,int flags){
    if(auto *model=qobject_cast<FileDirectoryModel *>(source.model.data()))return model->stageMedia(index,flags,source.revision);
    if(auto *model=dynamic_cast<LocalFileSnapshot *>(source.model.data()))return model->stageMedia(index,flags,source.revision);return false;
  }
  static bool commit(Source &source){
    if(auto *model=qobject_cast<FileDirectoryModel *>(source.model.data()))return model->commitStagedMedia(source.revision);
    if(auto *model=dynamic_cast<LocalFileSnapshot *>(source.model.data()))return model->commitStagedMedia(source.revision);return false;
  }
  void finish(bool okay,bool stale=false){
    for(auto &source:m_sources)clear(source);m_sources.clear();
    const QPointer<MediaFilterPreparation> guard(this);auto done=std::move(m_done);if(done)done(okay,stale);if(guard)deleteLater();
  }
  void next(){
    if(!m_service){finish(false);return;}
    QStringList names;QList<QPersistentModelIndex> indexes;qsizetype units=0;
    while(m_current<m_sources.size()){
      auto &source=m_sources[m_current];auto *model=source.model.data();
      if(!model||revision(source)!=source.revision){finish(false,true);return;}
      while(!source.stack.isEmpty()){
        auto &frame=source.stack.last();const QModelIndex parent=frame.parent;
        if(frame.row>=model->rowCount(parent)){source.stack.removeLast();continue;}
        const auto index=model->index(frame.row,0,parent);if(!index.isValid()){finish(false);return;}
        const bool folder=index.data(FileModel::FolderRole).toBool();
        const int column=model->property("fileNameColumn").isValid()?model->property("fileNameColumn").toInt():0;
        const auto name=index.siblingAtColumn(column).data(Qt::DisplayRole).toString();
        if(!folder&&(name.size()>32768||name.contains(QChar::Null))){finish(false);return;}
        if(!folder&&!names.isEmpty()&&(names.size()>=4096||units+name.size()>65536))break;
        ++frame.row;if(model->rowCount(index)>0)source.stack.append({QPersistentModelIndex(index),0});
        if(!folder){names.append(name);indexes.append(QPersistentModelIndex(index));units+=name.size();}
      }
      if(!names.isEmpty())break;
      if(source.stack.isEmpty()){++m_current;continue;}
      finish(false);return;
    }
    if(names.isEmpty()){
      for(const auto &source:std::as_const(m_sources))if(revision(source)!=source.revision){finish(false,true);return;}
      if(m_providerGeneration&&m_providerGeneration!=m_service->providerGeneration()){finish(false);return;}
      for(auto &source:m_sources)if(!commit(source)){finish(false);return;}
      finish(true);return;
    }
    m_waitNames=std::move(names);m_waitIndexes=std::move(indexes);m_waitSource=m_current;submit();
  }
  void submit(){
    if(!m_service||!m_service->available()){finish(false);return;}
    const int selected=m_waitSource;const auto indexes=m_waitIndexes;const QPointer<MediaFilterPreparation> guard(this);
    if(m_service->request(m_waitNames,this,[guard,selected,indexes](bool okay,QList<int> flags){
      if(!guard)return;auto *self=guard.data();
      if(!okay||flags.size()!=indexes.size()||selected>=self->m_sources.size()){self->finish(false);return;}
      const auto provider=self->m_service->providerGeneration();
      if(self->m_providerGeneration&&self->m_providerGeneration!=provider){self->finish(false);return;}
      self->m_providerGeneration=provider;auto &source=self->m_sources[selected];
      if(revision(source)!=source.revision){self->finish(false,true);return;}
      for(int i=0;i<flags.size();++i)if(!indexes[i].isValid()||!stage(source,indexes[i],flags[i])){self->finish(false,true);return;}
      self->next();
    })) {m_waitNames.clear();m_waitIndexes.clear();return;}
    connect(m_service,&MimeClassificationService::capacityAvailable,this,[this]{submit();},Qt::SingleShotConnection);
  }
  QPointer<MimeClassificationService> m_service;QList<Source> m_sources;int m_current=0;
  QStringList m_waitNames;QList<QPersistentModelIndex> m_waitIndexes;int m_waitSource=0;
  quint64 m_providerGeneration=0;Done m_done;
};
class MediaReceiptPreparation final:public QObject {
public:
  MediaReceiptPreparation(QVariantList entries,QObject *parent,std::function<void(bool,QByteArray)> done)
      :QObject(parent),m_service(MimeClassificationService::instance()),m_entries(std::move(entries)),m_flags(m_entries.size(),0),m_done(std::move(done)){}
  void start(){next();}
private:
  void finish(bool okay){
    const QPointer<MediaReceiptPreparation> guard(this);auto done=std::move(m_done);
    if(done)done(okay,okay?std::move(m_flags):QByteArray());if(guard)deleteLater();
  }
  void next(){
    if(!m_service){finish(false);return;}QStringList names;QList<int> positions;qsizetype units=0;
    while(m_position<m_entries.size()){
      const auto row=m_entries[m_position].toMap();if(row.value("folder").toBool()){++m_position;continue;}
      const auto name=LocalFiles::displayMetadata(row,0);
      if(name.size()>32768||name.contains(QChar::Null)){finish(false);return;}
      if(!names.isEmpty()&&(names.size()>=4096||units+name.size()>65536))break;
      names.append(name);positions.append(m_position++);units+=name.size();
    }
    if(names.isEmpty()){
      if(m_position!=m_entries.size()||(m_providerGeneration&&m_providerGeneration!=m_service->providerGeneration())){finish(false);return;}
      finish(true);return;
    }
    m_waitNames=std::move(names);m_waitPositions=std::move(positions);submit();
  }
  void submit(){
    if(!m_service||!m_service->available()){finish(false);return;}
    const auto positions=m_waitPositions;const QPointer<MediaReceiptPreparation> guard(this);
    if(m_service->request(m_waitNames,this,[guard,positions](bool okay,QList<int> flags){
      if(!guard)return;auto *self=guard.data();if(!okay||flags.size()!=positions.size()){self->finish(false);return;}
      const auto provider=self->m_service->providerGeneration();
      if(self->m_providerGeneration&&self->m_providerGeneration!=provider){self->finish(false);return;}
      self->m_providerGeneration=provider;
      for(int i=0;i<flags.size();++i)self->m_flags[positions[i]]=char(flags[i]+1);
      self->next();
    })) {m_waitNames.clear();m_waitPositions.clear();return;}
    connect(m_service,&MimeClassificationService::capacityAvailable,this,[this]{submit();},Qt::SingleShotConnection);
  }
  QPointer<MimeClassificationService> m_service;QVariantList m_entries;QByteArray m_flags;
  QStringList m_waitNames;QList<int> m_waitPositions;
  qsizetype m_position=0;quint64 m_providerGeneration=0;std::function<void(bool,QByteArray)> m_done;
};
}

bool FileBrowser::prepareSnapshotMedia(const State &state){
  if(!m_local||!state.rows||(state.filterType!=FileTypes::Images&&state.filterType!=FileTypes::Videos&&state.filterType!=FileTypes::Audio))return false;
  if(m_mediaRestorePreparation)delete m_mediaRestorePreparation.data();m_mediaRestorePreparation.clear();
  auto *service=MimeClassificationService::instance();if(!service)return false;watchMediaProvider();
  auto *snapshot=new LocalFileSnapshot(state.rows,m_local,this);const QPointer<FileBrowser> owner(this);const QPointer<LocalFileSnapshot> guard(snapshot);
  auto *preparation=new MediaFilterPreparation(nullptr,snapshot,this,[owner,guard,state](bool okay,bool){
    if(!owner||!guard)return;owner->m_mediaRestorePreparation.clear();auto flags=guard->committedMedia();
    if(flags.isEmpty())flags=QByteArray(state.rows->rows.size(),0);
    if(flags.size()!=state.rows->rows.size())okay=false;
    for(int i=0;okay&&i<flags.size();++i)if(!state.rows->rows[i].folder&&quint8(flags[i])==0)okay=false;
    auto *service=MimeClassificationService::existingInstance();if(!service)okay=false;
    if(!okay){if(owner->m_status)owner->m_status->setText(UiText::text(QString::fromUtf16(u"\u6587\u4ef6\u7c7b\u578b\u8bc6\u522b\u5931\u8d25")));emit owner->mediaRestorationFailed();return;}
    owner->m_mediaRestoreFlags=std::move(flags);owner->m_mediaRestoreProviderGeneration=service->providerGeneration();owner->m_mediaRestoreReady=true;
    owner->restoreState(state);
  });
  snapshot->setParent(preparation);m_mediaRestorePreparation=preparation;
  QMetaObject::invokeMethod(preparation,[preparation]{preparation->start();},Qt::QueuedConnection);return true;
}
bool FileBrowser::prepareMediaReceipt(const QString &directory,const QVariantList &entries,QObject *lifetime,std::function<void(bool,QByteArray)> done){
  if(!m_local||!lifetime||!done||(m_state.filterType!=FileTypes::Images&&m_state.filterType!=FileTypes::Videos&&m_state.filterType!=FileTypes::Audio))return false;
  auto *service=MimeClassificationService::instance();if(!service)return false;watchMediaProvider();
  Q_UNUSED(directory);
  auto *preparation=new MediaReceiptPreparation(entries,lifetime,std::move(done));
  QMetaObject::invokeMethod(preparation,[preparation]{preparation->start();},Qt::QueuedConnection);return true;
}
void FileBrowser::watchMediaProvider(){
  auto *service=MimeClassificationService::instance();if(!service||m_mediaProviderChanged)return;
  service->retainMediaConsumer(this);m_mediaProviderChanged=connect(service,&MimeClassificationService::changed,this,[this]{
    if(!m_local||(m_state.filterType!=FileTypes::Images&&m_state.filterType!=FileTypes::Videos&&m_state.filterType!=FileTypes::Audio))return;
    if(m_mediaFilterPreparation)return;
    m_mediaFilterRevalidate=true;applyFilters(m_state.query,m_state.regex,m_state.filterType,m_state.dateFrom,m_state.dateTo,m_state.starredOnly);m_mediaFilterRevalidate=false;
  });
}
QString FileBrowser::filterTypeText(int type){
  const char16_t *labels[]{u"\u5168\u90e8",u"\u4ec5\u6587\u4ef6",u"\u4ec5\u6587\u4ef6\u5939",u"\u4ec5\u89c6\u9891",u"\u4ec5\u56fe\u7247",u"\u4ec5\u538b\u7f29\u5305",u"\u4ec5\u97f3\u9891"};
  return UiText::text(QString::fromUtf16(labels[qBound(0,type,int(FileTypes::Count)-1)]));
}
void FileBrowser::updateFilterControls(){
  if(!m_search)return;
  if(m_search->text()!=m_state.query){const QSignalBlocker blocked(m_search);m_search->setText(m_state.query);}
  auto hint=UiText::text(QString::fromUtf16(u"\u7b5b\u9009\u540d\u79f0"));
  if(m_state.filterType)hint=filterTypeText(m_state.filterType);
  else if(m_state.starredOnly)hint=UiText::text(QString::fromUtf16(u"\u4ec5\u6536\u85cf"));
  else if(!m_state.dateFrom.isEmpty()||!m_state.dateTo.isEmpty())hint=UiText::text(QString::fromUtf16(u"\u65e5\u671f\u7b5b\u9009"));
  m_search->setPlaceholderText(hint);
  if(m_clearFilterAction)m_clearFilterAction->setVisible(!m_state.query.isEmpty()||m_state.regex||m_state.filterType||m_state.starredOnly||!m_state.dateFrom.isEmpty()||!m_state.dateTo.isEmpty());
}
bool FileBrowser::applyFilters(const QString &query,bool regex,int type,const QString &from,const QString &to,bool starred){
  const bool stars=m_local&&FileViewFilter::isStarQuery(query);FileViewFilter validation;
  if(!validation.setQuery(stars?QString():query,!stars&&regex)||!validation.setConstraints(type,from,to)){
    if(m_status)m_status->setText(validation.error());return false;
  }
  if(!m_mediaFilterReady&&!m_mediaFilterRetrying)m_mediaFilterRetries=0;
  const bool unchanged=m_state.query==query&&m_state.regex==regex&&m_state.filterType==type&&m_state.dateFrom==from&&m_state.dateTo==to&&m_state.starredOnly==starred;
  if(!m_mediaFilterReady){
    if(m_mediaFilterPreparation)delete m_mediaFilterPreparation.data();m_mediaFilterPreparation.clear();
    if((!unchanged||m_mediaFilterRevalidate)&&m_local&&(type==FileTypes::Images||type==FileTypes::Videos||type==FileTypes::Audio)){
      const QPointer<FileBrowser> owner(this);
      auto *service=MimeClassificationService::instance();if(!service)return false;
      watchMediaProvider();
      const bool revalidate=m_mediaFilterRevalidate;const auto generation=service->providerGeneration();
      auto *preparation=new MediaFilterPreparation(m_local,m_snapshot,this,[owner,query,regex,type,from,to,starred,revalidate,generation](bool okay,bool stale){
        if(!owner)return;owner->m_mediaFilterPreparation.clear();
        if(!okay){
          auto *service=MimeClassificationService::instance();
          if((stale||(service&&service->providerGeneration()!=generation))&&owner->m_mediaFilterRetries++<3){
            owner->m_mediaFilterRevalidate=revalidate;owner->m_mediaFilterRetrying=true;owner->applyFilters(query,regex,type,from,to,starred);
            if(owner){owner->m_mediaFilterRevalidate=false;owner->m_mediaFilterRetrying=false;}return;}
          if(owner->m_status)owner->m_status->setText(UiText::text(QString::fromUtf16(u"\u6587\u4ef6\u7c7b\u578b\u8bc6\u522b\u5931\u8d25")));owner->updateFilterControls();return;
        }
        owner->m_mediaFilterReady=true;owner->applyFilters(query,regex,type,from,to,starred);if(!owner)return;owner->m_mediaFilterReady=false;
        if(revalidate){
          if(owner->m_local&&owner->m_state.mode==Mode::Tree)owner->createView();
          else {owner->m_filter->setConstraints(type,from,to);if(auto *table=qobject_cast<FileTable *>(owner->m_view))table->setConstraints(type,from,to);}
          owner->updateStatus();
        }
      });
      m_mediaFilterPreparation=preparation;
      QMetaObject::invokeMethod(preparation,[preparation]{preparation->start();},Qt::QueuedConnection);
      return true;
    }
  }
  m_state.query=query;m_state.regex=regex;m_state.filterType=type;m_state.dateFrom=from;m_state.dateTo=to;m_state.starredOnly=starred;updateFilterControls();
  if(type!=FileTypes::Images&&type!=FileTypes::Videos&&type!=FileTypes::Audio){
    if(m_mediaProviderChanged){disconnect(m_mediaProviderChanged);m_mediaProviderChanged={};
      if(auto *service=MimeClassificationService::instance())service->releaseMediaConsumer(this);}
  }
  if(unchanged)return true;
  if((m_local&&m_state.mode==Mode::Tree)||stars||m_starResults){createView();updateStatus();return true;}
  m_filter->setQuery(query,regex);m_filter->setConstraints(type,from,to);m_filter->setStarredOnly(starred);
  if(auto *table=qobject_cast<FileTable *>(m_view)){table->setNameFilter(query,regex);table->setConstraints(type,from,to);table->setStarredOnly(starred);}
  updateStatus();return true;
}
FileBrowser::State FileBrowser::retainedState()const{
  return state();
}
bool FileBrowser::setFilter(const QString &query,bool regex){return applyFilters(query,regex,m_state.filterType,m_state.dateFrom,m_state.dateTo,m_state.starredOnly);}
bool FileBrowser::setConstraints(int type,const QString &from,const QString &to){return applyFilters(m_state.query,m_state.regex,type,from,to,m_state.starredOnly);}
void FileBrowser::setStarredOnly(bool enabled){applyFilters(m_state.query,m_state.regex,m_state.filterType,m_state.dateFrom,m_state.dateTo,enabled);}
void FileBrowser::clearFilters(){
  if(m_queryLease)m_queryLease->releaseIdleRetention();
  applyFilters({},false,FileTypes::All,{},{},false);
}

bool FileBrowser::recursiveFilterActive()const{
  return m_state.mode==Mode::Tree&&!FileViewFilter::isStarQuery(m_state.query)&&
    (!m_state.query.isEmpty()||m_state.filterType||!m_state.dateFrom.isEmpty()||!m_state.dateTo.isEmpty()||m_state.starredOnly);
}
bool FileBrowser::updateStarProjection(){
  updateFilterControls();
  const bool stars=m_local&&FileViewFilter::isStarQuery(m_state.query);
  const bool flat=m_local&&recursiveFilterActive(),needed=stars||flat;
  const QVariantList revision{m_state.query,m_state.regex,m_state.filterType,m_state.dateFrom,m_state.dateTo,m_state.starredOnly};
  auto query=flat?FileStarResults::sharedQuery(m_state.directory,revision,m_filter):std::shared_ptr<FileStarResults>();
  m_state.searchResults.reset();
  bool changed=false;
  if(m_starResults&&(!needed||!sameLocation(m_starResults->scope(),m_state.directory)||m_starResults->flatResults()!=flat||(flat&&m_starResults!=query.get()))){
    m_filter->setSourceModel(nullptr);if(!m_queryLease)delete m_starResults;m_queryLease.reset();m_starResults=nullptr;changed=true;
  }
  if(needed&&!m_starResults)m_filter->setSourceModel(nullptr);
  m_filter->setQuery(stars?QString():m_state.query,!stars&&m_state.regex);
  m_filter->setConstraints(m_state.filterType,m_state.dateFrom,m_state.dateTo);
  m_filter->setStarredOnly(!stars&&m_state.starredOnly);
  if(needed&&!m_starResults){
    if(flat){m_queryLease=std::move(query);m_starResults=m_queryLease.get();}
    else m_starResults=new FileStarResults(m_local,m_state.directory,this);
    changed=true;
  }
  m_projection=m_starResults?static_cast<QAbstractItemModel *>(m_starResults):m_snapshot?static_cast<QAbstractItemModel *>(m_snapshot):m_local?static_cast<QAbstractItemModel *>(m_local):m_records?m_records.data():m_hierarchy;
  if(m_filter->sourceModel()!=m_projection)m_filter->setSourceModel(m_projection);
  return changed;
}
QSet<QString> FileBrowser::retainedDirectories()const{
  auto retained=m_state.expanded;retained.insert(m_state.directory);if(m_starResults)retained.unite(m_starResults->retainedDirectories());
  for(const auto &prepared:m_tabPreparations){retained.insert(prepared.directory);retained.unite(prepared.expanded);}return retained;
}
