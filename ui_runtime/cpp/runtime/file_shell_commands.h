#pragma once
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QImage>
#include <QStringList>
#include <memory>
#include <atomic>
#include <functional>
#include <utility>
class QWidget;

class FileShellCommands final:public QObject {
    Q_OBJECT
    friend class FileShellPipelineTests;
public:
    enum class PathRequestClass { Foreground, Interactive, Reconciliation, Speculative };
    using QueryBackend=std::function<QVariantMap(QVariantMap,const std::shared_ptr<std::atomic_bool> &,std::function<void(QVariantMap)>)>;
    static void setCatalogBackendForTesting(QueryBackend backend);
    static void setSubmenuBackendForTesting(QueryBackend backend);
    static void selectPaths(QVariantMap request,QObject *owner,std::function<void(QVariantMap)> complete);
    static void revokeWindowRegistration(long cookie);
    static void openSystemNamespace(const QString &,QObject *owner,std::function<void(bool)> complete={});
    static QString systemFileManagerLabel();
    static QVariantMap systemFileManagerCommand();
    static void openInSystemFileManager(const QString &,QObject *owner,std::function<void(bool)> complete);
    explicit FileShellCommands(QObject *parent=nullptr,QueryBackend backend={},QueryBackend associationBackend={});
    ~FileShellCommands()override;
    void setContext(QString directory,QStringList paths,QList<bool> folders={},bool speculative=false);
    bool ready()const{return m_ready;}
    bool failed()const{return m_failed;}
    QVariantList rows()const{return m_catalogRows;}
    static void fillMissingArtwork(QVariantMap &row,const QVariantMap &fallback);
    QVariantMap commandArtwork(const QString &id)const;
    QVariantList currentRows()const{return m_rows;}
    QVariantList choices(bool includeSpecial=false)const;
    QVariantList chosenRows()const;
    bool setChosen(const QString &id,bool chosen);
    bool setChosen(const QVariantMap &offeredChoice,bool chosen);
    bool isChosen(const QString &id)const;
    bool showOpenOnHover()const;
    bool setShowOpenOnHover(bool enabled);
    void refresh();
    bool catalogueLoading()const;
    bool catalogueReady()const;
    bool catalogueMetadataReady()const;
    bool catalogueFailed()const;
    void refreshCatalog();
    void whenContextReady(QObject *owner,std::function<void(bool)> complete,bool associationsOnly=false,bool rootOnly=false);
    bool associationsReady()const{return m_associationsReady;}
    bool rootReady()const{return m_rootReady||m_ready;}
    static QString commandId(const QString &verb,const QStringList &parents,const QString &title);
    static QString applicationCommandId(const QString &name);
    static bool builtIn(const QVariantMap &row);
    static bool validNativePath(const QString &path);
    static QVariantList knownContextRows(const QStringList &paths,const QList<bool> &folders={});
    static QVariantList menuRows(const QVariantList &rows);
    static QStringList menuOrder(const QStringList &visible);
    static bool saveMenuOrder(const QStringList &visible);
    static void invoke(const QVariantMap &context,const QString &id,quintptr owner,std::function<void(QVariantMap)> complete,const QVariantMap &staticSource={});
    static void showSystemProperties(const QStringList &paths,QWidget *owner,std::function<void(bool)> complete);
    static std::shared_ptr<std::atomic_bool> resolveSubmenu(const QVariantMap &context,const QStringList &group,QObject *owner,std::function<void(QVariantList)> complete,bool speculative=false);
    static std::shared_ptr<std::atomic_bool> resolveLocation(const QString &address,QObject *owner,std::function<void(QString)> complete);
    static std::shared_ptr<std::atomic_bool> resolveBrowserLocation(const QString &address,QObject *owner,std::function<void(QVariantMap)> complete);
    static std::shared_ptr<std::atomic_bool> inspectEntry(const QString &path,QObject *owner,std::function<void(QVariantMap)> complete,std::function<void()> retired={});
    static void revealOperation(const QString &operation,const QString &path,QObject *owner,std::function<void(QVariantMap)> complete);
    static std::shared_ptr<std::atomic_bool> shortcutProperties(const QString &path,const QVariantMap &change,QObject *owner,std::function<void(QVariantMap)> complete);
    static std::shared_ptr<std::atomic_bool> shareProperties(const QString &path,const QVariantMap &change,QObject *owner,std::function<void(QVariantMap)> complete);
    static std::shared_ptr<std::atomic_bool> readDirectory(const QString &path,QObject *owner,std::function<void(QVariantMap)> complete,PathRequestClass requestClass);
    static std::shared_ptr<std::atomic_bool> fingerprintDirectory(const QString &path,QObject *owner,std::function<void(QVariantMap)> complete);
    static void retainDirectoryFingerprintLane(QObject *owner);
    static void releaseDirectoryFingerprintLane(QObject *owner);
    static std::shared_ptr<std::atomic_bool> readDirectory(const QString &path,QObject *owner,std::function<void(QVariantMap)> complete){return readDirectory(path,owner,std::move(complete),PathRequestClass::Foreground);}
    static std::shared_ptr<std::atomic_bool> searchDirectory(const QString &path,const QVariantList &revision,const QStringList &starred,QObject *owner,std::function<void(QVariantMap)> complete,std::function<void(QVariantMap)> frame={});
    static std::shared_ptr<std::atomic_bool> readVolume(const QString &path,QObject *owner,std::function<void(QVariantMap)> complete);
    static void openDefault(const QString &path,QObject *owner,std::function<void(bool)> complete);
    static QVariantMap readArtworkInWorker(const QString &path,const QString &kind,int side,const std::shared_ptr<std::atomic_bool> &cancel);
    static QVariantMap readArtworkBatchInWorker(const QVariantList &items,const std::shared_ptr<std::atomic_bool> &cancel);
    static QVariantMap readArtworkCatalogInWorker(const std::shared_ptr<std::atomic_bool> &cancel);
    static constexpr int ArtworkTimeoutMs=5000;
    static QVariantMap readCreationTypesInWorker(const QString &templates,const std::shared_ptr<std::atomic_bool> &cancel);
    static QImage readThumbnailInWorker(const QString &path,int side,const std::shared_ptr<std::atomic_bool> &cancel,bool qtRaster=false,QSize *sourceSize=nullptr,const QRect &region={});
    static QList<QSize> readImageSizesInWorker(const QStringList &,const std::shared_ptr<std::atomic_bool> &cancel);
    static QSize readImageSizeInWorker(const QString &,const std::shared_ptr<std::atomic_bool> &cancel);
    static constexpr int ThumbnailBatchLimit=16;
    static constexpr int ThumbnailParallelLimit=8;
    struct ThumbnailRequest {QString path;int side;qint64 sourceBytes=0;};
    static constexpr int thumbnailDeadlineMs(qint64 largestSourceBytes){
      constexpr qint64 quantum=8*1024*1024;
      return int(qMin<qint64>(15000,5000+(qMax<qint64>(0,largestSourceBytes)+quantum-1)/quantum*1000));
    }
    static void readThumbnailsInWorker(const QList<ThumbnailRequest> &,
      const std::shared_ptr<std::atomic_bool> &cancel,std::function<void(int,QImage,bool)> receipt,int parallel=1);
    QVariantMap context()const{return m_context;}
signals:
    void changed();
private:
    static void publishCatalog(const QVariantList &rows);
    struct QuerySlot;
    std::shared_ptr<QuerySlot> m_querySlot,m_associationSlot,m_prewarmSlot;
    std::shared_ptr<std::atomic_int> m_fallbackPrewarmState;
    QueryBackend m_queryBackend,m_associationBackend;
    void publishChoices(const QVariantMap &saved,bool application);
    void query(bool speculative=false);
    QVariantMap m_context,m_saved,m_applicationSaved;
    QVariantList m_rows,m_catalogRows,m_knownRows;
    QString m_contextId,m_preferencesRoot;
    quint64 m_generation=0;
    bool m_ready=false,m_failed=false,m_inFlight=false,m_queued=false,m_queuedSpeculative=false,m_storageOkay=true,m_applicationStorageOkay=true,m_associationsReady=false,m_rootReady=false;
    std::shared_ptr<std::atomic_bool> m_cancel;
};
int runFileShellHost(int argc,char **argv);
