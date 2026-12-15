#pragma once
#include "manifest.h"
#include <QByteArrayView>
#include <QFile>
#include <memory>
#include <functional>

class QLockFile;

namespace UpdateProtocol {
// Transport-independent sink. Only a verified manifest may supply the Asset.
// The controller runs file verification off the GUI thread and owns routing.
class ArtifactDownload final {
public:
    enum class State { Closed, Ready, Receiving, Verified, Failed };
    enum class OpenMode { Download, ExistingVerified };
    ArtifactDownload();
    ~ArtifactDownload();
    ArtifactDownload(const ArtifactDownload &) = delete;
    ArtifactDownload &operator=(const ArtifactDownload &) = delete;

    bool open(const QString &cacheDirectory, const Asset &asset, std::function<bool()> cancelled = {},
              OpenMode mode = OpenMode::Download);
    bool retire(const QString &cacheDirectory, const Asset &asset);
    bool beginResponse(int status, const QByteArray &contentRange,
                       qint64 contentLength = -1, const QByteArray &contentEncoding = {});
    bool append(QByteArrayView chunk);
    bool resumeResponse();
    bool complete() const { return m_received == m_asset.size && (m_state == State::Ready || m_state == State::Receiving); }
    bool finish(QByteArray verifiedDigest = {});
    void close();
    State state() const { return m_state; }
    qint64 receivedBytes() const { return m_received; }
    QByteArray rangeHeader() const;
    QString verifiedPath() const;
    QString errorString() const { return m_error; }

private:
    bool fail(const QString &message);
    bool verifyFile(const QString &path) const;
    bool acquire(const QString &cacheDirectory, const Asset &asset, bool createDirectory);
    Asset m_asset;
    std::function<bool()> m_cancelled;
    QFile m_file;
    std::unique_ptr<QLockFile> m_lock;
    QString m_finalPath, m_error;
    qint64 m_received = 0;
    State m_state = State::Closed;
};
}
