#pragma once
#include <QAbstractProxyModel>
#include <QPersistentModelIndex>
#include <QSet>
#include <QHash>
#include <QPointer>
#include <memory>
#include <atomic>
#include <vector>
#include <functional>
class LocalFiles;
class FileViewFilter;
class DirectoryMonitor;

// Starred rows project cached native identities; recursive filters admit only matches.
// A starred descendant has its own root occurrence and may also occur under an
// expanded starred folder. Children are materialized only on native fetch demand.
class FileStarResults final:public QAbstractProxyModel,public std::enable_shared_from_this<FileStarResults> {
public:
    static QVariantMap scanInHelper(const QVariantMap &request,std::function<bool(QVariantMap)> frame={});
    static std::shared_ptr<FileStarResults> sharedQuery(const QString &scope,const QVariantList &revision,FileViewFilter *);
    QModelIndex nativeIndex(const QString &path,int column=0)const;
    bool complete()const{return m_complete;}
    void releaseIdleRetention();
    void refresh(){updateCandidates();}
    void refresh(QObject *owner,std::function<void(QVariantMap)> complete);
    FileStarResults(LocalFiles *,const QString &scope,QObject *parent=nullptr,FileViewFilter *filter=nullptr);
    ~FileStarResults()override;
    QModelIndex mapToSource(const QModelIndex &)const override;
    QModelIndex mapFromSource(const QModelIndex &)const override;
    QModelIndex index(int,int,const QModelIndex &parent={})const override;
    QModelIndex parent(const QModelIndex &)const override;
    int rowCount(const QModelIndex &parent={})const override;
    int columnCount(const QModelIndex &parent={})const override;
    QVariant data(const QModelIndex &,int role=Qt::DisplayRole)const override;
    Qt::ItemFlags flags(const QModelIndex &)const override;
    bool setData(const QModelIndex &,const QVariant &,int role=Qt::EditRole)override;
    QStringList mimeTypes()const override;
    QMimeData *mimeData(const QModelIndexList &)const override;
    bool canDropMimeData(const QMimeData *,Qt::DropAction,int,int,const QModelIndex &)const override;
    bool dropMimeData(const QMimeData *,Qt::DropAction,int,int,const QModelIndex &)override;
    Qt::DropActions supportedDropActions()const override;
    bool hasChildren(const QModelIndex &parent={})const override;
    bool canFetchMore(const QModelIndex &)const override;
    void fetchMore(const QModelIndex &)override;
    QSet<QString> retainedDirectories()const{return m_parents;}
    QString scope()const{return m_scope;}
    bool flatResults()const{return m_flat;}
    void setFilterRevision(const QVariantList &revision);
private:
    struct Node {QPersistentModelIndex source;Node *parent=nullptr;int row=0;bool materialized=false;std::vector<std::unique_ptr<Node>> children;};
    Node *node(const QModelIndex &)const;
    QModelIndex modelIndex(Node *,int column=0)const;
    void updateCandidates();
    void pump();
    void queuePump();
    void pumpFilter();
    void publishMatches();
    void retainCompletedQuery();
    void completeRefresh(const QVariantMap &receipt);
    qsizetype retainedCost()const;
    void requestSearchDirectory(const QString &);
    void synchronize(Node *);
    void synchronizeAll(Node *);
    Node *find(Node *,const QModelIndex &)const;
    LocalFiles *m_local;
    bool m_flat=false;
    bool m_complete=false;
    bool m_incremental=false;
    bool m_idleRetentionAllowed=true;
    std::shared_ptr<LocalFiles> m_sharedSource;
    std::shared_ptr<LocalFiles> m_stagingSource;
    QByteArray m_sharedKey;
    QList<QPersistentModelIndex> m_stagedMatches;
    QVariantList m_filterRevision;
    QString m_scope;
    QStringList m_paths,m_queue;
    QSet<QString> m_parents,m_pending;
    Node m_root;
    int m_active=0;
    quint64 m_generation=0;
    bool m_pumping=false;
    bool m_pumpQueued=false;
    struct MatchBatch {QString directory;QVariantList entries;int cursor=0;bool complete=true;};
    QList<MatchBatch> m_readyMatches;
    QHash<QString,std::shared_ptr<std::atomic_bool>> m_readCancels;
    DirectoryMonitor *m_queryMonitor=nullptr;
    struct RefreshWaiter {QPointer<QObject> owner;std::function<void(QVariantMap)> complete;};
    QList<RefreshWaiter> m_refreshWaiters;
};
