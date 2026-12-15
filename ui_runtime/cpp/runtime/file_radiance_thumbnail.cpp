#include "file_native_image.h"
#include "file_hdr_display.h"
#include <QFile>
#include <QColorSpace>
#include <QRegularExpression>
#include <QFileInfo>
#include <QVector>
#include <array>
#include <atomic>
#include <cstring>

namespace {
constexpr quint64 RadianceMemoryLimit=640*1024;
struct Header {
  QSize size;int lines=0,length=0;bool rows=true,increasingLine=true,increasingColumn=true,xyz=false;
  Imath::M44f transform;bool assumed=true;
};
bool header(QFile &file,Header &value){
  auto line=file.readLine(4097).trimmed();
  if(line!="#?RADIANCE"&&line!="#?RGBE")return false;
  int bytes=line.size();bool format=false;
  for(int n=0;n<256;++n){
    line=file.readLine(4097);bytes+=line.size();if(line.isEmpty()||line.size()>4096||bytes>65536)return false;
    line=line.trimmed();if(line.isEmpty())break;
    if(line.startsWith("FORMAT=")){
      if(line!="FORMAT=32-bit_rle_rgbe"&&line!="FORMAT=32-bit_rle_xyze")return false;
      value.xyz=line.endsWith("xyze");format=true;
    }else if(line.startsWith("PRIMARIES=")){
      const auto fields=QString::fromLatin1(line.mid(10)).split(QRegularExpression("\\s+"),Qt::SkipEmptyParts);
      if(fields.size()==8){std::array<float,8> points{};bool valid=true;
        for(int i=0;i<8;++i){bool ok=false;points[i]=fields[i].toFloat(&ok);valid&=ok&&std::isfinite(points[i]);}
        if(valid)value.assumed=!HdrDisplay::chromaticities(Imf::Chromaticities({points[0],points[1]},{points[2],points[3]},{points[4],points[5]},{points[6],points[7]}),value.transform);
      }
    }
  }
  if(!format)return false;
  const auto resolution=QString::fromLatin1(file.readLine(4097)).trimmed();
  static const QRegularExpression dimensions("^([+-])([XY])\\s+(\\d+)\\s+([+-])([XY])\\s+(\\d+)$");
  const auto match=dimensions.match(resolution);if(!match.hasMatch()||match.captured(2)==match.captured(5))return false;
  bool first=false,second=false;value.lines=match.captured(3).toInt(&first);value.length=match.captured(6).toInt(&second);
  if(!first||!second||value.lines<1||value.length<1||value.lines>65535||value.length>65535)return false;
  value.rows=match.captured(2)=="Y";
  value.increasingLine=match.captured(1)==(value.rows?"-":"+");
  value.increasingColumn=match.captured(4)==(value.rows?"+":"-");
  value.size=value.rows?QSize(value.length,value.lines):QSize(value.lines,value.length);return true;
}
class Stream {
  QFile &m_file;std::array<char,65536> m_buffer;qint64 m_at=0,m_end=0;
public:
  explicit Stream(QFile &file):m_file(file){}
  bool read(uchar *output,int count){
    while(count){if(m_at==m_end){m_end=m_file.read(m_buffer.data(),qint64(m_buffer.size()));m_at=0;if(m_end<=0)return false;}
      const int chunk=int(qMin(qint64(count),m_end-m_at));if(output){std::memcpy(output,m_buffer.data()+m_at,size_t(chunk));output+=chunk;}
      m_at+=chunk;count-=chunk;
    }return true;
  }
  bool byte(uchar &value){return read(&value,1);}
  qint64 position()const{return m_file.pos()-(m_end-m_at);}
};
struct ScanlineIndex {
  QString path;quint64 bytes=0;qint64 modified=0,dataStart=0;QVector<qint64> offsets;
};
thread_local ScanlineIndex scanlineIndex;
bool scanline(Stream &input,int width,QByteArray &row,bool keep){
  std::array<uchar,4> pixel{};if(!input.read(pixel.data(),4))return false;
  if(width>=8&&width<=32767&&pixel[0]==2&&pixel[1]==2&&!(pixel[2]&128)){
    if((int(pixel[2])<<8|pixel[3])!=width)return false;
    for(int channel=0;channel<4;++channel){int position=0;
      while(position<width){uchar count=0;if(!input.byte(count)||!count)return false;
        const int length=count>128?count-128:count;if(length>width-position)return false;
        if(count>128){uchar value=0;if(!input.byte(value))return false;if(keep)for(int i=0;i<length;++i)row[(position+i)*4+channel]=char(value);}
        else {std::array<uchar,128> values;if(!input.read(keep?values.data():nullptr,length))return false;if(keep)for(int i=0;i<length;++i)row[(position+i)*4+channel]=char(values[i]);}
        position+=length;
      }
    }return true;
  }
  std::array<uchar,4> previous{};int position=0,shift=0;
  while(position<width){
    if(pixel[0]==1&&pixel[1]==1&&pixel[2]==1){
      if(!position||shift>24)return false;const quint64 repeat=quint64(pixel[3])<<shift;if(repeat>quint64(width-position))return false;
      if(keep)for(quint64 i=0;i<repeat;++i)std::memcpy(row.data()+4*(position+int(i)),previous.data(),4);
      position+=int(repeat);shift+=8;
    }else {if(keep)std::memcpy(row.data()+4*position,pixel.data(),4);previous=pixel;++position;shift=0;}
    if(position<width&&!input.read(pixel.data(),4))return false;
  }return true;
}
int sample(int output,int source,int count){return qMin(source-1,int((qint64(output)*2+1)*source/(qint64(count)*2)));}
}
QSize fileRadianceImageSize(const QString &path){QFile file(path);Header value;return file.open(QIODevice::ReadOnly)&&header(file,value)?value.size:QSize();}
static QImage readRadiance(const QString &path,int side,QVariantMap *diagnostics,bool preview,const QRect &region={},const std::atomic_bool *cancel=nullptr){
  if(side<1||side>(preview?16384:256))return {};
  QFile file(path);Header info;if(!file.open(QIODevice::ReadOnly)||!header(file,info))return {};
  const qint64 dataStart=file.pos();const QFileInfo identity(file);
  auto &index=scanlineIndex;const auto modified=identity.lastModified().toMSecsSinceEpoch();
  if(index.path!=identity.absoluteFilePath()||index.bytes!=quint64(file.size())||index.modified!=modified||index.dataStart!=dataStart){
    index={identity.absoluteFilePath(),quint64(file.size()),modified,dataStart,{dataStart}};
  }
  const QRect full(QPoint(),info.size);const QRect requested=region.isNull()?full:region;
  if(requested.isEmpty()||!full.contains(requested))return {};
  const auto target=preview?FileNativeImage::previewSize(requested.size(),side):
      (info.size.width()>side||info.size.height()>side?info.size.scaled(side,side,Qt::KeepAspectRatio):info.size).expandedTo(QSize(1,1));
  if(!target.isValid())return {};
  // The source-row/read-window budget is unchanged; only demand output grows.
  if(quint64(65536)+quint64(info.length)*4+(preview?0:quint64(target.width())*target.height()*4)>RadianceMemoryLimit)return {};
  QImage image(target,QImage::Format_ARGB32_Premultiplied);if(image.isNull())return {};image.fill(Qt::transparent);
  QByteArray row(info.length*4,Qt::Uninitialized);
  const auto displayTransform=info.xyz?Imf::XYZtoRGB(Imf::Chromaticities(),1):info.transform;
  const int selectedCount=info.rows?target.height():target.width(),otherCount=info.rows?target.width():target.height();
  int selected=info.increasingLine?0:selectedCount-1;
  const int selectedStart=info.rows?requested.y():requested.x(),selectedSize=info.rows?requested.height():requested.width();
  const int firstCanonical=selectedStart+sample(selected,selectedSize,selectedCount);
  const int firstLine=info.increasingLine?firstCanonical:info.lines-1-firstCanonical;
  const int line=qMin(firstLine,index.offsets.size()-1);if(!file.seek(index.offsets[line]))return {};Stream input(file);
  for(int sourceLine=line;sourceLine<info.lines;++sourceLine){
    if(cancel&&cancel->load())return {};
    const int canonical=info.increasingLine?sourceLine:info.lines-1-sourceLine;
    const bool keep=selected>=0&&selected<selectedCount&&selectedStart+sample(selected,selectedSize,selectedCount)==canonical;
    if(!scanline(input,info.length,row,keep))return {};
    if(index.offsets.size()==sourceLine+1&&index.offsets.size()<info.lines)index.offsets.append(input.position());
    if(!keep)continue;
    for(int other=0;other<otherCount;++other){
      const int otherStart=info.rows?requested.x():requested.y();
      const int otherSize=info.rows?requested.width():requested.height();
      const int coordinate=otherStart+sample(other,otherSize,otherCount),column=info.increasingColumn?coordinate:info.length-1-coordinate;
      const auto *pixel=reinterpret_cast<const uchar *>(row.constData()+column*4);
      const float scale=pixel[3]?std::ldexp(1.f,int(pixel[3])-136):0.f;
      Imath::V3f rgb(pixel[0]*scale,pixel[1]*scale,pixel[2]*scale);
      rgb=rgb*displayTransform;
      image.setPixel(info.rows?other:selected,info.rows?selected:other,qRgb(HdrDisplay::displayByte(rgb.x),HdrDisplay::displayByte(rgb.y),HdrDisplay::displayByte(rgb.z)));
    }
    selected+=info.increasingLine?1:-1;
    if(!region.isNull()&&selected==(info.increasingLine?selectedCount:-1))break;
  }
  if(selected!=(info.increasingLine?selectedCount:-1))return {};
  image.setColorSpace(QColorSpace(QColorSpace::SRgb));
  if(diagnostics)*diagnostics={{"decoder","Radiance-stream"},{"width",info.size.width()},{"height",info.size.height()},
      {"scratchBytes",qlonglong(65536+row.size()+image.sizeInBytes())},{"assumedPrimaries",info.assumed}};
  return image;
}

QImage fileRadianceThumbnail(const QString &path,int side,QVariantMap *diagnostics){
  return readRadiance(path,side,diagnostics,false);
}
QImage fileRadiancePreview(const QString &path,int side,QVariantMap *diagnostics){
  return readRadiance(path,side,diagnostics,true);
}
QImage fileRadiancePreviewRegion(const QString &path,const QRect &region,int side,QVariantMap *diagnostics,const std::atomic_bool *cancel){
  return readRadiance(path,side,diagnostics,true,region,cancel);
}
