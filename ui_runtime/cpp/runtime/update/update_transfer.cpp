#include "update_transfer.h"
#include "artifact_download.h"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrlQuery>
#include <QDebug>

namespace UpdateProtocol {
namespace {
bool offlineEligible(QNetworkReply::NetworkError error) {
    switch (error) {
    case QNetworkReply::ConnectionRefusedError: case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::HostNotFoundError: case QNetworkReply::TimeoutError:
    case QNetworkReply::TemporaryNetworkFailureError: case QNetworkReply::NetworkSessionFailedError:
    case QNetworkReply::ProxyConnectionRefusedError: case QNetworkReply::ProxyConnectionClosedError:
    case QNetworkReply::ProxyNotFoundError: case QNetworkReply::ProxyTimeoutError: return true;
    default: return false;
    }
}
}
static QList<QNetworkProxy> configuredRoutes(const UpdateOptions &options,const QUrl &url) {
    if(options.routes)return options.routes(url);
    const auto route=options.route?options.route(url):std::nullopt;
    return route?QList<QNetworkProxy>{*route}:QList<QNetworkProxy>{};
}
static TransferResult fetchOnce(const UpdateOptions &options, const QUrl &url,int routeIndex,
                     const std::shared_ptr<std::atomic_bool> &cancelled,
                     UpdateController *cancelSource, ArtifactDownload *sink, Progress progress) {
    TransferResult result;
    const auto fail = [&](TransferResult::Failure kind, const QString &error) {
        result.failure = kind; result.error = error;
    };
    if (cancelled->load()) { fail(TransferResult::Failure::Cancelled, "Cancelled"); return result; }
    if (!url.isValid() || url.scheme() != "https" || url.host().isEmpty()
        || !url.userInfo().isEmpty() || url.hasFragment()) {
        fail(TransferResult::Failure::Security, "Unsafe update endpoint"); return result;
    }
    const auto configured=configuredRoutes(options,url);
    if (routeIndex>=configured.size()) {
        fail(TransferResult::Failure::Transport, "No approved proxy route; local verification only");
        return result;
    }
    const auto route=configured.at(routeIndex);
    if (route.type() != QNetworkProxy::HttpProxy && route.type() != QNetworkProxy::Socks5Proxy
        && !(options.routes && route.type()==QNetworkProxy::NoProxy)) {
        fail(TransferResult::Failure::Security, "No approved proxy route; direct fallback is prohibited");
        return result;
    }
    if (!url.isValid() || url.scheme() != "https" || url.host().isEmpty()
        || !url.userInfo().isEmpty() || url.hasFragment()) {
        fail(TransferResult::Failure::Security, "Unsafe update endpoint"); return result;
    }
    std::unique_ptr<QNetworkAccessManager> network(options.networkFactory ? options.networkFactory() : new QNetworkAccessManager);
    if (!network) { fail(TransferResult::Failure::Protocol, "Cannot create update session"); return result; }
    network->setProxy(route);
    QNetworkRequest request(url);
    request.setRawHeader("Accept-Encoding", "identity");
    request.setRawHeader("User-Agent", options.product.toUtf8() + (options.developerAudience?"-Developer/1":"-Update/1"));
    if(!options.internalCode.isEmpty()&&url.scheme()==options.manifestUrl.scheme()
       &&url.host()==options.manifestUrl.host()&&url.port(443)==options.manifestUrl.port(443))
        request.setRawHeader("X-Update-Code",options.internalCode.toLatin1());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(sink?ArtifactNoProgressTimeoutMs:MetadataTransferTimeoutMs);
    if (sink && !sink->rangeHeader().isEmpty()) request.setRawHeader("Range", sink->rangeHeader());
    qInfo().noquote()<<"update-transfer-start"<<(sink?"artifact":"metadata")
        <<"proxy"<<route.hostName()<<route.port()<<"offset"<<(sink?sink->receivedBytes():0);
    result.networkAttempted=true;
    std::unique_ptr<QNetworkReply> reply(network->get(request));
    reply->setReadBufferSize(256 * 1024);
    QEventLoop loop;
    bool routeChanged=false;
    QObject::connect(cancelSource, &UpdateController::cancelRequested, reply.get(), &QNetworkReply::abort, Qt::QueuedConnection);
    QObject::connect(cancelSource,&UpdateController::networkRouteChanged,reply.get(),[&]{
        if(reply->isFinished()||routeChanged)return;
        if(configuredRoutes(options,url)==configured)return;
        routeChanged=true;reply->abort();
    },Qt::QueuedConnection);
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    bool headersAccepted = false;
    QElapsedTimer clock, lastProgress;
    clock.start(); lastProgress.start();
    const qint64 initial = sink ? sink->receivedBytes() : 0;
    const auto consume = [&] {
        if (cancelled->load()) { reply->abort(); return; }
        if (routeChanged) return;
        if (result.failure != TransferResult::Failure::None) return;
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        if (!status.isValid()) return;
        const int http = status.toInt();
        if (sink && (http == 200 || http == 206)) {
            if (!headersAccepted) {
                bool ok = true;
                const auto length = reply->rawHeader("Content-Length");
                const auto size = length.isEmpty() ? qint64(-1) : length.toLongLong(&ok);
                if (!ok || !sink->beginResponse(http, reply->rawHeader("Content-Range"), size,
                                               reply->rawHeader("Content-Encoding"))) {
                    fail(TransferResult::Failure::Protocol, ok ? sink->errorString() : "Invalid Content-Length");
                    reply->abort(); return;
                }
                headersAccepted = true;
            }
            while (reply->bytesAvailable()) {
                const auto chunk = reply->read(256 * 1024);
                if (chunk.isEmpty()) break;
                if (!sink->append(chunk)) { fail(TransferResult::Failure::Protocol, sink->errorString()); reply->abort(); return; }
                if (progress && lastProgress.elapsed() >= 50) {
                    const auto bytes = sink->receivedBytes();
                    progress(bytes, qMax<qint64>(0, bytes - initial) * 1000.0 / qMax<qint64>(1, clock.elapsed()), false);
                    lastProgress.restart();
                }
            }
        } else {
            while (reply->bytesAvailable()) {
                const auto chunk = reply->read(qMin<qint64>(256 * 1024 + 1 - result.bytes.size(), 16384));
                if (chunk.isEmpty()) break;
                result.bytes += chunk;
                if (result.bytes.size() > 256 * 1024) {
                    fail(TransferResult::Failure::Protocol, "Update response exceeds metadata limit");
                    reply->abort(); return;
                }
            }
        }
    };
    QObject::connect(reply.get(), &QIODevice::readyRead, &loop, consume);
    QObject::connect(reply.get(), &QNetworkReply::metaDataChanged, &loop, consume);
    if (cancelled->load()) reply->abort();
    if (!reply->isFinished()) loop.exec();
    consume();
    if (cancelled->load()) { fail(TransferResult::Failure::Cancelled, "Cancelled"); return result; }
    if (result.failure != TransferResult::Failure::None) return result;
    if(routeChanged){fail(TransferResult::Failure::RouteChanged,"Approved update proxy changed");return result;}
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    result.publicIdentityHeaderPresent=reply->hasRawHeader("x-public-release-id");
    result.publicReleaseId=QString::fromLatin1(reply->rawHeader("x-public-release-id").left(65));
    if (status == 503) {
        const auto object = QJsonDocument::fromJson(result.bytes).object();
        result.maintenance = object.value("schema").toInt() == 1 && object.value("state").toString() == "maintenance";
    }
    if (reply->error() == QNetworkReply::NoError && (status == 301 || status == 302 || status == 303 || status == 307 || status == 308)) {
        const auto target = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (!target.isEmpty()) { result.redirect = url.resolved(target); return result; }
    }
    if (reply->error() != QNetworkReply::NoError) {
        const bool transport=offlineEligible(reply->error())&&(status==0||(sink&&headersAccepted&&(status==200||status==206)));
        fail(transport ? TransferResult::Failure::Transport : TransferResult::Failure::Security,
             reply->errorString());
    } else if (status != 200 && !(sink && status == 206)) {
        fail(TransferResult::Failure::Http, QStringLiteral("Update HTTP status %1").arg(status));
    } else if (sink && !headersAccepted) {
        fail(TransferResult::Failure::Protocol, "Artifact response has no accepted headers");
    }
    // This is online, TLS-authenticated advisory metadata, never a cached grant.
    // Redirects/artifacts/foreign origins cannot supply manifest feedback.
    if(result.failure==TransferResult::Failure::None&&!sink&&status==200
       &&url.scheme()==options.manifestUrl.scheme()&&url.host()==options.manifestUrl.host()
       &&url.port(443)==options.manifestUrl.port(443)&&url.path()==options.manifestUrl.path()){
        const auto access=reply->rawHeader("X-Candidate-Access");
        if(access=="authorized")result.candidateAccess=CandidateAccess::Authorized;
        else if(access=="missing-code")result.candidateAccess=CandidateAccess::MissingCode;
        else if(access=="invalid-code")result.candidateAccess=CandidateAccess::InvalidCode;
        else if(access=="no-active-candidate")result.candidateAccess=CandidateAccess::NoActiveCandidate;
    }
    return result;
}
TransferResult fetch(const UpdateOptions &options, const QUrl &initialUrl,
                     const std::shared_ptr<std::atomic_bool> &cancelled, UpdateController *source,
                     ArtifactDownload *sink, Progress progress) {
    QUrl url = initialUrl;
    int routeChanges=0,redirects=0,retries=0,routeIndex=0;
    while(redirects<=5){
        auto result = fetchOnce(options, url, routeIndex, cancelled, source, sink, progress);
        if(result.networkAttempted&&result.failure==TransferResult::Failure::Transport&&!cancelled->load()
           &&routeIndex+1<configuredRoutes(options,url).size()){
            if(sink&&!sink->complete()&&!sink->resumeResponse()){
                result.failure=TransferResult::Failure::Protocol;result.error=sink->errorString();return result;
            }
            if(sink&&sink->complete()){result.failure=TransferResult::Failure::None;result.error.clear();return result;}
            ++routeIndex;continue;
        }
        if(sink&&result.networkAttempted&&result.failure==TransferResult::Failure::Transport&&!cancelled->load()){
            if(sink->complete()){
                result.failure=TransferResult::Failure::None;result.error.clear();return result;
            }
            if(retries<10){
                ++retries;
                if(!sink->resumeResponse()){
                    result.failure=TransferResult::Failure::Protocol;result.error=sink->errorString();return result;
                }
                qInfo()<<"update-download-retry"<<retries<<"limit"<<10<<"offset"<<sink->receivedBytes();
                continue;
            }
        }
        if(result.failure==TransferResult::Failure::RouteChanged){
            routeIndex=0;
            if(sink&&sink->complete())return {};
            if(++routeChanges>10){result.failure=TransferResult::Failure::Transport;result.error="Update proxy change limit exceeded";return result;}
            if(sink&&!sink->resumeResponse()){
                result.failure=TransferResult::Failure::Protocol;result.error=sink->errorString();return result;
            }
            continue;
        }
        if (result.failure != TransferResult::Failure::None || result.redirect.isEmpty()) return result;
        url = result.redirect;routeIndex=0;++redirects;
    }
    TransferResult result; result.failure = TransferResult::Failure::Security;
    result.error = QStringLiteral("Update redirect limit exceeded"); return result;
}
}
