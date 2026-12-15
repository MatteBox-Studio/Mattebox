#include "artifact_download.h"
#include "signature.h"
#include "native_io.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>

namespace UpdateProtocol {
ArtifactDownload::ArtifactDownload() = default;
ArtifactDownload::~ArtifactDownload() { close(); }

void ArtifactDownload::close() {
    m_file.close();
    m_lock.reset();
    m_state = State::Closed;
}

bool ArtifactDownload::fail(const QString &message) {
    close();
    m_error = message;
    m_state = State::Failed;
    return false;
}

bool ArtifactDownload::verifyFile(const QString &path) const {
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || info.size() != m_asset.size)
        return false;
    return UpdateSignature::sha256File(std::filesystem::u8path(path.toUtf8().constData()), {}, m_cancelled)
        == m_asset.sha256.toStdString();
}

bool ArtifactDownload::acquire(const QString &cacheDirectory, const Asset &asset, bool createDirectory) {
    close();
    m_error.clear();
    m_received = 0;
    m_finalPath.clear();
    if (!QDir::isAbsolutePath(cacheDirectory) || asset.size <= 0
        || !QRegularExpression("^[0-9a-f]{64}$").match(QString::fromLatin1(asset.sha256)).hasMatch()
        || !asset.url.isValid() || asset.url.scheme() != "https" || asset.url.host().isEmpty()
        || !asset.url.userInfo().isEmpty() || asset.url.hasFragment())
        return fail(QStringLiteral("Invalid artifact identity or cache directory"));
    m_asset = asset;
    QDir directory(cacheDirectory);
    const auto nativeDirectory=std::filesystem::u8path(cacheDirectory.toUtf8().constData());
    if (!NativeUpdate::plainPath(nativeDirectory,true))
        return fail(QStringLiteral("Unsafe update cache directory"));
    if (!createDirectory&&!directory.exists())
        return fail(QStringLiteral("No verified artifact in cache"));
    if (createDirectory&&!NativeUpdate::makeDirectory(nativeDirectory,nullptr))
        return fail(QStringLiteral("Cannot create update cache"));
    // Digest-derived names never trust a remote filename or sweep other products.
    const auto base = directory.filePath(QString::fromLatin1(asset.sha256));
    const auto descriptor = base + ".json";
    const auto partial = base + ".part";
    m_finalPath = base + ".archive";
    for (const auto &path : {descriptor, partial, m_finalPath, base + ".lock"})
        if (!NativeUpdate::plainPath(std::filesystem::u8path(path.toUtf8().constData()),true))
            return fail(QStringLiteral("Update cache contains a symbolic link"));
    m_lock = std::make_unique<QLockFile>(base + ".lock");
    m_lock->setStaleLockTime(0);
    if (!m_lock->tryLock())
        return fail(QStringLiteral("Artifact is already owned by another download"));
    return true;
}

bool ArtifactDownload::retire(const QString &cacheDirectory,const Asset &asset){
    m_cancelled={};
    if(!acquire(cacheDirectory,asset,false))return false;
    const auto base=m_finalPath.chopped(8);
    const QStringList paths{m_finalPath,base+".part",base+".json"};
    // Validate the whole owned set before removing any member. Never delete a
    // caller-provided filename or bypass a concurrent downloader's lock.
    for(const auto &path:paths){
        const QFileInfo info(path);
        if(info.exists()&&!info.isFile())return fail(QStringLiteral("Nonregular artifact cache entry"));
    }
    for(const auto &path:paths){
        std::string error;
        if(!NativeUpdate::removeOwnedFile(std::filesystem::u8path(path.toUtf8().constData()),&error))
            return fail(QString::fromStdString(error));
    }
    close();return true;
}

bool ArtifactDownload::open(const QString &cacheDirectory,const Asset &asset,std::function<bool()> cancelled,OpenMode mode){
    m_cancelled=std::move(cancelled);
    if(!acquire(cacheDirectory,asset,mode==OpenMode::Download))return false;
    const auto base=m_finalPath.chopped(8);
    const auto descriptor=base+".json",partial=base+".part";
    if (QFileInfo::exists(m_finalPath)) {
        if (verifyFile(m_finalPath)) {
            m_received = asset.size;
            m_state = State::Verified;
            return true;
        }
        if (mode==OpenMode::ExistingVerified)
            return fail(QStringLiteral("Cached artifact is not verified"));
        if (m_cancelled && m_cancelled()) return fail(QStringLiteral("Cancelled"));
        if (!QFile::remove(m_finalPath))
            return fail(QStringLiteral("Cannot retire invalid cached artifact"));
    }
    if (mode==OpenMode::ExistingVerified)
        return fail(QStringLiteral("No verified artifact in cache"));
    const QJsonObject identity{{"format", 1}, {"url", asset.url.toString(QUrl::FullyEncoded)},
                               {"size", QString::number(asset.size)},
                               {"sha256", QString::fromLatin1(asset.sha256)}};
    QFile previous(descriptor);
    const bool matching = previous.open(QIODevice::ReadOnly) && previous.size() <= 16384
        && QJsonDocument::fromJson(previous.readAll()).object() == identity;
    previous.close();
    m_file.setFileName(partial);
    if (!m_file.open(QIODevice::ReadWrite))
        return fail(m_file.errorString());
    if (!matching || m_file.size() > asset.size) {
        if (!m_file.resize(0))
            return fail(m_file.errorString());
    }
    QSaveFile metadata(descriptor);
    const auto encoded = QJsonDocument(identity).toJson(QJsonDocument::Compact);
    if (!metadata.open(QIODevice::WriteOnly) || metadata.write(encoded) != encoded.size() || !metadata.commit())
        return fail(QStringLiteral("Cannot persist partial artifact identity"));
    m_received = m_file.size();
    if (!m_file.seek(m_received))
        return fail(m_file.errorString());
    m_state = State::Ready;
    return true;
}

