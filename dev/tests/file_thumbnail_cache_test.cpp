#include "runtime/file_thumbnail_cache.h"
#include "runtime/file_image_cache_store.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QColorSpace>
#include "runtime/runtime_paths.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QProcess>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QDateTime>
#include <QDir>
#include <QLockFile>
#include <QSemaphore>
#include <QSaveFile>
#include <atomic>
#include <cstdio>
#include <functional>

class FileThumbnailCacheTests final:public QObject {
    Q_OBJECT
    static void work(const std::function<void()> &task){QThreadPool pool;pool.start(task);pool.waitForDone();}
    static QString source(const QString &root,const QString &name){return QDir(root).filePath(name+".source");}
    static void put(const QString &root,const QString &name,QRgb color){
        QImage image(64,64,QImage::Format_ARGB32);image.fill(color);
        work([&]{FileThumbnailCache::persist(source(root,name),name,image,64);});
    }
    static QImage get(const QString &root,const QString &name){
        QImage image;work([&]{image=FileThumbnailCache::disk(source(root,name),name,64).image;});return image;
    }
    static void write(const QString &path,const QByteArray &bytes){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(bytes),bytes.size());}
    static void child(const QString &root,const QString &mode){
        QProcess process;auto environment=QProcessEnvironment::systemEnvironment();
        environment.insert("FRAME_CACHE_PROBE_ROOT",root);environment.insert("FRAME_CACHE_PROBE_MODE",mode);
        process.setProcessEnvironment(environment);process.start(QCoreApplication::applicationFilePath(),{"cacheProcessProbe","-o","-,txt"});
        QVERIFY(process.waitForFinished(30000));QVERIFY2(process.exitStatus()==QProcess::NormalExit&&process.exitCode()==0,process.readAllStandardOutput().constData());
    }
