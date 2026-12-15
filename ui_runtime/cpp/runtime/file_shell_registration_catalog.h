#pragma once
#include <QHash>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QStringList>
#include <QFileInfo>
#include <QVariantMap>

namespace ShellRegistrationCatalog {
// Discovery metadata alone does not establish applicability or invocation identity.
inline QVariantMap source(const QString &key,const QStringList &conditions,const QString &commandId={},const QStringList &group={}){
    const auto sourceId=QStringLiteral("HKCR\\")+key.toCaseFolded();
    QVariantMap result{{"sourceId",sourceId},{"registryKey",key},{"dynamicConditions",conditions}};
    if(!commandId.isEmpty()){
        const auto material=QJsonDocument::fromVariant(QVariantList{QStringLiteral("shell-source-v1"),sourceId,group,commandId}).toJson(QJsonDocument::Compact);
        result.insert("choiceId",QString::fromLatin1(QCryptographicHash::hash(material,QCryptographicHash::Sha256).toHex()));
    }
    return result;
}
inline bool usableStaticSource(const QVariantMap &item,const QString &logicalId,const QStringList &group={}){
    const auto type=item.value("sourceType").toString(),verb=item.value("sourceVerb").toString();
    if(type.isEmpty()||type.size()>256||verb.isEmpty()||verb.size()>256||verb.contains('\\')||verb.contains('/')||verb.contains(QChar(0))||
       !item.value("dynamicConditions").toStringList().isEmpty())return false;
    const auto prefix=QStringLiteral("SystemFileAssociations\\");const auto extension=type.startsWith(prefix,Qt::CaseInsensitive)?type.mid(prefix.size()):type;
    const bool fileType=extension.startsWith('.')&&extension.size()>1&&!extension.contains('\\')&&!extension.contains('/');
    if(!fileType&&type!="*"&&type.compare("AllFilesystemObjects",Qt::CaseInsensitive)!=0&&
       type.compare("Directory",Qt::CaseInsensitive)!=0&&type.compare("Folder",Qt::CaseInsensitive)!=0)return false;
    const auto key=type+QStringLiteral("\\shell\\")+verb;const auto expected=source(key,{},logicalId,group);
    if(item.value("sourceId")!=expected.value("sourceId")||item.value("choiceId")!=expected.value("choiceId"))return false;
    const auto digest=item.value("commandDigest").toString();if(digest.size()!=64)return false;
    for(const auto c:digest)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
    return true;
}
inline bool appliesTo(const QVariantMap &item,const QVariantMap &context){
    const auto paths=context.value("paths").toStringList();const auto flags=context.value("folders").toList();
    if(paths.size()!=1||flags.size()!=1)return false;
    const auto type=item.value("sourceType").toString();const bool folder=flags.first().toBool();
    if(type.compare("AllFilesystemObjects",Qt::CaseInsensitive)==0)return true;
    if(folder)return type.compare("Directory",Qt::CaseInsensitive)==0||type.compare("Folder",Qt::CaseInsensitive)==0;
    if(type=="*")return true;const auto suffix=QFileInfo(paths.first()).suffix();if(suffix.isEmpty())return false;
    const auto extension=QStringLiteral(".")+suffix;return type.compare(extension,Qt::CaseInsensitive)==0||
        type.compare(QStringLiteral("SystemFileAssociations\\")+extension,Qt::CaseInsensitive)==0;
}
inline QVariantList mergeSources(QVariantList prior,const QVariantList &incoming){
    QHash<QString,qsizetype> positions;
    for(qsizetype i=0;i<prior.size();++i){const auto id=prior[i].toMap().value("sourceId").toString().toCaseFolded();if(!id.isEmpty())positions.insert(id,i);}
    for(const auto &value:incoming){const auto id=value.toMap().value("sourceId").toString().toCaseFolded();
        if(id.isEmpty())continue;if(positions.contains(id))prior[positions.value(id)]=value;else{positions.insert(id,prior.size());prior.append(value);}}
    return prior;
}
}
