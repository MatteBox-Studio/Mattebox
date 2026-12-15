#include "file_image_preview.h"
#include "file_native_image.h"
#include "file_types.h"
#include "file_thumbnail_cache.h"
#include "file_png_stream.h"
#include "file_bmp_stream.h"
#include "mapped_raster.h"
#include "background_process.h"
#include "generated_application_info.h"
#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QImageIOHandler>
#include <QJsonDocument>
#include <QProcess>
#include <QPointer>
#include <QtEndian>
#include <utility>
#include <cstring>
#include <limits>

namespace {constexpr quint32 magic=0x43524631;}
QSize FileImagePreview::sourceSize(const QString &path){
    if(FileTypes::nativeImageReader(path))return FileNativeImage::size(path);
    QImageReader reader(path);reader.setAutoTransform(true);auto size=reader.size();
    if(reader.format()=="bmp"&&size.width()>0&&size.height()<0&&size.height()!=std::numeric_limits<int>::min())
        size.setHeight(-size.height());
    return size;
}
bool FileImagePreview::Receiver::append(const char *data,qsizetype size){
    if(m_invalid||size<0||(!data&&size)){m_invalid=true;return false;}if(!size)return true;
    if(m_header.size()<20){
        const auto count=qMin(size,qsizetype(20-m_header.size()));m_header.append(data,count);data+=count;size-=count;
        if(m_header.size()<20)return true;
        const auto *header=reinterpret_cast<const uchar *>(m_header.constData());
        const auto signature=qFromBigEndian<quint32>(header),width=qFromBigEndian<quint32>(header+4),height=qFromBigEndian<quint32>(header+8);
        const auto sourceWidth=qFromBigEndian<quint32>(header+12),sourceHeight=qFromBigEndian<quint32>(header+16);
        if(signature!=magic||!width||!height||width>MaximumSide||height>MaximumSide||!sourceWidth||!sourceHeight||sourceWidth>1048576||sourceHeight>1048576||quint64(width)*height>MaximumPixels){m_invalid=true;return false;}
        m_image=MappedRaster::allocate(QSize(int(width),int(height)),QImage::Format_ARGB32_Premultiplied,qint64(MaximumPixels)*4,MappedRaster::Domain::ImagePreview);
        if(m_image.isNull()){m_invalid=true;return false;}m_sourceSize=QSize(int(sourceWidth),int(sourceHeight));
    }
    if(size>m_image.sizeInBytes()-m_received){m_invalid=true;m_image={};return false;}
    if(size){std::memcpy(m_image.bits()+m_received,data,size_t(size));m_received+=size;}
    return true;
}
QImage FileImagePreview::Receiver::finish(QSize *sourceSize){
    if(m_invalid||m_header.size()!=20||m_image.isNull()||m_received!=m_image.sizeInBytes()){m_image={};return {};}
    if(sourceSize)*sourceSize=m_sourceSize;m_image.setColorSpace(QColorSpace(QColorSpace::SRgb));return std::move(m_image);
}
QImage FileImagePreview::decodeInHelper(const QString &path,int side,QSize *sourceSize,const QRect &region,const std::atomic_bool *cancel){
    if(!qApp||(!qApp->arguments().contains("--file-shell-host")&&!qApp->arguments().contains("--file-image-preview-host"))||side<1||side>MaximumSide)return {};
    const auto normalized=QDir::fromNativeSeparators(path);
    if(!QDir::isAbsolutePath(normalized)||normalized.startsWith("//"))return {};
    const QFileInfo file(path);if(!file.isFile())return {};
    QImageReader::setAllocationLimit(128);
    QImageReader reader(path);reader.setAutoTransform(true);
    const bool native=FileTypes::nativeImageReader(path);
    const auto size=FileImagePreview::sourceSize(path);
    if(!size.isValid()||size.width()>1048576||size.height()>1048576)return {};
    const QRect requested=region.isNull()?QRect(QPoint(),size):region;
    if(requested.isEmpty()||!QRect(QPoint(),size).contains(requested))return {};
    auto target=requested.width()>side||requested.height()>side?requested.size().scaled(side,side,Qt::KeepAspectRatio):requested.size();
    if(qint64(target.width())*target.height()>MaximumPixels){
        const qreal factor=qSqrt(qreal(MaximumPixels)/(qreal(target.width())*target.height()));
        target=QSize(qMax(1,qFloor(target.width()*factor)),qMax(1,qFloor(target.height()*factor)));
    }
    const bool scalable=!native&&reader.supportsOption(QImageIOHandler::ScaledSize);
    const qint64 sourcePixels=qint64(size.width())*size.height();if(sourcePixels>256*1024*1024)return {};
    const bool premultiplyBeforeScaling=!native && region.isNull() && target!=size && reader.format()=="png"
        && (reader.imageFormat()==QImage::Format_ARGB32 || sourcePixels>MaximumPixels)
        && reader.transformation()==QImageIOHandler::TransformationNone
        && !scalable;
    QImage image;
    if(cancel&&cancel->load())return {};
    if(native)image=region.isNull()?FileNativeImage::preview(path,side):FileNativeImage::previewRegion(path,region,side,nullptr,cancel);
    if(native&&image.isNull())return {};
    if(!native&&!region.isNull()&&reader.format()=="png")image=FilePngStream::readRegion(path,size,region,target,cancel);
    if(!native&&!region.isNull()&&reader.format()=="bmp")image=FileBmpStream::readRegion(path,size,region,target,cancel);
    if(!native&&!region.isNull()&&image.isNull()&&reader.supportsOption(QImageIOHandler::ClipRect)){
        reader.setClipRect(region);image=reader.read();
        if(!image.isNull()&&image.size()!=target)image=image.scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    }
    // Some installed plugins cannot decode a region. Admit only a small source
    // under a separate allocation ceiling in this disposable helper.
    if(!native&&!region.isNull()&&image.isNull()&&(reader.format()=="tiff"||reader.format()=="webp")
       &&sourcePixels<=1024*1024&&(!cancel||!cancel->load())){
        QImageReader::setAllocationLimit(16);
        auto source=reader.read();
        QImageReader::setAllocationLimit(128);
        if(!source.isNull()&&source.size()==size&&(!cancel||!cancel->load())){
            image=source.copy(region);source={};
            if(!image.isNull()&&image.size()!=target)image=image.scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
        }
    }
    if(!native&&!region.isNull()&&image.isNull())return {};
    if(premultiplyBeforeScaling)image=FilePngStream::read(path,size,target,cancel);
    const bool streamed=!image.isNull();
    if(!native&&!streamed&&!scalable&&sourcePixels>MaximumPixels)return {};
    if(!native&&region.isNull()&&!premultiplyBeforeScaling)reader.setScaledSize(target);
    if(!streamed)image=reader.read();if(image.isNull())return {};
    if(premultiplyBeforeScaling&&!streamed){
        // Qt's smooth scaler uses premultiplied pixels. Give it the same
        // representation in the uniquely owned buffer to avoid a full copy.
        image=std::move(image).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        image=image.scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    }
    if(image.width()>side||image.height()>side)image=image.scaled(side,side,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    const QColorSpace srgb(QColorSpace::SRgb);
    if(image.colorSpace().isValid()&&image.colorSpace()!=srgb)image.convertToColorSpace(srgb);
    image=std::move(image).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    image.setColorSpace(srgb);
    if(image.isNull())return {};
    if(sourceSize)*sourceSize=size;
    return image;
}
QByteArray FileImagePreview::replyHeader(const QImage &image,const QSize &sourceSize){
    if(image.isNull()||image.format()!=QImage::Format_ARGB32_Premultiplied||image.width()>MaximumSide||image.height()>MaximumSide||
       qint64(image.width())*image.height()>MaximumPixels||!sourceSize.isValid()||sourceSize.width()>1048576||sourceSize.height()>1048576)return {};
    QByteArray header(20,Qt::Uninitialized);auto *bytes=reinterpret_cast<uchar *>(header.data());
    qToBigEndian(magic,bytes);qToBigEndian(quint32(image.width()),bytes+4);qToBigEndian(quint32(image.height()),bytes+8);
    qToBigEndian(quint32(sourceSize.width()),bytes+12);qToBigEndian(quint32(sourceSize.height()),bytes+16);
    return header;
}
QImage FileImagePreview::fromReply(const QByteArray &reply,QSize *sourceSize){
    if(reply.size()<20||reply.size()>MaximumReply)return {};
    QDataStream stream(reply);quint32 signature=0,width=0,height=0,sourceWidth=0,sourceHeight=0;stream>>signature>>width>>height>>sourceWidth>>sourceHeight;
    if(stream.status()!=QDataStream::Ok||signature!=magic||!width||!height||width>MaximumSide||height>MaximumSide||
       !sourceWidth||!sourceHeight||sourceWidth>1048576||sourceHeight>1048576||quint64(width)*height>MaximumPixels||
       reply.size()!=20+qint64(width)*height*4)return {};
    QImage image=MappedRaster::allocate(QSize(int(width),int(height)),QImage::Format_ARGB32_Premultiplied,
        qint64(MaximumPixels)*4,MappedRaster::Domain::ImagePreview);
    if(image.isNull())return {};
    for(int row=0;row<image.height();++row)
        std::memcpy(image.scanLine(row),reply.constData()+20+qint64(row)*width*4,size_t(width)*4);
    if(sourceSize)*sourceSize=QSize(int(sourceWidth),int(sourceHeight));
    image.setColorSpace(QColorSpace(QColorSpace::SRgb));return image;
}

FileImagePreviewSession::FileImagePreviewSession(QObject *parent):QObject(parent),m_process(new QProcess(this)){
    BackgroundProcess::prepare(*m_process);
    connect(m_process,&QProcess::started,this,[this]{m_starting=false;pump();});
    connect(m_process,&QProcess::readyReadStandardOutput,this,[this]{receive();});
    connect(m_process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError){failed();});
    connect(m_process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int,QProcess::ExitStatus){failed();});
}
FileImagePreviewSession::~FileImagePreviewSession(){cancel();}
qint64 FileImagePreviewSession::helperProcessId()const{return m_process->processId();}
void FileImagePreviewSession::request(const QString &path,int side,const QRect &region,Receipt receipt){
    if(path.isEmpty()||side<1||side>FileImagePreview::MaximumSide||region.isEmpty()||!receipt)return;
    m_pending.clear();
    if(!m_nextId)++m_nextId;
    m_latestId=m_nextId;m_pending.append({m_nextId++,path,side,region,std::move(receipt)});
    ensureStarted();
}
void FileImagePreviewSession::cancel(){
    m_inflight.clear();m_pending.clear();m_frameHeader.clear();m_receiver={};m_frameId=0;m_frameRemaining=0;m_starting=false;
    if(m_process->state()!=QProcess::NotRunning){m_process->kill();m_process->waitForFinished(5000);}
}
void FileImagePreviewSession::ensureStarted(){
    if(m_process->state()==QProcess::Running){pump();return;}
    if(m_starting)return;m_starting=true;QString name=QString::fromLatin1(ApplicationInfo::product);
#ifdef Q_OS_WIN
    name+=".exe";
#endif
    m_process->start(QDir(QCoreApplication::applicationDirPath()).filePath(name),{"--file-image-preview-host"});
}
void FileImagePreviewSession::pump(){
    while(m_process->state()==QProcess::Running&&m_inflight.isEmpty()&&!m_pending.isEmpty()){
        auto demand=m_pending.takeFirst();
        QVariantMap request{{"id",demand.id},{"operation","imagePreview"},{"directory",demand.path},{"side",demand.side},
            {"region",QVariantList{demand.region.x(),demand.region.y(),demand.region.width(),demand.region.height()}}};
        auto frame=QJsonDocument::fromVariant(request).toJson(QJsonDocument::Compact);frame.append('\n');
        if(frame.size()>1024*1024||m_process->write(frame)!=frame.size()){failed();return;}
        m_inflight.insert(demand.id,std::move(demand));
    }
}
void FileImagePreviewSession::receive(){
    while(m_process->bytesAvailable()>0){
        if(!m_frameId){
            m_frameHeader+=m_process->read(8-m_frameHeader.size());
            if(m_frameHeader.size()<8)return;
            const auto *header=reinterpret_cast<const uchar *>(m_frameHeader.constData());
            m_frameId=qFromBigEndian<quint32>(header);m_frameRemaining=qFromBigEndian<quint32>(header+4);
            m_frameHeader.clear();
            if(!m_frameId||m_frameRemaining>FileImagePreview::MaximumReply||!m_inflight.contains(m_frameId)||
               (m_frameRemaining&&m_frameRemaining<20)){failed();return;}
        }
        if(m_frameRemaining){
            const auto chunk=m_process->read(qMin<qint64>(m_frameRemaining,16*1024));
            if(chunk.isEmpty())return;
            if(!m_receiver.append(chunk.constData(),chunk.size())){failed();return;}
            m_frameRemaining-=quint32(chunk.size());
            if(m_frameRemaining)continue;
        }
        const auto id=m_frameId;m_frameId=0;
        auto completed=m_inflight.take(id);QSize source;auto image=m_receiver.finish(&source);m_receiver={};
        QPointer<FileImagePreviewSession> guard(this);
        if(completed.receipt&&(!image.isNull()||id==m_latestId))completed.receipt(std::move(image),source,completed.region);
        if(!guard)return;
        pump();
    }
}
void FileImagePreviewSession::failed(){
    if(m_failing)return;m_failing=true;
    Demand latest;
    if(m_inflight.contains(m_latestId))latest=m_inflight.value(m_latestId);
    else if(!m_pending.isEmpty()&&m_pending.constLast().id==m_latestId)latest=m_pending.constLast();
    if(m_process->state()!=QProcess::NotRunning){m_process->kill();m_process->waitForFinished(5000);}
    m_frameHeader.clear();m_receiver={};m_frameId=0;m_frameRemaining=0;m_starting=false;m_inflight.clear();
    m_pending.clear();
    m_failing=false;
    if(latest.receipt)latest.receipt({}, {}, latest.region);
}