QByteArray ArtifactDownload::rangeHeader() const {
    return m_state == State::Ready && m_received > 0 && m_received < m_asset.size
        ? QByteArray("bytes=") + QByteArray::number(m_received) + '-' : QByteArray();
}

bool ArtifactDownload::beginResponse(int status, const QByteArray &contentRange,
                                   qint64 contentLength, const QByteArray &contentEncoding) {
    if (m_state != State::Ready || m_received == m_asset.size)
        return fail(QStringLiteral("Unexpected artifact response"));
    if (contentLength < -1 || (!contentEncoding.isEmpty() && contentEncoding.toLower() != "identity"))
        return fail(QStringLiteral("Artifact response must preserve signed byte representation"));
    qint64 expected = m_asset.size;
    if (status == 206) {
        const auto match = QRegularExpression("^bytes ([0-9]+)-([0-9]+)/([0-9]+)$")
                               .match(QString::fromLatin1(contentRange));
        bool startOk = false, endOk = false, totalOk = false;
        const auto start = match.captured(1).toLongLong(&startOk);
        const auto end = match.captured(2).toLongLong(&endOk);
        const auto total = match.captured(3).toLongLong(&totalOk);
        if (!match.hasMatch() || !startOk || !endOk || !totalOk || start != m_received
            || end != m_asset.size - 1 || total != m_asset.size)
            return fail(QStringLiteral("Artifact range does not match signed size and offset"));
        expected -= m_received;
    } else if (status != 200 || !contentRange.isEmpty()) {
        return fail(QStringLiteral("Artifact response is not a complete file or valid range"));
    }
    if (contentLength != -1 && contentLength != expected)
        return fail(QStringLiteral("Artifact response length does not match signed size"));
    // A server ignoring Range returns the whole file. Reset only after all
    // headers pass; maintenance/error responses must not destroy a partial.
    if (status == 200 && m_received > 0) {
        if (!m_file.resize(0) || !m_file.seek(0))
            return fail(m_file.errorString());
        m_received = 0;
    }
    m_state = State::Receiving;
    return true;
}

bool ArtifactDownload::append(QByteArrayView chunk) {
    if (m_state != State::Receiving)
        return fail(QStringLiteral("Artifact body arrived before accepted headers"));
    if (chunk.size() > 256 * 1024 || chunk.size() > m_asset.size - m_received)
        return fail(QStringLiteral("Artifact body exceeds bounded chunk or signed size"));
    if (m_file.write(chunk.data(), chunk.size()) != chunk.size())
        return fail(m_file.errorString());
    m_received += chunk.size();
    return true;
}

bool ArtifactDownload::resumeResponse(){
    if(m_state!=State::Ready&&m_state!=State::Receiving)
        return fail(QStringLiteral("Cannot resume an inactive artifact"));
    if(!m_file.flush()||!m_file.seek(m_received))return fail(m_file.errorString());
    m_state=State::Ready;return true;
}

bool ArtifactDownload::finish(QByteArray verifiedDigest) {
    if ((m_state != State::Ready && m_state != State::Receiving) || m_received != m_asset.size)
        return fail(QStringLiteral("Artifact is incomplete"));
    if (!m_file.flush())
        return fail(m_file.errorString());
    m_file.close();
    const bool verified=verifiedDigest.isEmpty()?verifyFile(m_file.fileName()):
        verifiedDigest==m_asset.sha256;
    if (!verified) {
        if (m_cancelled && m_cancelled()) return fail(QStringLiteral("Cancelled"));
        // A full-size corrupt partial must not become an endless resume loop.
        if (!m_file.remove())
            return fail(QStringLiteral("Cannot retire corrupt artifact"));
        return fail(QStringLiteral("Artifact digest does not match signed manifest"));
    }
    if (!m_file.rename(m_finalPath))
        return fail(QStringLiteral("Cannot publish verified artifact"));
    m_state = State::Verified;
    return true;
}

QString ArtifactDownload::verifiedPath() const {
    return m_state == State::Verified ? m_finalPath : QString();
}
}
