#pragma once
#include <QByteArray>
#include <QString>
#include <QVariantMap>
#include <memory>

// Physical undo storage is independent of chronological user-facing paths.
// Windows keeps stable IDs without persistent descendant handles; Linux shares
// one O_PATH parent descriptor for every distinct live storage directory.
class FileHistoryStorage final {
public:
    static FileHistoryStorage capture(const QString &path,const QString &identitySource={});
    QString location()const;
    QString verifiedLocation()const;
    bool hasStableIdentity()const{return m_parent&&!m_identity.isEmpty();}
    void refreshIdentity();
    QVariantMap serialize()const;
    static FileHistoryStorage restore(const QVariantMap &);
private:
    struct Parent;
    std::shared_ptr<Parent> m_parent;
    QString m_name;
    QByteArray m_identity;
};
