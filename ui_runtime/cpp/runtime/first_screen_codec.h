#pragma once
#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>
#include <QtEndian>
#include "first_screen_profile.h"

namespace FirstScreenCodec {
constexpr int MaximumBytes=256*1024;
FRAME_SCREEN_INLINE QByteArray encode(const QVariantMap &snapshot){
    FRAME_SCREEN_SCOPE(profileEncode,Encode);
    const auto json=[&]{FRAME_SCREEN_SCOPE(profileSerialize,Serialize);return QJsonDocument::fromVariant(snapshot).toJson(QJsonDocument::Compact);}();
    if(json.isEmpty()||json.size()>MaximumBytes)return {};
    const auto compressed=[&]{FRAME_SCREEN_SCOPE(profileCompress,Compress);return qCompress(json,1);}();
    FRAME_SCREEN_SIZE(profileEncode,json.size()+compressed.size());
    if(!compressed.isEmpty()&&compressed.size()+5<json.size())return QByteArrayLiteral("FSSZ1")+compressed;
    return json;
}
inline QVariantMap decode(const QByteArray &stored){
    QByteArray json=stored;
    if(stored.startsWith(QByteArrayLiteral("FSSZ1"))){
        if(stored.size()<9||qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(stored.constData()+5))>MaximumBytes)return {};
        json=qUncompress(stored.mid(5));
    }
    if(json.isEmpty()||json.size()>MaximumBytes)return {};
    const auto document=QJsonDocument::fromJson(json);return document.isObject()?document.object().toVariantMap():QVariantMap();
}
}
