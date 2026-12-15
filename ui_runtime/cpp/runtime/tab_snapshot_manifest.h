#pragma once
#include <QJsonDocument>
#include <QVariantMap>

// Freeze only fields that participate in the snapshot view key. Selection,
// history and headers remain owned by the live tab state.
namespace TabSnapshotManifest {
inline QVariantMap merge(const QVariantMap &live,const QVariantMap &snapshot){
    if(snapshot.isEmpty())return live;auto result=live;
    for(const auto *field:{"directory","mode","treeZoom","tileZoom","sort","descending","expanded","x","y","anchor","offset","cacheToken","firstScreen"})
        if(snapshot.contains(QLatin1String(field)))result.insert(QLatin1String(field),snapshot.value(QLatin1String(field)));
    return result;
}
inline QVariantMap trimScreens(QVariantMap manifest,int limit,int perScreen=32*1024,int totalScreens=256*1024){
    auto tabs=manifest.value("tabs").toList();int used=0;
    for(auto &value:tabs){auto tab=value.toMap();const auto encoded=tab.value("firstScreen").toByteArray();
        const auto bytes=QByteArray::fromBase64(encoded,QByteArray::AbortOnBase64DecodingErrors);
        if(bytes.size()>perScreen||bytes.size()>totalScreens-used||(!encoded.isEmpty()&&bytes.isEmpty()))tab.remove("firstScreen");
        else used+=bytes.size();value=tab;}
    manifest.insert("tabs",tabs);
    if(QJsonDocument::fromVariant(manifest).toJson(QJsonDocument::Compact).size()>limit){
        for(auto &value:tabs){auto tab=value.toMap();tab.remove("firstScreen");value=tab;}manifest.insert("tabs",tabs);}
    return manifest;
}
}
