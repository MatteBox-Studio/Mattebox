#include "mapped_raster.h"
#include <QScopeGuard>
#include <array>
#include <atomic>
#include <new>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {
constexpr int domainCount=3;
std::array<std::atomic<qint64>,domainCount> bytes{};
struct Mapping {void *pixels=nullptr;qint64 size=0;MappedRaster::Domain domain=MappedRaster::Domain::ThumbnailSource;};
int index(MappedRaster::Domain domain){return int(domain);}
void retire(void *context){
  auto *mapping=static_cast<Mapping *>(context);
#ifdef Q_OS_WIN
  VirtualFree(mapping->pixels,0,MEM_RELEASE);
#elif defined(Q_OS_LINUX)
  munmap(mapping->pixels,size_t(mapping->size));
#endif
  bytes[index(mapping->domain)].fetch_sub(mapping->size,std::memory_order_relaxed);
  delete mapping;
}
}

QImage MappedRaster::allocate(QSize size,QImage::Format format,qint64 byteLimit,Domain domain){
  if(!size.isValid()||size.width()>1048576||size.height()>1048576||byteLimit<=0||
     format<=QImage::Format_Invalid||format>=QImage::NImageFormats||index(domain)<0||index(domain)>=domainCount)return {};
  const qint64 bits=QImage::toPixelFormat(format).bitsPerPixel();if(bits<1)return {};
  const qint64 stride=((qint64(size.width())*bits+31)/32)*4;
  const qint64 requested=stride*size.height();if(requested<1||requested>byteLimit)return {};
  qint64 allocated=0;void *pixels=nullptr;
#ifdef Q_OS_WIN
  static const DWORD page=[] {SYSTEM_INFO info{};GetSystemInfo(&info);return info.dwPageSize;}();
  if(!page)return {};allocated=((requested+page-1)/page)*page;
  pixels=VirtualAlloc(nullptr,SIZE_T(allocated),MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
#elif defined(Q_OS_LINUX)
  static const long page=sysconf(_SC_PAGESIZE);
  if(page<1)return {};allocated=((requested+page-1)/page)*page;
  pixels=mmap(nullptr,size_t(allocated),PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
  if(pixels==MAP_FAILED)pixels=nullptr;
#else
  Q_UNUSED(domain);Q_UNUSED(byteLimit);
#endif
  if(!pixels)return {};
  auto *mapping=new(std::nothrow) Mapping{pixels,allocated,domain};
  if(!mapping){
#ifdef Q_OS_WIN
    VirtualFree(pixels,0,MEM_RELEASE);
#elif defined(Q_OS_LINUX)
    munmap(pixels,size_t(allocated));
#endif
    return {};
  }
  bytes[index(domain)].fetch_add(allocated,std::memory_order_relaxed);
  auto cleanup=qScopeGuard([mapping]{retire(mapping);});
  QImage image{static_cast<uchar *>(pixels),size.width(),size.height(),qsizetype(stride),format,retire,mapping};
  if(!image.isNull())cleanup.dismiss();
  return image;
}

qint64 MappedRaster::liveBytes(Domain domain){
  const int slot=index(domain);return slot>=0&&slot<domainCount?bytes[slot].load(std::memory_order_relaxed):0;
}
