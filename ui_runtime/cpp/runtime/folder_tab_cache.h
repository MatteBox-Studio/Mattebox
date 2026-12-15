#pragma once
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <functional>
class QObject;

// Synchronous storage transaction. Callers schedule these operations away from
// the GUI thread and own the lifetime and generation of each tab token.
namespace FolderTabCache {
constexpr int maximumChunkBytes=256*1024;
enum class ChunkResult {Data,End,Error};
using ChunkSource=std::function<ChunkResult(QByteArray *)>;
using ChunkSink=std::function<bool(const QByteArray &)>;
struct WriteObserver {ChunkSink chunk;std::function<void()> finished;std::function<void()> failed;};
// Synchronous streaming transactions; callers run them away from the GUI.
// A reader must stage results until readChunks returns true.
bool writeChunks(const QString &token,const ChunkSource &source);
bool readChunks(const QString &token,const ChunkSink &sink);
bool remove(const QString &token);
QString createToken();
void cleanupAbandonedAsync();
void setPersistentTokens(const QStringList &tokens);
void protectRecoveryTokens(const QStringList &tokens);
void retainRecoveryTokens(const QStringList &tokens);
void releaseRecoveryTokens(const QStringList &tokens);
void copyForRecoveryAsync(const QString &source,QObject *owner,std::function<void(bool,QString)> complete);
// Source is called on owner's thread once per chunk; encryption and disk I/O
// run on the existing cache worker, with only one chunk in transit.
void writeChunksAsync(const QString &token,QObject *owner,ChunkSource source,std::function<void(bool)> complete={},WriteObserver observer={});
// Sink runs on the cache worker; completion runs on owner's thread.
void readChunksAsync(const QString &token,QObject *owner,ChunkSink sink,std::function<void(bool)> complete,std::function<void()> workerFinished={});
// True only when the worker positively establishes that the cache file is absent.
void isMissingAsync(const QString &token,QObject *owner,std::function<void(bool)> complete);
void removeAsync(const QString &token);
bool idle();
}