private slots:
    void singleIconReadRetainsOnlyRequestedPixels(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto key=QCryptographicHash::hash("single-large-artwork",QCryptographicHash::Sha256),stamp=QCryptographicHash::hash("single-generation",QCryptographicHash::Sha256);
        QImage image(256,128,QImage::Format_ARGB32_Premultiplied);
        for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)image.setPixelColor(x,y,QColor(x,y,97,(x+y)%256));
        bool saved=false;work([&]{saved=FileImageCacheStore::write(Domain::Icons,key,stamp,image,256,{{"cacheKey","single-large"}});});QVERIFY(saved);
        for(int side:{64,128,256}){
            Entry single;QList<Entry> batch;
            work([&]{single=FileImageCacheStore::read(Domain::Icons,key,stamp,side);batch=readIcons({{key,side}},stamp);});
            QCOMPARE(single.side,side);QCOMPARE(single.image,image.scaled(side,side,Qt::KeepAspectRatio,Qt::SmoothTransformation));
            QCOMPARE(batch.size(),1);QCOMPARE(single.image,batch.first().image);
        }
        Entry original;work([&]{original=FileImageCacheStore::read(Domain::Icons,key,stamp,256);});QCOMPARE(original.image,image);
        const QDir directory(RuntimePaths::iconCacheDirectory());QFile index(directory.filePath("index.bin"));QVERIFY(index.open(QIODevice::ReadOnly));
        const auto plain=RuntimePaths::openTemporaryCache(index.readAll());index.close();QDataStream input(plain);input.setVersion(QDataStream::Qt_6_0);
        QByteArray tag,storedKey,storedStamp;quint64 epoch=0,used=0;quint32 count=0;int storedSide=0,slot=0;qint64 bytes=0;QVariantMap metadata;
        input>>tag>>epoch>>count>>storedKey>>storedStamp>>storedSide>>slot>>bytes>>used>>metadata;
        QCOMPARE(input.status(),QDataStream::Ok);QCOMPARE(count,quint32(1));QVERIFY(input.atEnd());QVERIFY(metadata.remove("_crfValueDigest"));
        QByteArray legacy;QDataStream output(&legacy,QIODevice::WriteOnly);output.setVersion(QDataStream::Qt_6_0);
        output<<tag<<epoch<<count<<storedKey<<storedStamp<<storedSide<<slot<<bytes<<used<<metadata;
        QSaveFile replacement(directory.filePath("index.bin"));QVERIFY(replacement.open(QIODevice::WriteOnly));const auto sealed=RuntimePaths::sealTemporaryCache(legacy);
        QCOMPARE(replacement.write(sealed),qint64(sealed.size()));QVERIFY(replacement.commit());
        Entry legacyRead;work([&]{legacyRead=FileImageCacheStore::read(Domain::Icons,key,stamp,64);});
        QCOMPARE(legacyRead.side,64);QCOMPARE(legacyRead.image,image.scaled(64,64,Qt::KeepAspectRatio,Qt::SmoothTransformation));
        bool imageSaved=false;Entry preview;
        work([&]{imageSaved=FileImageCacheStore::write(Domain::Images,key,stamp,image,256);preview=FileImageCacheStore::read(Domain::Images,key,stamp,64);});
        QVERIFY(imageSaved);QCOMPARE(preview.side,256);QCOMPARE(preview.image,image);
    }
    void iconPreloadUsesRecentInProcessAccessOrderWithoutWaiting(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto first=QCryptographicHash::hash("recent-a",QCryptographicHash::Sha256),second=QCryptographicHash::hash("recent-b",QCryptographicHash::Sha256);
        const auto stamp=QCryptographicHash::hash("generation",QCryptographicHash::Sha256);
        QImage image(64,64,QImage::Format_ARGB32);image.fill(Qt::red);bool saved=false;QList<Entry> warmed;
        work([&]{saved=FileImageCacheStore::write(Domain::Icons,first,stamp,image,64,{{"cacheKey","a"}})
                &&FileImageCacheStore::write(Domain::Icons,second,stamp,image,64,{{"cacheKey","b"}});
            const auto touched=FileImageCacheStore::read(Domain::Icons,first,stamp,64);saved=saved&&!touched.image.isNull();
            warmed=preload(Domain::Icons,stamp,17*1024,64);});
        QVERIFY(saved);QCOMPARE(warmed.size(),1);QCOMPARE(warmed.first().key,first);
    }
    void authenticatedIconReadsKeepRecentEntriesDuringEviction(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto stamp=QCryptographicHash::hash("lru-generation",QCryptographicHash::Sha256);
        QList<QByteArray> keys;for(int i=0;i<32;++i)keys.append(QCryptographicHash::hash(QByteArray::number(i),QCryptographicHash::Sha256));
        QImage image(256,256,QImage::Format_ARGB32);quint32 random=17;
        for(int y=0;y<256;++y)for(int x=0;x<256;++x){random^=random<<13;random^=random>>17;random^=random<<5;image.setPixel(x,y,0xff000000|(random&0xffffff));}
        bool okay=true,evicted=false;QHash<QByteArray,IndexEntry> index;
        work([&]{
            for(int i=0;i<13&&okay;++i)okay=FileImageCacheStore::write(Domain::Icons,keys[i],stamp,image,256,{{"cacheKey",QString::number(i)}});
            index=FileImageCacheStore::index(Domain::Icons);okay=okay&&index.contains(keys[0])&&index.contains(keys[1])&&index.contains(keys[2]);
            const auto single=FileImageCacheStore::read(Domain::Icons,keys[0],stamp,64);const auto batch=readIcons({{keys[2],64}},stamp);
            okay=okay&&!single.image.isNull()&&batch.size()==1&&!batch.first().image.isNull();
            for(int i=13;i<keys.size()&&okay&&!evicted;++i){okay=FileImageCacheStore::write(Domain::Icons,keys[i],stamp,image,256,{{"cacheKey",QString::number(i)}});
                index=FileImageCacheStore::index(Domain::Icons);evicted=!index.contains(keys[1]);}
        });
        QVERIFY(okay);QVERIFY(evicted);QVERIFY(index.contains(keys[0]));QVERIFY(index.contains(keys[2]));
    }
    void iconBatchUsesRequestedRasterBudget(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto key=QCryptographicHash::hash("large-icon",QCryptographicHash::Sha256),stamp=QCryptographicHash::hash("generation",QCryptographicHash::Sha256);
        QImage image(256,256,QImage::Format_ARGB32);image.fill(Qt::cyan);bool saved=false;QList<Entry> rows,overflow;
        work([&]{saved=FileImageCacheStore::write(Domain::Icons,key,stamp,image,256,{{"cacheKey","large"}});
            rows=readIcons({{key,64}},stamp);QList<IconRead> many;for(int i=0;i<64;++i)many.append({key,256});overflow=readIcons(many,stamp);});
        QVERIFY(saved);QCOMPARE(rows.size(),1);QCOMPARE(rows.first().image.size(),QSize(64,64));
        QCOMPARE(rows.first().side,64);QCOMPARE(rows.first().image.pixelColor(0,0),QColor(Qt::cyan));QVERIFY(overflow.isEmpty());
    }
    void contendedIconReadUsesOnlyIndexBoundSealedRecords(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto first=QCryptographicHash::hash("bound-first",QCryptographicHash::Sha256);
        const auto second=QCryptographicHash::hash("bound-second",QCryptographicHash::Sha256);
        const auto stamp=QCryptographicHash::hash("bound-stamp",QCryptographicHash::Sha256);
        QImage red(64,64,QImage::Format_ARGB32);red.fill(Qt::red);
        QImage green(64,64,QImage::Format_ARGB32);green.fill(Qt::green);
        bool saved=false;work([&]{saved=FileImageCacheStore::write(Domain::Icons,first,stamp,red,64,{{"cacheKey","first"},{"contentStamp",1}})
            &&FileImageCacheStore::write(Domain::Icons,second,stamp,green,64,{{"cacheKey","second"},{"contentStamp",2}});});QVERIFY(saved);
        const QDir directory(RuntimePaths::iconCacheDirectory());
        QLockFile held(directory.filePath("cache.lock"));held.setStaleLockTime(0);QVERIFY(held.tryLock());
        Entry item;QList<Entry> warmed;
        work([&]{item=FileImageCacheStore::read(Domain::Icons,first,stamp,64);warmed=preload(Domain::Icons,stamp,1024*1024,64);});
        QCOMPARE(item.image.pixelColor(0,0),QColor(Qt::red));QCOMPARE(warmed.size(),2);
        QSemaphore writerStarted,readerDone;QThreadPool concurrent;concurrent.setMaxThreadCount(2);QList<Entry> batch;
        const auto third=QCryptographicHash::hash("bound-third",QCryptographicHash::Sha256);
        concurrent.start([&]{writerStarted.release();FileImageCacheStore::write(Domain::Icons,third,stamp,green,64,{{"cacheKey","third"}});});
        QVERIFY(writerStarted.tryAcquire(1,5000));
        concurrent.start([&]{batch=readIcons({{first,64},{second,64}},stamp);readerDone.release();});
        const bool independent=readerDone.tryAcquire(1,700);held.unlock();const bool finished=concurrent.waitForDone(5000);
        QVERIFY(independent);QVERIFY(finished);QCOMPARE(batch.size(),2);QCOMPARE(batch[0].image.pixelColor(0,0),QColor(Qt::red));QCOMPARE(batch[1].image.pixelColor(0,0),QColor(Qt::green));
        QVERIFY(held.tryLock());
        QFile originalFile(directory.filePath("icon-0001.bin"));QVERIFY(originalFile.open(QIODevice::ReadOnly));const auto original=originalFile.readAll();originalFile.close();
        QFile replacementFile(directory.filePath("icon-0002.bin"));QVERIFY(replacementFile.open(QIODevice::ReadOnly));const auto replacement=replacementFile.readAll();replacementFile.close();
        QSaveFile swap(directory.filePath("icon-0001.bin"));QVERIFY(swap.open(QIODevice::WriteOnly));QCOMPARE(swap.write(replacement),qint64(replacement.size()));QVERIFY(swap.commit());
        work([&]{item=FileImageCacheStore::read(Domain::Icons,first,stamp,64);warmed=preload(Domain::Icons,stamp,1024*1024,64);});
        QVERIFY(item.image.isNull());QVERIFY(!warmed.isEmpty());
        for(const auto &entry:warmed)QCOMPARE(entry.image.pixelColor(0,0),QColor(Qt::green));
        QSaveFile restore(directory.filePath("icon-0001.bin"));QVERIFY(restore.open(QIODevice::WriteOnly));QCOMPARE(restore.write(original),qint64(original.size()));QVERIFY(restore.commit());
        held.unlock();work([&]{item=FileImageCacheStore::read(Domain::Icons,first,stamp,64);});QCOMPARE(item.image.pixelColor(0,0),QColor(Qt::red));
    }
    void contendedPreloadRejectsASealedSlotReplacedDuringDecode(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto key=QCryptographicHash::hash("bound-race",QCryptographicHash::Sha256),stamp=QCryptographicHash::hash("generation",QCryptographicHash::Sha256);
        QImage image(64,64,QImage::Format_ARGB32);image.fill(Qt::blue);bool saved=false;
        work([&]{saved=FileImageCacheStore::write(Domain::Icons,key,stamp,image,64,{{"cacheKey","race"}});});QVERIFY(saved);
        const QDir directory(RuntimePaths::iconCacheDirectory());QLockFile held(directory.filePath("cache.lock"));held.setStaleLockTime(0);QVERIFY(held.tryLock());
        QSemaphore decoding,resume;QThreadPool pool;QList<Entry> loaded;
        pool.start([&]{loaded=preload(Domain::Icons,stamp,1024*1024,64,[&]{decoding.release();resume.acquire();});});
        const bool reached=decoding.tryAcquire(1,5000);
        bool replaced=false;if(reached){QSaveFile slot(directory.filePath("icon-0001.bin"));if(slot.open(QIODevice::WriteOnly))replaced=slot.write("replacement")==11&&slot.commit();}
        resume.release();const bool finished=pool.waitForDone(10000);held.unlock();
        QVERIFY(reached);QVERIFY(replaced);QVERIFY(finished);QVERIFY(loaded.isEmpty());
    }
    void legacyIconIndexRemainsReadableWithoutTrustingUnlockedMetadata(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto key=QCryptographicHash::hash("legacy-icon",QCryptographicHash::Sha256),stamp=QCryptographicHash::hash("generation",QCryptographicHash::Sha256);
        QImage image(64,64,QImage::Format_ARGB32);image.fill(Qt::yellow);bool saved=false;
        work([&]{saved=FileImageCacheStore::write(Domain::Icons,key,stamp,image,64,{{"cacheKey","legacy"},{"contentStamp",7}});});QVERIFY(saved);
        const QDir directory(RuntimePaths::iconCacheDirectory());QFile index(directory.filePath("index.bin"));QVERIFY(index.open(QIODevice::ReadOnly));
        auto plain=RuntimePaths::openTemporaryCache(index.readAll());index.close();QDataStream input(plain);input.setVersion(QDataStream::Qt_6_0);
        QByteArray tag,readKey,readStamp;quint64 epoch=0,used=0;quint32 count=0;int side=0,slot=0;qint64 bytes=0;QVariantMap metadata;
        input>>tag>>epoch>>count>>readKey>>readStamp>>side>>slot>>bytes>>used>>metadata;
        QCOMPARE(input.status(),QDataStream::Ok);QCOMPARE(count,quint32(1));QVERIFY(input.atEnd());
        QVERIFY(metadata.remove("_crfValueDigest"));QByteArray legacy;QDataStream output(&legacy,QIODevice::WriteOnly);output.setVersion(QDataStream::Qt_6_0);
        output<<tag<<epoch<<count<<readKey<<readStamp<<side<<slot<<bytes<<used<<metadata;
        const auto sealed=RuntimePaths::sealTemporaryCache(legacy);QVERIFY(!sealed.isEmpty());QSaveFile savedIndex(directory.filePath("index.bin"));
        QVERIFY(savedIndex.open(QIODevice::WriteOnly));QCOMPARE(savedIndex.write(sealed),qint64(sealed.size()));QVERIFY(savedIndex.commit());
        QLockFile held(directory.filePath("cache.lock"));held.setStaleLockTime(0);QVERIFY(held.tryLock());Entry item;QList<Entry> warmed,batch;
        work([&]{item=FileImageCacheStore::read(Domain::Icons,key,stamp,64);warmed=preload(Domain::Icons,stamp,1024*1024,64);batch=readIcons({{key,64}},stamp);});
        QVERIFY(item.image.isNull());QVERIFY(warmed.isEmpty());QCOMPARE(batch.size(),1);QVERIFY(batch.first().image.isNull());held.unlock();
        work([&]{item=FileImageCacheStore::read(Domain::Icons,key,stamp,64);batch=readIcons({{key,64}},stamp);});
        QCOMPARE(item.image.pixelColor(0,0),QColor(Qt::yellow));QCOMPARE(batch.first().image.pixelColor(0,0),QColor(Qt::yellow));
        QSemaphore published,allowMigration;QThreadPool migrationPool;QList<Entry> early;
        migrationPool.start([&]{warmed=preload(Domain::Icons,stamp,1024*1024,64,{},[&](const QList<Entry> &entries){early=entries;published.release();allowMigration.acquire();});});
        const bool publishedBeforeMigration=published.tryAcquire(1,5000);
        allowMigration.release();const bool migrated=migrationPool.waitForDone(10000);
        QVERIFY(publishedBeforeMigration);QVERIFY(migrated);QCOMPARE(early.size(),1);
        QCOMPARE(early.first().image.pixelColor(0,0),QColor(Qt::yellow));QCOMPARE(warmed.size(),1);
        QVERIFY(held.tryLock());work([&]{item=FileImageCacheStore::read(Domain::Icons,key,stamp,64);});
        QCOMPARE(item.image.pixelColor(0,0),QColor(Qt::yellow));held.unlock();
        // Replace the slot while an old-format record is being decoded: the
        // migration must not bind old metadata to the replacement value.
        QSaveFile legacyAgain(directory.filePath("index.bin"));QVERIFY(legacyAgain.open(QIODevice::WriteOnly));
        QCOMPARE(legacyAgain.write(sealed),qint64(sealed.size()));QVERIFY(legacyAgain.commit());
        QSemaphore decoding,resume,writerDone;QThreadPool pool;pool.setMaxThreadCount(2);bool replaced=false;QList<Entry> raced;
        pool.start([&]{raced=preload(Domain::Icons,stamp,1024*1024,64,[&]{decoding.release();resume.acquire();});});
        const bool reached=decoding.tryAcquire(1,5000);
        if(reached)pool.start([&]{QImage fresh(64,64,QImage::Format_ARGB32);fresh.fill(Qt::green);
            replaced=FileImageCacheStore::write(Domain::Icons,key,stamp,fresh,64,{{"cacheKey","legacy"},{"contentStamp",8}});writerDone.release();});
        const bool progressed=reached&&writerDone.tryAcquire(1,5000);resume.release();const bool finished=pool.waitForDone(10000);
        QVERIFY(reached);QVERIFY(progressed);QVERIFY(finished);QVERIFY(replaced);QVERIFY(raced.isEmpty());
        QVERIFY(held.tryLock());work([&]{item=FileImageCacheStore::read(Domain::Icons,key,stamp,64);});held.unlock();
        QCOMPARE(item.image.pixelColor(0,0),QColor(Qt::green));QCOMPARE(item.metadata.value("contentStamp").toInt(),8);
    }
    void mixedLegacyAndBoundIconsWarmTheAuthenticatedEntriesWhileLocked(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(root.isValid());QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto legacyKey=QCryptographicHash::hash("mixed-legacy",QCryptographicHash::Sha256),boundKey=QCryptographicHash::hash("mixed-bound",QCryptographicHash::Sha256);
        const auto stamp=QCryptographicHash::hash("generation",QCryptographicHash::Sha256);
        QImage red(64,64,QImage::Format_ARGB32);red.fill(Qt::red);QImage green(64,64,QImage::Format_ARGB32);green.fill(Qt::green);
        bool saved=false;work([&]{saved=FileImageCacheStore::write(Domain::Icons,legacyKey,stamp,red,64,{{"cacheKey","legacy"}})
            &&FileImageCacheStore::write(Domain::Icons,boundKey,stamp,green,64,{{"cacheKey","bound"}});});QVERIFY(saved);
        const QDir directory(RuntimePaths::iconCacheDirectory());QFile index(directory.filePath("index.bin"));QVERIFY(index.open(QIODevice::ReadOnly));
        const auto plain=RuntimePaths::openTemporaryCache(index.readAll());index.close();QDataStream input(plain);input.setVersion(QDataStream::Qt_6_0);
        QByteArray tag;quint64 epoch=0;quint32 count=0;input>>tag>>epoch>>count;QCOMPARE(count,quint32(2));
        struct IndexRow {QByteArray key,stamp;int side=0,slot=0;qint64 bytes=0;quint64 used=0;QVariantMap metadata;};
        QList<IndexRow> records;for(quint32 i=0;i<count;++i){IndexRow row;input>>row.key>>row.stamp>>row.side>>row.slot>>row.bytes>>row.used>>row.metadata;
            if(row.key==legacyKey)QVERIFY(row.metadata.remove("_crfValueDigest"));records.append(row);}
        QCOMPARE(input.status(),QDataStream::Ok);QVERIFY(input.atEnd());QByteArray adjusted;QDataStream output(&adjusted,QIODevice::WriteOnly);output.setVersion(QDataStream::Qt_6_0);
        output<<tag<<epoch<<count;for(const auto &row:records)output<<row.key<<row.stamp<<row.side<<row.slot<<row.bytes<<row.used<<row.metadata;
        const auto sealed=RuntimePaths::sealTemporaryCache(adjusted);QVERIFY(!sealed.isEmpty());QSaveFile rewritten(directory.filePath("index.bin"));
        QVERIFY(rewritten.open(QIODevice::WriteOnly));QCOMPARE(rewritten.write(sealed),qint64(sealed.size()));QVERIFY(rewritten.commit());
        QLockFile held(directory.filePath("cache.lock"));held.setStaleLockTime(0);QVERIFY(held.tryLock());QList<Entry> warmed,batch;
        work([&]{warmed=preload(Domain::Icons,stamp,1024*1024,64);batch=readIcons({{legacyKey,64},{boundKey,64}},stamp);});
        QCOMPARE(warmed.size(),1);QCOMPARE(warmed.first().key,boundKey);QCOMPARE(batch.size(),2);QVERIFY(batch[0].image.isNull());QCOMPARE(batch[1].image.pixelColor(0,0),QColor(Qt::green));
        held.unlock();work([&]{warmed=preload(Domain::Icons,stamp,1024*1024,64);batch=readIcons({{legacyKey,64},{boundKey,64}},stamp);});
        QCOMPARE(warmed.size(),2);QCOMPARE(batch[0].image.pixelColor(0,0),QColor(Qt::red));QCOMPARE(batch[1].image.pixelColor(0,0),QColor(Qt::green));
    }
    void preloadReleasesLocksDuringDecodeAndRejectsReplacedSlot(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto key=QCryptographicHash::hash("preload-race",QCryptographicHash::Sha256);
        const auto stamp=QCryptographicHash::hash("generation",QCryptographicHash::Sha256);
        QImage oldImage(64,64,QImage::Format_ARGB32);oldImage.fill(Qt::red);
        QImage newImage(64,64,QImage::Format_ARGB32);newImage.fill(Qt::green);
        bool initial=false;work([&]{initial=FileImageCacheStore::write(Domain::Icons,key,stamp,oldImage,64,{{"cacheKey","race"},{"contentStamp",1}});});QVERIFY(initial);
        QSemaphore decoding,resume,writerDone;QThreadPool pool;pool.setMaxThreadCount(2);
        QList<Entry> loaded;bool replaced=false;
        pool.start([&]{loaded=preload(Domain::Icons,stamp,1024*1024,64,[&]{decoding.release();resume.acquire();});});
        const bool reached=decoding.tryAcquire(1,5000);
        if(reached)pool.start([&]{replaced=FileImageCacheStore::write(Domain::Icons,key,stamp,newImage,64,{{"cacheKey","race"},{"contentStamp",2}});writerDone.release();});
        const bool progressed=reached&&writerDone.tryAcquire(1,5000);
        resume.release();const bool finished=pool.waitForDone(10000);
        QVERIFY(reached);QVERIFY(progressed);QVERIFY(finished);QVERIFY(replaced);QVERIFY(loaded.isEmpty());
        Entry current;work([&]{current=FileImageCacheStore::read(Domain::Icons,key,stamp,64);});
        QCOMPARE(current.image.pixelColor(0,0),QColor(Qt::green));
    }
    void passiveBudgetPreservesActualRecentAccessAcrossOwners(){
        using namespace FileThumbnailCache;clearMemory();setActiveMemoryBytes(2*1024*1024);
        for(int i=0;i<16;++i){QImage image(128,128,QImage::Format_ARGB32);image.fill(QColor(i,40,80));remember(QString::number(i),image,128);}
        const auto recent=memory("0").image.cacheKey();QVERIFY(recent);
        setActiveMemoryBytes(0);QVERIFY(memoryBytes()<=RetainedMemoryLimit);
        QCOMPARE(memory("0").image.cacheKey(),recent);QVERIFY(memory("1").image.isNull());
        clearMemory();setActiveMemoryBytes(0);
    }
    void identicalPixelsFromDifferentIdentitiesShareTheLruAllocation(){
        FileThumbnailCache::clearMemory();
        QImage first(256,256,QImage::Format_ARGB32_Premultiplied);first.fill(Qt::magenta);
        QImage second(256,256,QImage::Format_ARGB32_Premultiplied);second.fill(Qt::magenta);
        QVERIFY(first.constBits()!=second.constBits());
        FileThumbnailCache::remember("pixel-owner-a",first,256);
        FileThumbnailCache::remember("pixel-owner-b",second,256);
        const auto one=FileThumbnailCache::memory("pixel-owner-a").image;
        const auto two=FileThumbnailCache::memory("pixel-owner-b").image;
        QCOMPARE(one,two);QCOMPARE(one.constBits(),two.constBits());
        second.fill(Qt::cyan);FileThumbnailCache::remember("pixel-owner-c",second,256);
        QVERIFY(FileThumbnailCache::memory("pixel-owner-c").image.constBits()!=one.constBits());
        FileThumbnailCache::clearMemory();
    }
    void repeatedValidationRetainsTheExistingPixelOwner(){
        FileThumbnailCache::clearMemory();
        QImage first(128,128,QImage::Format_ARGB32_Premultiplied);first.fill(Qt::cyan);
        QImage repeated=first.copy();QVERIFY(first.constBits()!=repeated.constBits());
        const QByteArray stamp(32,'p');FileThumbnailCache::remember("same-owner",first,128,FileThumbnailCache::Validation::Presentation,stamp);
        const auto pixels=FileThumbnailCache::memory("same-owner").image.constBits();
        FileThumbnailCache::remember("same-owner",repeated,128,FileThumbnailCache::Validation::Verified,stamp);
        const auto retained=FileThumbnailCache::memory("same-owner");QCOMPARE(retained.image.constBits(),pixels);QCOMPARE(retained.validation,FileThumbnailCache::Validation::Verified);
        FileThumbnailCache::clearMemory();
    }
    void lateSmallPreviewCannotReplaceAnAlreadyPersistedLargerPreview(){
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto path=source(root.path(),"quality");write(path,"source");
        QImage large(256,128,QImage::Format_ARGB32);large.fill(Qt::green);
        QImage small(64,32,QImage::Format_ARGB32);small.fill(Qt::green);
        FileThumbnailCache::Entry restored;
        work([&]{FileThumbnailCache::persist(path,"quality",large,256);FileThumbnailCache::persist(path,"quality",small,64);restored=FileThumbnailCache::disk(path,"quality",256);});
        QCOMPARE(restored.image.size(),large.size());
        const auto record=QDir(RuntimePaths::imageCacheDirectory()).filePath("image-0001.bin");
        write(record,"corrupt");
        work([&]{FileThumbnailCache::persist(path,"quality",small,64);restored=FileThumbnailCache::disk(path,"quality",64);});
        QCOMPARE(restored.image.size(),small.size());
    }
    void unchangedLegacyProofUpgradesWithoutDecodingButRejectsLaterChanges(){
#ifndef Q_OS_WIN
        QSKIP("Windows native change-time proof migration");
#else
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));FileThumbnailCache::clearMemory();
        const auto path=source(root.path(),"legacy-proof");write(path,"original");const QFileInfo info(path);
        const auto key=FileThumbnailCache::identity(path,info.size(),info.lastModified().toMSecsSinceEpoch());
        const auto legacy=QCryptographicHash::hash(info.canonicalFilePath().toUtf8()+'\0'+QByteArray::number(info.size())+':'+QByteArray::number(info.lastModified().toMSecsSinceEpoch())+':'+QByteArray::number(info.metadataChangeTime().toMSecsSinceEpoch())+':'+QByteArray::number(info.birthTime().toMSecsSinceEpoch()),QCryptographicHash::Sha256);
        QImage image(64,64,QImage::Format_ARGB32);image.fill(Qt::green);QTest::qWait(25);bool saved=false;
        work([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Images,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),legacy,image,64);});QVERIFY(saved);
        FileThumbnailCache::Entry restored;work([&]{restored=FileThumbnailCache::disk(path,key,64);});QVERIFY(!restored.image.isNull());
        QCOMPARE(restored.image.pixelColor(0,0),QColor(Qt::green));QVERIFY(restored.sourceStamp!=legacy);
        QTest::qWait(25);write(path,"new-data");QFile edit(path);QVERIFY(edit.open(QIODevice::ReadWrite));QVERIFY(edit.setFileTime(info.lastModified(),QFileDevice::FileModificationTime));edit.close();
        QCOMPARE(QFileInfo(path).size(),info.size());work([&]{restored=FileThumbnailCache::disk(path,key,64);});QVERIFY(restored.image.isNull());
