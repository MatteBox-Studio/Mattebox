#pragma once
#include <QString>
#include <QImage>
#include <QRect>
#include <QVariantMap>
#include "file_archive.h"
#include <functional>
#include <memory>
#include <atomic>
class QObject;

namespace DocumentPreview {
constexpr int CharacterLimit=10000;
using Cancellation=std::shared_ptr<std::atomic_bool>;
struct Result {
    QString text,error;
    QImage image;
    QSize sourceSize;
    bool markdown=false,html=false,truncated=false,complete=true,sourceUnavailable=false;
    quint64 bytesRead=0,sourceBytes=0;
};
// Worker-only, bounded read. No GUI object, external resource or document cache.
using Receipt=std::function<void(Result)>;
Result read(const QString &path,const Cancellation &cancel,const Receipt &initial={},int initialCharacters=1024,int imageSide=1024,const QRect &imageRegion={},int imageClassification=-1);
Result readBytes(const QByteArray &bytes,const QString &name,const Cancellation &cancel,int initialCharacters=1024);
void request(QObject *consumer,const QString &path,Receipt receipt,int initialCharacters=1024,int imageSide=1024,const QRect &imageRegion={},bool preserveRunningRegion=false);
void requestArchiveMember(QObject *consumer,FileArchive::Request archive,const QString &member,Receipt receipt,int initialCharacters=1024);
void cancel(QObject *consumer);
int activeRequests();
int pendingRequests();
}
