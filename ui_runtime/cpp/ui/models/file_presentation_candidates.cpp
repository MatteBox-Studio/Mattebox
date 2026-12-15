#include "file_presentation_candidates.h"
#include "file_hierarchy.h"
#include "local_files.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_types.h"
#include "runtime/mime_classification_service.h"
#include "../controls/file_tiles.h"
#include "../theme/theme.h"
#include <QDir>
#include <QFileInfo>
#include <QDateTime>
#include <algorithm>
#include <queue>

namespace FilePresentationCandidates {
namespace {
QString entryPath(const QVariantMap &row,const QString &prefix){
    const auto path=row.value("path").toString();if(!path.isEmpty())return path;
    const auto name=row.value("name").toString();if(name.isEmpty()||name=="."||name==".."||name.contains('/')||name.contains('\\'))return {};
    return prefix+name;
}
struct Candidate {int row=0;FileViewFilter::SortKey key;};
}
QVariantList select(LocalFiles *source,const QVariantList &rows,const Options &options){
    QVariantList selected;if(!source||rows.isEmpty())return selected;
    FileViewFilter filter;
    filter.setQuery(FileViewFilter::isStarQuery(options.query)?QString():options.query,options.regex);
    filter.setStarredOnly(options.starredOnly||FileViewFilter::isStarQuery(options.query));filter.setConstraints(options.filterType,options.dateFrom,options.dateTo);
    FileViewFilter pendingFilter;
    pendingFilter.setQuery(FileViewFilter::isStarQuery(options.query)?QString():options.query,options.regex);
    pendingFilter.setStarredOnly(options.starredOnly||FileViewFilter::isStarQuery(options.query));pendingFilter.setConstraints(FileTypes::All,options.dateFrom,options.dateTo);
    const int columns=options.mode==2?qMax(1,FileTiles::columnsForWidth(options.viewport.width(),options.zoom)):1;
    const int height=options.mode==2?FileTiles::minimumCellForWidth(options.viewport.width(),options.zoom).height():Theme::dp(18);
    const int count=qBound(1,columns*(qMax(1,options.viewport.height()/qMax(1,height))+2),64);
    QString prefix=QDir::fromNativeSeparators(options.directory);if(!prefix.isEmpty()&&!prefix.endsWith('/'))prefix+='/';
    const bool visibilityRules=LocalFiles::hasEntryVisibilityRules(options.directory);
    const bool mediaFilter=options.filterType==FileTypes::Images||options.filterType==FileTypes::Videos||options.filterType==FileTypes::Audio;
    const auto mediaAt=[&](int row)->QVariant{
        if(options.media.size()!=rows.size())return {};
        const auto encoded=quint8(options.media.at(row));return encoded>=1&&encoded<=8?QVariant(int(encoded)-1):QVariant();
    };
    const auto matches=[&](int row,const QVariantMap &item,const QString &path){
        const auto media=mediaAt(row);
        // Unknown classification must not be treated as a failed filter. This
        // selection only preloads artwork; the view's classification barrier
        // remains responsible for committing the actual filtered rows.
        if(mediaFilter&&!item.value("folder").toBool()&&!media.isValid())return pendingFilter.matchesMetadata(item,options.directory,path,visibilityRules);
        return filter.matchesMetadata(item,options.directory,path,visibilityRules,media);
    };
    const int kind=options.sortColumn<0?-1:source->headerData(options.sortColumn,Qt::Horizontal,FileModel::ColumnKindRole).toInt();
    int extraColumn=-1;if(kind==FileModel::Name)for(int column=0;column<source->columnCount();++column)
        if(source->headerData(column,Qt::Horizontal,FileModel::ColumnKindRole).toInt()==-1){extraColumn=column;break;}
    const auto candidate=[&](int index,const QVariantMap &row,const QString &path){Candidate result;result.row=index;result.key.path=path;
        result.key.name=LocalFiles::displayMetadata(row,0);result.key.folder=row.value("folder").toBool();result.key.bytes=row.value("bytes").toLongLong();
        const auto modified=row.value("modified").toLongLong();if(modified)result.key.modified=modified;
        if(options.sortColumn>=0&&kind!=FileModel::Size&&kind!=FileModel::Modified)result.key.value=LocalFiles::displayMetadata(row,options.sortColumn);
        if(extraColumn>=0)result.key.extra=LocalFiles::displayMetadata(row,extraColumn);return result;};
    const auto less=[&](const Candidate &a,const Candidate &b){
        if(options.sortColumn<0)return a.row<b.row;
        const int comparison=filter.compareKeys(a.key,b.key,kind);if(!comparison)return a.row<b.row;
        return options.sortOrder==Qt::AscendingOrder?comparison<0:comparison>0;
    };
    int anchor=-1;Candidate anchorKey;const auto wanted=LocalFiles::pathIdentity(options.scrollIdentity);
    if(!wanted.isEmpty())for(int row=0;row<rows.size();++row){const auto item=rows[row].toMap();const auto path=entryPath(item,prefix);
        if(LocalFiles::pathIdentity(path)==wanted&&matches(row,item,path)){anchor=row;anchorKey=candidate(row,item,path);break;}}
    auto later=less;auto earlier=[&](const Candidate &a,const Candidate &b){return less(b,a);};
    std::priority_queue<Candidate,std::vector<Candidate>,decltype(later)> after(later);
    std::priority_queue<Candidate,std::vector<Candidate>,decltype(earlier)> before(earlier);
    const int preceding=anchor<0?0:qMin(count-1,qMax(1,columns-1));
    for(int row=0;row<rows.size();++row){const auto item=rows[row].toMap();const auto path=entryPath(item,prefix);if(!matches(row,item,path))continue;
        const auto current=candidate(row,item,path);
        if(anchor>=0&&less(current,anchorKey)){if(preceding){if(int(before.size())<preceding)before.push(current);else if(less(before.top(),current)){before.pop();before.push(current);}}}
        else if(int(after.size())<count)after.push(current);else if(less(current,after.top())){after.pop();after.push(current);}
    }
    QList<Candidate> ordered;while(!before.empty()){ordered.append(before.top());before.pop();}while(!after.empty()){ordered.append(after.top());after.pop();}
    std::sort(ordered.begin(),ordered.end(),less);if(ordered.size()>count)ordered.resize(count);
    for(const auto &entry:ordered){const auto item=rows[entry.row].toMap();if(entry.key.folder)continue;
        const auto path=entry.key.path;if(path.isEmpty())continue;
        if(options.mode==2){
            int flags=0;auto *types=MimeClassificationService::instance();
            const auto media=mediaAt(entry.row);const bool sameName=QFileInfo(path).fileName()==LocalFiles::displayMetadata(item,0);
            if(FileTypes::knownImageName(path)||FileTypes::knownVideoName(path)||(sameName&&media.isValid()&&(media.toInt()&3))||
               (types&&types->lookup(path,&flags)&&(flags&3)))continue;
        }
        selected.append(QVariantMap{{"path",path},{"modified",item.value("modified")}});
    }
    return selected;
}
QVariantList selectVisibleTree(QAbstractItemModel *model,const QModelIndex &root,const QModelIndex &anchor,
                               const QSet<QString> &expanded,int viewportHeight){
    QVariantList result;if(!model)return result;
    const auto expandedIndex=[&](const QModelIndex &index){const auto path=index.data(FileModel::IdentityRole).toString();if(expanded.contains(path))return true;
        const auto identity=LocalFiles::pathIdentity(path);for(const auto &candidate:expanded)if(LocalFiles::pathIdentity(candidate)==identity)return true;return false;};
    const auto next=[&](QModelIndex index){
        if(expandedIndex(index)&&model->rowCount(index)>0)return model->index(0,0,index);
        for(int depth=0;depth<64&&index.isValid()&&index!=root;++depth){const auto sibling=index.siblingAtRow(index.row()+1);if(sibling.isValid())return sibling;index=index.parent();}
        return QModelIndex();
    };
    const auto previous=[&](QModelIndex index){
        if(index.row()>0){index=index.siblingAtRow(index.row()-1);for(int depth=0;depth<64&&expandedIndex(index)&&model->rowCount(index)>0;++depth)
            index=model->index(model->rowCount(index)-1,0,index);return index;}
        const auto parent=index.parent();return parent==root?QModelIndex():parent;
    };
    auto index=anchor.isValid()?anchor.siblingAtColumn(0):QModelIndex();
    if(index.isValid()){auto parent=index.parent();int depth=0;while(parent.isValid()&&parent!=root&&depth++<64)parent=parent.parent();
        if(parent!=root)index=QModelIndex();}
    if(!index.isValid())index=model->index(0,0,root);
    for(int i=0;i<2&&index.isValid();++i){const auto prior=previous(index);if(!prior.isValid())break;index=prior;}
    const int limit=qBound(1,viewportHeight/qMax(1,Theme::dp(18))+4,64);
    for(int count=0;index.isValid()&&count<limit;++count,index=next(index)){
        if(index.data(FileModel::FolderRole).toBool())continue;
        const auto path=index.data(FileModel::PathRole).toString();if(path.isEmpty())continue;
        result.append(QVariantMap{{"path",path},{"modified",index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch()}});
    }return result;
}
}