#endif
    }
    void briefCrossProcessLockContentionDoesNotDropCachedPixelsOrWrites(){
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto path=source(root.path(),"contention");write(path,"source");put(root.path(),"contention",qRgb(255,0,0));
        QLockFile held(QDir(RuntimePaths::imageCacheDirectory()).filePath("cache.lock"));held.setStaleLockTime(0);QVERIFY(held.tryLock());
        QThreadPool pool;std::atomic_bool started=false;QImage image;
        pool.start([&]{started=true;image=FileThumbnailCache::disk(path,"contention",64).image;});
        QTRY_VERIFY(started.load());QTest::qWait(25);held.unlock();QVERIFY(pool.waitForDone(5000));QVERIFY(!image.isNull());
        QVERIFY(held.tryLock());started=false;bool saved=false;
        const auto key=QCryptographicHash::hash("second",QCryptographicHash::Sha256),stamp=QCryptographicHash::hash("stamp",QCryptographicHash::Sha256);
        pool.start([&]{started=true;saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Images,key,stamp,image,64);});
        QTRY_VERIFY(started.load());QTest::qWait(25);held.unlock();QVERIFY(pool.waitForDone(5000));QVERIFY(saved);
    }
    void retainedPresentationReadsOnlyCacheAndKeepsSourceVerificationStrict(){
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));FileThumbnailCache::clearMemory();
        const auto path=source(root.path(),"retained");write(path,"original");const QFileInfo info(path);
        const auto key=FileThumbnailCache::identity(path,info.size(),info.lastModified().toMSecsSinceEpoch());
        QImage red(128,128,QImage::Format_ARGB32);red.fill(Qt::red);QByteArray proof;
        work([&]{proof=FileThumbnailCache::persist(path,key,red,128);});QCOMPARE(proof.size(),32);
        QVERIFY(QFile::remove(path));FileThumbnailCache::Entry retained,verified;
        work([&]{retained=FileThumbnailCache::presentationDisk(key,64);verified=FileThumbnailCache::disk(path,key,64);});
        QCOMPARE(retained.image.size(),QSize(64,64));QVERIFY(verified.image.isNull());
        QCOMPARE(retained.validation,FileThumbnailCache::Validation::Presentation);QCOMPARE(retained.sourceStamp,proof);
        FileThumbnailCache::remember(key,retained.image,64,retained.validation,retained.sourceStamp);
        FileThumbnailCache::revalidatePresentation(root.path());
        QCOMPARE(FileThumbnailCache::memory(key).validation,FileThumbnailCache::Validation::NeedsVerification);
        FileThumbnailCache::remember(key,{},64,FileThumbnailCache::Validation::Verified,{});
        const auto unavailable=FileThumbnailCache::memory(key);QCOMPARE(unavailable.validation,FileThumbnailCache::Validation::Presentation);QVERIFY(!unavailable.image.isNull());
        write(path,"new-data");QImage blue(32,32,QImage::Format_ARGB32);blue.fill(Qt::blue);QByteArray replacement;
        work([&]{replacement=FileThumbnailCache::persist(path,key,blue,32);});QVERIFY(replacement!=proof);
        FileThumbnailCache::remember(key,blue,32,FileThumbnailCache::Validation::Verified,replacement);
        QCOMPARE(FileThumbnailCache::memory(key).image.pixelColor(0,0),QColor(Qt::blue));QCOMPARE(FileThumbnailCache::memory(key).image.size(),QSize(32,32));
        FileThumbnailCache::clearMemory();
    }
    void presentationCandidatesShareReceiptPathsAndRejectStaleContent(){
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto path=source(root.path(),"candidate");write(path,"source");const QFileInfo info(path);
        const auto key=FileThumbnailCache::identity(path,info.size(),info.lastModified().toMSecsSinceEpoch());
        QImage image(64,32,QImage::Format_ARGB32);image.fill(Qt::yellow);
        work([&]{FileThumbnailCache::persist(path,key,image,64);});
        QVariantMap row{{"name",info.fileName()},{"folder",false},{"bytes",info.size()},{"modified",info.lastModified().toMSecsSinceEpoch()}};
        QVariantList ordinary,computer,stale;FileThumbnailCache::Entry fallback,strict;
        work([&]{
          ordinary=FileThumbnailCache::cachedEntries({row},root.path());
          auto explicitPath=row;explicitPath.insert("path",path);computer=FileThumbnailCache::cachedEntries({explicitPath},QString());
          auto changed=row;changed.insert("modified",row.value("modified").toLongLong()+1);stale=FileThumbnailCache::cachedEntries({changed},root.path());
          fallback=FileThumbnailCache::disk(path,key,256,true);strict=FileThumbnailCache::disk(path,key,256);
        });
        QCOMPARE(ordinary.size(),1);QCOMPARE(ordinary.first().toMap().value("path").toString(),path);
        QCOMPARE(computer,ordinary);QVERIFY(stale.isEmpty());QCOMPARE(ordinary.first().toMap().value("cacheSide").toInt(),64);QCOMPARE(ordinary.first().toMap().value("cacheStamp").toByteArray().size(),32);
        QCOMPARE(fallback.image.size(),image.size());QCOMPARE(fallback.attemptedSide,64);QVERIFY(strict.image.isNull());
    }
    void presentationReuseRequiresSameVersionAndNoBetterDiskRaster(){
        using namespace FileThumbnailCache;QImage pixels(64,64,QImage::Format_ARGB32);pixels.fill(Qt::red);const QByteArray stamp(32,'a');
        Entry cached{pixels,128,Validation::Verified,stamp,{}};
        QVERIFY(canReuseForPresentation(cached,512,128,stamp,ReadPolicy::VerifiedSource));
        QVERIFY(!canReuseForPresentation(cached,512,256,stamp,ReadPolicy::VerifiedSource));
        QVERIFY(!canReuseForPresentation(cached,512,128,QByteArray(32,'b'),ReadPolicy::VerifiedSource));
        QVERIFY(!canReuseForPresentation(cached,512,0,{},ReadPolicy::VerifiedSource));
        cached.validation=Validation::NeedsVerification;
        QVERIFY(!canReuseForPresentation(cached,512,128,stamp,ReadPolicy::VerifiedSource));
        QVERIFY(canReuseForPresentation(cached,512,128,stamp,ReadPolicy::RetainedPresentation));
        cached.image={};QVERIFY(!canReuseForPresentation(cached,512,128,stamp,ReadPolicy::RetainedPresentation));
    }
    void smallDemandDoesNotAdmitThePreviousLargeZoomToMemory(){
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto path=source(root.path(),"zoom");write(path,"source");
        QImage raster(1024,512,QImage::Format_ARGB32);raster.fill(Qt::cyan);
        work([&]{FileThumbnailCache::persist(path,"zoom",raster,1024);});
        FileThumbnailCache::Entry small,large;
        work([&]{small=FileThumbnailCache::disk(path,"zoom",64);large=FileThumbnailCache::disk(path,"zoom",1024);});
        QCOMPARE(small.image.size(),QSize(64,32));QCOMPARE(small.attemptedSide,64);
        QVERIFY(small.image.sizeInBytes()<=64*32*4);
        QCOMPARE(small.image.pixelColor(0,0),QColor(Qt::cyan));
        QCOMPARE(large.image.size(),raster.size());QCOMPARE(large.attemptedSide,1024);
        auto expected=raster.convertToFormat(QImage::Format_ARGB32_Premultiplied);expected.setColorSpace(QColorSpace::SRgb);
        QCOMPARE(large.image,expected);
    }
    void iconPreloadChargesTheSameRoundedBudgetAsItsMemoryOwner(){
        using namespace FileImageCacheStore;QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto stamp=QCryptographicHash::hash("budget",QCryptographicHash::Sha256);QImage image(64,64,QImage::Format_ARGB32);image.fill(Qt::green);
        QList<Entry> entries;work([&]{for(int i=0;i<256;++i){const auto key=QString(100,'K')+QString::number(i);
          QVERIFY(FileImageCacheStore::write(Domain::Icons,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),stamp,image,64,{{"cacheKey",key}}));}
          entries=FileImageCacheStore::preload(Domain::Icons,stamp,IconDiskLimit);
        });
        QVERIFY(!entries.isEmpty());qint64 cost=0;
        for(const auto &entry:entries){const auto key=entry.metadata.value("cacheKey").toString();cost+=qMax<qint64>(1,(entry.image.sizeInBytes()+key.size()*2+128+1023)/1024)*1024;}
        QVERIFY(cost<=IconDiskLimit);QVERIFY(cost>IconDiskLimit-32*1024);
    }
    void iconMetadataChangeCanReplaceAnOlderLargerRecord(){
        using namespace FileImageCacheStore;QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto key=QCryptographicHash::hash("icon",QCryptographicHash::Sha256),stamp=QCryptographicHash::hash("theme",QCryptographicHash::Sha256);
        QImage oldImage(128,128,QImage::Format_ARGB32);oldImage.fill(Qt::red);QImage newImage(64,64,QImage::Format_ARGB32);newImage.fill(Qt::green);
        Entry restored;work([&]{QVERIFY(FileImageCacheStore::write(Domain::Icons,key,stamp,oldImage,128,{{"cacheKey","icon"},{"contentStamp",qint64(1)}}));
            QVERIFY(FileImageCacheStore::write(Domain::Icons,key,stamp,newImage,64,{{"cacheKey","icon"},{"contentStamp",qint64(2)}}));restored=FileImageCacheStore::read(Domain::Icons,key,stamp,64);});
        QCOMPARE(restored.image.size(),newImage.size());QCOMPARE(restored.image.pixelColor(0,0),QColor(Qt::green));QCOMPARE(restored.metadata.value("contentStamp").toLongLong(),qint64(2));
    }
    void cacheMaintenanceMeasuresAndClearsEachDomainIndependently(){
        using namespace FileImageCacheStore;QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto stamp=QCryptographicHash::hash("maintenance",QCryptographicHash::Sha256);QImage image(64,64,QImage::Format_ARGB32);image.fill(Qt::green);
        bool imageSaved=false,iconSaved=false;work([&]{
          imageSaved=FileImageCacheStore::write(Domain::Images,QCryptographicHash::hash("image",QCryptographicHash::Sha256),stamp,image,64);
          iconSaved=FileImageCacheStore::write(Domain::Icons,QCryptographicHash::hash("icon",QCryptographicHash::Sha256),stamp,image,64,{{"cacheKey","icon"}});
        });QVERIFY(imageSaved);QVERIFY(iconSaved);qint64 imageBytes=-1,iconBytes=-1;bool cleared=false;
        work([&]{imageBytes=bytes(Domain::Images);iconBytes=bytes(Domain::Icons);cleared=clear(Domain::Images);});
        QVERIFY(imageBytes>0);QVERIFY(iconBytes>0);QVERIFY(cleared);qint64 remainingImages=-1,remainingIcons=-1;
        work([&]{remainingImages=bytes(Domain::Images);remainingIcons=bytes(Domain::Icons);});
        QCOMPARE(remainingImages,qint64(0));QCOMPARE(remainingIcons,iconBytes);
    }
    void iconEvictionCannotConsumeThePictureCacheQuota(){
        using namespace FileImageCacheStore;
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        write(source(root.path(),"red"),"source");put(root.path(),"red",qRgb(255,0,0));
        const auto stamp=QCryptographicHash::hash("stamp",QCryptographicHash::Sha256);
        QImage raster(256,256,QImage::Format_ARGB32);quint32 random=17;
        for(int y=0;y<256;++y)for(int x=0;x<256;++x){random^=random<<13;random^=random>>17;random^=random<<5;raster.setPixel(x,y,0xff000000|(random&0xffffff));}
        int successes=0;work([&]{for(int i=0;i<32;++i){const auto key=QCryptographicHash::hash(QByteArray::number(i),QCryptographicHash::Sha256);if(FileImageCacheStore::write(Domain::Icons,key,stamp,raster,256,{{"cacheKey","private-test-association"}}))++successes;}});
        QCOMPARE(successes,32);QCOMPARE(get(root.path(),"red").pixelColor(0,0),QColor(Qt::red));
        QVERIFY(RuntimePaths::iconCacheDirectory()!=RuntimePaths::imageCacheDirectory());
        qint64 bytes=0;const auto files=QDir(RuntimePaths::iconCacheDirectory()).entryInfoList(QDir::Files);
        for(const auto &file:files){bytes+=file.size();QVERIFY(file.fileName().size()<=13);QFile payload(file.filePath());QVERIFY(payload.open(QIODevice::ReadOnly));QVERIFY(!payload.readAll().contains("private-test-association"));}
        QVERIFY(bytes<=IconDiskLimit);QVERIFY(files.size()<33);QVERIFY(files.size()>2);
    }
    void cacheProcessProbe(){
        const auto root=qEnvironmentVariable("FRAME_CACHE_PROBE_ROOT");if(root.isEmpty())QSKIP("Owned subprocess fixture only");
        QVERIFY(RuntimePaths::initialize(root,false));
        if(qEnvironmentVariable("FRAME_CACHE_PROBE_MODE")=="hold-lock"){
            QLockFile lock(QDir(RuntimePaths::iconCacheDirectory()).filePath("cache.lock"));lock.setStaleLockTime(0);QVERIFY(lock.tryLock());
            std::puts("cache-lock-ready");std::fflush(stdout);QThread::msleep(30000);return;
        }
        if(qEnvironmentVariable("FRAME_CACHE_PROBE_MODE")=="write")put(root,"blue",qRgb(0,0,255));
        else {QCOMPARE(get(root,"red").pixelColor(0,0),QColor(Qt::red));QCOMPARE(get(root,"blue").pixelColor(0,0),QColor(Qt::blue));QCOMPARE(get(root,"green").pixelColor(0,0),QColor(Qt::green));}
    }
    void deadProcessIconCacheLockIsRecovered(){
        using namespace FileImageCacheStore;QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto key=QCryptographicHash::hash("dead-lock",QCryptographicHash::Sha256),stamp=QCryptographicHash::hash("stamp",QCryptographicHash::Sha256);QImage image(64,64,QImage::Format_ARGB32);image.fill(Qt::magenta);
        bool saved=false;work([&]{saved=FileImageCacheStore::write(Domain::Icons,key,stamp,image,64,{{"cacheKey","dead-lock"}});});QVERIFY(saved);
        QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_CACHE_PROBE_ROOT",root.path());environment.insert("FRAME_CACHE_PROBE_MODE","hold-lock");child.setProcessEnvironment(environment);child.start(QCoreApplication::applicationFilePath(),{"cacheProcessProbe","-o","-,txt"});QVERIFY(child.waitForStarted(5000));
        QByteArray output;QElapsedTimer deadline;deadline.start();
        while(!output.contains("cache-lock-ready")&&child.state()!=QProcess::NotRunning&&deadline.elapsed()<5000){child.waitForReadyRead(int(qMax(qint64(1),5000-deadline.elapsed())));output+=child.readAllStandardOutput();}
        output+=child.readAllStandardOutput();QVERIFY2(output.contains("cache-lock-ready"),output.constData());child.kill();QVERIFY(child.waitForFinished(5000));
        Entry restored;work([&]{restored=FileImageCacheStore::read(Domain::Icons,key,stamp,64);});QCOMPARE(restored.image.pixelColor(0,0),QColor(Qt::magenta));
    }
    void committedSlotsSurviveAnotherWriterAndProcessRestart(){
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        for(const auto &name:{"red","blue","green"})write(source(root.path(),name),name);
        put(root.path(),"red",qRgb(255,0,0));child(root.path(),"write");
        QCOMPARE(get(root.path(),"blue").pixelColor(0,0),QColor(Qt::blue));
        put(root.path(),"green",qRgb(0,255,0));child(root.path(),"read");
        const auto directory=RuntimePaths::imageCacheDirectory();const auto files=QDir(directory).entryList({"*.bin"},QDir::Files);
        QCOMPARE(files.size(),4);for(const auto &name:files){QVERIFY(name.size()<=14);QFile file(QDir(directory).filePath(name));QVERIFY(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();QVERIFY(!bytes.contains("CRF.Image"));QVERIFY(!bytes.contains(QByteArray::fromHex("89504e470d0a1a0a")));}
        write(source(root.path(),"red"),"changed-source");QVERIFY(get(root.path(),"red").isNull());
    }
    void corruptIndexRecoversWithoutLeakingOrphanedSlots(){
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));write(source(root.path(),"red"),"source");
        put(root.path(),"red",qRgb(255,0,0));const auto directory=RuntimePaths::imageCacheDirectory();
        write(QDir(directory).filePath("index.bin"),"corrupt");write(QDir(directory).filePath("image-0999.bin"),QByteArray(1024,'x'));
        QVERIFY(get(root.path(),"red").isNull());put(root.path(),"red",qRgb(255,0,0));
        QCOMPARE(get(root.path(),"red").pixelColor(0,0),QColor(Qt::red));QVERIFY(!QFileInfo::exists(QDir(directory).filePath("image-0999.bin")));
        QCOMPARE(QDir(directory).entryList({"image-????.bin"},QDir::Files).size(),1);
    }
};
QTEST_GUILESS_MAIN(FileThumbnailCacheTests)
#include "file_thumbnail_cache_test.moc"
