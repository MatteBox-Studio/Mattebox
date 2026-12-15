#include <QImage>
#include "file_exr_thumbnail.h"
#include "file_native_image.h"
#include "native_bitmap_image.h"
#include "file_types.h"
#include <QImageReader>
#include <QVariantMap>
#include <QFileInfo>
#include <QDateTime>
#include <QDir>
#include <QBuffer>
#include <QFile>
#include <QUrl>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <QMimeDatabase>
#include <QScopeGuard>
#include <QLocale>
#include <cmath>
#include <cstring>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#elif defined(Q_OS_LINUX)
#include <png.h>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QEventLoop>
#include <QTimer>
namespace {
QImage desktopThumbnail(const QString &path,const QByteArray &uri,qint64 modified,int side){
    QFile file(path);if(!file.open(QIODevice::ReadOnly)||file.size()>2*1024*1024)return {};
    auto *png=png_create_read_struct(PNG_LIBPNG_VER_STRING,nullptr,[](png_structp context,png_const_charp){png_longjmp(context,1);},[](png_structp,png_const_charp){});
    if(!png)return {};auto *info=png_create_info_struct(png);
    if(!info){png_destroy_read_struct(&png,nullptr,nullptr);return {};}
    const auto cleanup=qScopeGuard([&]{png_destroy_read_struct(&png,&info,nullptr);});
    if(setjmp(png_jmpbuf(png)))return {};
    png_set_user_limits(png,1024,1024);png_set_chunk_malloc_max(png,65536);png_set_chunk_cache_max(png,32);
    png_set_read_fn(png,&file,[](png_structp context,png_bytep output,png_size_t count){
        auto *input=static_cast<QFile *>(png_get_io_ptr(context));if(input->read(reinterpret_cast<char *>(output),qint64(count))!=qint64(count))png_error(context,"Incomplete thumbnail");
    });
    png_read_png(png,info,PNG_TRANSFORM_EXPAND|PNG_TRANSFORM_STRIP_16|PNG_TRANSFORM_GRAY_TO_RGB,nullptr);
    png_textp text=nullptr;const auto count=png_get_text(png,info,&text,nullptr);QByteArray storedUri,storedTime;
    for(int i=0;i<count;++i){
        if(qstrcmp(text[i].key,"Thumb::URI")==0)storedUri=QByteArray(text[i].text);
        else if(qstrcmp(text[i].key,"Thumb::MTime")==0)storedTime=QByteArray(text[i].text);
    }
    bool valid=false;const auto time=QLocale::c().toDouble(QString::fromLatin1(storedTime),&valid);
    if(storedUri!=uri||!valid||!std::isfinite(time)||std::floor(time)!=modified)return {};
    const auto channels=png_get_channels(png,info);if(channels!=3&&channels!=4)return {};
    const int width=int(png_get_image_width(png,info)),height=int(png_get_image_height(png,info));
    QImage result(width,height,channels==4?QImage::Format_RGBA8888:QImage::Format_RGB888);if(result.isNull())return {};
    const auto rows=png_get_rows(png,info);for(int y=0;y<height;++y)memcpy(result.scanLine(y),rows[y],size_t(width*channels));
    return result.scaled(side,side,Qt::KeepAspectRatio,Qt::SmoothTransformation);
}
class ThumbnailReply final:public QObject {
    Q_OBJECT
public:
    uint handle=0;QString uri;QEventLoop loop;
public slots:
    void ready(uint current,const QStringList &paths){if(current==handle&&paths.contains(uri))loop.quit();}
    void finished(uint current){if(current==handle)loop.quit();}
    void failed(uint current,const QStringList &,int,const QString &){if(current==handle)loop.quit();}
};
}
#endif

