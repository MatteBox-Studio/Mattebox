#pragma once
#include <QAbstractItemModel>
#include <QHash>
#include <QVariantMap>
#include <memory>

// Model access is cache-only, including flags, paths and directory hints.
// A derived public filesystem owner supplies isolated directory receipts.
class FileDirectoryModel:public QAbstractItemModel {
    Q_OBJECT
public:
    explicit FileDirectoryModel(QObject *parent=nullptr);
    ~FileDirectoryModel()override;
    QModelIndex index(int,int,const QModelIndex &parent={})const override;
    QModelIndex index(const QString &,int column=0)const;
    QModelIndex parent(const QModelIndex &)const override;
    int rowCount(const QModelIndex &parent={})const override;
    int columnCount(const QModelIndex &parent={})const override{Q_UNUSED(parent);return 4;}
    bool hasChildren(const QModelIndex &parent={})const override;
    bool canFetchMore(const QModelIndex &)const override;
    void fetchMore(const QModelIndex &)override;
    QVariant data(const QModelIndex &,int role=Qt::DisplayRole)const override;
    Qt::ItemFlags flags(const QModelIndex &)const override;
    QString filePath(const QModelIndex &)const;
    QString fileName(const QModelIndex &)const;
    bool isDir(const QModelIndex &)const;
    qint64 size(const QModelIndex &)const;
    QVariantMap entryMetadata(const QModelIndex &)const;
    // Read-only hot paths reuse the node's implicitly shared fields, without
    // inserting derived admission state into a copy. No cache or retained owner
    // is added; snapshots detach on caller writes and survive node retirement.
    QVariantMap cachedEntryMetadata(const QModelIndex &)const;
    QVariant metadataValue(const QModelIndex &,const QString &key,const QVariant &fallback={})const;
    bool isListedRoot(const QModelIndex &)const;
    QModelIndex setRootPath(const QString &);
    QString rootPath()const{return m_rootPath;}
    bool directoryLoadedFromCache(const QString &)const;
    bool directoryPending(const QString &)const;
    QVariantMap directoryError(const QString &)const;
    QStringList loadedDirectoryPaths()const;
    void setReadOnly(bool value){m_readOnly=value;}
    bool isReadOnly()const{return m_readOnly;}
    static Qt::ItemFlags capabilities(bool valid,bool folder,bool hasParent,bool provisional,bool readOnly,int column);
    bool structuralChangeInProgress()const{return m_structuralChange;}
    bool cacheRetirementInProgress()const{return m_cacheRetirement;}
    quint64 mediaRevision()const{return m_mediaRevision;}
    void clearStagedMedia();
    bool stageMedia(const QModelIndex &,int flags,quint64 revision);
    bool commitStagedMedia(quint64 revision);
signals:
    void structuralChangeFinished();
    void directoryLoaded(const QString &path);
    void confirmedDirectoryContentChanged(const QString &path);
    void directoryReadFailed(const QString &path,const QVariantMap &failure);
protected:
    virtual void requestDirectory(const QString &)=0;
    virtual bool isRetainedAnchor(const QString &)const{return false;}
    void markDirectoryPending(const QString &,quint64 readGeneration=0);
    void clearDirectoryPending(const QString &);
    void discardProvisionalDirectory(const QString &,const QString &retainedPath={});
    bool applyDirectory(const QString &,const QVariantMap &);
    void clearDirectoryError(const QString &);
    bool renameCachedEntry(const QString &before,const QString &after,int mediaFlags=-1);
    void retainDirectories(const QStringList &paths);
    static QString directoryIdentity(QString);
private:
    struct Node;
    Node *node(const QModelIndex &)const;
    QModelIndex modelIndex(Node *,int column=0)const;
    Node *ensureDirectory(const QString &);
    Node *append(Node *,QString,QVariantMap);
    void erase(Node *);
    std::unique_ptr<Node> m_root;
    QHash<QString,std::shared_ptr<Node>> m_nodes;
    QString m_rootPath;
    bool m_readOnly=false;
    bool m_structuralChange=false;
    bool m_cacheRetirement=false;
    quint64 m_rootGeneration=0;
    quint64 m_mediaRevision=1;
};
