#pragma once
#include <QObject>
#include <QString>
#include <QList>
#include <QVariantList>
#include <QSet>
#include <functional>

class FileBookmarks final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(QVariantList userGroups READ userGroups NOTIFY changed)
public:
    enum class DefaultPlacement { Ungrouped, AutomaticGroup };
    DefaultPlacement defaultPlacement()const{return m_defaultPlacement;}
    struct Entry {QString path,name;bool folder=false;};
    explicit FileBookmarks(QObject *parent=nullptr):QObject(parent){}
    static FileBookmarks *instance();
    static FileBookmarks *addresses();
    bool includesSystemLocations()const{return m_includeDefaults;}
    QString collectionId()const{return m_storageKey;}
    QList<Entry> entries()const;
    bool contains(const QString &path)const;
    bool quickAccessEnabled()const;
    Q_INVOKABLE bool setQuickAccessEnabled(bool enabled);
    bool isStarred(const QString &path)const;
    QStringList starredPaths()const;
    bool hasStarredPathMatching(const std::function<bool(const QString &)> &accept)const;
    bool setStarred(const QStringList &paths,bool starred);
    bool add(const QList<Entry> &entries);
    bool addToGroup(const QList<Entry> &entries,const QString &group={});
    QVariantList userGroups() const;
    bool remove(const QString &path);
    bool replace(const QString &id,const Entry &entry);
    QVariantList rows() const;
    Q_INVOKABLE bool addGroup(const QString &name);
    Q_INVOKABLE bool renameGroup(const QString &id,const QString &name);
    Q_INVOKABLE bool setAlias(const QString &id,const QString &name);
    Q_INVOKABLE bool move(const QString &id,const QString &group,const QString &before={});
    Q_INVOKABLE bool toggle(const QString &id);
signals:
    void changed();
    void starsChanged(const QStringList &paths);
private:
    QString m_storageKey=QStringLiteral("fileBrowser/bookmarks");
    bool m_includeDefaults=true;
    DefaultPlacement m_defaultPlacement=DefaultPlacement::AutomaticGroup;
    struct State {QVariantList entries;QStringList hidden;QSet<QString> stars,quickIds;bool valid=true,quickAccess=true;int systemOrder=0;};
    mutable QString m_starsRoot;
    mutable QSet<QString> m_stars;
    State load() const;
    bool commit(const State &state);
    bool upsert(State &state,const QList<Entry> &entries,const QString *parent,bool *changed) const;
    static QString normalized(const QString &path);
};
