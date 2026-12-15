#pragma once
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QQueue>

// Candidate shared lease. No saved result is usable until its provider epoch
// has been verified by a fresh helper receipt in this process.
class MimeClassificationCache final {
public:
    static constexpr int MaxEntries=4096;
    static constexpr qsizetype MaxNameBytes=1024*1024;
    quint64 generation()const{return m_generation;}
    QByteArray providerIdentity()const{return m_identity;}
    quint64 verifyProvider(const QByteArray &identity);
    void invalidate();
    bool lookup(const QString &name,int *flags)const;
    bool store(quint64 generation,const QByteArray &identity,const QString &name,int flags);
    int size()const{return int(m_values.size());}
private:
    QHash<QString,int> m_values;
    QQueue<QString> m_order;
    QByteArray m_identity;
    qsizetype m_nameBytes=0;
    quint64 m_generation=1;
};