// Runs only in the existing bounded native helper process. A stalled system
// thumbnail provider is killed with that helper, never kept in the UI worker.
QVariantMap fileShellThumbnail(const QString &path,int side){
    const QVariantMap failure{{"ok",false}};
    if(path.startsWith("//")||path.startsWith("\\\\")||!QFileInfo(path).isFile())return failure;
    QImage image;QVariantMap diagnostics;
    if(FileTypes::nativeImageReader(path)){
        image=FileNativeImage::thumbnail(path,side,&diagnostics);
        if(image.isNull())return {{"ok",false},{"diagnostics",diagnostics}};
    }else {
#ifdef Q_OS_WIN
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(initialized))return failure;
    const auto uninitialize=qScopeGuard([]{CoUninitialize();});
    Microsoft::WRL::ComPtr<IShellItemImageFactory> factory;
    const auto native=QDir::toNativeSeparators(path);
    if(FAILED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(native.utf16()),nullptr,IID_PPV_ARGS(&factory))))return failure;
    HBITMAP bitmap=nullptr;
    if(FAILED(factory->GetImage(SIZE{side,side},SIIGBF_THUMBNAILONLY|SIIGBF_BIGGERSIZEOK,&bitmap))||!bitmap)return failure;
    const auto release=qScopeGuard([&]{DeleteObject(bitmap);});image=NativeBitmapImage::fromHandle(bitmap,4096);
#elif defined(Q_OS_LINUX)
    const auto uri=QUrl::fromLocalFile(path).toEncoded();
    const auto name=QString::fromLatin1(QCryptographicHash::hash(uri,QCryptographicHash::Md5).toHex())+".png";
    const auto cache=QDir(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)).filePath("thumbnails");
    const auto cached=[&]()->QImage{
        for(const auto *bucket:{"large","normal","x-large"}){
            const auto thumbnail=QDir(cache).filePath(QString::fromLatin1(bucket)+'/'+name);
            const auto decoded=desktopThumbnail(thumbnail,uri,QFileInfo(path).lastModified().toSecsSinceEpoch(),side);
            if(!decoded.isNull())return decoded;
        }return {};
    };
    image=cached();
    if(image.isNull()){
        const QString service="org.freedesktop.thumbnails.Thumbnailer1",object="/org/freedesktop/thumbnails/Thumbnailer1";
        auto bus=QDBusConnection::sessionBus();if(!bus.isConnected())return failure;
        ThumbnailReply reply;reply.uri=QString::fromUtf8(uri);
        bus.connect(service,object,service,"Ready",&reply,SLOT(ready(uint,QStringList)));
        bus.connect(service,object,service,"Finished",&reply,SLOT(finished(uint)));
        bus.connect(service,object,service,"Error",&reply,SLOT(failed(uint,QStringList,int,QString)));
        auto request=QDBusMessage::createMethodCall(service,object,service,"Queue");
        request.setArguments({QStringList{reply.uri},QStringList{QMimeDatabase().mimeTypeForFile(path,QMimeDatabase::MatchExtension).name()},QString(side>128?"large":"normal"),QString("foreground"),uint(0)});
        const QDBusReply<uint> queued(bus.call(request,QDBus::Block,1500));if(!queued.isValid())return failure;
        reply.handle=queued.value();image=cached();
        if(image.isNull()){
            // Provider IPC has a resource deadline; no UI/layout timing depends on it.
            QTimer deadline;deadline.setSingleShot(true);QObject::connect(&deadline,&QTimer::timeout,&reply.loop,&QEventLoop::quit);deadline.start(2000);
            reply.loop.exec();image=cached();
        }
        if(image.isNull()){auto cancel=QDBusMessage::createMethodCall(service,object,service,"Dequeue");cancel.setArguments({reply.handle});bus.send(cancel);}
    }
#else
    return failure;
#endif
    }
    if(image.isNull())return failure;
    if(image.width()>side||image.height()>side)image=image.scaled(side,side,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);
    if(!image.save(&buffer,"PNG")||png.size()>384*1024)return failure;
    QVariantMap result{{"ok",true},{"image",QString::fromLatin1(png.toBase64())}};
    if(!diagnostics.isEmpty())result.insert("diagnostics",diagnostics);
    return result;
}
#ifdef Q_OS_LINUX
#include "file_shell_thumbnails.moc"
#endif
