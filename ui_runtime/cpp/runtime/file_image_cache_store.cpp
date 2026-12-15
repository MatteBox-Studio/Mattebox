#include "file_image_cache_store.h"
#include "runtime_paths.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLockFile>
#include <QMutex>
#include <QMutexLocker>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <algorithm>

namespace {
using Domain=FileImageCacheStore::Domain;
struct Policy {QString root,relative,prefix;int slotCapacity,side; qint64 disk,index,record;};
Policy policy(Domain domain){
    if(domain==Domain::Icons)return {RuntimePaths::iconCacheDirectory(),"temp/icons","icon-",256,256,FileImageCacheStore::IconDiskLimit,256*1024,1024*1024};
    return {RuntimePaths::imageCacheDirectory(),"temp/images","image-",1024,1024,FileImageCacheStore::ImageDiskLimit,1024*1024,8*1024*1024};
}
QByteArray magic(const Policy &p,bool index){return QByteArray("CRF.Raster.")+(index?"Index.":"Value.")+p.prefix.toLatin1()+"v2";}
struct Record {QByteArray key,stamp;int side=0,slot=0;qint64 bytes=0;quint64 used=0;QVariantMap metadata;};
struct State {QMutex mutex;QString root;QByteArray envelope;QList<Record> records;quint64 epoch=0;bool loaded=false,valid=false;};
State &state(Domain domain){static State domains[2];return domains[domain==Domain::Icons?1:0];}
// The application QObject may already be retiring while its owned worker pool drains.
bool worker(){return !QThread::isMainThread();}
// All callers are workers. Brief cross-process transactions must not masquerade
// as missing cache entries or silently discard already decoded artwork.
bool lockCache(QLockFile &lock,bool writing=false){
    lock.setStaleLockTime(0);if(lock.tryLock(writing?1000:250))return true;
    if(lock.error()!=QLockFile::LockFailedError||!lock.removeStaleLockFile())return false;
    return lock.tryLock(writing?1000:250);
}
bool legacyReadCanLockImmediately(const Policy &p){
    QLockFile lock(QDir(p.root).filePath("cache.lock"));lock.setStaleLockTime(0);return lock.tryLock(0);
}

QString filename(const Policy &p,int slot){return p.prefix+QString("%1.bin").arg(slot,4,10,QChar('0'));}
bool safe(const Policy &p){
    const auto config=QDir(RuntimePaths::userConfigDirectory()).absolutePath();
    if(QDir(config).relativeFilePath(p.root)!=p.relative||QFileInfo(config).isSymLink())return false;
    QString path=config;for(const auto &part:p.relative.split('/')){path=QDir(path).filePath(part);if(QFileInfo(path).isSymLink())return false;}
    return true;
}
QByteArray readBytes(const QString &path,qint64 limit){QFile file(path);return !QFileInfo(path).isSymLink()&&file.open(QIODevice::ReadOnly)&&file.size()<=limit?file.readAll():QByteArray();}
bool writeBytes(const QString &path,const QByteArray &bytes){
    if(QFileInfo(path).isSymLink())return false;
    QSaveFile file(path);return file.open(QIODevice::WriteOnly)&&file.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)&&file.write(bytes)==bytes.size()&&file.commit();
}
QByteArray serialize(const Policy &p,const State &s){
    QByteArray plain;QDataStream stream(&plain,QIODevice::WriteOnly);stream.setVersion(QDataStream::Qt_6_0);
    stream<<magic(p,true)<<s.epoch<<quint32(s.records.size());
    for(const auto &row:s.records)stream<<row.key<<row.stamp<<row.side<<row.slot<<row.bytes<<row.used<<row.metadata;
    return plain;
}
void load(const Policy &p,State &s){
    if(s.root!=p.root){s.root=p.root;s.envelope.clear();s.records.clear();s.epoch=0;s.loaded=false;s.valid=false;}
    const auto envelope=readBytes(QDir(p.root).filePath("index.bin"),p.index);
    if(s.loaded&&s.envelope==envelope)return;
    s.loaded=true;s.valid=false;s.envelope=envelope;s.records.clear();s.epoch=0;
    auto plain=RuntimePaths::openTemporaryCache(envelope);QDataStream stream(plain);stream.setVersion(QDataStream::Qt_6_0);
    QByteArray tag;quint32 count=0;quint64 epoch=0;stream>>tag>>epoch>>count;
    if(tag!=magic(p,true)||count>quint32(p.slotCapacity))return;
    QList<Record> rows;QSet<int> slotCapacity;QSet<QByteArray> keys;qint64 total=envelope.size();
    for(quint32 i=0;i<count;++i){
        Record row;stream>>row.key>>row.stamp>>row.side>>row.slot>>row.bytes>>row.used>>row.metadata;
        if(stream.status()!=QDataStream::Ok||row.key.size()!=32||row.stamp.size()!=32||row.side<1||row.side>p.side||row.slot<1||row.slot>p.slotCapacity||slotCapacity.contains(row.slot)||keys.contains(row.key)||row.bytes<1||row.bytes>p.record)return;
        total+=row.bytes;if(total>p.disk)return;
        slotCapacity.insert(row.slot);keys.insert(row.key);rows.append(std::move(row));
    }
    if(stream.status()==QDataStream::Ok&&stream.atEnd()){s.records=std::move(rows);s.epoch=epoch;s.valid=true;}
}
bool flush(const Policy &p,State &s){
    const auto plain=serialize(p,s);if(plain.size()>p.index-1024)return false;
    const auto envelope=RuntimePaths::sealTemporaryCache(plain);
    qint64 total=envelope.size();for(const auto &row:s.records){if(row.bytes>p.disk-total)return false;total+=row.bytes;}
    if(envelope.isEmpty()||!safe(p)||!writeBytes(QDir(p.root).filePath("index.bin"),envelope))return false;
    s.envelope=envelope;return true;
}
QByteArray sealed(const Policy &p,const Record &row){return readBytes(QDir(p.root).filePath(filename(p,row.slot)),p.record);}
const QString &valueDigestKey(){static const QString key=QStringLiteral("_crfValueDigest");return key;}
bool boundValue(const Record &row,const QByteArray &envelope){
    const auto digest=row.metadata.value(valueDigestKey()).toByteArray();
    return digest.size()==32&&!envelope.isEmpty()&&QCryptographicHash::hash(envelope,QCryptographicHash::Sha256)==digest;
}
QByteArray encoded(const Policy &p,const Record &row,QByteArray bytes){
    if(row.metadata.contains(valueDigestKey())&&!boundValue(row,bytes))return {};
    auto plain=RuntimePaths::openTemporaryCache(bytes);QDataStream stream(plain);stream.setVersion(QDataStream::Qt_6_0);
    QByteArray tag,key,stamp,png;int side=0;stream>>tag>>key>>stamp>>side>>png;
    if(stream.status()!=QDataStream::Ok||!stream.atEnd()||tag!=magic(p,false)||key!=row.key||stamp!=row.stamp||side!=row.side||png.size()>p.record)return {};
    return png;
}
QByteArray encoded(const Policy &p,const Record &row){return encoded(p,row,sealed(p,row));}
FileImageCacheStore::Entry decode(const Policy &p,const Record &row,QByteArray png){
    if(png.isEmpty())return {};
    QBuffer input(&png);input.open(QIODevice::ReadOnly);QImageReader reader(&input,"PNG");const auto size=reader.size();
    if(!size.isValid()||size.width()>p.side||size.height()>p.side)return {};
    auto image=reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);if(image.isNull())return {};
    return {row.key,row.stamp,std::move(image),row.side,row.metadata,QFileInfo(QDir(p.root).filePath(filename(p,row.slot))).lastModified().toMSecsSinceEpoch()};
}
// QSaveFile atomically replaces both the authenticated index and each sealed
// value. The index-bound value digest prevents an old index from accepting a
// slot overwritten by a writer that has not committed its new index yet.
bool unchangedSnapshot(const Policy &p,const QByteArray &index,const Record &row){
    return readBytes(QDir(p.root).filePath("index.bin"),p.index)==index&&boundValue(row,sealed(p,row));
}
template<typename Update> void touchBoundSnapshot(const Policy &p,const State &snapshot,Update update){
    auto &shared=state(Domain::Icons);if(!shared.mutex.tryLock())return;
    if(RuntimePaths::iconCacheDirectory()==p.root){
        if(shared.root!=p.root||!shared.loaded||!shared.valid||shared.envelope!=snapshot.envelope){
            shared.root=p.root;shared.envelope=snapshot.envelope;shared.records=snapshot.records;
            shared.epoch=snapshot.epoch;shared.loaded=true;shared.valid=true;
        }
        update(shared);
    }
    shared.mutex.unlock();
}
void limitIconEntry(FileImageCacheStore::Entry &entry,int side){
    if(entry.image.isNull())return;
    if(entry.image.width()>side||entry.image.height()>side)entry.image=entry.image.scaled(side,side,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    entry.side=qMin(entry.side,side);
}
FileImageCacheStore::Entry readBoundSnapshot(const Policy &p,const QByteArray &key,const QByteArray &stamp,int requestedSide,bool *complete){
    *complete=false;if(!safe(p)||!QFileInfo(p.root).isDir())return {};
    State snapshot;load(p,snapshot);if(snapshot.envelope.isEmpty()){*complete=true;return {};}if(!snapshot.valid)return {};
    for(const auto &row:snapshot.records)if(row.key==key&&row.stamp==stamp&&row.side>=requestedSide){
        if(row.metadata.value(valueDigestKey()).toByteArray().size()!=32)return {};
        *complete=true;const auto envelope=sealed(p,row);if(!boundValue(row,envelope))return {};
        auto entry=decode(p,row,encoded(p,row,envelope));
        if(entry.image.isNull()||!unchangedSnapshot(p,snapshot.envelope,row))return {};
        touchBoundSnapshot(p,snapshot,[&](State &shared){for(auto &current:shared.records)if(current.key==row.key){current.used=++shared.epoch;break;}});
        limitIconEntry(entry,requestedSide);
        return entry;
    }
    *complete=readBytes(QDir(p.root).filePath("index.bin"),p.index)==snapshot.envelope;
    return {};
}
QList<FileImageCacheStore::Entry> preloadBoundSnapshot(const Policy &p,const QByteArray &stamp,qint64 rasterBudget,int warmSide,const std::function<void()> &beforeDecode,bool *complete){
    *complete=false;QList<FileImageCacheStore::Entry> result;if(!safe(p)||!QFileInfo(p.root).isDir())return result;
    State snapshot;load(p,snapshot);if(snapshot.envelope.isEmpty()){*complete=true;return result;}if(!snapshot.valid)return result;
    auto records=snapshot.records;auto &shared=state(Domain::Icons);
    if(shared.mutex.tryLock()){
        if(shared.root==p.root&&shared.loaded&&shared.valid&&shared.envelope==snapshot.envelope)records=shared.records;
        shared.mutex.unlock();
    }
    bool legacy=false;for(const auto &row:records)if(row.stamp==stamp&&row.metadata.value(valueDigestKey()).toByteArray().size()!=32){legacy=true;break;}
    if(legacy&&legacyReadCanLockImmediately(p))return result;
    std::sort(records.begin(),records.end(),[](const Record &a,const Record &b){return a.used>b.used;});
    for(const auto &row:records){
        if(row.stamp!=stamp)continue;if(rasterBudget<1024)break;
        if(row.metadata.value(valueDigestKey()).toByteArray().size()!=32)continue;
        const auto envelope=sealed(p,row);if(!boundValue(row,envelope))continue;
        if(beforeDecode)beforeDecode();
        auto entry=decode(p,row,encoded(p,row,envelope));if(entry.image.isNull())continue;
        if(!boundValue(row,sealed(p,row))){*complete=true;return {};}
        const int side=qMin(row.side,warmSide);
        if(entry.image.width()>side||entry.image.height()>side)entry.image=entry.image.scaled(side,side,Qt::KeepAspectRatio,Qt::SmoothTransformation);
        entry.side=side;const auto key=entry.metadata.value("cacheKey").toString();
        const qint64 cost=qMax<qint64>(1,(entry.image.sizeInBytes()+key.size()*2+128+1023)/1024)*1024;
        if(cost>rasterBudget)continue;rasterBudget-=cost;result.prepend(std::move(entry));
    }
    *complete=true;return readBytes(QDir(p.root).filePath("index.bin"),p.index)==snapshot.envelope?result:QList<FileImageCacheStore::Entry>{};
}
QList<FileImageCacheStore::Entry> readBoundIcons(const Policy &p,const QList<FileImageCacheStore::IconRead> &requests,const QByteArray &stamp,
                                                const std::shared_ptr<std::atomic_bool> &cancel,bool *complete){
    *complete=false;QList<FileImageCacheStore::Entry> result;result.resize(requests.size());
    if(!safe(p)||!QFileInfo(p.root).isDir())return result;
    State snapshot;load(p,snapshot);if(snapshot.envelope.isEmpty()){*complete=true;return result;}if(!snapshot.valid)return result;
    QHash<QByteArray,int> positions;positions.reserve(snapshot.records.size());
    for(int i=0;i<snapshot.records.size();++i)positions.insert(snapshot.records[i].key,i);
    bool legacy=false;
    for(const auto &request:requests){const auto at=positions.constFind(request.key);if(at==positions.cend())continue;
        const auto &row=snapshot.records[*at];if(row.stamp==stamp&&row.side>=request.side&&row.metadata.value(valueDigestKey()).toByteArray().size()!=32){legacy=true;break;}}
    if(legacy&&legacyReadCanLockImmediately(p))return result;
    for(int i=0;i<requests.size();++i){if(cancel&&cancel->load())return result;const auto at=positions.constFind(requests[i].key);if(at==positions.cend())continue;
        const auto &row=snapshot.records[*at];if(row.stamp!=stamp||row.side<requests[i].side)continue;
        const auto envelope=sealed(p,row);if(!boundValue(row,envelope))continue;
        auto entry=decode(p,row,encoded(p,row,envelope));if(entry.image.isNull()||!boundValue(row,sealed(p,row)))continue;
        limitIconEntry(entry,requests[i].side);
        result[i]=std::move(entry);
    }
    *complete=true;if(readBytes(QDir(p.root).filePath("index.bin"),p.index)!=snapshot.envelope){result.clear();result.resize(requests.size());return result;}
    touchBoundSnapshot(p,snapshot,[&](State &shared){for(int i=0;i<requests.size();++i)if(!result[i].image.isNull())
        for(auto &row:shared.records)if(row.key==requests[i].key){row.used=++shared.epoch;break;}});
    return result;
}
qint64 diskBytes(const QString &root){
    qint64 total=0;
    for(const auto &file:QDir(root).entryInfoList(QDir::Files|QDir::Hidden|QDir::NoDotAndDotDot))
        if(file.fileName()!="cache.lock")total+=file.size();
    return total;
}
void pruneOrphans(const Policy &p,const State &s){
    QSet<int> indexed;for(const auto &row:s.records)indexed.insert(row.slot);
    for(const auto &name:QDir(p.root).entryList({p.prefix+"????.bin"},QDir::Files|QDir::NoSymLinks)){
        const int slot=name.mid(p.prefix.size(),4).toInt();
        if(slot>=1&&slot<=p.slotCapacity&&filename(p,slot)==name&&!indexed.contains(slot))QFile::remove(QDir(p.root).filePath(name));
    }
}
}

