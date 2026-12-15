#include "file_png_stream.h"
#include "file_stream_scale.h"
#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QDir>
#include <QLockFile>
#include <QStorageInfo>
#include <QUuid>
#include <QVector>
#include <QThreadPool>
#include <QRunnable>
#include <QtCore/qscopeguard.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#ifdef Q_OS_WIN
#include <QtPng/png.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#else
#include <png.h>
#include <unistd.h>
#endif

namespace FilePngStream {
bool tryStartBacking(QThreadPool &pool,QRunnable *task){
    if(!task)return false;
    task->setAutoDelete(true);
    if(pool.tryStart(task))return true;
    delete task;return false;
}
namespace {
constexpr qint64 BackingLimit=256ll*1024*1024;
constexpr qint64 FreeSpaceReserve=768ll*1024*1024;
struct PngBacking {
    QString path;qint64 sourceBytes=0,modified=0;QSize size;std::unique_ptr<QFile> file;std::unique_ptr<QLockFile> admission;
    bool matches(const QFileInfo &info,const QSize &dimensions)const{
        return file&&file->isOpen()&&path==info.absoluteFilePath()&&sourceBytes==info.size()&&
            modified==info.lastModified().toMSecsSinceEpoch()&&size==dimensions;
    }
};
std::mutex backingMutex;
std::shared_ptr<PngBacking> backing;
QString backingSource;
qint64 backingSourceBytes=-1,backingSourceModified=-1;
quint64 backingGeneration=0;

std::unique_ptr<QFile> temporaryBacking(){
#ifdef Q_OS_WIN
    const auto failure=[](const char *stage,DWORD error){
        if(qEnvironmentVariableIsSet("FRAME_IMAGE_PREVIEW_TRACE"))qWarning("PNG backing %s failed: %lu",stage,static_cast<unsigned long>(error));
    };
    HANDLE handle=INVALID_HANDLE_VALUE;
    for(int attempt=0;attempt<4;++attempt){
        const auto path=QDir::temp().filePath("crf-image-preview-"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".rgba");
        handle=CreateFileW(reinterpret_cast<const wchar_t *>(path.utf16()),GENERIC_READ|GENERIC_WRITE|DELETE,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,CREATE_NEW,
            FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
        if(handle!=INVALID_HANDLE_VALUE)break;
        const auto error=GetLastError();if(error!=ERROR_FILE_EXISTS&&error!=ERROR_ALREADY_EXISTS){failure("create",error);return {};}
    }
    if(handle==INVALID_HANDLE_VALUE){failure("collision",GetLastError());return {};}
    const int descriptor=_open_osfhandle(reinterpret_cast<intptr_t>(handle),_O_BINARY);
    if(descriptor==-1){const auto error=GetLastError();CloseHandle(handle);failure("descriptor",error);return {};}
    auto file=std::make_unique<QFile>();
    if(!file->open(descriptor,QIODevice::ReadWrite,QFileDevice::AutoCloseHandle)){const auto error=GetLastError();_close(descriptor);failure("qfile",error);return {};}
    return file;
#else
    auto file=std::make_unique<QTemporaryFile>(QDir::temp().filePath("crf-image-preview-XXXXXX.rgba"));
    if(!file->open())return {};
    if(::unlink(QFile::encodeName(file->fileName()).constData())!=0)return {};
    static_cast<QTemporaryFile *>(file.get())->setAutoRemove(false);
    return file;
#endif
}

void buildBacking(const QString &path,const QSize &source){
    const bool trace=qEnvironmentVariableIsSet("FRAME_IMAGE_PREVIEW_TRACE");
    const qint64 rasterBytes=qint64(source.width())*source.height()*4;
    if(trace)qInfo("PNG backing begin: %lld",static_cast<long long>(rasterBytes));
    if(rasterBytes<1||rasterBytes>BackingLimit){if(trace)qInfo("PNG backing rejected by size");return;}
    const QFileInfo requested(path);
    quint64 generation;
    {
        std::lock_guard lock(backingMutex);
        if(backingSource!=requested.absoluteFilePath())return;
        if(backing&&backing->matches(requested,source))return;
        generation=backingGeneration;
    }
    const auto cancelled=[&]{std::lock_guard lock(backingMutex);return generation!=backingGeneration;};
    QStorageInfo storage(QDir::tempPath());storage.refresh();if(storage.bytesAvailable()<rasterBytes+FreeSpaceReserve){if(trace)qInfo("PNG backing rejected by free space");return;}
    auto admission=std::make_unique<QLockFile>(QDir::temp().filePath("crf-image-preview-backing.lock"));
    if(!admission->tryLock(0)){if(trace)qInfo("PNG backing rejected by admission lock: %d",int(admission->error()));return;}
    QFile input(path);const QFileInfo identity(input);if(!input.open(QIODevice::ReadOnly))return;
    auto output=temporaryBacking();if(!output||!output->resize(0)){if(trace)qInfo("PNG backing temporary file unavailable");return;}
    png_structp png=png_create_read_struct(PNG_LIBPNG_VER_STRING,nullptr,nullptr,nullptr);if(!png)return;
    png_infop info=png_create_info_struct(png);if(!info){png_destroy_read_struct(&png,nullptr,nullptr);return;}
    const auto release=qScopeGuard([&]{png_destroy_read_struct(&png,&info,nullptr);});
    if(setjmp(png_jmpbuf(png)))return;
    png_set_user_limits(png,1048576,1048576);png_set_chunk_cache_max(png,4);png_set_chunk_malloc_max(png,512*1024);
    png_set_read_fn(png,&input,[](png_structp state,png_bytep destination,png_size_t count){
        auto *file=static_cast<QFile *>(png_get_io_ptr(state));
        if(count>png_size_t(std::numeric_limits<qint64>::max())||file->read(reinterpret_cast<char *>(destination),qint64(count))!=qint64(count))png_error(state,"read failed");
    });
    png_read_info(png,info);
    if(png_get_image_width(png,info)!=png_uint_32(source.width())||png_get_image_height(png,info)!=png_uint_32(source.height())||
       png_get_interlace_type(png,info)!=PNG_INTERLACE_NONE){if(trace)qInfo("PNG backing rejected by dimensions or interlace");return;}
    const int colorType=png_get_color_type(png,info),depth=png_get_bit_depth(png,info);
    if(depth==16)png_set_strip_16(png);
    if(colorType==PNG_COLOR_TYPE_PALETTE)png_set_palette_to_rgb(png);
    if(colorType==PNG_COLOR_TYPE_GRAY&&depth<8)png_set_expand_gray_1_2_4_to_8(png);
    if(png_get_valid(png,info,PNG_INFO_tRNS))png_set_tRNS_to_alpha(png);
    if(colorType==PNG_COLOR_TYPE_GRAY||colorType==PNG_COLOR_TYPE_GRAY_ALPHA)png_set_gray_to_rgb(png);
    if(!(colorType&PNG_COLOR_MASK_ALPHA)&&!png_get_valid(png,info,PNG_INFO_tRNS))png_set_add_alpha(png,0xff,PNG_FILLER_AFTER);
    png_read_update_info(png,info);if(png_get_channels(png,info)!=4||png_get_rowbytes(png,info)!=png_size_t(source.width())*4)return;
    QByteArray row(source.width()*4,Qt::Uninitialized);
    for(int y=0;y<source.height();++y){
        if(cancelled())return;
        png_read_row(png,reinterpret_cast<png_bytep>(row.data()),nullptr);
        if(output->write(row)!=row.size()){if(trace)qInfo("PNG backing row write failed: %d",y);return;}
    }
    png_read_end(png,info);if(!output->flush()||output->size()!=rasterBytes)return;
    auto ready=std::make_shared<PngBacking>();ready->path=identity.absoluteFilePath();ready->sourceBytes=identity.size();
    ready->modified=identity.lastModified().toMSecsSinceEpoch();ready->size=source;ready->file=std::move(output);ready->admission=std::move(admission);
    std::lock_guard lock(backingMutex);
    if(generation!=backingGeneration||!ready->matches(QFileInfo(path),source))return;
    backing=std::move(ready);if(trace)qInfo("PNG backing published");
}

QImage readBacking(const std::shared_ptr<PngBacking> &source,const QRect &region,const QSize &target,const std::atomic_bool *cancel){
    if(!source||!source->file||!source->file->isOpen())return {};
    QByteArray row(region.width()*4,Qt::Uninitialized);
    return FileStreamScale::read(region.size(),target,QImage::Format_ARGB32_Premultiplied,[&](int y,QRgb *pixels){
        const qint64 offset=(qint64(region.y()+y)*source->size.width()+region.x())*4;
        if(!source->file->seek(offset)||source->file->read(row.data(),row.size())!=row.size())return false;
        const auto *rgba=reinterpret_cast<const uchar *>(row.constData());
        for(int x=0;x<region.width();++x)pixels[x]=qPremultiply(qRgba(rgba[x*4],rgba[x*4+1],rgba[x*4+2],rgba[x*4+3]));
        return true;
    },cancel);
}
}

void selectRegionBackingSource(const QString &path){
    const QFileInfo info(path);
    const auto selected=path.isEmpty()?QString():info.absoluteFilePath();
    const auto bytes=path.isEmpty()?-1:info.size();
    const auto modified=path.isEmpty()?-1:info.lastModified().toMSecsSinceEpoch();
    std::lock_guard lock(backingMutex);
    if(selected==backingSource&&bytes==backingSourceBytes&&modified==backingSourceModified)return;
    backingSource=selected;backingSourceBytes=bytes;backingSourceModified=modified;
    ++backingGeneration;backing.reset();
}
void prepareRegionBacking(const QString &path,const QSize &source){buildBacking(path,source);}

QImage readRegion(const QString &path,const QSize &source,const QRect &region,const QSize &target,const std::atomic_bool *cancel,bool untaggedOnly){
    if(!source.isValid()||!target.isValid()||region.isEmpty()||!QRect(QPoint(),source).contains(region)||
       qint64(source.width())*4>4*1024*1024||qint64(target.width())*target.height()*4>64*1024*1024)return {};
    const QFileInfo identity(path);
    std::shared_ptr<PngBacking> ready;
    {std::lock_guard lock(backingMutex);if(!untaggedOnly&&backing&&backing->matches(identity,source))ready=backing;}
    if(ready)return readBacking(ready,region,target,cancel);
    if(cancel&&cancel->load())return {};
    QFile input(path);if(!input.open(QIODevice::ReadOnly))return {};
    png_structp png=png_create_read_struct(PNG_LIBPNG_VER_STRING,nullptr,nullptr,nullptr);if(!png)return {};
    png_infop info=png_create_info_struct(png);if(!info){png_destroy_read_struct(&png,nullptr,nullptr);return {};}
    const auto release=qScopeGuard([&]{png_destroy_read_struct(&png,&info,nullptr);});
    if(setjmp(png_jmpbuf(png)))return {};
    png_set_user_limits(png,1048576,1048576);png_set_chunk_cache_max(png,4);png_set_chunk_malloc_max(png,512*1024);
    png_set_read_fn(png,&input,[](png_structp state,png_bytep destination,png_size_t count){
        auto *file=static_cast<QFile *>(png_get_io_ptr(state));
        if(count>png_size_t(std::numeric_limits<qint64>::max())||file->read(reinterpret_cast<char *>(destination),qint64(count))!=qint64(count))png_error(state,"read failed");
    });
    png_read_info(png,info);
    if(untaggedOnly&&png_get_valid(png,info,PNG_INFO_gAMA|PNG_INFO_cHRM|PNG_INFO_iCCP|PNG_INFO_sRGB|PNG_INFO_tRNS
#ifdef PNG_INFO_eXIf
        |PNG_INFO_eXIf
#endif
    ))return {};
    if(png_get_image_width(png,info)!=png_uint_32(source.width())||png_get_image_height(png,info)!=png_uint_32(source.height())||
       png_get_interlace_type(png,info)!=PNG_INTERLACE_NONE)return {};
    const int colorType=png_get_color_type(png,info),depth=png_get_bit_depth(png,info);
    if(depth==16)png_set_strip_16(png);
    if(colorType==PNG_COLOR_TYPE_PALETTE)png_set_palette_to_rgb(png);
    if(colorType==PNG_COLOR_TYPE_GRAY&&depth<8)png_set_expand_gray_1_2_4_to_8(png);
    if(png_get_valid(png,info,PNG_INFO_tRNS))png_set_tRNS_to_alpha(png);
    if(colorType==PNG_COLOR_TYPE_GRAY||colorType==PNG_COLOR_TYPE_GRAY_ALPHA)png_set_gray_to_rgb(png);
    if(!(colorType&PNG_COLOR_MASK_ALPHA)&&!png_get_valid(png,info,PNG_INFO_tRNS))png_set_add_alpha(png,0xff,PNG_FILLER_AFTER);
    png_read_update_info(png,info);
    if(png_get_channels(png,info)!=4)return {};
    QByteArray row(qsizetype(png_get_rowbytes(png,info)),Qt::Uninitialized);
    if(row.size()!=qsizetype(source.width())*4)return {};
    int nextSource=0;
    auto output=FileStreamScale::read(region.size(),target,QImage::Format_ARGB32_Premultiplied,[&](int y,QRgb *pixels){
        const int wanted=region.y()+y;if(wanted<nextSource)return false;
        if(setjmp(png_jmpbuf(png)))return false;
        while(nextSource<=wanted){if(cancel&&cancel->load())return false;png_read_row(png,reinterpret_cast<png_bytep>(row.data()),nullptr);++nextSource;}
        const auto *rgba=reinterpret_cast<const uchar *>(row.constData()+qsizetype(region.x())*4);
        for(int x=0;x<region.width();++x)pixels[x]=qPremultiply(qRgba(rgba[x*4],rgba[x*4+1],rgba[x*4+2],rgba[x*4+3]));
        return true;
    },cancel);
    if(output.isNull())return {};
    if(setjmp(png_jmpbuf(png)))return {};
    while(nextSource<source.height()){if(cancel&&cancel->load())return {};png_read_row(png,reinterpret_cast<png_bytep>(row.data()),nullptr);++nextSource;}
    png_read_end(png,info);
    return output;
}

QImage read(const QString &path,const QSize &source,const QSize &target,const std::atomic_bool *cancel){
    if(!source.isValid()||!target.isValid())return {};
    if(source.width()%target.width()||source.height()%target.height())
        return readRegion(path,source,QRect(QPoint(),source),target,cancel,true);
    const int factor=source.width()/target.width();
    if(factor<2||factor>256||source.height()/target.height()!=factor||qint64(source.width())*4>1024*1024||
       qint64(target.width())*target.height()*4>64*1024*1024)return {};
    const bool largeBand=qint64(source.width())*factor*4>2*1024*1024;
    if(largeBand&&((factor&(factor-1))||target.width()>4096))return {};
    QFile input(path);if(!input.open(QIODevice::ReadOnly))return {};
    QImage band;if(!largeBand)band=QImage(source.width(),factor,QImage::Format_ARGB32_Premultiplied);
    QImage output=QImage(target,QImage::Format_ARGB32_Premultiplied);
    struct Sum {quint32 red=0,green=0,blue=0,alpha=0;};QVector<Sum> sums;if(largeBand)sums.resize(target.width());
    png_structp png=png_create_read_struct(PNG_LIBPNG_VER_STRING,nullptr,nullptr,nullptr);if(!png)return {};
    png_infop info=png_create_info_struct(png);if(!info){png_destroy_read_struct(&png,nullptr,nullptr);return {};}
    const auto release=qScopeGuard([&]{png_destroy_read_struct(&png,&info,nullptr);});
    if(setjmp(png_jmpbuf(png)))return {};
    png_set_user_limits(png,1048576,1048576);png_set_chunk_cache_max(png,4);png_set_chunk_malloc_max(png,512*1024);
    png_set_read_fn(png,&input,[](png_structp state,png_bytep destination,png_size_t count){
        auto *file=static_cast<QFile *>(png_get_io_ptr(state));
        if(count>png_size_t(std::numeric_limits<qint64>::max())||file->read(reinterpret_cast<char *>(destination),qint64(count))!=qint64(count))png_error(state,"read failed");
    });
    png_read_info(png,info);
    const int colorType=png_get_color_type(png,info);
    if(png_get_image_width(png,info)!=png_uint_32(source.width())||png_get_image_height(png,info)!=png_uint_32(source.height())||
       png_get_bit_depth(png,info)!=8||(colorType!=PNG_COLOR_TYPE_RGB&&colorType!=PNG_COLOR_TYPE_RGBA)||
       png_get_interlace_type(png,info)!=PNG_INTERLACE_NONE||
       png_get_valid(png,info,PNG_INFO_gAMA|PNG_INFO_cHRM|PNG_INFO_iCCP|PNG_INFO_sRGB|PNG_INFO_tRNS
#ifdef PNG_INFO_eXIf
           |PNG_INFO_eXIf
#endif
       ))return {};
    const int channels=colorType==PNG_COLOR_TYPE_RGBA?4:3;
    QByteArray row(source.width()*channels,Qt::Uninitialized);if((!largeBand&&band.isNull())||output.isNull()||row.isEmpty())return {};
    png_read_update_info(png,info);if(png_get_rowbytes(png,info)!=png_size_t(row.size()))return {};
    for(int y=0;y<target.height();++y){
        if(cancel&&cancel->load())return {};
        if(largeBand)std::fill(sums.begin(),sums.end(),Sum{});
        for(int line=0;line<factor;++line){
            if(cancel&&cancel->load())return {};
            png_read_row(png,reinterpret_cast<png_bytep>(row.data()),nullptr);
            const auto *rgba=reinterpret_cast<const uchar *>(row.constData());
            if(largeBand){for(int x=0;x<target.width();++x){auto &sum=sums[x];for(int offset=0;offset<factor;++offset){const int at=channels*(x*factor+offset);
                const auto pixel=qPremultiply(qRgba(rgba[at],rgba[at+1],rgba[at+2],channels==4?rgba[at+3]:255));
                sum.red+=qRed(pixel);sum.green+=qGreen(pixel);sum.blue+=qBlue(pixel);sum.alpha+=qAlpha(pixel);}}}
            else {auto *pixels=reinterpret_cast<QRgb *>(band.scanLine(line));
                for(int x=0;x<source.width();++x){const int at=channels*x;pixels[x]=qPremultiply(qRgba(rgba[at],rgba[at+1],rgba[at+2],channels==4?rgba[at+3]:255));}}
        }
        if(largeBand){auto *pixels=reinterpret_cast<QRgb *>(output.scanLine(y));const quint32 count=quint32(factor)*factor;
            for(int x=0;x<target.width();++x){const auto &sum=sums[x];pixels[x]=qRgba(sum.red/count,sum.green/count,sum.blue/count,sum.alpha/count);}}
        else {const auto scaled=band.scaled(QSize(target.width(),1),Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
            if(scaled.isNull())return {};std::memcpy(output.scanLine(y),scaled.constScanLine(0),size_t(target.width())*4);}
    }
    png_read_end(png,info);return output;
}
}
