#pragma once
#include <QImage>
#include <QStringList>
#include <QVariantList>
class QObject;

// Shared value cache, never widgets or source rasters. Disk I/O is worker-only.
namespace FileThumbnailCache {
constexpr qint64 MemoryLimit=8*1024*1024;
constexpr qint64 RetainedMemoryLimit=640*1024;
constexpr qint64 RetainedLargeEntryLimit=2176*1024;
constexpr qint64 PresentationMemoryLimit=9*1024*1024;
constexpr qint64 ActiveTransitionReserve=2*1024*1024;
constexpr qint64 ActiveMemoryLimit=16*1024*1024;
constexpr qint64 DiskLimit=128*1024*1024;
enum class ReadPolicy { VerifiedSource, RetainedPresentation };
enum class Validation { Verified, Presentation, NeedsVerification };
struct Entry {QImage image;int attemptedSide=0;Validation validation=Validation::Verified;QByteArray sourceStamp,pixelStamp;};
QString identity(const QString &path,qint64 bytes,qint64 modified);
int entryCostKiB(const QString &key,qint64 pixelBytes);
QImage compactPreview(QImage image);
Entry memory(const QString &key);
bool canReuseForPresentation(const Entry &,int requestedSide,int diskSide,const QByteArray &diskStamp,ReadPolicy);
void remember(const QString &key,const QImage &,int attemptedSide,Validation=Validation::Verified,const QByteArray &sourceStamp={},const QObject *presentationOwner=nullptr,quint64 preparedLease=0);
void retainPresentation(const QString &key,const QObject *owner=nullptr,quint64 preparedLease=0);
void revalidatePresentation(const QString &directory);
qint64 memoryBytes();
void setActiveMemoryBytes(qint64 bytes);
quint64 reservePreparedMemory(const QObject *owner,qint64 bytes);
void releasePreparedMemory(const QObject *owner);
qint64 preparedMemoryBytes(const QObject *owner);
qint64 referencedBytes(const QStringList &keys);
void clearMemory();
bool claim(const QString &key);
bool claimed(const QString &key);
void release(const QString &key);
QVariantList cachedEntries(const QVariantList &,const QString &directory,const QString &anchor={});
Entry disk(const QString &path,const QString &key,int requestedSide,bool allowSmaller=false);
Entry presentationDisk(const QString &key,int requestedSide);
QByteArray persist(const QString &path,const QString &key,const QImage &,int attemptedSide);
}
