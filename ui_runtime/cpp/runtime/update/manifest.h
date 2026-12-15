#pragma once
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace UpdateProtocol {
enum class AssetKind { None, Exact, Cumulative, Full };
struct Context {
    QString currentVersion;
    QString currentReleaseId;
    QString profile;
    QStringList supersededReleaseIds;
};
struct Asset {
    AssetKind kind=AssetKind::None;
    QUrl url;
    qint64 size=0;
    QByteArray sha256;
    QString fileName,targetVersion,baseVersion,baseReleaseId,minimumVersion,passwordRevision;
    bool baselineFallback=false;
};
struct Release {
    QString latestVersion,releaseId,notes;
    QByteArray signedEnvelope;
    bool updateAvailable=false;
    Asset asset;
};
bool isUpdate(const Context &,const QString &version,const QString &releaseId);
bool verifyManifest(const QByteArray &envelope,const QByteArray &publicKeyDer,const Context &,Release *,QString *error);
// Internal protocol implementation, shared by UI/download and launcher consumers.
bool selectAsset(const QHash<QByteArray,QByteArray> &,const Context &,Release &,QString *error);
}
