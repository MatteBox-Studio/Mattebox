#include "document_preview.h"
#include "document_preview_office.h"
#include "file_shell_commands.h"
#include "file_image_preview.h"
#include "file_types.h"
#include "file_archive.h"
#include "mime_classification_service.h"
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QDirIterator>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QRunnable>
#include <QStringConverter>
#include <QThreadPool>
#include <algorithm>
#include <utility>
#include <vector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <iconv.h>
#include <cerrno>
#endif

namespace DocumentPreview {
namespace {
bool stopped(const Cancellation &cancel){return cancel&&cancel->load();}
struct Job { QPointer<QObject> owner;QString path;Receipt receipt;Cancellation cancellation;int initialCharacters=1024,imageSide=1024;QRect imageRegion;int classification=-1;QPointer<QObject> classificationOwner;FileArchive::Request archive;QString member; };
struct Running { Cancellation cancellation;QRect imageRegion; };
class Scheduler final:public QObject {
    QThreadPool m_pool;
    QHash<QObject *,Job> m_pending;
    QList<QObject *> m_order;
    QHash<QObject *,Running> m_running;
    QHash<QObject *,QMetaObject::Connection> m_deaths;
public:
    Scheduler():QObject(QCoreApplication::instance()){
        setObjectName("documentPreviewScheduler");m_pool.setMaxThreadCount(2);m_pool.setStackSize(256*1024);m_pool.setExpiryTimeout(1000);
    }
    void cancel(QObject *owner){
        discardPending(owner);if(auto token=m_running.value(owner).cancellation)token->store(true);
        if(!m_running.contains(owner))retire(owner);
        retireIfIdle();
    }
    void submit(QObject *owner,const QString &path,Receipt receipt,int initialCharacters,int imageSide,const QRect &imageRegion,bool preserveRunningRegion){
        bool preserve=false;
        if(preserveRunningRegion&&!imageRegion.isEmpty()&&m_running.contains(owner)){
            const auto active=m_running.value(owner).imageRegion;
            const auto overlap=active.intersected(imageRegion);
            preserve=!active.isEmpty()&&qint64(overlap.width())*overlap.height()*2>=qint64(imageRegion.width())*imageRegion.height();
        }
        if(preserve)discardPending(owner);
        else cancel(owner);
        if(!m_deaths.contains(owner))m_deaths.insert(owner,connect(owner,&QObject::destroyed,this,[this,owner]{cancel(owner);retire(owner);}));
        const auto token=std::make_shared<std::atomic_bool>(false);
        int flags=-1;if(FileTypes::knownImageName(path))flags=1;else if(FileArchive::readableName(path)||FileTypes::definitelyNotMedia(path))flags=0;else MimeClassificationService::instance()->lookup(path,&flags);
        QObject *classificationOwner=flags<0?new QObject(this):nullptr;
        m_pending.insert(owner,{owner,path,std::move(receipt),token,qBound(256,initialCharacters,4096),qBound(256,imageSide,16384),imageRegion,flags,classificationOwner});m_order.append(owner);
        if(flags<0){
            const auto complete=[this,owner,token](bool okay,QList<int> values){
                auto it=m_pending.find(owner);if(it==m_pending.end()||it->cancellation!=token)return;
                if(it->classificationOwner)it->classificationOwner->deleteLater();it->classificationOwner.clear();
                it->classification=okay&&values.size()==1?values.first():-2;pump();
            };
            if(!MimeClassificationService::instance()->request({path},classificationOwner,complete))complete(false,{});
        }
        pump();
    }
    void submitArchive(QObject *owner,FileArchive::Request archive,const QString &member,Receipt receipt,int initialCharacters){
        cancel(owner);if(!m_deaths.contains(owner))m_deaths.insert(owner,connect(owner,&QObject::destroyed,this,[this,owner]{cancel(owner);retire(owner);}));
        const auto token=std::make_shared<std::atomic_bool>(false);Job job;job.owner=owner;job.path=member;job.receipt=std::move(receipt);job.cancellation=token;
        job.initialCharacters=qBound(256,initialCharacters,4096);job.classification=0;job.archive=std::move(archive);job.member=member;m_pending.insert(owner,std::move(job));m_order.append(owner);pump();
    }
    int active()const{return m_running.size();}
    int pending()const{return m_pending.size();}
private:
    void discardPending(QObject *owner){auto it=m_pending.find(owner);if(it!=m_pending.end()){delete it->classificationOwner.data();m_pending.erase(it);}m_order.removeAll(owner);}
    void retire(QObject *owner){if(m_deaths.contains(owner))disconnect(m_deaths.take(owner));}
    bool idle()const{return m_pending.isEmpty()&&m_running.isEmpty()&&m_deaths.isEmpty();}
    void retireIfIdle(){
        if(!idle())return;
        QPointer<Scheduler> guard(this);
        QMetaObject::invokeMethod(this,[guard]{if(guard&&guard->idle())delete guard.data();},Qt::QueuedConnection);
    }
    void pump(){
        while(m_running.size()<2){
            const auto it=std::find_if(m_order.begin(),m_order.end(),[this](QObject *owner){return !m_running.contains(owner)&&m_pending.value(owner).classification!=-1;});
            if(it==m_order.end())return;
            auto *identity=*it;m_order.erase(it);auto job=m_pending.take(identity);
            if(!job.owner){retire(identity);continue;}
            m_running.insert(identity,{job.cancellation,job.imageRegion});
            m_pool.start(QRunnable::create([this,identity,job=std::move(job)]()mutable{
                Result result;try{if(!stopped(job.cancellation)&&!job.member.isEmpty()){
                    QByteArray bytes;const auto archive=FileArchive::readMember(job.archive,job.member,&bytes,[token=job.cancellation]{return stopped(token);});
                    const auto clear=qScopeGuard([&]{bytes.fill('\0');bytes.clear();job.archive.password.fill('\0');job.archive.password.clear();});
                    if(archive.status==FileArchive::Status::Success)result=readBytes(bytes,job.member,job.cancellation,job.initialCharacters);
                    else if(archive.status!=FileArchive::Status::Cancelled)result.error=QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u538b\u7f29\u5305\u6210\u5458\u9884\u89c8");
                }else if(!stopped(job.cancellation))result=read(job.path,job.cancellation,
                    [this,owner=job.owner,token=job.cancellation,receipt=job.receipt](Result initial){
                        if(stopped(token))return;
                        QMetaObject::invokeMethod(this,[owner,token,receipt,initial=std::move(initial)]()mutable{
                            if(owner&&!stopped(token)&&receipt)receipt(std::move(initial));
                        },Qt::QueuedConnection);
                    },job.initialCharacters,job.imageSide,job.imageRegion,job.classification);}catch(...){result.error=QString::fromUtf16(u"\u6587\u6863\u9884\u89c8\u5931\u8d25");}
                QMetaObject::invokeMethod(this,[this,identity,job=std::move(job),result=std::move(result)]()mutable{
                    m_running.remove(identity);
                    if(job.owner&&!stopped(job.cancellation)&&job.receipt)job.receipt(std::move(result));
                    if(!m_pending.contains(identity)&&!m_running.contains(identity))retire(identity);pump();retireIfIdle();
                },Qt::QueuedConnection);
            }));
        }
    }
};
QPointer<Scheduler> schedulerInstance;
Scheduler *scheduler(){if(!schedulerInstance)schedulerInstance=new Scheduler;return schedulerInstance;}
// Append scalars, not UTF-16 code units: a surrogate pair is one character.
void append(QString &target,const QString &text,int &count,bool &truncated){
    for(qsizetype i=0;i<text.size();++i){
        if(count==CharacterLimit){truncated=true;return;}
        const auto c=text.at(i);target+=c;
        if(c.isHighSurrogate()&&i+1<text.size()&&text.at(i+1).isLowSurrogate())target+=text.at(++i);
        ++count;
    }
}
void treeLine(Result &result,int &count,int depth,const QString &name,bool directory){
    append(result.text,QString(depth*4,' ')+"|-- "+name+(directory?"/":"")+"\n",count,result.truncated);
}
Result directoryTree(const QString &path,const Cancellation &cancel,const Receipt &initial,int initialCharacters){
    Result result;int count=0;bool published=false;
    const auto line=[&](const QString &value){append(result.text,value,count,result.truncated);};
    line(QFileInfo(path).fileName()+"/\n");
    if(result.truncated||stopped(cancel))return stopped(cancel)?Result{}:result;
    std::vector<std::unique_ptr<QDirIterator>> stack;
    const auto descend=[&](const QString &directory){stack.push_back(std::make_unique<QDirIterator>(directory,QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System));};
    descend(path);
    while(!stack.empty()&&!result.truncated){
        if(stopped(cancel))return {};
        auto &cursor=*stack.back();
        if(!cursor.hasNext()){stack.pop_back();continue;}
        if(stopped(cancel))return {};
        cursor.next();const auto entry=cursor.fileInfo();const bool directory=entry.isDir();
        treeLine(result,count,int(stack.size()-1),entry.fileName(),directory);
        if(initial&&!published&&count>=initialCharacters&&!result.truncated){auto prefix=result;prefix.complete=false;initial(std::move(prefix));published=true;}
        if(stopped(cancel))return {};
        if(directory&&!entry.isSymLink()&&!entry.isJunction()&&!result.truncated){
            if(stack.size()==128){result.truncated=true;break;}
            descend(entry.filePath());
        }
    }
    return stopped(cancel)?Result{}:result;
}
Result archiveTree(const QString &path,const Cancellation &cancel,const Receipt &initial,int initialCharacters){
    Result result;if(stopped(cancel))return result;
    if(!QFileInfo(path).isFile()){result.sourceUnavailable=true;result.error=QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u9009\u4e2d\u7684\u6587\u6863");return result;}
    FileArchive::Request request;request.operation=FileArchive::Operation::List;request.sources={path};
    auto archive=FileArchive::perform(request,[cancel]{return stopped(cancel);});
    if(stopped(cancel)||archive.status==FileArchive::Status::Cancelled)return {};
    if(archive.status!=FileArchive::Status::Success){
        result.error=archive.status==FileArchive::Status::PasswordRequired||archive.status==FileArchive::Status::WrongPassword?
            QString::fromUtf16(u"\u538b\u7f29\u5305\u9700\u8981\u5bc6\u7801\uff0c\u8bf7\u5728\u538b\u7f29\u5305\u7a97\u53e3\u6253\u5f00"):
            QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u538b\u7f29\u5305\u9884\u89c8");
        return result;
    }
    std::sort(archive.entries.begin(),archive.entries.end(),[](const auto &a,const auto &b){return a.path<b.path;});
    int count=0;bool published=false;QStringList parents;
    append(result.text,QFileInfo(path).fileName()+"/\n",count,result.truncated);
    const auto publish=[&]{
        if(initial&&!published&&count>=initialCharacters&&!result.truncated){auto prefix=result;prefix.complete=false;initial(std::move(prefix));published=true;}
    };
    for(const auto &entry:std::as_const(archive.entries)){
        if(stopped(cancel))return {};
        if(result.truncated)break;
        const auto parts=entry.path.split('/',Qt::SkipEmptyParts);if(parts.isEmpty())continue;
        const int parentCount=parts.size()-1;int common=0;
        while(common<parentCount&&common<parents.size()&&parents[common]==parts[common])++common;
        while(parents.size()>common)parents.removeLast();
        for(int i=common;i<parentCount&&!result.truncated;++i){
            treeLine(result,count,i,parts[i],true);parents.append(parts[i]);publish();
        }
        if(result.truncated)break;
        treeLine(result,count,parentCount,parts.last(),entry.directory);publish();
        if(entry.directory)parents.append(parts.last());
    }
    return stopped(cancel)?Result{}:result;
}
Result legacyText(QFile &file,const Cancellation &cancel){
    Result result;if(stopped(cancel)||!file.seek(0))return result;
    // Four bytes per GB18030 scalar, plus one scalar proving truncation.
    const auto bytes=file.read(4*(CharacterLimit+1));result.bytesRead=bytes.size();
    if(stopped(cancel))return {};
    QString text;
#ifdef Q_OS_WIN
    int length=0,admitted=int(bytes.size());
    for(int tail=0;tail<4&&admitted>0;++tail,--admitted){
        length=MultiByteToWideChar(54936,MB_ERR_INVALID_CHARS,bytes.constData(),admitted,nullptr,0);
        if(length||file.atEnd())break;
    }
    if(length){text.resize(length);if(!MultiByteToWideChar(54936,MB_ERR_INVALID_CHARS,bytes.constData(),admitted,reinterpret_cast<wchar_t *>(text.data()),length))text.clear();}
#else
    const auto converter=iconv_open("UTF-8","GB18030");
    if(converter!=iconv_t(-1)){
        QByteArray output(8*(CharacterLimit+1),Qt::Uninitialized);char *input=const_cast<char *>(bytes.constData()),*target=output.data();
        size_t remaining=size_t(bytes.size()),available=size_t(output.size());
        const auto converted=iconv(converter,&input,&remaining,&target,&available);
        if(converted!=size_t(-1)||(errno==EINVAL&&!file.atEnd()))text=QString::fromUtf8(output.constData(),output.size()-qsizetype(available));
        iconv_close(converter);
    }
#endif
    int count=0;if(text.isEmpty()||!FileTypes::textContent(text))result.error=QString::fromUtf16(u"\u6b64\u6587\u4ef6\u683c\u5f0f\u6216\u7f16\u7801\u6682\u4e0d\u652f\u6301\u9884\u89c8");
    else append(result.text,text,count,result.truncated);return result;
}
}
Result readBytes(const QByteArray &bytes,const QString &name,const Cancellation &cancel,int initialCharacters){
    Result result;if(stopped(cancel)||bytes.isEmpty()||bytes.size()>8*1024*1024)return result;
    result.sourceBytes=result.bytesRead=bytes.size();const auto suffix=QFileInfo(name).suffix().toLower();
    QImage image;if(FileTypes::accepts(FileTypes::Images,name,false))image.loadFromData(bytes);
    if(!image.isNull()){result.image=image;result.sourceSize=image.size();return result;}
    const auto encoding=QStringConverter::encodingForData(bytes.left(8192)).value_or(QStringConverter::Utf8);QStringDecoder decoder(encoding);const QString text=decoder.decode(bytes);
    if(decoder.hasError()||!FileTypes::textContent(text)){result.error=QString::fromUtf16(u"\u6b64\u538b\u7f29\u5305\u6210\u5458\u683c\u5f0f\u6216\u7f16\u7801\u6682\u4e0d\u652f\u6301\u9884\u89c8");return result;}
    result.markdown=suffix=="md"||suffix=="markdown"||suffix=="mdown";int count=0;append(result.text,text,count,result.truncated);
    Q_UNUSED(initialCharacters);return stopped(cancel)?Result{}:result;
}
Result read(const QString &path,const Cancellation &cancel,const Receipt &initial,int initialCharacters,int imageSide,const QRect &imageRegion,int imageClassification){
    Result result;if(stopped(cancel))return result;
    if(QFileInfo(path).isDir())return directoryTree(path,cancel,initial,initialCharacters);
    if(FileArchive::readableName(path))return archiveTree(path,cancel,initial,initialCharacters);
    if(imageClassification==-2){result.error=QString::fromUtf16(u"\u6587\u6863\u9884\u89c8\u5931\u8d25");return result;}
    if(imageClassification<0?FileTypes::accepts(FileTypes::Images,path,false):(imageClassification&1)!=0){
        const bool native=FileTypes::nativeImageReader(path);
        result.sourceBytes=quint64(qMax<qint64>(0,QFileInfo(path).size()));
        result.image=FileShellCommands::readThumbnailInWorker(path,qMax(1,imageSide),cancel,true,&result.sourceSize,imageRegion);
        if(result.image.isNull()&&!native&&imageRegion.isNull()){
            result.image=FileShellCommands::readThumbnailInWorker(path,256,cancel,false);
            if(!result.image.isNull())result.sourceSize=FileImagePreview::sourceSize(path);
        }
        if(stopped(cancel))return {};
        if(result.image.isNull()){
            result.sourceUnavailable=!QFileInfo(path).isFile();
            result.error=QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u56fe\u7247\u9884\u89c8");
        }
        return result;
    }
    if(readOffice(path,cancel,&result,initial,initialCharacters))return stopped(cancel)?Result{}:result;
    QFile file(path);if(!QFileInfo(path).isFile()||!file.open(QIODevice::ReadOnly)){
        result.sourceUnavailable=true;
        result.error=QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u9009\u4e2d\u7684\u6587\u6863");return result;
    }
    auto bytes=file.read(initial?2048:8192);result.bytesRead+=bytes.size();
    if(stopped(cancel))return {};
    const auto encoding=QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8);
    const auto suffix=QFileInfo(path).suffix().toLower();result.markdown=suffix=="md"||suffix=="markdown"||suffix=="mdown";
    QStringDecoder decoder(encoding);int count=0;bool published=false;
    for(;;){
        const QString text=decoder.decode(bytes);
        if(decoder.hasError()&&encoding==QStringConverter::Utf8){
            auto legacy=legacyText(file,cancel);legacy.bytesRead+=result.bytesRead;
            const auto suffix=QFileInfo(path).suffix().toLower();legacy.markdown=suffix=="md"||suffix=="markdown"||suffix=="mdown";return legacy;
        }
        if(decoder.hasError()||!FileTypes::textContent(text)){
            result.text.clear();result.error=QString::fromUtf16(u"\u6b64\u6587\u4ef6\u683c\u5f0f\u6216\u7f16\u7801\u6682\u4e0d\u652f\u6301\u9884\u89c8");return result;
        }
        append(result.text,text,count,result.truncated);
        if(initial&&!published&&count>=initialCharacters&&!result.truncated&&!file.atEnd()&&!stopped(cancel)){
            auto prefix=result;prefix.complete=false;initial(std::move(prefix));published=true;
        }
        if(result.truncated||file.atEnd()||stopped(cancel))break;
        bytes=file.read(8192);result.bytesRead+=bytes.size();
        if(bytes.isEmpty()){if(file.error()!=QFile::NoError)result.error=file.errorString();break;}
    }
    if(stopped(cancel))return {};
    if(!result.truncated&&file.atEnd()){
        const bool utf16=encoding==QStringConverter::Utf16||encoding==QStringConverter::Utf16LE||encoding==QStringConverter::Utf16BE;
        const bool utf32=encoding==QStringConverter::Utf32||encoding==QStringConverter::Utf32LE||encoding==QStringConverter::Utf32BE;
        const QString flush=decoder.decode(QByteArray(4,'\0'));Q_UNUSED(flush);
        if(decoder.hasError()||(utf16&&file.pos()%2)||(utf32&&file.pos()%4)){
            result.text.clear();result.error=QString::fromUtf16(u"\u6587\u6863\u5b57\u7b26\u7f16\u7801\u4e0d\u5b8c\u6574\uff0c\u672a\u663e\u793a\u635f\u574f\u7684\u6587\u5b57");
        }
    }
    return result;
}
void request(QObject *consumer,const QString &path,Receipt receipt,int initialCharacters,int imageSide,const QRect &imageRegion,bool preserveRunningRegion){if(consumer)scheduler()->submit(consumer,path,std::move(receipt),initialCharacters,imageSide,imageRegion,preserveRunningRegion);}
void requestArchiveMember(QObject *consumer,FileArchive::Request archive,const QString &member,Receipt receipt,int initialCharacters){if(consumer)scheduler()->submitArchive(consumer,std::move(archive),member,std::move(receipt),initialCharacters);}
void cancel(QObject *consumer){if(consumer&&schedulerInstance)schedulerInstance->cancel(consumer);}
int activeRequests(){return schedulerInstance?schedulerInstance->active():0;}
int pendingRequests(){return schedulerInstance?schedulerInstance->pending():0;}
}
