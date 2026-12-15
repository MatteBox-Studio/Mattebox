#include "manifest.h"
#include "signature.h"
#include "versions.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <limits>

namespace {
constexpr qsizetype manifestLimit=256*1024;
bool hash(const QByteArray &value){
    if(value.size()!=64)return false;
    for(char ch:value)if(!((ch>='0'&&ch<='9')||(ch>='a'&&ch<='f')))return false;
    return true;
}
bool decoded(const QByteArray &text,QByteArray &result){
    const auto value=QByteArray::fromBase64Encoding(text,QByteArray::AbortOnBase64DecodingErrors);
    if(!value)return false;result=value.decoded;return true;
}
std::vector<std::uint8_t> bytes(const QByteArray &value){
    const auto *begin=reinterpret_cast<const std::uint8_t *>(value.constData());
    return {begin,begin+value.size()};
}
bool selectedAsset(const QHash<QByteArray,QByteArray> &fields,const UpdateProtocol::Context &context,
                   UpdateProtocol::Release &candidate,QString *error){
    QString detail;
    if(!UpdateProtocol::selectAsset(fields,context,candidate,&detail)){if(error)*error=detail;return false;}
    if(!hash(candidate.asset.sha256)){if(error)*error="Invalid artifact digest";return false;}
    if(!candidate.asset.url.userInfo().isEmpty()||candidate.asset.url.hasFragment()){
        if(error)*error="Invalid artifact URL";return false;
    }
    return true;
}
}
bool UpdateProtocol::isUpdate(const Context &context,const QString &version,const QString &releaseId){
    if(!UpdateVersions::isValid(version)||!UpdateVersions::isValid(context.currentVersion))return false;
    const int order=UpdateVersions::compareApplicationVersions(version,context.currentVersion);
    return order>0||(order==0&&hash(releaseId.toLatin1())&&hash(context.currentReleaseId.toLatin1())
        &&releaseId!=context.currentReleaseId&&!context.supersededReleaseIds.contains(releaseId));
}
bool UpdateProtocol::verifyManifest(const QByteArray &envelope,const QByteArray &publicKeyDer,const Context &context,Release *output,QString *error){
    const auto fail=[&](const char *message){if(error)*error=QString::fromLatin1(message);return false;};
    if(error)error->clear();
    if(!output||envelope.isEmpty()||envelope.size()>manifestLimit||publicKeyDer.isEmpty()||publicKeyDer.size()>16384)
        return fail("Invalid manifest or trust anchor");
    if(!UpdateVersions::isValid(context.currentVersion)||!QRegularExpression("^[a-z0-9][a-z0-9_-]{0,63}$").match(context.profile).hasMatch()
       ||(!context.currentReleaseId.isEmpty()&&!hash(context.currentReleaseId.toLatin1())))return fail("Invalid installed identity");
    const auto document=QJsonDocument::fromJson(envelope);
    if(!document.isObject())return fail("Invalid envelope");
    const auto object=document.object();
    if(object.value("schema").toInt()!=1)return fail("Unsupported manifest schema");
    QByteArray payload,signature;
    if(!decoded(object.value("payload").toString().toLatin1(),payload)||payload.isEmpty()
       ||!decoded(object.value("signature").toString().toLatin1(),signature))return fail("Invalid signature encoding");
    if(!UpdateSignature::verifyRsaSha256(bytes(publicKeyDer),bytes(payload),bytes(signature)))return fail("Invalid manifest signature");
    QHash<QByteArray,QByteArray> fields;
    for(auto line:payload.split('\n')){
        if(line.endsWith('\r'))line.chop(1);
        if(line.isEmpty())continue;
        const auto separator=line.indexOf('=');
        if(separator<=0||line.contains('\0'))return fail("Invalid signed field");
        const auto key=line.left(separator);
        if(fields.contains(key))return fail("Duplicate signed field");
        fields.insert(key,line.mid(separator+1));
    }
    Release candidate;
    candidate.latestVersion=QString::fromUtf8(fields.value("version")).trimmed();
    candidate.releaseId=QString::fromLatin1(fields.value("release_id")).trimmed().toLower();
    QByteArray notes;
    if(fields.value("format")!="1"||!UpdateVersions::isValid(candidate.latestVersion)
       ||(!candidate.releaseId.isEmpty()&&!hash(candidate.releaseId.toLatin1()))||!decoded(fields.value("notes"),notes))return fail("Invalid release metadata");
    candidate.notes=QString::fromUtf8(notes);candidate.signedEnvelope=envelope;
    candidate.updateAvailable=isUpdate(context,candidate.latestVersion,candidate.releaseId);
    if(candidate.updateAvailable){
        // Authenticate before interpreting any URL/size; malformed assets fail
        // closed rather than turning into an implicit alternative download.
        auto selection=fields;
        if(!selectedAsset(selection,context,candidate,error))return false;
        const auto exact=QByteArray("asset.")+context.profile.toUtf8()+".from."+context.currentVersion.toUtf8()+'.';
        if(candidate.asset.kind==AssetKind::Exact&&fields.contains(exact+"base_release_id")){
            const auto required=fields.value(exact+"base_release_id");
            if(!hash(required))return fail("Invalid exact base release identity");
            if(required!=context.currentReleaseId.toLatin1()){
                // A valid exact package for different program bytes is
                // incompatible, not corrupt. Reuse the original fallback policy.
                for(const auto &name:fields.keys())if(name.startsWith(exact))selection.remove(name);
                candidate.asset=Asset{};
                if(!selectedAsset(selection,context,candidate,error))return false;
            }else candidate.asset.baseReleaseId=QString::fromLatin1(required);
        }
        // Older clients retain the signed ZIP full fallback. Retail-capable
        // clients select the same target's separately signed archive resource.
        const auto retail=QByteArray("retail.")+context.profile.toUtf8()+'.';
        if(candidate.asset.kind==AssetKind::Full&&fields.contains(retail+"url")){
            QByteArray target,name;
            if(!decoded(fields.value(retail+"target_version"),target)||!decoded(fields.value(retail+"file_name"),name)
                ||UpdateVersions::compareApplicationVersions(QString::fromUtf8(target),candidate.asset.targetVersion)!=0
                ||!UpdateVersions::isValid(QString::fromUtf8(target))||!name.endsWith(".7z"))return fail("Invalid retail full-package pairing");
            auto retailSelection=selection;const auto full=QByteArray("full.")+context.profile.toUtf8()+'.';
            for(const auto *suffix:{"url","size","sha256","file_name","target_version","password_revision"})
                retailSelection[full+suffix]=fields.value(retail+suffix);
            if(!selectedAsset(retailSelection,context,candidate,error))return false;
        }
    }
    *output=std::move(candidate);return true;
}
