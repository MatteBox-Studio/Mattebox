#pragma once
#include <QObject>
#include <QImage>
#include <QCache>
#include <QSet>
#include <QPointer>
#include <QVariantMap>
#include <atomic>
#include <memory>
#include <functional>
#include <QAbstractNativeEventFilter>
class QThreadPool;

// Shared, bounded association artwork. No shell extensions execute in the UI.
class SystemFileIcons final:public QObject,public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    static constexpr int ByteLimit=4*1024*1024;
    static SystemFileIcons *instance();
    static void retireApplicationResources();
    ~SystemFileIcons()override;
    QImage request(const QString &path,bool folder,int physicalSide,bool allowLoad=true,qint64 contentStamp=0,QObject *owner=nullptr);
    void setVisibleWanted(QObject *owner,const QVariantList &items);
    void invalidate();
    void whenCacheReady(QObject *owner,std::function<void()> ready);
    // False means no work was admitted; the caller may retry on a later demand.
    bool preparePresentation(const QVariantList &items,QObject *owner,std::function<bool()> valid,std::function<void()> ready,bool cacheOnly=false);
    bool preparePresentationItem(const QString &path,qint64 contentStamp,int physicalSide);
    bool cacheReady(){ensurePersistentCache();return m_diskReady&&!m_warming;}
    static QVariantMap artworkInHelper(const QString &path,const QString &kind,int side);
    static QVariantMap artworkBatchInHelper(const QVariantList &items);
    static QVariantMap folderCatalogInHelper();
    qint64 cachedBytes()const{return m_cache.totalCost()*1024LL;}
    int runningJobs()const{return m_pending.size()+m_untrackedArtwork+m_diskWrites+m_dirtyWrites.size();}
    quint64 submittedJobs()const{return m_submitted;}
    bool nativeEventFilter(const QByteArray &,void *,qintptr *)override;
signals:
    void changed();
private:
    friend class TileThumbnailsTests;
    friend class SystemFileIconsTests;
    void pumpWrites();
    void flushPendingWrites();
    void ensurePersistentCache();
    void persist(const QString &key,const QString &kind,const QImage &,int side);
    bool publishArtwork(const QString &key,const QString &kind,const QImage &image,int side,qint64 stamp,quint64 revision,const QByteArray &persistedStamp);
    explicit SystemFileIcons(QObject *parent=nullptr);
    void startAssociationMonitor();
    void shutdown();
    void requestFolderCatalog();
    struct ArtworkFlight {
        QString key;
        int side=0;
        qint64 stamp=0;
        bool cacheOnly=false;
        quint64 sequence=0;
        bool superseded=false;
        bool tracked=false;
        bool anonymous=false;
        std::atomic_bool canceled{false};
        QList<QPointer<QObject>> owners;
        QList<std::function<void()>> waiters;
    };
    std::shared_ptr<ArtworkFlight> artworkFlight(const QString &key,int side,qint64 stamp,bool cacheOnly)const;
    std::shared_ptr<ArtworkFlight> beginArtworkFlight(const QString &key,int side,qint64 stamp,bool cacheOnly);
    void finishArtworkFlight(const std::shared_ptr<ArtworkFlight> &flight);
    void attachOwner(const std::shared_ptr<ArtworkFlight> &flight,QObject *owner);
    QHash<QString,QString> m_specialFolders;
    bool m_catalogQueried=false;
    std::shared_ptr<std::atomic_bool> m_cancel=std::make_shared<std::atomic_bool>(false);
    struct Entry {QImage image;int side=0;quint64 revision=0;QByteArray persistedStamp;qint64 contentStamp=0;};
    QCache<QString,Entry> m_cache{ByteLimit/1024};
    QSet<QString> m_pending;
    QHash<QString,QList<std::shared_ptr<ArtworkFlight>>> m_artworkFlights;
    QSet<QObject *> m_visibleOwners;
    quint64 m_artworkSequence=0;
    int m_artworkFlightCount=0;
    int m_untrackedArtwork=0;
    quint64 m_revision=1,m_submitted=0;
    struct CacheWaiter {QPointer<QObject> owner;std::function<void()> ready;};
    QList<CacheWaiter> m_cacheWaiters;
    QString m_diskRoot;
    QByteArray m_diskStamp;
    bool m_warming=false,m_diskReady=false,m_diskInvalidated=false;
    int m_diskWrites=0;
    QHash<QString,int> m_dirtyWrites;
    std::shared_ptr<std::atomic_bool> m_writeCancel=std::make_shared<std::atomic_bool>(false);
    quint64 m_catalogLoaded=0;
    void *m_monitor=nullptr;
    quintptr m_monitorConnection=0;
    bool m_monitorStarted=false;
    bool m_shuttingDown=false;
    bool m_nativeFilterInstalled=false;
    QThreadPool *m_workers=nullptr;
    QThreadPool *m_cacheWorkers=nullptr;
};
