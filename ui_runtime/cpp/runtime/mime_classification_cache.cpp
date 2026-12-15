#include "mime_classification_cache.h"

quint64 MimeClassificationCache::verifyProvider(const QByteArray &identity){
    if(identity.size()!=64){invalidate();return m_generation;}
    if(m_identity!=identity){invalidate();m_identity=identity;}
    return m_generation;
}
void MimeClassificationCache::invalidate(){
    m_values.clear();m_order.clear();m_identity.clear();m_nameBytes=0;
    if(++m_generation==0)++m_generation;
}
bool MimeClassificationCache::lookup(const QString &name,int *flags)const{
    if(!flags||m_identity.isEmpty())return false;
    const auto found=m_values.constFind(name);if(found==m_values.cend())return false;
    *flags=*found;return true;
}
bool MimeClassificationCache::store(quint64 generation,const QByteArray &identity,const QString &name,int flags){
    if(generation!=m_generation||identity!=m_identity||m_identity.isEmpty()||flags<0||flags>7||name.contains(QChar::Null))return false;
    auto found=m_values.find(name);if(found!=m_values.end()){*found=flags;return true;}
    const qsizetype bytes=name.size()*qsizetype(sizeof(QChar));
    if(bytes>MaxNameBytes)return false;
    while(!m_order.isEmpty()&&(m_values.size()>=MaxEntries||bytes>MaxNameBytes-m_nameBytes)){
        const auto oldest=m_order.dequeue();m_values.remove(oldest);m_nameBytes-=oldest.size()*qsizetype(sizeof(QChar));
    }
    m_values.insert(name,flags);m_order.enqueue(name);m_nameBytes+=bytes;return true;
}
