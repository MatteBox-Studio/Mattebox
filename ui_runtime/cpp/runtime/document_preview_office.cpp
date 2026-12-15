#include "document_preview_office.h"
#include "document_xml_stream.h"
#include "miniz.h"
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QXmlStreamReader>
#include <QMap>
#include <QSet>
#include <QColor>
#include <cstdlib>
#include <cstddef>
#include <algorithm>

namespace DocumentPreview {
namespace {
constexpr size_t ZipAllocationBudget=2*1024*1024;
constexpr qint64 XmlTraversalBudget=8*1024*1024;
struct alignas(std::max_align_t) Allocation {size_t size;};
struct Zip {
    QFile file;mz_zip_archive archive{};size_t allocated=0;quint64 bytes=0;Cancellation cancel;
    explicit Zip(const QString &path,const Cancellation &token):file(path),cancel(token){
        archive.m_pAlloc=[](void *owner,size_t count,size_t size)->void *{
            auto &zip=*static_cast<Zip *>(owner);if(size&&count>ZipAllocationBudget/size)return nullptr;
            const auto bytes=count*size;if(bytes>ZipAllocationBudget-zip.allocated)return nullptr;
            auto *block=static_cast<Allocation *>(std::malloc(sizeof(Allocation)+bytes));if(!block)return nullptr;
            block->size=bytes;zip.allocated+=bytes;return block+1;
        };
        archive.m_pFree=[](void *owner,void *address){if(!address)return;auto &zip=*static_cast<Zip *>(owner);auto *block=static_cast<Allocation *>(address)-1;zip.allocated-=block->size;std::free(block);};
        archive.m_pRealloc=[](void *owner,void *address,size_t count,size_t size)->void *{
            auto &zip=*static_cast<Zip *>(owner);if(!address)return zip.archive.m_pAlloc(owner,count,size);
            if(size&&count>ZipAllocationBudget/size)return nullptr;const auto bytes=count*size;
            auto *block=static_cast<Allocation *>(address)-1;const auto previous=block->size;
            if(bytes>ZipAllocationBudget-(zip.allocated-previous))return nullptr;
            auto *next=static_cast<Allocation *>(std::realloc(block,sizeof(Allocation)+bytes));if(!next)return nullptr;
            next->size=bytes;zip.allocated=zip.allocated-previous+bytes;return next+1;
        };
        archive.m_pAlloc_opaque=this;archive.m_pIO_opaque=this;
        archive.m_pRead=[](void *owner,mz_uint64 offset,void *data,size_t count)->size_t{
            auto &zip=*static_cast<Zip *>(owner);if(zip.cancel&&zip.cancel->load())return 0;
            if(offset>quint64(zip.file.size())||!zip.file.seek(qint64(offset)))return 0;
            const auto got=zip.file.read(static_cast<char *>(data),qint64(count));if(got<0)return 0;
            zip.bytes+=got;return size_t(got);
        };
    }
    ~Zip(){mz_zip_reader_end(&archive);}
    bool open(){return file.open(QIODevice::ReadOnly)&&mz_zip_reader_init(&archive,mz_uint64(file.size()),0);}
};
class Entry final:public QIODevice {
    mz_zip_reader_extract_iter_state *m_iterator=nullptr;
    qint64 m_read=0,m_limit;
public:
    bool failed=false;
    Entry(Zip &zip,const char *name,qint64 limit):m_limit(limit){
        m_iterator=mz_zip_reader_extract_file_iter_new(&zip.archive,name,0);if(m_iterator)open(QIODevice::ReadOnly);else failed=true;
    }
    ~Entry(){if(m_iterator)mz_zip_reader_extract_iter_free(m_iterator);}
    bool isSequential()const override{return true;}
protected:
    qint64 readData(char *data,qint64 maximum)override{
        if(!m_iterator||failed)return -1;
        if(m_read>=m_limit){failed=true;return -1;}
        const auto got=mz_zip_reader_extract_iter_read(m_iterator,data,size_t(std::min({maximum,m_limit-m_read,qint64(8192)})));
        m_read+=got;if(!got&&m_iterator->status<0){failed=true;return -1;}return qint64(got);
    }
    qint64 writeData(const char *,qint64)override{return -1;}
};
using Properties=QMap<QString,QString>;
struct Style {QString parent;Properties properties;};
using Styles=QMap<QString,Style>;
QString attribute(const QXmlStreamAttributes &attributes,const char *name){
    for(const auto &item:attributes)if(item.name()==QLatin1String(name))return item.value().toString();return {};
}
void putColor(Properties &style,const QString &value){const QColor color(value.startsWith('#')?value:'#'+value);if(color.isValid())style["color"]=color.name();}
void putBackground(Properties &style,const QString &value){
    const QColor color(value);if(!color.isValid())return;
    // QColor::name() discards alpha: ODF's transparent would become black.
    style["background-color"]=color.alpha()==0?QStringLiteral("transparent"):color.name();
}
void putFont(Properties &style,const QString &value){
    // Font names are data, never an additional CSS declaration or URL.
    if(value.isEmpty()||value.size()>128)return;
    for(const auto ch:value)if(!ch.isLetterOrNumber()&&ch!=' '&&ch!='-'&&ch!='_'&&ch!=','&&ch!='.'&&ch!='\''&&ch!='"')return;
    style["font-family"]=value;
}
void property(Properties &style,const QString &name,const QXmlStreamAttributes &attributes,bool odt){
    const auto value=attribute(attributes,"val");
    if(odt){
        for(const auto &item:attributes){const auto key=item.name().toString(),v=item.value().toString();
            if(key=="color")putColor(style,v);
            else if(key=="background-color")putBackground(style,v);
            else if(key=="font-weight"&&(v=="bold"||v=="normal"))style["font-weight"]=v;
            else if(key=="font-style"&&(v=="italic"||v=="normal"))style["font-style"]=v;
            else if(key=="text-underline-style")style["text-decoration"]=v=="none"?"none":"underline";
            else if(key=="text-align"&&(v=="left"||v=="right"||v=="center"||v=="justify"))style["text-align"]=v;
            else if(key=="font-size"){bool ok=false;const auto size=v.chopped(2).toDouble(&ok);if(ok&&v.endsWith("pt")&&size>0&&size<=200)style["font-size"]=QString::number(size)+"pt";}
            else if(key=="font-family")putFont(style,v);
        }
    }else{
        if(name=="color"&&value!="auto")putColor(style,value);
        else if(name=="highlight")putBackground(style,value);
        else if(name=="shd")putBackground(style,'#'+attribute(attributes,"fill"));
        else if(name=="b")style["font-weight"]=(value=="0"||value=="false")?"normal":"bold";
        else if(name=="i")style["font-style"]=(value=="0"||value=="false")?"normal":"italic";
        else if(name=="u")style["text-decoration"]=value=="none"?"none":"underline";
        else if(name=="strike"&&value!="0")style["text-decoration"]="line-through";
        else if(name=="sz"){bool ok=false;const auto size=value.toDouble(&ok)/2;if(ok&&size>0&&size<=200)style["font-size"]=QString::number(size)+"pt";}
        else if(name=="rFonts"){auto font=attribute(attributes,"eastAsia");if(font.isEmpty())font=attribute(attributes,"ascii");putFont(style,font);}
        else if(name=="jc"&&(value=="left"||value=="right"||value=="center"||value=="both"))style["text-align"]=value=="both"?"justify":value;
        else if(name=="spacing"){
            for(const auto *part:{"before","after"}){bool ok=false;const auto points=attribute(attributes,part).toDouble(&ok)/20;if(ok&&points>=0&&points<=200)style[QString("margin-")+(QString(part)=="before"?"top":"bottom")]=QString::number(points)+"pt";}
        }
    }
}
Properties resolved(const Styles &styles,QString id){
    QStringList chain;QSet<QString> visited;
    while(!id.isEmpty()&&styles.contains(id)&&!visited.contains(id)&&chain.size()<32){visited.insert(id);chain.prepend(id);id=styles.value(id).parent;}
    Properties result;for(const auto &key:chain){const auto &entry=styles[key];for(auto it=entry.properties.begin();it!=entry.properties.end();++it)result[it.key()]=it.value();}return result;
}
bool inheritedTextProperty(const QString &key,const QString &value,const Properties &base){
    if(key!="color"&&!key.startsWith("font-"))return false;
    const auto found=base.constFind(key);return found!=base.cend()&&found.value()==value;
}
QString css(const Properties &style,const Properties &base={}){
    QString result;for(auto it=style.cbegin();it!=style.cend();++it)if(!inheritedTextProperty(it.key(),it.value(),base))result+=it.key()+":"+it.value().toHtmlEscaped()+";";return result;
}
bool parseStyles(Zip &zip,const char *member,Styles &styles,bool odt){
    if(mz_zip_reader_locate_file(&zip.archive,member,nullptr,0)<0)return true;
    Entry input(zip,member,1024*1024);QXmlStreamReader reader(&input);Style current;QString id;bool inStyle=false;
    while(!reader.atEnd()){
        const auto token=reader.readNext();if(token==QXmlStreamReader::DTD)return false;
        const auto name=reader.name();
        if(reader.isStartElement()){
            if(name==u"style"||name==u"default-style"){
                if(inStyle||styles.size()>=1024)return false;
                id=attribute(reader.attributes(),odt?"name":"styleId");if(odt&&name==u"default-style"&&attribute(reader.attributes(),"family")=="paragraph")id="$default";if(id.size()>128)return false;
                current={};current.parent=attribute(reader.attributes(),"parent-style-name");inStyle=true;
                if(!odt&&attribute(reader.attributes(),"default")=="1"&&attribute(reader.attributes(),"type")=="paragraph")styles["$default"].parent=id;
            }else if(inStyle){if(name==u"basedOn")current.parent=attribute(reader.attributes(),"val");property(current.properties,name.toString(),reader.attributes(),odt);}
            else if(!odt)property(styles["$default"].properties,name.toString(),reader.attributes(),false);
        }else if(reader.isEndElement()&&(name==u"style"||name==u"default-style")&&inStyle){styles[id]=current;inStyle=false;}
    }
    return !reader.hasError()&&!input.failed;
}
class Writer {
public:
    QString html;int count=0;bool truncated=false,block=false,span=false,colorSpan=false;QStringList containers;Properties spanStyle,blockStyle;
    const char *spanEnd()const{return colorSpan?"</font>":"</span>";}
    void openContainer(const QString &tag){end();html+='<'+tag+'>';containers.append(tag.section(' ',0,0));}
    void closeContainer(){end();if(!containers.isEmpty())html+="</"+containers.takeLast()+'>';}
    void begin(const Properties &style){if(block)end();html+="<p style=\"white-space:pre-wrap;"+css(style)+"\">";blockStyle=style;block=true;}
    void end(){if(span){html+=spanEnd();span=false;}if(block){html+="</p>";block=false;}spanStyle.clear();blockStyle.clear();}
    void text(QStringView value,const Properties &style){
        if(truncated)return;
        QString admitted;
        for(qsizetype i=0;i<value.size();++i){if(count==CharacterLimit){truncated=true;break;}const auto ch=value.at(i);admitted+=ch;
            if(ch.isHighSurrogate()&&i+1<value.size()&&value.at(i+1).isLowSurrogate())admitted+=value.at(++i);++count;}
        if(admitted.isEmpty())return;if(!block)begin({});
        if(spanStyle!=style){
            if(span){html+=spanEnd();span=false;}spanStyle=style;
            int overrides=0;QString color;
            for(auto it=style.cbegin();it!=style.cend();++it)if(!inheritedTextProperty(it.key(),it.value(),blockStyle)){++overrides;if(it.key()=="color")color=it.value();}
            if(!overrides){html+=admitted.toHtmlEscaped();return;}
            // Canonical #RRGGBB needs no CSS declaration parsing or quoted token.
            // Other explicit properties retain the same sanitized CSS route.
            colorSpan=overrides==1&&!color.isEmpty();
            if(colorSpan)html+="<font color="+color+">";
            else html+="<span style=\""+css(style,blockStyle)+"\">";
            span=true;
        }
        html+=admitted.toHtmlEscaped();
    }
};
bool content(Zip &zip,const char *member,Styles &styles,bool odt,Result &result,const Receipt &initial,int initialCharacters){
    Entry input(zip,member,XmlTraversalBudget);DocumentXmlStream reader(input);Writer out;
    Properties paragraph=resolved(styles,"$default"),run=paragraph;QList<Properties> spans;
    bool body=false,text=false,runProperties=false,paragraphProperties=false,automaticStyle=false;
    QString styleId;Style automatic;bool published=false;
    while(!reader.atEnd()&&!out.truncated){
        if(zip.cancel&&zip.cancel->load())return false;
        const auto token=reader.readNext();if(token==QXmlStreamReader::DTD||out.html.size()>512*1024)return false;
        const auto name=reader.name();
        if(reader.isStartElement()){
            if(name==u"body")body=true;
            if(odt&&!body){
                if(name==u"style"){if(styles.size()>=1024)return false;styleId=attribute(reader.attributes(),"name");automatic={};automatic.parent=attribute(reader.attributes(),"parent-style-name");automaticStyle=true;}
                else if(automaticStyle)property(automatic.properties,name.toString(),reader.attributes(),true);
            }
            if(!body)continue;
            if(out.containers.size()>=32||spans.size()>=32)return false;
            if((!odt&&name==u"tbl")||(odt&&name==u"table"))out.openContainer("table border=\"1\" cellspacing=\"0\" cellpadding=\"3\"");
            else if((!odt&&name==u"tr")||(odt&&name==u"table-row"))out.openContainer("tr");
            else if((!odt&&name==u"tc")||(odt&&name==u"table-cell"))out.openContainer("td");
            else if(name==u"p"||(odt&&name==u"h")){
                paragraph=resolved(styles,"$default");const auto named=resolved(styles,odt?attribute(reader.attributes(),"style-name"):"$default");
                for(auto it=named.begin();it!=named.end();++it)paragraph[it.key()]=it.value();run=paragraph;
                if(odt)out.begin(paragraph);text=odt;
            }else if(!odt&&name==u"pPr")paragraphProperties=true;
            else if(!odt&&name==u"r"){run=paragraph;runProperties=false;}
            else if(!odt&&name==u"rPr")runProperties=true;
            else if(!odt&&(name==u"pStyle"||name==u"rStyle")){
                const auto properties=resolved(styles,attribute(reader.attributes(),"val"));auto &target=name==u"pStyle"?paragraph:run;
                for(auto it=properties.begin();it!=properties.end();++it)target[it.key()]=it.value();
            }else if(!odt&&(runProperties||paragraphProperties))property(runProperties?run:paragraph,name.toString(),reader.attributes(),false);
            else if(!odt&&name==u"t"){if(!out.block)out.begin(paragraph);text=true;}
            else if(odt&&name==u"span"){
                spans.append(run);const auto properties=resolved(styles,attribute(reader.attributes(),"style-name"));
                for(auto it=properties.begin();it!=properties.end();++it)run[it.key()]=it.value();
            }else if(name==u"tab")out.text(u"\t",run);
            else if(name==u"br"||name==u"line-break")out.text(u"\n",run);
            else if(odt&&name==u"s"){bool ok=false;const int count=attribute(reader.attributes(),"c").toInt(&ok);out.text(QString(qBound(1,ok?count:1,CharacterLimit+1),' '),run);}
        }else if(reader.isCharacters()&&body&&text)out.text(reader.text(),run);
        else if(reader.isEndElement()){
            if(odt&&name==u"style"&&automaticStyle){styles[styleId]=automatic;automaticStyle=false;}
            if(name==u"t"&&!odt)text=false;
            if(name==u"pPr")paragraphProperties=false;
            if(name==u"rPr")runProperties=false;
            if(odt&&name==u"span"&&!spans.isEmpty())run=spans.takeLast();
            if(name==u"p"||(odt&&name==u"h")){out.end();text=false;}
            if((!odt&&(name==u"tbl"||name==u"tr"||name==u"tc"))||(odt&&(name==u"table"||name==u"table-row"||name==u"table-cell")))out.closeContainer();
        }
        if(initial&&!published&&out.count>=initialCharacters&&!out.truncated){
            Result prefix;prefix.html=true;prefix.complete=false;prefix.text=out.html+(out.span?out.spanEnd():"")+(out.block?"</p>":"");
            for(auto it=out.containers.crbegin();it!=out.containers.crend();++it)prefix.text+="</"+*it+'>';
            prefix.bytesRead=zip.bytes;initial(std::move(prefix));published=true;
        }
    }
    out.end();while(!out.containers.isEmpty())out.closeContainer();if(!out.truncated&&(reader.hasError()||input.failed))return false;
    result.text=std::move(out.html);result.html=true;result.truncated=out.truncated;return true;
}
}
bool readOffice(const QString &path,const Cancellation &cancel,Result *result,const Receipt &initial,int initialCharacters){
    const auto suffix=QFileInfo(path).suffix().toLower();const bool odt=suffix=="odt"||suffix=="ott";
    if(!odt&&suffix!="docx"&&suffix!="docm"&&suffix!="dotx"&&suffix!="dotm")return false;
    Zip zip(path,cancel);Styles styles;
    if(!zip.open()||!parseStyles(zip,odt?"styles.xml":"word/styles.xml",styles,odt)||
       !content(zip,odt?"content.xml":"word/document.xml",styles,odt,*result,initial,initialCharacters)){
        result->text.clear();result->error=QString::fromUtf16(u"\u6587\u6863\u5df2\u635f\u574f\u3001\u5df2\u52a0\u5bc6\uff0c\u6216\u5176\u7ed3\u6784\u8d85\u51fa\u9884\u89c8\u8bfb\u53d6\u9884\u7b97");
    }
    result->bytesRead=zip.bytes;return true;
}
}
