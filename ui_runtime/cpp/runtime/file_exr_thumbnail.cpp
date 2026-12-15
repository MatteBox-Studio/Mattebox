#include "file_exr_thumbnail.h"
#include "file_native_image.h"
#include <QVarLengthArray>
#include "file_hdr_display.h"
#include <openexr.h>
#include <ImfChromaticities.h>
#include <Imath/half.h>
#include <QByteArray>
#include <QFile>
#include <atomic>
#include <QColorSpace>
#include <QScopeGuard>
#include <QHash>
#include <QVector>
#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {
constexpr size_t AllocationLimit=128*1024*1024;
constexpr quint64 BlockLimit=32*1024*1024;
constexpr quint64 ReadWindowSize=1024*1024;
struct Budget;
thread_local Budget *activeBudget=nullptr;
struct Budget {
  size_t used=0;
  size_t peak=0;
  struct alignas(std::max_align_t) Allocation {size_t size;Budget *owner;};
  static void *allocate(size_t size){
    auto *self=activeBudget;
    if(!self||size>AllocationLimit-self->used||size>SIZE_MAX-sizeof(Allocation))return nullptr;
    auto *allocation=static_cast<Allocation *>(std::malloc(sizeof(Allocation)+size));
    if(!allocation)return nullptr;
    allocation->size=size;allocation->owner=self;self->used+=size;
    self->peak=qMax(self->peak,self->used);
    return allocation+1;
  }
  static void release(void *data){
    if(!data)return;
    auto *allocation=static_cast<Allocation *>(data)-1;
    allocation->owner->used-=allocation->size;std::free(allocation);
  }
};
struct Source {
  QFile *file;
  quint64 size;
  quint64 windowOffset=0;
  QByteArray window;
  bool sparseMetadata=false;
  qint64 bytesRead=0;
  int error=0;
  QByteArray message;
  qint64 read(char *buffer,qint64 count){const auto actual=file->read(buffer,count);if(actual>0)bytesRead+=actual;return actual;}
};
int64_t readSource(exr_const_context_t,void *opaque,void *output,uint64_t size,uint64_t offset,exr_stream_error_func_ptr_t){
  auto &source=*static_cast<Source *>(opaque);
  if(offset>source.size||size>AllocationLimit)return -1;
  const auto count=qMin(quint64(size),source.size-offset);
  const auto windowEnd=source.windowOffset+quint64(source.window.size());
  if(source.sparseMetadata && count<=64 && (offset<source.windowOffset||offset+count>windowEnd)){
    if(!source.file->seek(qint64(offset)))return -1;
    return source.read(static_cast<char *>(output),qint64(count));
  }
  const bool fitsWindow=count<=ReadWindowSize && offset%ReadWindowSize+count<=ReadWindowSize;
  if(fitsWindow&&(offset<source.windowOffset||offset+count>windowEnd)){
    source.windowOffset=(offset/ReadWindowSize)*ReadWindowSize;
    const auto available=qMin(ReadWindowSize,source.size-source.windowOffset);
    source.window.resize(qsizetype(available));
    if(!source.file->seek(qint64(source.windowOffset))||source.read(source.window.data(),qint64(available))!=qint64(available))return -1;
  }
  if(fitsWindow){
    std::memcpy(output,source.window.constData()+qsizetype(offset-source.windowOffset),size_t(count));
    return int64_t(count);
  }
  if(!source.file->seek(qint64(offset)))return -1;
  return source.read(static_cast<char *>(output),qint64(count));
}
int64_t sourceSize(exr_const_context_t,void *opaque){return int64_t(static_cast<Source *>(opaque)->size);}
using HdrDisplay::displayByte;
struct Channels {std::array<int,4> index{{-1,-1,-1,-1}};bool yc=false;};
Channels channelsFor(const exr_attr_chlist_t &header){
  Channels result;
  const auto nameAt=[&](int i){const auto &name=header.entries[i].name;return QByteArray(name.str,name.length);};
  const auto named=[&](const QByteArray &name){for(int i=0;i<header.num_channels;++i)if(name==nameAt(i))return i;return -1;};
  QList<QByteArray> prefixes{QByteArray()};
  for(int i=0;i<header.num_channels;++i){const auto name=nameAt(i);if(name.endsWith(".R"))prefixes.append(name.left(name.size()-1));}
  for(const auto &prefix:prefixes){
    const int r=named(prefix+'R'),g=named(prefix+'G'),b=named(prefix+'B');
    if(r>=0&&g>=0&&b>=0){result.index={{r,g,b,named(prefix+'A')}};return result;}
  }
  const int y=named("Y"),ry=named("RY"),by=named("BY");
  if(y>=0&&ry>=0&&by>=0){result.index={{ry,y,by,named("A")}};result.yc=true;}
  else if(y>=0)result.index={{y,y,y,named("A")}};
  else if(header.num_channels==1)result.index={{0,0,0,-1}};
  return result;
}
struct Demand {exr_chunk_info_t info{};int x0=0,y0=0;QList<int> destinations;};
int firstSample(int origin,int sampling){return origin+(sampling-((origin%sampling)+sampling)%sampling)%sampling;}
struct ColorPreview {
  Imath::M44f transform;
  Imath::V3f weights{.2126f,.7152f,.0722f};
  QString source="unidentified";
  bool assumed=true;
};
ColorPreview colorPreview(exr_const_context_t context,int part){
  ColorPreview result;Imf::Chromaticities chroma;
  int32_t length=0;const char *interop=nullptr;bool identified=false;
  if(exr_attr_get_string(context,part,"colorInteropID",&length,&interop)==EXR_ERR_SUCCESS&&interop&&length>0&&length<256){
    result.source=QString::fromUtf8(interop,length);
    identified=Imf::colorInteropIDToChromaticities(std::string(interop,size_t(length)),chroma);
  }
  exr_attr_chromaticities_t legacy{};
  if(!identified&&exr_attr_get_chromaticities(context,part,"chromaticities",&legacy)==EXR_ERR_SUCCESS){
    chroma=Imf::Chromaticities({legacy.red_x,legacy.red_y},{legacy.green_x,legacy.green_y},{legacy.blue_x,legacy.blue_y},{legacy.white_x,legacy.white_y});
    identified=true;result.source="chromaticities";
  }
  if(!identified)return result;
  if(!HdrDisplay::chromaticities(chroma,result.transform,&result.weights))return ColorPreview{};
  result.assumed=false;
  return result;
}
}
static QImage readExr(const QString &path,int side,QVariantMap *diagnostics,QSize *dimensions=nullptr,bool preview=false,const QRect &region={},const std::atomic_bool *cancel=nullptr){
  if(side<0||side>(preview?16384:256)||(!side&&!dimensions))return {};
  QFile file(path);if(!file.open(QIODevice::ReadOnly|QIODevice::Unbuffered)||file.size()<8||file.size()>qint64(8)*1024*1024*1024)return {};
  Source source{&file,quint64(file.size())};
  bool completed=false;
  const auto reportFailure=qScopeGuard([&]{if(!completed&&diagnostics)*diagnostics={{"decoder","OpenEXR"},{"stage","decode"},{"code",source.error},{"message",QString::fromUtf8(source.message)}};});
  Budget budget;auto *previous=activeBudget;activeBudget=&budget;
  const auto restoreBudget=qScopeGuard([&]{activeBudget=previous;});
  exr_context_initializer_t initialize=EXR_DEFAULT_CONTEXT_INITIALIZER;
  initialize.user_data=&source;initialize.read_fn=readSource;initialize.size_fn=sourceSize;
  initialize.alloc_fn=Budget::allocate;initialize.free_fn=Budget::release;
  initialize.max_image_width=initialize.max_image_height=1048576;
  initialize.max_tile_width=initialize.max_tile_height=8192;
  initialize.flags=EXR_CONTEXT_FLAG_STRICT_HEADER|EXR_CONTEXT_FLAG_DISABLE_CHUNK_RECONSTRUCTION;
  initialize.error_handler_fn=[](exr_const_context_t context,exr_result_t code,const char *message){
    void *opaque=nullptr;
    if(context&&code!=EXR_ERR_NO_ATTR_BY_NAME&&exr_get_user_data(context,&opaque)==EXR_ERR_SUCCESS&&opaque){auto *source=static_cast<Source *>(opaque);source->error=int(code);source->message=QByteArray(message).left(512);}
  };
  exr_context_t context=nullptr;
  const auto name=file.fileName().toUtf8();
  if(exr_start_read(&context,name.constData(),&initialize)!=EXR_ERR_SUCCESS)return {};
  const auto finish=qScopeGuard([&]{exr_finish(&context);});
  int count=0;if(exr_get_count(context,&count)!=EXR_ERR_SUCCESS)return {};
  int part=-1;Channels selected;exr_storage_t storage=EXR_STORAGE_UNKNOWN;
  for(int i=0;i<qMin(count,64);++i){
    exr_storage_t type;const exr_attr_chlist_t *channels=nullptr;
    if(exr_get_storage(context,i,&type)!=EXR_ERR_SUCCESS||type>EXR_STORAGE_TILED)continue;
    if(exr_get_channels(context,i,&channels)!=EXR_ERR_SUCCESS||!channels||channels->num_channels<1||channels->num_channels>64)continue;
    auto found=channelsFor(*channels);if(found.index[0]<0)continue;
    part=i;selected=found;storage=type;break;
  }
  if(part<0)return {};
  const auto color=colorPreview(context,part);
  exr_attr_box2i_t data{},display{};
  if(exr_get_data_window(context,part,&data)!=EXR_ERR_SUCCESS||exr_get_display_window(context,part,&display)!=EXR_ERR_SUCCESS)return {};
  const qint64 width=qint64(display.max.x)-display.min.x+1,height=qint64(display.max.y)-display.min.y+1;
  if(width<1||height<1||width>1048576||height>1048576||width*height>qint64(1024)*1024*1024)return {};
  if(dimensions)*dimensions=QSize(int(width),int(height));
  if(!side){completed=true;return {};}
  float aspect=1;exr_attr_get_float(context,part,"pixelAspectRatio",&aspect);
  if(!std::isfinite(aspect)||aspect<.01f||aspect>100.f)aspect=1;
  const QRect full(0,0,int(width),int(height));
  const QRect requested=region.isNull()?full:region;
  if(requested.isEmpty()||!full.contains(requested))return {};
  const QSizeF physical(requested.width()*double(aspect),double(requested.height()));const qreal scale=qMin(1.,qMin(side/physical.width(),side/physical.height()));
  QSize output(qMax(1,qRound(physical.width()*scale)),qMax(1,qRound(physical.height()*scale)));
  if(preview)output=FileNativeImage::previewSize(output,side);
  if(!output.isValid())return {};
  QImage result(output,QImage::Format_ARGB32_Premultiplied);
  if(result.isNull())return {};
  result.fill(Qt::transparent);
  result.setColorSpace(QColorSpace(QColorSpace::SRgb));
  QHash<quint64,Demand> demands;int32_t tileWidth=0,tileHeight=0;
  if(storage==EXR_STORAGE_TILED&&(exr_get_tile_sizes(context,part,0,0,&tileWidth,&tileHeight)!=EXR_ERR_SUCCESS||tileWidth<1||tileHeight<1))return {};
  QVarLengthArray<int,256> sourceX(output.width()),sourceY(output.height());
  for(int x=0;x<output.width();++x)
    sourceX[x]=int(display.min.x+requested.x()+(qint64(2*x+1)*requested.width())/(2*output.width()));
  source.sparseMetadata=true;
  for(int y=0;y<output.height();++y){
    sourceY[y]=int(display.min.y+requested.y()+(qint64(2*y+1)*requested.height())/(2*output.height()));
    const int sy=sourceY[y];
    if(sy<data.min.y||sy>data.max.y)continue;
    for(int x=0;x<output.width();++x){
      const int sx=sourceX[x];
      if(sx<data.min.x||sx>data.max.x)continue;
      const int tx=storage==EXR_STORAGE_TILED?(sx-data.min.x)/tileWidth:0;
      const int ty=storage==EXR_STORAGE_TILED?(sy-data.min.y)/tileHeight:sy;
      const quint64 key=(quint64(quint32(ty))<<32)|quint32(tx);
      if(!demands.contains(key)){
        Demand demand;const auto status=storage==EXR_STORAGE_TILED?
          exr_read_tile_chunk_info(context,part,tx,ty,0,0,&demand.info):exr_read_scanline_chunk_info(context,part,sy,&demand.info);
        if(status!=EXR_ERR_SUCCESS||demand.info.width<1||demand.info.height<1||demand.info.packed_size>BlockLimit||demand.info.unpacked_size>BlockLimit)return {};
        demand.x0=storage==EXR_STORAGE_TILED?data.min.x+tx*tileWidth:demand.info.start_x;
        demand.y0=storage==EXR_STORAGE_TILED?data.min.y+ty*tileHeight:demand.info.start_y;
        demands.insert(key,std::move(demand));
      }
      demands[key].destinations.append(y*output.width()+x);
    }
  }
  source.sparseMetadata=false;
  // Scanline requests can share one native chunk. Merge by its stable index.
  QHash<int,Demand> chunks;
  for(auto &demand:demands){auto found=chunks.find(demand.info.idx);if(found==chunks.end())chunks.insert(demand.info.idx,std::move(demand));else found->destinations.append(demand.destinations);}
  QVector<const Demand *> orderedChunks;orderedChunks.reserve(chunks.size());
  for(const auto &chunk:chunks)orderedChunks.append(&chunk);
  std::sort(orderedChunks.begin(),orderedChunks.end(),[](const Demand *a,const Demand *b){return a->info.data_offset<b->info.data_offset;});
  exr_decode_pipeline_t pipeline=EXR_DECODE_PIPELINE_INITIALIZER;
  const auto destroy=qScopeGuard([&]{exr_decoding_destroy(context,&pipeline);});
  QVector<QByteArray> planes;
  qsizetype peakPlaneCapacity=0;
  bool initialized=false;
  for(const auto *item:orderedChunks){
    if(cancel&&cancel->load())return {};
    const auto &chunk=*item;
    const auto status=initialized?exr_decoding_update(context,part,&chunk.info,&pipeline):
      exr_decoding_initialize(context,part,&chunk.info,&pipeline);
    if(status!=EXR_ERR_SUCCESS)return {};
    initialized=true;
    planes.resize(pipeline.channel_count);quint64 bytes=0;
    int firstRow=0,lastRow=chunk.info.height-1;bool denseRows=true;
    // Keep subsampled planes on the original path; dense planes only convert
    // the sampled row window, while the codec still decompresses its full chunk.
    for(int channel:selected.index)if(channel>=0&&pipeline.channels[channel].y_samples!=1)denseRows=false;
    if(denseRows){
      firstRow=chunk.info.height;lastRow=-1;
      for(const auto &destination:chunk.destinations){const int row=sourceY[destination/output.width()]-chunk.y0;firstRow=qMin(firstRow,row);lastRow=qMax(lastRow,row);}
      if(firstRow<0||lastRow<firstRow||lastRow>=chunk.info.height)return {};
    }
    pipeline.user_line_begin_skip=firstRow;
    pipeline.user_line_end_ignore=chunk.info.height-lastRow-1;
    for(int channel=0;channel<pipeline.channel_count;++channel)pipeline.channels[channel].decode_to_ptr=nullptr;
    for(int channel:selected.index)if(channel>=0&&!pipeline.channels[channel].decode_to_ptr){
      auto &description=pipeline.channels[channel];
      const qint64 samples=qint64(description.width)*(denseRows?lastRow-firstRow+1:description.height);
      if(samples<=0||description.x_samples<1||description.y_samples<1||description.x_samples>16||description.y_samples>16)return {};
      const bool half=description.data_type==EXR_PIXEL_HALF;
      const int elementBytes=half?sizeof(std::uint16_t):sizeof(float);
      const auto planeBytes=qsizetype(samples*elementBytes);
      bytes+=quint64(planeBytes);if(bytes>BlockLimit)return {};
      auto &plane=planes[channel];
      if(plane.capacity()<planeBytes){
        // The decoder overwrites each plane, so replacement need not copy or
        // overlap the previous chunk's storage.
        plane=QByteArray();
        plane.reserve(planeBytes);
      }
      plane.resize(planeBytes);
      description.user_data_type=half?EXR_PIXEL_HALF:EXR_PIXEL_FLOAT;
      description.user_bytes_per_element=elementBytes;
      description.user_pixel_stride=elementBytes;
      description.user_line_stride=description.width*elementBytes;
      description.decode_to_ptr=reinterpret_cast<uint8_t *>(plane.data());
    }
    qsizetype planeCapacity=0;
    for(const auto &plane:planes)planeCapacity+=plane.capacity();
    peakPlaneCapacity=qMax(peakPlaneCapacity,planeCapacity);
    const auto chosen=exr_decoding_choose_default_routines(context,part,&pipeline);
    const auto decoded=chosen==EXR_ERR_SUCCESS?exr_decoding_run(context,part,&pipeline):chosen;
    if(decoded!=EXR_ERR_SUCCESS){qWarning("exr-thumbnail-decode-failed status=%d compression=%u",int(decoded),unsigned(chunk.info.compression));return {};}
    for(const auto &destination:chunk.destinations){
      const int outputX=destination%output.width(),outputY=destination/output.width();
      std::array<float,4> pixel{0,0,0,1};
      for(int component=0;component<4;++component){
        const int channel=selected.index[component];if(channel<0)continue;
        const auto &description=pipeline.channels[channel];
        const int x=qBound(0,(sourceX[outputX]-firstSample(chunk.x0,description.x_samples))/description.x_samples,description.width-1);
        const int y=qBound(0,(sourceY[outputY]-firstSample(chunk.y0,description.y_samples))/description.y_samples-firstRow,denseRows?lastRow-firstRow:description.height-1);
        const qsizetype index=qsizetype(y)*description.width+x;
        const auto *sample=planes[channel].constData()+index*description.user_bytes_per_element;
        if(description.user_data_type==EXR_PIXEL_HALF){
          std::uint16_t bits;
          std::memcpy(&bits,sample,sizeof(bits));
          Imath::half value;value.setBits(bits);
          pixel[component]=float(value);
        }else std::memcpy(&pixel[component],sample,sizeof(float));
      }
      if(selected.yc){const float luminance=pixel[1];pixel[0]=(pixel[0]+1)*luminance;pixel[2]=(pixel[2]+1)*luminance;pixel[1]=(luminance-color.weights.x*pixel[0]-color.weights.z*pixel[2])/color.weights.y;}
      const float alpha=std::isfinite(pixel[3])?qBound(0.f,pixel[3],1.f):1.f;
      const float inverse=alpha>0?1/alpha:0;
      const auto clean=[inverse](float value){return std::isfinite(value)?qBound(-1.e10f,value*inverse,1.e10f):0.f;};
      const auto rgb=Imath::V3f(clean(pixel[0]),clean(pixel[1]),clean(pixel[2]))*color.transform;
      result.setPixel(outputX,outputY,
          qPremultiply(qRgba(displayByte(rgb.x),displayByte(rgb.y),displayByte(rgb.z),qRound(alpha*255))));
    }
  }
  if(diagnostics)*diagnostics={{"decoder","OpenEXR"},{"sourceColorSpace",color.source},{"assumedLinearRec709",color.assumed},{"targetColorSpace","sRGB"},{"displayMapping","highlight-shoulder"},{"decodedChunks",chunks.size()},{"sourceBytesRead",source.bytesRead},{"peakPlaneCapacityBytes",qint64(peakPlaneCapacity)},{"peakCodecAllocationBytes",qint64(budget.peak)}};
  completed=true;
  return result;
}

QImage fileExrThumbnail(const QString &path,int side,QVariantMap *diagnostics){
  return readExr(path,side,diagnostics);
}
QSize fileExrImageSize(const QString &path){
  QSize result;readExr(path,0,nullptr,&result);return result;
}

QImage fileExrPreview(const QString &path,int side,QVariantMap *diagnostics){
  return readExr(path,side,diagnostics,nullptr,true);
}
QImage fileExrPreviewRegion(const QString &path,const QRect &region,int side,QVariantMap *diagnostics,const std::atomic_bool *cancel){
  return readExr(path,side,diagnostics,nullptr,true,region,cancel);
}
