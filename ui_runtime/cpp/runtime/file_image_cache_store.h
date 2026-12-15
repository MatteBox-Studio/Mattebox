#pragma once
#include <QByteArray>
#include <QImage>
#include <QList>
#include <QSet>
#include <QHash>
#include <QVariantMap>
#include <functional>
#include <atomic>
#include <memory>

// One encrypted raster-store implementation; each domain has its own quota,
// index, short slot names and eviction policy. All entry points are worker-only.
namespace FileImageCacheStore {
enum class Domain { Images, Icons };
constexpr qint64 ImageDiskLimit=128*1024*1024;
constexpr qint64 IconDiskLimit=4*1024*1024;
constexpr qint64 IconBatchRasterLimit=4*1024*1024;
struct Entry {QByteArray key,stamp;QImage image;int side=0;QVariantMap metadata;qint64 writtenMs=0;};
struct IndexEntry {QByteArray stamp;int side=0;};
struct IconRead {QByteArray key;int side=0;};
QHash<QByteArray,IndexEntry> index(Domain);
Entry read(Domain,const QByteArray &key,const QByteArray &stamp,int requestedSide,const QByteArray &legacyStamp={});
QList<Entry> readIcons(const QList<IconRead> &,const QByteArray &stamp,const std::shared_ptr<std::atomic_bool> &cancel={});
// Authenticated local pixels for a retained screen, not a source-validity claim.
Entry readPresentation(const QByteArray &key,int requestedSide);
bool write(Domain,const QByteArray &key,const QByteArray &stamp,const QImage &,int side,const QVariantMap &metadata={});
// Optional observer runs after copying one sealed record and releasing both locks.
QList<Entry> preload(Domain,const QByteArray &stamp,qint64 rasterBudget,int warmSide=64,const std::function<void()> &beforeDecode={},const std::function<void(const QList<Entry> &)> &beforeMigration={});
qint64 bytes(Domain);
bool clear(Domain);
}