QHash<QByteArray,FileImageCacheStore::IndexEntry> FileImageCacheStore::index(Domain domain){
    QHash<QByteArray,IndexEntry> result;if(!worker())return result;
    const auto p=policy(domain);auto &s=state(domain);QMutexLocker guard(&s.mutex);
    if(!safe(p)||!QFileInfo(p.root).isDir())return result;
    QLockFile lock(QDir(p.root).filePath("cache.lock"));if(!lockCache(lock))return result;load(p,s);
    for(const auto &row:s.records)result.insert(row.key,{row.stamp,row.side});return result;
}

FileImageCacheStore::Entry FileImageCacheStore::read(Domain domain,const QByteArray &key,const QByteArray &stamp,int requestedSide,const QByteArray &legacyStamp){
    if(!worker()||key.size()!=32||stamp.size()!=32)return {};
    const auto p=policy(domain);if(requestedSide<1||requestedSide>p.side)return {};
    if(domain==Domain::Icons){bool complete=false;auto entry=readBoundSnapshot(p,key,stamp,requestedSide,&complete);if(complete)return entry;}
    auto &s=state(domain);Record found;QByteArray envelope;bool contended=false;
    {QMutexLocker guard(&s.mutex);if(!safe(p)||!QFileInfo(p.root).isDir())return {};
      QLockFile lock(QDir(p.root).filePath("cache.lock"));if(!lockCache(lock))contended=true;else {load(p,s);
        for(auto &row:s.records)if(row.key==key&&(row.stamp==stamp||(domain==Domain::Images&&!legacyStamp.isEmpty()&&row.stamp==legacyStamp))&&row.side>=requestedSide){
          envelope=sealed(p,row);if(!envelope.isEmpty()){row.used=++s.epoch;found=row;}break;
        }}}
    if(contended){bool complete=false;return domain==Domain::Icons?readBoundSnapshot(p,key,stamp,requestedSide,&complete):FileImageCacheStore::Entry{};}
    auto entry=decode(p,found,encoded(p,found,std::move(envelope)));
    if(domain==Domain::Icons)limitIconEntry(entry,requestedSide);
    return entry;
}
QList<FileImageCacheStore::Entry> FileImageCacheStore::readIcons(const QList<IconRead> &requests,const QByteArray &stamp,const std::shared_ptr<std::atomic_bool> &cancel){
    QList<Entry> result;if(!worker()||requests.size()>64||stamp.size()!=32)return result;result.resize(requests.size());
    const auto p=policy(Domain::Icons);qint64 rasterBudget=0;
    for(const auto &item:requests){if(item.key.size()!=32||item.side<1||item.side>p.side)return {};
        rasterBudget+=qint64(item.side)*item.side*4;if(rasterBudget>IconBatchRasterLimit)return {};}
    bool complete=false;auto snapshot=readBoundIcons(p,requests,stamp,cancel,&complete);if(complete)return snapshot;
    // Legacy indexes have no digest binding, so read them under a single
    // bounded transaction. A failed lock must not cost 250 ms per item.
    auto &shared=state(Domain::Icons);QMutexLocker guard(&shared.mutex);
    if(!safe(p)||!QFileInfo(p.root).isDir())return result;
    QLockFile lock(QDir(p.root).filePath("cache.lock"));if(!lockCache(lock))return result;load(p,shared);
    QHash<QByteArray,int> positions;positions.reserve(shared.records.size());
    for(int i=0;i<shared.records.size();++i)positions.insert(shared.records[i].key,i);
    for(int i=0;i<requests.size();++i){if(cancel&&cancel->load())return {};const auto at=positions.constFind(requests[i].key);if(at==positions.cend())continue;
        auto &row=shared.records[*at];if(row.stamp!=stamp||row.side<requests[i].side)continue;
        auto entry=decode(p,row,encoded(p,row));if(entry.image.isNull())continue;
        row.used=++shared.epoch;limitIconEntry(entry,requests[i].side);result[i]=std::move(entry);
    }
    return result;
}
FileImageCacheStore::Entry FileImageCacheStore::readPresentation(const QByteArray &key,int requestedSide){
    if(!worker()||key.size()!=32)return {};
    const auto p=policy(Domain::Images);if(requestedSide<1||requestedSide>p.side)return {};
    auto &s=state(Domain::Images);Record found;QByteArray envelope;
    {QMutexLocker guard(&s.mutex);if(!safe(p)||!QFileInfo(p.root).isDir())return {};
      QLockFile lock(QDir(p.root).filePath("cache.lock"));if(!lockCache(lock))return {};load(p,s);
      for(auto &row:s.records)if(row.key==key&&row.side>=requestedSide){envelope=sealed(p,row);if(!envelope.isEmpty()){row.used=++s.epoch;found=row;}break;}}
    return decode(p,found,encoded(p,found,std::move(envelope)));
}
bool FileImageCacheStore::write(Domain domain,const QByteArray &key,const QByteArray &stamp,const QImage &image,int side,const QVariantMap &metadata){
    if(!worker()||key.size()!=32||stamp.size()!=32||image.isNull())return false;
    const auto p=policy(domain);if(side<1||side>p.side||image.width()>p.side||image.height()>p.side)return false;
    QByteArray metadataBytes;
    QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);if(!image.save(&buffer,"PNG")||png.size()>p.record-2048)return false;
    QByteArray plain;QDataStream output(&plain,QIODevice::WriteOnly);output.setVersion(QDataStream::Qt_6_0);output<<magic(p,false)<<key<<stamp<<side<<png;
    const auto sealed=RuntimePaths::sealTemporaryCache(plain);if(sealed.isEmpty())return false;
    auto indexedMetadata=metadata;if(domain==Domain::Icons)indexedMetadata.insert(valueDigestKey(),QCryptographicHash::hash(sealed,QCryptographicHash::Sha256));
    QDataStream metadataStream(&metadataBytes,QIODevice::WriteOnly);metadataStream<<indexedMetadata;if(metadataBytes.size()>64*1024)return false;
    auto &s=state(domain);QMutexLocker guard(&s.mutex);if(!safe(p)||!QDir().mkpath(p.root))return false;
    QLockFile lock(QDir(p.root).filePath("cache.lock"));if(!lockCache(lock,true))return false;load(p,s);pruneOrphans(p,s);
    // Quality is monotonic only within the same source generation. This must
    // be checked inside the cross-process transaction: a slower small decode
    // may finish after a different window has already persisted a larger one.
    // Authenticate compressed bytes without allocating another decoded raster.
    for(auto &row:s.records)if(row.key==key&&row.stamp==stamp&&row.side>side&&
        (domain!=Domain::Icons||row.metadata.value("contentStamp")==metadata.value("contentStamp"))&&!encoded(p,row).isEmpty()){
        row.used=++s.epoch;return true;
    }
    int slot=0;QSet<int> occupied;for(const auto &row:s.records){occupied.insert(row.slot);if(row.key==key)slot=row.slot;}
    if(!slot)for(int candidate=1;candidate<=p.slotCapacity;++candidate)if(!occupied.contains(candidate)){slot=candidate;break;}
    auto total=diskBytes(p.root);
    while(!s.records.isEmpty()&&(!slot||total+sealed.size()+p.index>p.disk||serialize(p,s).size()+metadataBytes.size()+512>p.index-1024)){
        const auto oldest=std::min_element(s.records.cbegin(),s.records.cend(),[](const Record &a,const Record &b){return a.used<b.used;});const auto row=*oldest;
        const auto path=QDir(p.root).filePath(filename(p,row.slot));const QFileInfo info(path);
        if(info.isSymLink()||(!QFile::remove(path)&&info.exists()))return false;
        total-=info.size();s.records.removeAt(int(oldest-s.records.cbegin()));if(!slot)slot=row.slot;
    }
    if(!slot||total+sealed.size()+p.index>p.disk||!safe(p)||!writeBytes(QDir(p.root).filePath(filename(p,slot)),sealed))return false;
    for(auto it=s.records.begin();it!=s.records.end();)if(it->slot==slot)it=s.records.erase(it);else ++it;
    s.records.append({key,stamp,side,slot,sealed.size(),++s.epoch,indexedMetadata});
    if(!flush(p,s)){s.loaded=false;s.envelope.clear();return false;}return true;
}
QList<FileImageCacheStore::Entry> FileImageCacheStore::preload(Domain domain,const QByteArray &stamp,qint64 rasterBudget,int warmSide,const std::function<void()> &beforeDecode,const std::function<void(const QList<Entry> &)> &beforeMigration){
    QList<Entry> result;if(!worker()||stamp.size()!=32||rasterBudget<=0)return result;
    const auto initialBudget=rasterBudget;
    const auto p=policy(domain);if(warmSide<1||warmSide>p.side)return result;
    if(domain==Domain::Icons){bool complete=false;auto entries=preloadBoundSnapshot(p,stamp,rasterBudget,warmSide,beforeDecode,&complete);if(complete)return entries;}
    auto &s=state(domain);QList<Record> records;QList<QPair<Record,QByteArray>> migrations;
    bool contended=false;
    {QMutexLocker guard(&s.mutex);if(!safe(p)||!QFileInfo(p.root).isDir())return result;
      QLockFile lock(QDir(p.root).filePath("cache.lock"));if(!lockCache(lock))contended=true;else {load(p,s);records=s.records;}}
    if(contended){bool complete=false;return domain==Domain::Icons?preloadBoundSnapshot(p,stamp,rasterBudget,warmSide,beforeDecode,&complete):result;}
    std::sort(records.begin(),records.end(),[](const Record &a,const Record &b){return a.used>b.used;});
    for(const auto &row:records){
        const int previewSide=qMin(row.side,warmSide);
        if(row.stamp!=stamp)continue;if(rasterBudget<1024)break;
        QByteArray envelope;Record current;bool blocked=false;
        {QMutexLocker guard(&s.mutex);if(!safe(p)||!QFileInfo(p.root).isDir())break;
          QLockFile lock(QDir(p.root).filePath("cache.lock"));if(!lockCache(lock))blocked=true;else {load(p,s);
            for(const auto &candidate:s.records)if(candidate.key==row.key&&candidate.stamp==row.stamp&&candidate.side==row.side&&candidate.slot==row.slot&&candidate.metadata==row.metadata){current=candidate;envelope=sealed(p,current);break;}}}
        if(blocked){bool complete=false;return domain==Domain::Icons?preloadBoundSnapshot(p,stamp,initialBudget,warmSide,beforeDecode,&complete):result;}
        if(envelope.isEmpty())continue;
        if(beforeDecode)beforeDecode();
        auto entry=decode(p,current,encoded(p,current,envelope));if(entry.image.isNull())continue;
        // A writer can replace or clear this slot while decoding. Validate the
        // exact sealed value as well as its index record before publishing it.
        bool unchanged=false;blocked=false;
        {QMutexLocker guard(&s.mutex);if(!safe(p)||!QFileInfo(p.root).isDir())break;
          QLockFile lock(QDir(p.root).filePath("cache.lock"));if(!lockCache(lock))blocked=true;else {load(p,s);
            for(const auto &candidate:s.records)if(candidate.key==current.key&&candidate.stamp==current.stamp&&candidate.side==current.side&&candidate.slot==current.slot&&candidate.metadata==current.metadata){unchanged=sealed(p,candidate)==envelope;break;}}}
        if(blocked){bool complete=false;return domain==Domain::Icons?preloadBoundSnapshot(p,stamp,initialBudget,warmSide,beforeDecode,&complete):result;}
        if(!unchanged)continue;
        if(domain==Domain::Icons&&!current.metadata.contains(valueDigestKey()))
            migrations.append({current,QCryptographicHash::hash(envelope,QCryptographicHash::Sha256)});
        if(entry.image.width()>previewSide||entry.image.height()>previewSide)entry.image=entry.image.scaled(previewSide,previewSide,Qt::KeepAspectRatio,Qt::SmoothTransformation);
        entry.side=previewSide;
        const auto key=entry.metadata.value("cacheKey").toString();
        const qint64 cost=domain==Domain::Icons?qMax<qint64>(1,(entry.image.sizeInBytes()+key.size()*2+128+1023)/1024)*1024:entry.image.sizeInBytes()+256;if(cost>rasterBudget)continue;rasterBudget-=cost;result.prepend(std::move(entry));
    }
    // Upgrade only records verified above, and revalidate both index metadata
    // and the sealed slot under the writer lock before committing one index.
    if(!migrations.isEmpty()){
        // All entries are authenticated and their index/slot pairs verified.
        // Deliver this immutable pixel snapshot before optional index upgrades.
        if(beforeMigration)beforeMigration(result);
        QMutexLocker guard(&s.mutex);QLockFile lock(QDir(p.root).filePath("cache.lock"));
        if(safe(p)&&lockCache(lock)){load(p,s);bool changed=false;
            for(const auto &migration:migrations)for(auto &candidate:s.records){const auto &old=migration.first;
                if(candidate.key!=old.key||candidate.stamp!=old.stamp||candidate.side!=old.side||candidate.slot!=old.slot||candidate.metadata!=old.metadata)continue;
                if(QCryptographicHash::hash(sealed(p,candidate),QCryptographicHash::Sha256)!=migration.second)break;
                candidate.metadata.insert(valueDigestKey(),migration.second);changed=true;break;}
            if(changed&&!flush(p,s)){s.loaded=false;s.valid=false;s.envelope.clear();}
        }
    }
    return result;
}
qint64 FileImageCacheStore::bytes(Domain domain){
    if(!worker())return -1;const auto p=policy(domain);
    return safe(p)&&QFileInfo(p.root).exists()?diskBytes(p.root):0;
}
bool FileImageCacheStore::clear(Domain domain){
    if(!worker())return false;const auto p=policy(domain);auto &s=state(domain);QMutexLocker guard(&s.mutex);
    if(!safe(p))return false;if(!QFileInfo(p.root).exists()){s.records.clear();s.loaded=false;s.epoch=0;s.envelope.clear();return true;}
    QLockFile lock(QDir(p.root).filePath("cache.lock"));if(!lockCache(lock,true))return false;
    for(const auto &info:QDir(p.root).entryInfoList(QDir::Files|QDir::Hidden|QDir::NoDotAndDotDot|QDir::NoSymLinks)){
        if(info.fileName()=="cache.lock")continue;
        if(!QFile::remove(info.filePath()))return false;
    }
    s.records.clear();s.loaded=false;s.epoch=0;s.envelope.clear();return true;
}
