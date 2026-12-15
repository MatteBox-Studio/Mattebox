#include "file_bookmarks.h"
#include "runtime_paths.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QHash>
#include <QVariantMap>
#include <QCryptographicHash>
#include <QUuid>

FileBookmarks *FileBookmarks::instance(){static auto *value=new FileBookmarks(qApp);return value;}
FileBookmarks *FileBookmarks::addresses(){
    static auto *value=[] {auto *store=new FileBookmarks(qApp);store->m_storageKey="fileBrowser/addressBookmarks";store->m_includeDefaults=false;store->m_defaultPlacement=DefaultPlacement::Ungrouped;return store;}();return value;
}
QString FileBookmarks::normalized(const QString &path){
    if(path.isEmpty())return {};
    auto value=QDir::fromNativeSeparators(path);
#ifdef Q_OS_WIN
    if(value.size()==2&&value.endsWith(':'))value+='/';
#endif
    if(!QFileInfo(value).isAbsolute())return {};
    value=QDir::cleanPath(value);
#ifdef Q_OS_WIN
    value=value.toCaseFolded();
#endif
    return value;
}
QList<FileBookmarks::Entry> FileBookmarks::entries()const{
    QList<Entry> result;const auto state=load();if(!state.valid)return result;
    for(const auto &item:state.entries){const auto row=item.toMap();
        if(row.value("kind")=="link"&&!row.value("system").toBool())result.append({row.value("path").toString(),row.value("name").toString(),row.value("folder").toBool()});}
    return result;
}
bool FileBookmarks::contains(const QString &path)const{
    const auto identity=normalized(path);if(identity.isEmpty())return false;const auto state=load();if(!state.valid)return false;
    for(const auto &item:state.entries){const auto row=item.toMap();if(row.value("kind")=="link"&&!row.value("system").toBool()&&normalized(row.value("path").toString())==identity)return true;}return false;
}
bool FileBookmarks::isStarred(const QString &path)const{
    const auto root=RuntimePaths::userConfigDirectory();
    if(m_starsRoot!=root){const auto state=load();m_stars=state.valid?state.stars:QSet<QString>{};m_starsRoot=root;}
    return m_stars.contains(normalized(path));
}
QStringList FileBookmarks::starredPaths()const{isStarred({});auto paths=m_stars.values();paths.sort();return paths;}
bool FileBookmarks::hasStarredPathMatching(const std::function<bool(const QString &)> &accept)const{isStarred({});for(const auto &path:m_stars)if(accept(path))return true;return false;}
bool FileBookmarks::quickAccessEnabled()const{if(!m_includeDefaults)return false;const auto state=load();return state.valid&&state.quickAccess;}
bool FileBookmarks::setQuickAccessEnabled(bool enabled){
    if(!m_includeDefaults)return !enabled;
    auto state=load();if(!state.valid)return false;
    if(!enabled){if(!state.quickAccess)return true;state.quickAccess=false;return commit(state);}
    state.quickAccess=true;
    for(const auto &item:RuntimePaths::bookmarkLocations()){
        const auto native=item.toMap();const auto id=native.value("id").toString();
        if(id!="system-quick"&&native.value("parent")!="system-quick")continue;
        state.hidden.removeAll(id);bool exists=false;
        for(auto &entry:state.entries){auto row=entry.toMap();if(row.value("id")!=id)continue;
            row.insert("parent",native.value("parent"));entry=row;exists=true;break;
        }
        if(!exists)state.entries.append(native);
    }
    state.systemOrder=1;return commit(state);
}
bool FileBookmarks::setStarred(const QStringList &paths,bool starred){
    auto state=load();if(!state.valid||paths.isEmpty())return false;QStringList changed;
    for(const auto &path:paths){const auto id=normalized(path);if(id.isEmpty())return false;
        if(state.stars.contains(id)==starred)continue;
        if(starred)state.stars.insert(id);else state.stars.remove(id);changed.append(path);
    }
    if(state.stars.size()>4096)return false;if(changed.isEmpty())return true;
    if(!commit(state))return false;emit starsChanged(changed);return true;
}
FileBookmarks::State FileBookmarks::load()const{
    State state;bool readable=false;const auto value=RuntimePaths::userData(m_storageKey,&readable);
    if(!readable){state.valid=false;return state;}
    if(value.metaType()==QMetaType::fromType<QVariantList>()){
        QSet<QString> paths;
        for(const auto &item:value.toList()){
            auto row=item.toMap();const auto path=normalized(row.value("path").toString());
            if(path.isEmpty()||paths.contains(path))continue;paths.insert(path);
            row.insert("path",path);row.insert("kind","link");row.insert("parent","");
            row.insert("id","item-"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex()));
            if(row.value("name").toString().isEmpty())row.insert("name",QDir::toNativeSeparators(path));
            state.entries.append(row);
        }
    }else if(value.isValid()){
        const auto record=value.toMap();
        if(record.value("version").toInt()!=2){state.valid=false;return state;}
        state.entries=record.value("entries").toList();state.hidden=record.value("hidden").toStringList();state.systemOrder=record.value("systemOrder").toInt();
        state.quickAccess=record.value("quickAccessEnabled",!state.hidden.contains("system-quick")).toBool();
        const auto stars=record.value("stars").toStringList();if(stars.size()>4096){state.valid=false;return state;}
        for(const auto &path:stars){const auto id=normalized(path);if(id.isEmpty()||id.size()>4096){state.valid=false;return state;}state.stars.insert(id);}
    }
    if(state.entries.size()>2048||state.hidden.size()>2048){state.valid=false;return state;}
    QSet<QString> ids,groups;
    for(const auto &item:state.entries){
        const auto row=item.toMap();const auto id=row.value("id").toString(),name=row.value("name").toString(),kind=row.value("kind").toString();
        if(id.isEmpty()||id.size()>128||ids.contains(id)||name.trimmed().isEmpty()||name.size()>256){state.valid=false;return state;}ids.insert(id);
        if(kind=="group"){
            if(!row.value("parent").toString().isEmpty()){state.valid=false;return state;}groups.insert(id);
        }else if(kind!="link"||normalized(row.value("path").toString()).isEmpty()||row.value("path").toString().size()>4096){state.valid=false;return state;}
    }
    for(const auto &item:state.entries){const auto parent=item.toMap().value("parent").toString();if(!parent.isEmpty()&&!groups.contains(parent)){state.valid=false;return state;}}
    const auto defaults=m_includeDefaults?RuntimePaths::bookmarkLocations():QVariantList{};QSet<QString> active;
    for(const auto &item:defaults){const auto row=item.toMap();const auto id=row.value("id").toString();active.insert(id);
        if(id=="system-quick"||row.value("parent")=="system-quick")state.quickIds.insert(id);
    }
    for(int i=state.entries.size()-1;i>=0;--i){const auto row=state.entries[i].toMap();
        if(row.value("system").toBool()&&!active.contains(row.value("id").toString()))state.entries.removeAt(i);}
    for(const auto &item:defaults){
        const auto native=item.toMap();const auto id=native.value("id").toString(),parent=native.value("parent").toString();
        if(!state.quickAccess&&(id=="system-quick"||parent=="system-quick"))continue;
        const bool protectedRow=id=="system-computer"||parent=="system-computer";
        if(protectedRow){state.hidden.removeAll(id);state.hidden.removeAll("system-computer");}
        else if(state.hidden.contains(id)||(!parent.isEmpty()&&state.hidden.contains(parent)))continue;
        bool exists=false;for(auto &existing:state.entries){auto row=existing.toMap();if(row.value("id")!=id)continue;
            if(protectedRow){row.insert("protected",true);row.insert("parent",parent);}
            if(native.value("kind")=="link"&&!row.value("pathOverride").toBool())row.insert("path",native.value("path"));existing=row;exists=true;break;}
        if(!exists){auto row=native;if(protectedRow)row.insert("protected",true);state.entries.append(row);}
    }
    if(state.systemOrder<1){
        int computer=-1,quick=-1;for(int i=0;i<state.entries.size();++i){const auto id=state.entries[i].toMap().value("id").toString();if(id=="system-computer")computer=i;else if(id=="system-quick")quick=i;}
        if(computer>=0&&quick>=0&&quick<computer)state.entries.swapItemsAt(quick,computer);
        state.systemOrder=1;
    }
    if(state.systemOrder<2){
        QList<int> positions;QHash<QString,QVariant> quick;
        for(int i=0;i<state.entries.size();++i){const auto row=state.entries[i].toMap();
            if(row.value("system").toBool()&&row.value("parent")=="system-quick"){
                positions.append(i);quick.insert(row.value("id").toString(),state.entries[i]);
            }
        }
        int slot=0;
        for(const auto &item:defaults){const auto row=item.toMap();const auto id=row.value("id").toString();
            if(row.value("parent")=="system-quick"&&quick.contains(id))state.entries[positions[slot++]]=quick.value(id);
        }
        state.systemOrder=2;
    }
    return state;
}
QVariantList FileBookmarks::rows()const{
    const auto state=load();if(!state.valid)return {};QVariantList result;
    for(const auto &item:state.entries){auto row=item.toMap();if(!row.value("parent").toString().isEmpty())continue;
        if(!state.quickAccess&&state.quickIds.contains(row.value("id").toString()))continue;
        row.insert("depth",0);result.append(row);
        if(row.value("kind")!="group"||!row.value("expanded").toBool())continue;
        for(const auto &child:state.entries){auto nested=child.toMap();if(nested.value("parent")!=row.value("id"))continue;nested.insert("depth",1);result.append(nested);}
    }
    return result;
}
bool FileBookmarks::commit(const State &state){
    if(!state.valid||state.entries.size()>2048||state.hidden.size()>2048)return false;
    auto stars=state.stars.values();stars.sort();
    if(!RuntimePaths::setUserData(m_storageKey,QVariantMap{{"version",2},{"systemOrder",state.systemOrder},{"quickAccessEnabled",state.quickAccess},{"entries",state.entries},{"hidden",state.hidden},{"stars",stars}}))return false;
    m_stars=state.stars;m_starsRoot=RuntimePaths::userConfigDirectory();
    emit changed();return true;
}
bool FileBookmarks::add(const QList<Entry> &items){
    auto state=load();if(!state.valid)return false;bool changed=false;
    return upsert(state,items,nullptr,&changed)&&(!changed||commit(state));
}
bool FileBookmarks::upsert(State &state,const QList<Entry> &items,const QString *parent,bool *changed)const{
    const int previousCount=state.entries.size();
    QHash<QString,int> positions;
    for(int i=0;i<state.entries.size();++i){const auto row=state.entries[i].toMap();if(row.value("kind")=="link"&&!row.value("system").toBool())positions.insert(normalized(row.value("path").toString()),i);}
    for(auto entry:items){
        entry.path=normalized(entry.path);if(entry.path.isEmpty())return false;
        if(entry.name.isEmpty())entry.name=QDir::toNativeSeparators(entry.path);
        if(entry.name.size()>256||entry.path.size()>4096)return false;
        const int found=positions.value(entry.path,-1);
        if(found>=0){auto row=state.entries[found].toMap(),next=row;
            if(!row.value("alias").toBool())next.insert("name",entry.name);next.insert("folder",entry.folder);if(parent)next.insert("parent",*parent);
            if(next!=row){state.entries[found]=next;*changed=true;}
        }else {positions.insert(entry.path,state.entries.size());state.entries.append(QVariantMap{{"id",QUuid::createUuid().toString(QUuid::WithoutBraces)},{"kind","link"},{"parent",parent?*parent:QString()},{"path",entry.path},{"name",entry.name},{"folder",entry.folder}});*changed=true;}
    }
    if(state.entries.size()>previousCount)state.entries=state.entries.mid(previousCount)+state.entries.mid(0,previousCount);
    return state.entries.size()<=2048;
}
QVariantList FileBookmarks::userGroups()const{
    const auto state=load();QVariantList groups;if(!state.valid)return groups;
    for(const auto &item:state.entries){const auto row=item.toMap();if(row.value("kind")=="group"&&!row.value("system").toBool())groups.append(row);}
    return groups;
}
bool FileBookmarks::addToGroup(const QList<Entry> &items,const QString &requested){
    if(requested.isEmpty()&&m_defaultPlacement==DefaultPlacement::Ungrouped)return !items.isEmpty()&&add(items);
    if(items.isEmpty())return false;auto state=load();if(!state.valid)return false;QVariantList groups;
    for(const auto &item:state.entries){const auto row=item.toMap();if(row.value("kind")=="group"&&!row.value("system").toBool())groups.append(row);}
    QString group=requested;bool changed=false;
    if(group.isEmpty()){
        if(groups.size()>1)return false;
        if(groups.size()==1)group=groups.first().toMap().value("id").toString();
        else {group=QUuid::createUuid().toString(QUuid::WithoutBraces);state.entries.prepend(QVariantMap{{"id",group},{"kind","group"},{"name",QString::fromUtf16(u"\u6211\u7684\u6536\u85cf")},{"parent",""},{"expanded",true}});changed=true;}
    }else {bool valid=false;for(const auto &item:groups)if(item.toMap().value("id")==group)valid=true;if(!valid)return false;}
    return upsert(state,items,&group,&changed)&&(!changed||commit(state));
}
bool FileBookmarks::remove(const QString &path){
    auto state=load();if(!state.valid)return false;const auto identity=normalized(path);
    for(int i=0;i<state.entries.size();++i){const auto row=state.entries[i].toMap();
        if(row.value("id")!=path&&(row.value("system").toBool()||identity.isEmpty()||normalized(row.value("path").toString())!=identity))continue;
        if(row.value("protected").toBool())return false;
        const auto id=row.value("id").toString();if(row.value("system").toBool()&&!state.hidden.contains(id))state.hidden.append(id);
        if(id=="system-quick")state.quickAccess=false;
        state.entries.removeAt(i);
        // Match the upstream preset contract: removing a group keeps its links.
        for(auto &item:state.entries){auto child=item.toMap();if(child.value("parent")==id){child.insert("parent","");item=child;}}
        return commit(state);
    }
    return true;
}
bool FileBookmarks::replace(const QString &id,const Entry &entry){
    const auto path=normalized(entry.path);if(path.isEmpty()||path.size()>4096)return false;
    auto state=load();if(!state.valid)return false;
    for(auto &item:state.entries){auto row=item.toMap();if(row.value("id")!=id||row.value("kind")!="link")continue;
        row.insert("path",path);row.insert("folder",entry.folder);row.insert("pathOverride",true);
        if(!row.value("alias").toBool())row.insert("name",entry.name.isEmpty()?QDir::toNativeSeparators(path):entry.name);
        if(row.value("name").toString().size()>256)return false;
        if(row==item.toMap())return true;item=row;return commit(state);
    }return false;
}
bool FileBookmarks::addGroup(const QString &name){
    const auto label=name.trimmed();if(label.isEmpty()||label.size()>128)return false;
    auto state=load();if(!state.valid)return false;int groups=0;for(const auto &item:state.entries)if(item.toMap().value("kind")=="group")++groups;
    if(groups>=64)return false;
    state.entries.prepend(QVariantMap{{"id",QUuid::createUuid().toString(QUuid::WithoutBraces)},{"kind","group"},{"name",label},{"parent",""},{"expanded",true}});return commit(state);
}
bool FileBookmarks::renameGroup(const QString &id,const QString &name){
    const auto state=load();if(!state.valid)return false;
    for(const auto &item:state.entries){const auto row=item.toMap();if(row.value("id")==id&&row.value("kind")=="group")return setAlias(id,name);}
    return false;
}
bool FileBookmarks::setAlias(const QString &id,const QString &name){
    const auto label=name.trimmed();if(label.isEmpty()||label.size()>128)return false;
    auto state=load();if(!state.valid)return false;
    for(auto &item:state.entries){auto row=item.toMap();if(row.value("id")!=id)continue;if(row.value("name").toString()==label)return true;row.insert("name",label);row.insert("alias",true);item=row;return commit(state);}return false;
}
bool FileBookmarks::toggle(const QString &id){
    auto state=load();if(!state.valid)return false;
    for(auto &item:state.entries){auto row=item.toMap();if(row.value("id")!=id||row.value("kind")!="group")continue;row.insert("expanded",!row.value("expanded").toBool());item=row;return commit(state);}return false;
}
bool FileBookmarks::move(const QString &id,const QString &group,const QString &before){
    auto state=load();if(!state.valid||id==group||id==before)return false;int source=-1;bool valid=group.isEmpty();
    for(int i=0;i<state.entries.size();++i){const auto row=state.entries[i].toMap();if(row.value("id")==id)source=i;if(row.value("id")==group&&row.value("kind")=="group")valid=true;}
    if(source<0||!valid)return false;auto row=state.entries[source].toMap();if(row.value("kind")=="group"&&!group.isEmpty())return false;
    if(!before.isEmpty()){
        bool found=false;for(const auto &item:state.entries){const auto target=item.toMap();if(target.value("id")!=before)continue;
            if(target.value("parent").toString()!=group)return false;found=true;break;}
        if(!found)return false;
    }
    row.insert("parent",group);state.entries.removeAt(source);int destination=state.entries.size();
    for(int i=0;i<state.entries.size();++i)if(state.entries[i].toMap().value("id")==before){destination=i;break;}
    state.entries.insert(destination,row);return commit(state);
}
