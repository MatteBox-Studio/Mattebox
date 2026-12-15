#include "file_history_storage.h"
#include "file_locations.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QScopeGuard>
#include <array>
#include <cstring>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
#ifdef Q_OS_WIN
QByteArray handleIdentity(HANDLE handle){
    FILE_ID_INFO info{};
    if(GetFileInformationByHandleEx(handle,FileIdInfo,&info,sizeof(info)))
        return QByteArray("w128",4)+QByteArray(reinterpret_cast<const char *>(&info),sizeof(info));
    BY_HANDLE_FILE_INFORMATION legacy{};
    if(!GetFileInformationByHandle(handle,&legacy))return {};
    const DWORD values[]{legacy.dwVolumeSerialNumber,legacy.nFileIndexHigh,legacy.nFileIndexLow,
        legacy.ftCreationTime.dwHighDateTime,legacy.ftCreationTime.dwLowDateTime};
    return QByteArray("w64",3)+QByteArray(reinterpret_cast<const char *>(values),sizeof(values));
}
#endif
QByteArray identity(const QString &path){
#ifdef Q_OS_WIN
    const auto native=FileLocations::nativeFilePath(path);
    const auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(handle==INVALID_HANDLE_VALUE)return {};
    const auto close=qScopeGuard([&]{CloseHandle(handle);});return handleIdentity(handle);
#elif defined(Q_OS_LINUX)
    struct stat info{};const auto native=QFile::encodeName(path);
    if(::lstat(native.constData(),&info))return {};
    const quint64 values[]{quint64(info.st_dev),quint64(info.st_ino)};
    return QByteArray(reinterpret_cast<const char *>(values),sizeof(values));
#else
    Q_UNUSED(path);return {};
#endif
}
}
struct FileHistoryStorage::Parent {
    QString original,volume;
    QByteArray id;
#ifdef Q_OS_LINUX
    int descriptor=-1;
    ~Parent(){if(descriptor>=0)::close(descriptor);}
#endif
    QString location()const{
#ifdef Q_OS_WIN
        if(id.startsWith("w128")&&!volume.isEmpty()){
            const auto root=CreateFileW(reinterpret_cast<LPCWSTR>(volume.utf16()),FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
            if(root!=INVALID_HANDLE_VALUE){
                const auto closeRoot=qScopeGuard([&]{CloseHandle(root);});FILE_ID_DESCRIPTOR reference{};
                reference.dwSize=sizeof(reference);reference.Type=ExtendedFileIdType;
                std::memcpy(reference.ExtendedFileId.Identifier,id.constData()+4+sizeof(ULONGLONG),16);
                const auto parent=OpenFileById(root,&reference,FILE_READ_ATTRIBUTES,
                    FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,FILE_FLAG_BACKUP_SEMANTICS);
                if(parent!=INVALID_HANDLE_VALUE){
                    const auto closeParent=qScopeGuard([&]{CloseHandle(parent);});std::array<wchar_t,32768> buffer{};
                    const DWORD size=GetFinalPathNameByHandleW(parent,buffer.data(),DWORD(buffer.size()),VOLUME_NAME_DOS);
                    if(size&&size<buffer.size()&&handleIdentity(parent)==id){
                        auto path=QString::fromWCharArray(buffer.data());path.replace('\\','/');
                        if(path.startsWith("//?/UNC/",Qt::CaseInsensitive))return "//"+path.mid(8);
                        if(path.startsWith("//?/")&&path.size()>6&&path[5]==':')return path.mid(4);
                    }
                }
            }
        }
#elif defined(Q_OS_LINUX)
        if(descriptor>=0){
            std::array<char,32768> buffer{};const auto link=QByteArray("/proc/self/fd/")+QByteArray::number(descriptor);
            const auto size=::readlink(link.constData(),buffer.data(),buffer.size());
            if(size>0&&size<ssize_t(buffer.size())){
                const auto path=QFile::decodeName(QByteArray(buffer.data(),int(size)));
                if(identity(path)==id)return path;
            }
        }
#endif
        return !id.isEmpty()&&identity(original)==id?original:QString();
    }
};
FileHistoryStorage FileHistoryStorage::capture(const QString &path,const QString &identitySource){
    FileHistoryStorage result;const QFileInfo info(path);
    const auto original=QFileInfo(info.absolutePath()).canonicalFilePath();
    if(original.isEmpty())return result;
    const auto parentId=identity(original);if(parentId.isEmpty())return result;
    // Weak indexing shares descriptors without turning retired undo into a cache.
    static QMutex mutex;static QHash<QByteArray,std::weak_ptr<Parent>> parents;
    QMutexLocker lock(&mutex);
    for(auto it=parents.begin();it!=parents.end();)if(it.value().expired())it=parents.erase(it);else ++it;
    // A cloned Windows volume can repeat its serial and file IDs. Include its
    // canonical namespace in the index; each token still resolves by volume GUID.
#ifdef Q_OS_WIN
    const auto cacheKey=parentId+QByteArray(1,'\0')+original.toCaseFolded().toUtf8();
#else
    const auto cacheKey=parentId;
#endif
    auto parent=parents.value(cacheKey).lock();
    if(!parent){
        parent=std::make_shared<Parent>();parent->original=original;parent->id=parentId;
#ifdef Q_OS_WIN
        const auto native=FileLocations::nativeFilePath(original);std::array<wchar_t,32768> mount{},volume{};
        if(GetVolumePathNameW(reinterpret_cast<LPCWSTR>(native.utf16()),mount.data(),DWORD(mount.size()))&&
            GetVolumeNameForVolumeMountPointW(mount.data(),volume.data(),DWORD(volume.size())))parent->volume=QString::fromWCharArray(volume.data());
#elif defined(Q_OS_LINUX)
        const auto native=QFile::encodeName(original);parent->descriptor=::open(native.constData(),O_PATH|O_DIRECTORY|O_CLOEXEC);
        if(parent->descriptor>=0){
            struct stat opened{};const bool read=::fstat(parent->descriptor,&opened)==0;
            const quint64 values[]{quint64(opened.st_dev),quint64(opened.st_ino)};
            if(!read||QByteArray(reinterpret_cast<const char *>(values),sizeof(values))!=parentId){::close(parent->descriptor);parent->descriptor=-1;}
        }
#endif
        parents.insert(cacheKey,parent);
    }
    result.m_parent=std::move(parent);result.m_name=info.fileName();
    result.m_identity=identity(identitySource.isEmpty()?path:identitySource);return result;
}
QString FileHistoryStorage::location()const{
    if(!m_parent)return {};const auto parent=m_parent->location();
    return parent.isEmpty()?QString():QDir(parent).filePath(m_name);
}
QString FileHistoryStorage::verifiedLocation()const{
    const auto path=location();return !path.isEmpty()&&!m_identity.isEmpty()&&identity(path)==m_identity?path:QString();
}
void FileHistoryStorage::refreshIdentity(){m_identity=identity(location());}

QVariantMap FileHistoryStorage::serialize()const{
    if(!m_parent)return {};
    const auto current=m_parent->location();if(current.isEmpty())return {};
    return {{"parent",current},{"volume",m_parent->volume},{"parentId",m_parent->id},{"name",m_name},{"entryId",m_identity}};
}
FileHistoryStorage FileHistoryStorage::restore(const QVariantMap &record){
    FileHistoryStorage result;const auto path=record.value("parent").toString(),name=record.value("name").toString();
    const auto id=record.value("parentId").toByteArray(),entry=record.value("entryId").toByteArray();
    if(!QDir::isAbsolutePath(path)||name.isEmpty()||name=="."||name==".."||name.contains('/')||name.contains('\\')||path.size()>32768||name.size()>1024||id.isEmpty()||id.size()>64||entry.size()>64)return result;
    auto parent=std::make_shared<Parent>();parent->original=path;parent->id=id;parent->volume=record.value("volume").toString();
#ifdef Q_OS_WIN
    if(!parent->volume.isEmpty()&&(!parent->volume.startsWith(QStringLiteral("\\\\?\\Volume{"),Qt::CaseInsensitive)||!parent->volume.endsWith(QStringLiteral("}\\"))))return result;
    if(id.startsWith("w128")&&id.size()!=28)return result;
#elif defined(Q_OS_LINUX)
    if(id.size()!=16||(!entry.isEmpty()&&entry.size()!=16))return result;
    if(identity(path)==id){const auto native=QFile::encodeName(path);parent->descriptor=::open(native.constData(),O_PATH|O_DIRECTORY|O_CLOEXEC);}
#endif
    result.m_parent=std::move(parent);result.m_name=name;result.m_identity=entry;return result;
}
