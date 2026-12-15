#pragma once
#include "update_controller.h"
namespace UpdateProtocol {
inline constexpr int ArtifactNoProgressTimeoutMs = 4000;
inline constexpr int MetadataTransferTimeoutMs = 30000;
struct TransferResult {
    enum class Failure { None, Transport, Security, Http, Protocol, Cancelled, RouteChanged };
    Failure failure = Failure::None;
    QByteArray bytes;
    QUrl redirect;
    QString error;
    bool maintenance = false;
    QString publicReleaseId;
    bool publicIdentityHeaderPresent=false;
    bool networkAttempted=false;
    CandidateAccess candidateAccess = CandidateAccess::Unknown;
};
using Progress = std::function<void(qint64, double, bool)>;
TransferResult fetch(const UpdateOptions &, const QUrl &, const std::shared_ptr<std::atomic_bool> &,
                     UpdateController *cancelSource, class ArtifactDownload *sink = nullptr,
                     Progress progress = {});
}
