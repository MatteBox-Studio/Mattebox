#pragma once
#include <QByteArray>
#include <QImage>
#include <QString>
#include <QRect>
#include <QObject>
#include <QHash>
#include <QList>
#include <functional>
class QProcess;

// Same Qt decoder and pixel normalization as local previews; only the bounded
// final raster crosses the disposable helper boundary, without base64 copies.
namespace FileImagePreview {
constexpr int MaximumSide=16384;
constexpr int MaximumPixels=16*1024*1024;
constexpr int MaximumReply=20+MaximumPixels*4;
class Receiver {
public:
    bool append(const char *data,qsizetype size);
    QImage finish(QSize *sourceSize=nullptr);
private:
    QByteArray m_header;
    QImage m_image;
    QSize m_sourceSize;
    qsizetype m_received=0;
    bool m_invalid=false;
};
QImage decodeInHelper(const QString &path,int side,QSize *sourceSize,const QRect &region={},const std::atomic_bool *cancel=nullptr);
QByteArray replyHeader(const QImage &image,const QSize &sourceSize);
QImage fromReply(const QByteArray &reply,QSize *sourceSize=nullptr);
QSize sourceSize(const QString &path);
}

class FileImagePreviewSession final:public QObject {
public:
    using Receipt=std::function<void(QImage,QSize,QRect)>;
    explicit FileImagePreviewSession(QObject *parent=nullptr);
    ~FileImagePreviewSession()override;
    void request(const QString &path,int side,const QRect &region,Receipt receipt);
    void cancel();
    qint64 helperProcessId()const;
    int activeRequests()const{return m_inflight.size();}
private:
    struct Demand {quint32 id=0;QString path;int side=0;QRect region;Receipt receipt;};
    void ensureStarted();
    void pump();
    void receive();
    void failed();
    QProcess *m_process;
    QHash<quint32,Demand> m_inflight;
    QList<Demand> m_pending;
    QByteArray m_frameHeader;
    FileImagePreview::Receiver m_receiver;
    quint32 m_frameId=0;
    quint32 m_frameRemaining=0;
    quint32 m_nextId=1;
    quint32 m_latestId=0;
    bool m_starting=false;
    bool m_failing=false;
};
