#include "file_archive.h"
#include "archive_process.h"
#include "update/launcher_service.h"
#include "update/native_io.h"
#include "generated_archive_contract.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>
#include <filesystem>
#include <algorithm>
#include <vector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace FileArchive {
namespace {
namespace fs=std::filesystem;
fs::path native(const QString &s){return fs::u8path(s.toUtf8().constData());}
QString text(const fs::path &p){return QString::fromUtf8(p.generic_u8string().c_str());}
Result failure(const QString &message){Result r;r.message=message;return r;}
const ArchiveContract::Tool *toolInfo(){
    const auto profile=NativeUpdate::applicationInstallIdentity().profile;
    for(const auto &tool:ArchiveContract::tools)if(profile==tool.profile)return &tool;
    return nullptr;
}
bool plain(const QString &path,bool missing=false){return NativeUpdate::plainPath(native(path),missing);}
QString key(const QString &s){
#ifdef Q_OS_WIN
    return s.toCaseFolded();
#else
    return s;
#endif
}
bool safeName(QString name,bool portable=true){
    if(name.isEmpty()||name.size()>32768||name.contains('\0')||name.contains('\r')||name.contains('\n')||name.contains('\\')||QDir::isAbsolutePath(name))return false;
    const auto parts=name.split('/');
    if(parts.size()>256)return false;
    for(const auto &part:parts)if(part.isEmpty()||part=="."||part=="..")return false;
#ifdef Q_OS_WIN
    if(portable)for(const auto &part:parts){
        if(part.contains(QRegularExpression("[<>:\"|?*]"))||part.endsWith('.')||part.endsWith(' '))return false;
        const auto base=part.section('.',0,0).toUpper();
        if(base=="CON"||base=="PRN"||base=="AUX"||base=="NUL"||QRegularExpression("^(COM|LPT)[1-9]$").match(base).hasMatch())return false;
    }
#endif
    Q_UNUSED(portable);
    return true;
}
bool listing(const QByteArray &bytes,QVector<Entry> *entries,bool extraction=true){
    QMap<QString,QString> fields;QSet<QString> names,files;quint64 total=0;
    auto finish=[&]{
        if(fields.isEmpty())return true;
        Entry e;e.path=fields.value("Path");
#ifdef Q_OS_WIN
        e.path.replace('\\','/');
#endif
        const auto attr=fields.value("Attributes");
        // 7-Zip emits Windows attributes as an unordered flag set. Hidden or
        // system directories are commonly reported as "HD"/"HSD", so testing
        // only the first character misclassified them as files and then
        // rejected every descendant as a file/directory conflict.
        e.directory=fields.value("Folder")=="+"||attr.contains('D');
        e.hardLink=fields.contains("Hard Link");e.link=e.hardLink||fields.contains("Symbolic Link")||!attr.split(' ').filter(QRegularExpression("^l")).isEmpty();
        e.linkTarget=fields.value(e.hardLink?"Hard Link":"Symbolic Link");
        bool number=false;e.size=fields.value("Size").toULongLong(&number);
        const auto identity=extraction?key(e.path):e.path;
        if(!number||!safeName(e.path,extraction)||names.contains(identity))return false;
        if(extraction&&(!attr.split(' ').filter(QRegularExpression("^[bcps]")).isEmpty()||(!e.link&&e.directory&&e.size)||e.size>ArchiveContract::expanded_limit-total))return false;
        e.modified=QDateTime::fromString(fields.value("Modified").left(19),"yyyy-MM-dd HH:mm:ss");
        if(extraction)total+=e.size;names.insert(identity);if(!e.directory||e.link)files.insert(identity);
        entries->append(e);fields.clear();return quint64(entries->size())<=ArchiveContract::file_limit;
    };
    if(!ArchiveProcess::readRecords(bytes,[&](const auto &record){fields=record;return finish();}))return false;
    for(const auto &e:*entries){const auto name=extraction?key(e.path):e.path;for(int at=name.indexOf('/');at>=0;at=name.indexOf('/',at+1))if(files.contains(name.left(at)))return false;}
    return true;
}
Result invoke(const QString &tool,QStringList args,const Request &r,QByteArray *output,
              const std::function<bool()> &cancelled,const QString &cwd={},int passwordLines=1,quint64 outputLimit=ArchiveContract::listing_limit){
    ArchiveProcess::Options options;options.timeoutMs=0;options.workingDirectory=cwd;options.passwordLines=passwordLines;
    options.outputLimit=outputLimit;
    options.allowWarnings=args.value(0)=="a";
    if(options.allowWarnings&&r.progressDetails){
        options.details=r.progressDetails;
        options.pause=r.pause;
        options.stagingOutput=args.value(args.indexOf("--")+1);
    }
    if(r.progress&&(args.value(0)=="a"||(args.value(0)=="x"&&!args.contains("-so"))))
        options.progress=r.progress;
    const auto terminator=args.indexOf("--");args.insert(terminator<0?args.size():terminator,"-spd");
    QString error;const auto code=ArchiveProcess::run(tool,args,r.password,output,&error,cancelled,options);
    Result result;result.message=error;
    if(cancelled&&cancelled())result.status=Status::Cancelled;
    else switch(code){
    case ArchiveProcess::Result::Success:result.status=Status::Success;break;
    case ArchiveProcess::Result::PasswordRequired:result.status=Status::PasswordRequired;break;
    case ArchiveProcess::Result::WrongPassword:result.status=Status::WrongPassword;break;
    default:break;
    }
    return result;
}
struct PreparedExtraction {
    Request request;QStringList createdRoots;std::unique_ptr<QTemporaryDir> staging;
    QVector<QVector<Entry>> inventories;QHash<QString,Entry> links;QSet<QString> skipped;
    QString payload,backup;bool committed=false;
    ~PreparedExtraction(){staging.reset();if(!committed)for(auto it=createdRoots.crbegin();it!=createdRoots.crend();++it)QDir().rmdir(*it);}
};
struct ExtractionJournal {
    QStringList installed,directories;QList<QPair<QString,QString>> backups;
    QList<PreparedExtraction *> prepared;bool finished=false,restored=true;
    ~ExtractionJournal(){if(!finished)restore();}
    QStringList changedDirectories()const{
        QSet<QString> paths;for(const auto &path:installed)paths.insert(QFileInfo(path).absolutePath());
        for(const auto &path:directories)paths.insert(QFileInfo(path).absolutePath());
        for(const auto &saved:backups)paths.insert(QFileInfo(saved.first).absolutePath());
        for(const auto *group:prepared){
            if(!group->request.destination.isEmpty()){
                paths.insert(group->request.destination);paths.insert(QFileInfo(group->request.destination).absolutePath());
            }
            for(const auto &path:group->createdRoots)paths.insert(QFileInfo(path).absolutePath());
        }
        return paths.values();
    }
    bool restore(){
        if(finished)return restored;finished=true;
        for(auto it=installed.crbegin();it!=installed.crend();++it){std::error_code error;restored=fs::remove(native(*it),error)&&!error&&restored;}
        for(auto it=backups.crbegin();it!=backups.crend();++it)restored=QDir().rename(it->second,it->first)&&restored;
        for(auto it=directories.crbegin();it!=directories.crend();++it)QDir().rmdir(*it);
        if(!restored)for(auto *group:prepared)if(group->staging)group->staging->setAutoRemove(false);
        return restored;
    }
    Result abort(const QString &message,bool cancelled=false){
        Result result=failure(message);if(cancelled)result.status=Status::Cancelled;
        if(!restore()){
            result.status=Status::Failed;
            for(const auto *group:prepared)if(group->staging)result.recoveryDirectories.append(group->backup);
            if(!result.recoveryDirectories.isEmpty())result.recoveryDirectory=result.recoveryDirectories.first();
        }
        result.changedDirectories=changedDirectories();return result;
    }
};
Result prepareExtraction(const QString &tool,const Request &r,const std::function<bool()> &cancelled,PreparedExtraction &prepared,quint64 &recordCount,quint64 &expandedBytes,quint64 &listingBytes){
    prepared.request=r;
    if(!QFileInfo(r.destination).isAbsolute()||!plain(r.destination,true))return failure("Invalid extraction directory");
    auto &createdRoots=prepared.createdRoots;
    QString existing=r.destination;
    while(!QFileInfo::exists(existing)){createdRoots.prepend(existing);const auto parent=QFileInfo(existing).absolutePath();if(parent==existing)return failure("Invalid extraction directory");existing=parent;}
    if(!QFileInfo(existing).isDir()||!plain(existing))return failure("Invalid extraction parent");
    for(const auto &directory:createdRoots)if(!QDir().mkdir(directory))return failure("Cannot create extraction directory");
    if(!QFileInfo(r.destination).isDir())return failure("Invalid extraction directory");
    // Preflight every archive and collision before spending work on decompression.
    auto &inventories=prepared.inventories;QSet<QString> allFiles,allNames;quint64 total=0;
    for(const auto &source:r.sources){
        QByteArray output;QStringList args{"l","-slt","-ba"};if(!r.format.isEmpty())args<<"-t"+r.format;args<<"--"<<source;
        auto result=invoke(tool,args,r,&output,cancelled);if(result.status!=Status::Success)return result;
        if(quint64(output.size())>ArchiveContract::listing_limit-listingBytes)return failure("Archive expansion exceeds supported bound");listingBytes+=quint64(output.size());
        QVector<Entry> entries;if(!listing(output,&entries))return failure("Unsafe or malformed archive listing");
        if(!r.members.isEmpty()){
            bool valid=false;entries=selectedEntries(entries,r.members,&valid);
            if(!valid)return failure("Selected archive member no longer exists");
        }
        if(quint64(entries.size())>ArchiveContract::file_limit-recordCount)return failure("Archive expansion exceeds supported bound");
        recordCount+=quint64(entries.size());
        for(const auto &e:entries){
            const auto name=key(e.path),target=QDir(r.destination).filePath(e.path);const QFileInfo info(target);
            if(allNames.contains(name)&&(!e.directory||allFiles.contains(name)))return failure("Selected archives contain conflicting names");
            allNames.insert(name);if(!e.directory||e.link)allFiles.insert(name);
            if(!plain(target,true)||(info.exists()&&info.isDir()!=e.directory))return failure("Unsafe extraction path or file/directory conflict");
            if(info.exists()&&!e.directory&&!r.overwrite){Result conflict;conflict.status=Status::ConfirmOverwrite;return conflict;}
            if(e.size>ArchiveContract::expanded_limit-expandedBytes)return failure("Archive expansion exceeds supported bound");total+=e.size;expandedBytes+=e.size;
        }
        inventories.append(entries);
    }
    for(const auto &name:allNames)for(int at=name.indexOf('/');at>=0;at=name.indexOf('/',at+1))if(allFiles.contains(name.left(at)))return failure("Archive file/directory conflict");
    std::error_code ec;const auto space=fs::space(native(r.destination),ec);
    if(ec||space.available<total||space.available-total<ArchiveContract::space_reserve)return failure("Insufficient extraction space");
    prepared.staging=std::make_unique<QTemporaryDir>(QDir(r.destination).filePath(".crf-extract-XXXXXX"));auto &staging=*prepared.staging;if(!staging.isValid())return failure("Cannot create extraction staging");
    prepared.payload=staging.filePath("payload");prepared.backup=staging.filePath("backup");const auto &payload=prepared.payload;QDir().mkpath(payload);QDir().mkpath(prepared.backup);
    auto &links=prepared.links;QHash<QString,QString> targets;QSet<QString> directoryNames;
    for(const auto &inventory:inventories)for(const auto &entry:inventory){
        if(entry.directory&&!entry.link)directoryNames.insert(key(entry.path));
        for(int at=entry.path.indexOf('/');at>=0;at=entry.path.indexOf('/',at+1))directoryNames.insert(key(entry.path.left(at)));
        if(entry.link){links.insert(key(entry.path),entry);if(!entry.linkTarget.isEmpty())targets.insert(key(entry.path),entry.linkTarget);}
    }
    for(int i=0;i<r.sources.size();++i){
        QByteArray excluded,requested,included;QVector<Entry> unknown;quint64 targetBytes=0;
        if(!r.members.isEmpty())for(const auto &entry:inventories[i])included+=entry.path.toUtf8()+'\n';
        for(const auto &entry:inventories[i])if(entry.link){
            excluded+=entry.path.toUtf8()+'\n';
            if(entry.linkTarget.isEmpty()&&entry.size<=32768&&targetBytes+entry.size<=1024*1024){unknown.append(entry);requested+=entry.path.toUtf8()+'\n';targetBytes+=entry.size;}
        }
        const auto writeList=[&](const QString &name,const QByteArray &bytes){QFile file(staging.filePath(name));return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size();};
        QByteArray output;QStringList args{"x","-y","-o"+payload};if(!r.format.isEmpty())args<<"-t"+r.format;
        if(!included.isEmpty()){
            if(!writeList("members.txt",included))return failure("Cannot create extraction staging");args<<"-i@"+staging.filePath("members.txt");
        }
        if(!excluded.isEmpty()){
            if(!writeList("excluded.txt",excluded))return failure("Cannot create extraction staging");args<<"-x@"+staging.filePath("excluded.txt");
        }
        args<<"--"<<r.sources[i];
        auto stage=r;
        if(r.progress)stage.progress=[&,i](int value){r.progress(int((qint64(i)*100+value)/r.sources.size()));};
        auto result=invoke(tool,args,stage,&output,cancelled);if(result.status!=Status::Success)return result;
        if(!unknown.isEmpty()){
            if(!writeList("links.txt",requested))return failure("Cannot create extraction staging");
            QStringList readArgs{"x","-so","-i@"+staging.filePath("links.txt")};if(!r.format.isEmpty())readArgs<<"-t"+r.format;readArgs<<"--"<<r.sources[i];
            QByteArray bytes;const auto read=invoke(tool,readArgs,r,&bytes,cancelled,{},1,1024*1024);
            if(read.status==Status::Cancelled||read.status==Status::PasswordRequired||read.status==Status::WrongPassword)return read;
            // The pinned CLI lists/extracts selected records in archive index order.
            if(read.status==Status::Success&&quint64(bytes.size())==targetBytes){
                qsizetype offset=0;for(const auto &entry:unknown){const auto raw=bytes.mid(offset,qsizetype(entry.size));offset+=qsizetype(entry.size);const auto target=QString::fromUtf8(raw);if(target.toUtf8()==raw)targets.insert(key(entry.path),target);}
            }
        }
    }
    auto &skipped=prepared.skipped;
    for(auto it=links.cbegin();it!=links.cend();++it){
        if(cancelled&&cancelled()){Result result;result.status=Status::Cancelled;return result;}
        auto current=it.key();QSet<QString> visited;QString resolved;
        while(links.contains(current)&&!visited.contains(current)){
            visited.insert(current);const auto entry=links.value(current);auto target=targets.value(current);target.replace('\\','/');
            if(target.isEmpty()||QDir::isAbsolutePath(target)||target.contains('\0')||target.contains('\r')||target.contains('\n'))break;
            const auto parent=entry.path.contains('/')?entry.path.left(entry.path.lastIndexOf('/')):QString();
            const auto next=QDir::cleanPath(entry.hardLink||parent.isEmpty()?target:parent+'/'+target);
            if(!safeName(next))break;
            bool linkedParent=false;for(int at=next.indexOf('/');at>=0;at=next.indexOf('/',at+1))if(links.contains(key(next.left(at)))){linkedParent=true;break;}
            if(linkedParent)break;current=key(next);
            if(!links.contains(current)&&(allNames.contains(current)||directoryNames.contains(current))){resolved=next;break;}
        }
        const auto &entry=it.value();const auto path=QDir(payload).filePath(entry.path),target=QDir(payload).filePath(resolved);std::error_code ec;
        bool restored=false;
        if(!resolved.isEmpty()&&plain(target)&&QDir().mkpath(QFileInfo(path).absolutePath())&&plain(QFileInfo(path).absolutePath())){
            if(entry.hardLink){if(fs::is_regular_file(native(target),ec)){fs::create_hard_link(native(target),native(path),ec);restored=!ec;}}
            else {
                const auto relative=native(resolved).lexically_relative(native(entry.path).parent_path());
#ifdef Q_OS_WIN
                const DWORD directory=fs::is_directory(native(target),ec)?SYMBOLIC_LINK_FLAG_DIRECTORY:0;
                restored=CreateSymbolicLinkW(native(path).c_str(),relative.c_str(),directory|2)!=0;
                if(!restored&&GetLastError()==ERROR_INVALID_PARAMETER)restored=CreateSymbolicLinkW(native(path).c_str(),relative.c_str(),directory)!=0;
#else
                fs::create_symlink(relative,native(path),ec);restored=!ec;
#endif
            }
        }
        if(!restored)skipped.insert(it.key());
    }
    QSet<QString> expected=allFiles;
    for(const auto &name:skipped)expected.remove(name);
    for(const auto &item:fs::recursive_directory_iterator(native(payload))){
        const auto path=text(item.path()),relative=text(item.path().lexically_relative(native(payload)));
        if(item.is_symlink()){
            if(!links.contains(key(relative))||skipped.contains(key(relative))||!expected.remove(key(relative)))return failure("Unexpected extracted file");
            continue;
        }
        if(!plain(path)||(!item.is_directory()&&!item.is_regular_file()))return failure("Archive contains links or special files");
        if(item.is_regular_file()&&!expected.remove(key(relative)))return failure("Unexpected extracted file");
    }
    if(!expected.isEmpty())return failure("Missing extracted files");
    Result result;result.status=Status::Success;return result;
}
Result commitExtraction(PreparedExtraction &prepared,ExtractionJournal &journal,const std::function<bool()> &cancelled){
    const auto &r=prepared.request;const auto &inventories=prepared.inventories;const auto &skipped=prepared.skipped;const auto &links=prepared.links;
    const auto &payload=prepared.payload;const auto &backup=prepared.backup;
    auto &installed=journal.installed;auto &directories=journal.directories;auto &backups=journal.backups;
    // Directories first, tracking only entries created by this transaction.
    const auto ensure=[&](QString target){
        QStringList missing;
        while(!QFileInfo::exists(target)){
            if(cancelled&&cancelled())return false;missing.prepend(target);
            const auto parent=QFileInfo(target).absolutePath();if(parent==target)return false;target=parent;
        }
        if(!QFileInfo(target).isDir()||!plain(target))return false;
        for(const auto &path:missing){if(!QDir().mkdir(path))return false;directories.append(path);}return true;
    };
    for(const auto &inventory:inventories)for(const auto &e:inventory){
        if(skipped.contains(key(e.path)))continue;
        if(cancelled&&cancelled())return journal.abort("Archive extraction cancelled",true);
        const auto target=QDir(r.destination).filePath(e.path),source=QDir(payload).filePath(e.path);
        if(!plain(target,true))return journal.abort("Destination changed during extraction");
        if(e.directory&&!e.link){if(!ensure(target))return journal.abort("Cannot create extracted directory");continue;}
        if(!ensure(QFileInfo(target).absolutePath()))return journal.abort("Cannot create extracted parent");
        if(QFileInfo::exists(target)){
            if(!r.overwrite||!QFileInfo(target).isFile())return journal.abort("Destination changed during extraction");
            const auto saved=QDir(backup).filePath(QString::number(backups.size()));
            if(!QDir().rename(target,saved))return journal.abort("Cannot preserve overwritten file");backups.append({target,saved});
        }
        if(!QDir().rename(source,target))return journal.abort("Cannot commit extracted file");installed.append(target);
    }
    Result result;result.status=Status::Success;
    result.changedDirectories=journal.changedDirectories();
    // Publish bounded visible roots only after the whole transaction commits.
    // Existing parents, empty directories and overwritten files all participate.
    QSet<QString> outputs;
    for(const auto &inventory:inventories)for(const auto &entry:inventory){
        if(skipped.contains(key(entry.path)))continue;
        const auto path=QDir(r.destination).filePath(entry.path.section('/',0,0));
        if(outputs.size()<64)outputs.insert(path);
    }
    result.outputPaths=outputs.values();result.outputPaths.sort();
    for(const auto &name:skipped)result.skippedLinks.append(links.value(name).path);result.skippedLinks.sort();return result;
}
Result extract(const QString &tool,const Request &request,const std::function<bool()> &cancelled){
    QVector<Request> groups;QSet<QString> destinations;
    if(request.extractionLayout==ExtractionLayout::AlongsideEachArchive){
        for(const auto &source:request.sources){
            auto group=request;group.sources={source};group.destination=FileArchive::namedDestination(source);if(group.destination.isEmpty())return failure("Invalid extraction directory");
            const auto identity=key(group.destination);if(destinations.contains(identity))return failure("Selected archives resolve to the same folder");
            destinations.insert(identity);groups.append(std::move(group));
        }
    }else groups.append(request);
    std::vector<std::unique_ptr<PreparedExtraction>> prepared;prepared.reserve(size_t(groups.size()));
    ExtractionJournal journal;quint64 records=0,bytes=0,listingBytes=0;
    for(const auto &group:groups){
        auto item=std::make_unique<PreparedExtraction>();auto *pointer=item.get();prepared.push_back(std::move(item));journal.prepared.append(pointer);
        auto stage=group;
        const qint64 index=prepared.size()-1;
        if(request.progress)stage.progress=[&,index](int value){request.progress(int((index*100+value)*95/(groups.size()*100)));};
        auto result=prepareExtraction(tool,stage,cancelled,*pointer,records,bytes,listingBytes);
        if(result.status!=Status::Success){result.changedDirectories=journal.changedDirectories();return result;}
    }
    // Compare complete output identities, not member names from unrelated roots.
    QSet<QByteArray> plannedNames,plannedFiles;
    const auto identity=[](const QString &path){return QCryptographicHash::hash(key(QDir::cleanPath(path)).toUtf8(),QCryptographicHash::Sha256);};
    const auto admit=[&](QString path,bool folder){
        const auto name=identity(path);
        if(plannedFiles.contains(name)||(!folder&&plannedNames.contains(name)))return false;
        plannedNames.insert(name);if(!folder)plannedFiles.insert(name);
        for(int slash=path.lastIndexOf('/');slash>0;slash=path.lastIndexOf('/')){
            path.truncate(slash);const auto parent=identity(path);if(plannedFiles.contains(parent))return false;plannedNames.insert(parent);
        }
        return true;
    };
    for(const auto &group:prepared)if(!admit(group->request.destination,true))return journal.abort("Named extraction targets contain conflicting paths");
    for(const auto &group:prepared)for(const auto &inventory:group->inventories)for(const auto &entry:inventory){
        if(cancelled&&cancelled())return journal.abort("Archive extraction cancelled",true);
        if(!admit(QDir(group->request.destination).filePath(entry.path),entry.directory&&!entry.link))return journal.abort("Named extraction targets contain conflicting paths");
    }
    Result result;result.status=Status::Success;QSet<QString> outputs;
    for(const auto &group:prepared){
        auto committed=commitExtraction(*group,journal,cancelled);if(committed.status!=Status::Success)return committed;
        result.skippedLinks.append(committed.skippedLinks);
        if(request.extractionLayout==ExtractionLayout::AlongsideEachArchive){if(outputs.size()<64)outputs.insert(group->request.destination);}
        else for(const auto &path:committed.outputPaths)if(outputs.size()<64)outputs.insert(path);
    }
    result.changedDirectories=journal.changedDirectories();result.outputPaths=outputs.values();result.outputPaths.sort();result.skippedLinks.sort();
    for(const auto &group:prepared)group->committed=true;journal.finished=true;
    if(request.progress)request.progress(100);
    return result;
}
QStringList numberedVolumes(const QFileInfo &archive,qsizetype limit){
    QStringList volumes;
    const auto prefix=archive.fileName()+'.';
    QDirIterator entries(archive.absolutePath(),QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot);
    while(entries.hasNext()){
        const auto path=entries.next();const auto name=entries.fileName();
        if(!key(name).startsWith(key(prefix)))continue;
        const auto suffix=QStringView(name).mid(prefix.size());
        if(suffix.size()<3||!std::all_of(suffix.begin(),suffix.end(),[](QChar c){return c>='0'&&c<='9';}))continue;
        volumes.append(path);
        if(volumes.size()>=limit)break;
    }
    return volumes;
}
Result publishVolumes(const QStringList &volumes,const QFileInfo &destination,const std::function<bool()> &cancelled){
    QStringList installed;
    Result result;
    for(const auto &path:volumes){
        const auto suffix=QFileInfo(path).suffix();
        const auto target=destination.absoluteFilePath()+'.'+suffix;
        if(cancelled&&cancelled()){result.status=Status::Cancelled;break;}
        std::string error;
        if(!plain(path)||!NativeUpdate::syncFile(native(path),&error)||!QFile::rename(path,target)){
            result=failure("Cannot publish archive volume");break;
        }
        installed.append(target);
    }
    if(!installed.isEmpty())result.changedDirectories={destination.absolutePath()};
    if(installed.size()==volumes.size()){
        result.status=Status::Success;result.outputPaths=installed.mid(0,64);return result;
    }
    for(auto it=installed.crbegin();it!=installed.crend();++it){
        if(!QFile::remove(*it)){
            result.status=Status::Failed;result.message="Cannot remove incomplete archive volumes";
            result.recoveryDirectory=destination.absolutePath();
        }
    }
    return result;
}
Result create(const QString &tool,const Request &r,const std::function<bool()> &cancelled){
    const QFileInfo destination(r.destination);
    if(!destination.isAbsolute()||!plain(r.destination,true)||!destination.absoluteDir().exists()||destination.isDir())return failure("Invalid output archive path");
    if(r.volumeBytes&&(destination.exists()||!numberedVolumes(destination,1).isEmpty()))return failure("Archive volume destination already exists");
    if(destination.exists()&&!r.overwrite){Result result;result.status=Status::ConfirmOverwrite;return result;}
    if(r.additionalSources.size()>16)return failure("Too many additional archive sources");
    for(const auto &extra:r.additionalSources)for(const auto &source:r.sources)
        if(key(extra)==key(source))return failure("Duplicate additional archive source");
    const auto sources=r.sources+r.additionalSources;
    QString parent=QFileInfo(r.sources.first()).absolutePath();
    for(const auto &source:sources)while(key(source)!=key(parent)&&!key(source).startsWith(key(parent.endsWith('/')?parent:parent+'/'))){
        const auto next=QFileInfo(parent).absolutePath();if(next==parent)return failure("Select sources on the same filesystem root");parent=next;
    }
    QStringList relative,additional;for(const auto &source:sources){
        const bool extra=r.additionalSources.contains(source);
        if(!plain(source)||!QFileInfo(source).exists())return failure("Invalid archive source path");
        if(QFileInfo(source).isDir())for(auto it=fs::recursive_directory_iterator(native(source));it!=fs::recursive_directory_iterator();++it){
            const auto &entry=*it;
            if(cancelled&&cancelled()){Result result;result.status=Status::Cancelled;return result;}
            if(!extra&&FileArchive::sourceExcluded(text(entry.path()),r.excludedDirectories)){if(entry.is_directory())it.disable_recursion_pending();continue;}
            if(!plain(text(entry.path()))||!entry.is_directory()&&!entry.is_regular_file())return failure("Archive sources contain unsupported links or special files");
        }
        const auto name=QDir(parent).relativeFilePath(source);if(!safeName(name))return failure("Invalid archive source path");
        if(key(source)==key(r.destination)||QFileInfo(source).isDir()&&key(r.destination).startsWith(key(source+'/')))return failure("Output archive cannot be inside a selected source");
        bool covered=false;for(const auto &other:r.sources)if(!extra&&key(other)!=key(source)&&QFileInfo(other).isDir()&&key(source).startsWith(key(other+'/')))covered=true;
        auto &names=extra?additional:relative;if(!covered&&!names.contains(name))names.append(name);
    }
    QTemporaryDir staging(destination.absoluteDir().filePath(".crf-create-XXXXXX"));if(!staging.isValid())return failure("Cannot create archive staging");
    const auto outputPath=staging.filePath(r.operation==Operation::CreateZip?"payload.zip":"payload.7z");
    QStringList args{"a",r.operation==Operation::CreateZip?"-tzip":"-t7z","-mx"+QString::number(r.compression),"-y","-bso0","-ssw"};
    const auto baseArgs=args;
    if(r.excludedDirectories.size()>16)return failure("Too many excluded archive directories");
    for(const auto &excluded:r.excludedDirectories){const auto relative=QDir(parent).relativeFilePath(excluded);if(!safeName(relative))return failure("Invalid excluded archive directory");args<<"-xr!"+relative;}
    if(r.operation==Operation::Create7z)args<<"-md32m"<<"-ms=on";
    if(r.volumeBytes)args<<"-v"+QString::number(r.volumeBytes)+"b";
    if(!r.password.isEmpty()){args<<"-p";if(r.operation==Operation::Create7z)args<<"-mhe=on";}
    args<<"--"<<outputPath;args<<relative;
    auto stage=r;
    if(r.progress)stage.progress=[progress=r.progress,limit=additional.isEmpty()?95:45](int value){progress(value*limit/100);};
    QByteArray output;auto result=invoke(tool,args,stage,&output,cancelled,parent,2);if(result.status!=Status::Success)return result;
    if(!additional.isEmpty()){
        auto appendArgs=baseArgs;
        if(r.operation==Operation::Create7z)appendArgs<<"-md32m"<<"-ms=on";
        if(!r.password.isEmpty()){appendArgs<<"-p";if(r.operation==Operation::Create7z)appendArgs<<"-mhe=on";}
        appendArgs<<"--"<<outputPath;appendArgs<<additional;
        if(r.progress)stage.progress=[progress=r.progress](int value){progress(45+value*45/100);};
        result=invoke(tool,appendArgs,stage,&output,cancelled,parent,2);if(result.status!=Status::Success)return result;
    }
    QStringList volumes;
    if(r.volumeBytes){
        volumes=numberedVolumes(QFileInfo(outputPath),10000);
        if(volumes.isEmpty()||volumes.size()>9999)return failure("Invalid created archive volume count");
        std::sort(volumes.begin(),volumes.end(),[](const QString &a,const QString &b){return QFileInfo(a).suffix().toUInt()<QFileInfo(b).suffix().toUInt();});
        for(int i=0;i<volumes.size();++i){
            const QFileInfo part(volumes[i]);
            if(part.suffix()!=QStringLiteral("%1").arg(i+1,3,10,QChar('0'))||!part.isFile()||!plain(part.filePath())||part.size()<=0||quint64(part.size())>r.volumeBytes)
                return failure("Invalid created archive volume sequence");
        }
    }
    if(r.progress||r.volumeBytes){
        if(r.progress)r.progress(96);
        output.clear();
        auto verified=invoke(tool,{"l","-slt","-ba","--",volumes.isEmpty()?outputPath:volumes.first()},r,&output,cancelled,parent);
        if(verified.status!=Status::Success)return verified;
        QVector<Entry> entries;if(!listing(output,&entries,false))return failure("Invalid created archive headers");
    }
    if(cancelled&&cancelled()){result.status=Status::Cancelled;return result;}
    if(!volumes.isEmpty()){
        if(destination.exists()||!numberedVolumes(destination,1).isEmpty())return failure("Archive volume destination already exists");
        result=publishVolumes(volumes,destination,cancelled);
        if(result.status==Status::Success&&r.progress)r.progress(100);
        return result;
    }
    if(QFileInfo::exists(r.destination)&&!r.overwrite)return failure("Output archive appeared during compression");
    std::string error;
    if(!NativeUpdate::syncFile(native(outputPath),&error)||!NativeUpdate::durableRename(native(outputPath),native(r.destination),&error)){auto failed=failure(QString::fromStdString(error));failed.changedDirectories={destination.absolutePath()};return failed;}
    result.changedDirectories={destination.absolutePath()};
    result.outputPaths={r.destination};
    if(r.progress)r.progress(100);
    return result;
}
}
QString toolPath(){const auto *info=toolInfo();return info?QDir(QCoreApplication::applicationDirPath()).filePath("tools/7zip/"+QString::fromLatin1(info->file)):QString();}
bool openOriginalCompressionDialog(const QStringList &sources,const QString &destination){
#ifdef Q_OS_WIN
    if(sources.isEmpty()||sources.size()>10000||!QDir::isAbsolutePath(destination))return false;
    QStringList args{"a","-ad","-t7z","--",QDir::toNativeSeparators(destination)};
    qsizetype units=destination.size()+64;
    for(const auto &source:sources){
        units+=source.size()+4;
        if(!QDir::isAbsolutePath(source)||source.contains(QChar::Null)||source.contains('"')||units>30000)return false;
        args.append(QDir::toNativeSeparators(source));
    }
    if(destination.contains(QChar::Null)||destination.contains('"'))return false;
    for(DWORD view:{RRF_SUBKEY_WOW6464KEY,RRF_SUBKEY_WOW6432KEY}){
        wchar_t path[4096]{};
        DWORD bytes=sizeof(path);
        if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\7-Zip",L"Path",RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ|view,nullptr,path,&bytes)!=ERROR_SUCCESS)continue;
        const auto folder=QString::fromWCharArray(path);
        if(!QDir::isAbsolutePath(folder))continue;
        const auto program=QDir(folder).filePath("7zG.exe");
        if(QFileInfo(program).isFile()&&QProcess::startDetached(program,args,QFileInfo(sources.first()).absolutePath()))return true;
    }
#else
    Q_UNUSED(sources);Q_UNUSED(destination);
#endif
    return false;
}
bool sourceExcluded(const QString &path,const QStringList &directories){
    const auto value=key(QDir::cleanPath(path));
    for(const auto &directory:directories){const auto root=key(QDir::cleanPath(directory));if(value==root||value.startsWith(root+'/'))return true;}
    return false;
}
QVector<Entry> selectedEntries(const QVector<Entry> &entries,const QStringList &members,bool *valid){
    if(members.isEmpty()){if(valid)*valid=true;return entries;}
    QSet<QString> wanted,found;for(const auto &member:members)wanted.insert(key(member));QVector<Entry> selected;
    for(const auto &entry:entries){
        auto path=key(entry.path);bool included=false;
        for(;;){
            if(wanted.contains(path)){found.insert(path);included=true;}
            const auto slash=path.lastIndexOf('/');if(slash<0)break;path.truncate(slash);
        }
        if(included)selected.append(entry);
    }
    if(valid)*valid=found==wanted;return selected;
}
QString namedDestination(const QString &path){const QFileInfo info(path);const auto name=info.completeBaseName();return name.isEmpty()||name=="."||name==".."?QString():info.absoluteDir().filePath(name);}
bool readableName(const QString &path,bool directory){
    if(directory)return false;
    static const QStringList suffixes{"7z","zip","zipx","cab","tar","gz","gzip","tgz","tpz","bz2","bzip2","tbz","tbz2","xz","txz","zst","tzst","lzma","lzma86",
        "rar","r00","arj","lzh","lha","cpio","rpm","deb","udeb","ar","iso","udf","dmg","xar","xip","z","taz","001","ova","wim","swm","esd","ppkg","jar","xpi","apk","appx","epub","ipa"};
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}
Result perform(const Request &input,const std::function<bool()> &cancelled){
    try{
        Request r=input;
        for(auto &source:r.sources)source=QDir::cleanPath(QDir::fromNativeSeparators(source));
        if(!r.destination.isEmpty())r.destination=QDir::cleanPath(QDir::fromNativeSeparators(r.destination));
        if(r.sources.isEmpty()||r.sources.size()>10000||r.password.size()>1024||r.compression<0||r.compression>9||!QStringList{"","7z","zip","tar","gzip","bzip2","xz"}.contains(r.format))return failure("Invalid archive request");
        if(r.volumeBytes&&(r.operation!=Operation::Create7z||r.volumeBytes<1024*1024||r.volumeBytes>(quint64(1)<<40)||!r.additionalSources.isEmpty()))return failure("Invalid archive volume size");
        if(r.extractionLayout!=ExtractionLayout::IntoDirectory&&(r.extractionLayout!=ExtractionLayout::AlongsideEachArchive||r.operation!=Operation::Extract))return failure("Invalid archive request");
        if(r.operation==Operation::List&&r.sources.size()!=1)return failure("Select one archive to open");
        if(!r.members.isEmpty()){
            if(r.operation!=Operation::Extract||r.sources.size()!=1||r.members.size()>10000)return failure("Invalid selected archive members");
            qsizetype bytes=0;for(const auto &member:r.members){bytes+=member.size();if(!safeName(member)||bytes>1024*1024)return failure("Invalid selected archive members");}
            r.members.removeDuplicates();
            QSet<QString> requested;for(const auto &member:r.members)requested.insert(key(member));
            QStringList roots;for(const auto &member:r.members){
                bool covered=false;for(int slash=member.indexOf('/');slash>=0;slash=member.indexOf('/',slash+1))if(requested.contains(key(member.left(slash)))){covered=true;break;}
                if(!covered)roots.append(member);
            }r.members=std::move(roots);
        }
        if(cancelled&&cancelled()){Result result;result.status=Status::Cancelled;return result;}
        const auto *info=toolInfo();
        if(!info||!ArchiveProcess::verifyTool(toolPath(),info->sha256,info->companion,info->companionSha256,cancelled)){
            if(cancelled&&cancelled()){Result result;result.status=Status::Cancelled;return result;}
            return failure("Bundled archive tool integrity mismatch");
        }
        for(const auto &source:r.sources)if(!QFileInfo(source).isAbsolute()||!QFileInfo::exists(source)||!plain(source)||!QFileInfo(source).isFile()&&!QFileInfo(source).isDir())return failure("Archive source no longer exists or is unsafe");
        if(r.operation==Operation::Create7z||r.operation==Operation::CreateZip)return create(toolPath(),r,cancelled);
        for(const auto &source:r.sources)if(!QFileInfo(source).isFile())return failure("Select archive files");
        if(r.operation==Operation::Extract)return extract(toolPath(),r,cancelled);
        Result result;result.status=Status::Success;
        for(const auto &source:r.sources){
            QByteArray output;QStringList args=r.operation==Operation::List?QStringList{"l","-slt","-ba"}:QStringList{"t"};
            if(!r.format.isEmpty())args<<"-t"+r.format;args<<"--"<<source;
            const auto operation=invoke(toolPath(),args,r,&output,cancelled);if(operation.status!=Status::Success)return operation;
            if(r.operation==Operation::List&&!listing(output,&result.entries,false))return failure("Unsafe or malformed archive listing");
            if(r.operation==Operation::Test){
                QMap<QString,quint64> values;
                static const QRegularExpression summary("^(Files|Folders|Size|Compressed):[ \\t]*([0-9]+)[ \\t\\r]*$",QRegularExpression::MultilineOption);
                auto matches=summary.globalMatch(QString::fromUtf8(output));
                while(matches.hasNext()){
                    const auto match=matches.next();bool valid=false;const auto number=match.captured(2).toULongLong(&valid);
                    if(!valid||values.contains(match.captured(1)))return failure("Archive statistics are unavailable");
                    values.insert(match.captured(1),number);
                }
                if(!values.contains("Size")||!values.contains("Compressed"))return failure("Archive statistics are unavailable");
                result.files+=values.value("Files",values.contains("Folders")?0:1);result.folders+=values.value("Folders");
                result.bytes+=values.value("Size");result.packedBytes+=values.value("Compressed");
            }
        }
        return result;
    }catch(const std::exception &){return failure("Archive filesystem operation failed");}
}
Result readMember(const Request &input,const QString &member,QByteArray *bytes,const std::function<bool()> &cancelled){
    if(!bytes||member.isEmpty()||!safeName(member,true)||member.size()>1024*1024)return failure("Invalid archive preview member");
    Request request=input;request.operation=Operation::Extract;request.members={member};request.destination.clear();
    if(request.sources.size()!=1||request.password.size()>1024)return failure("Invalid archive preview request");
    const auto *info=toolInfo();if(!info||!ArchiveProcess::verifyTool(toolPath(),info->sha256,info->companion,info->companionSha256,cancelled))return cancelled&&cancelled()?Result{Status::Cancelled}:failure("Bundled archive tool integrity mismatch");
    const auto source=QDir::cleanPath(QDir::fromNativeSeparators(request.sources.first()));
    if(!QFileInfo(source).isAbsolute()||!QFileInfo::exists(source)||!plain(source)||!QFileInfo(source).isFile())return failure("Archive source no longer exists or is unsafe");
    QByteArray list;QStringList listArgs{"l","-slt","-ba"};if(!request.format.isEmpty())listArgs<<"-t"+request.format;listArgs<<"--"<<source;
    auto listed=invoke(toolPath(),listArgs,request,&list,cancelled);if(listed.status!=Status::Success)return listed;QVector<Entry> entries;
    if(!listing(list,&entries,false))return failure("Unsafe or malformed archive listing");
    const auto found=std::find_if(entries.cbegin(),entries.cend(),[&](const Entry &entry){return entry.path==member;});
    if(found==entries.cend()||found->directory||found->link||found->size>8*1024*1024)return failure("Archive preview member is unavailable or too large");
    QStringList args{"x","-so","-i!"+member};if(!request.format.isEmpty())args<<"-t"+request.format;args<<"--"<<source;
    QByteArray output;auto result=invoke(toolPath(),args,request,&output,cancelled,{},1,8*1024*1024);
    if(result.status==Status::Success&&quint64(output.size())!=found->size)return failure("Archive preview member size mismatch");
    if(result.status==Status::Success)*bytes=std::move(output);return result;
}
}
