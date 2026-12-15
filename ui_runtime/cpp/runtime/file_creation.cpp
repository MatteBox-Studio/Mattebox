#include "file_creation.h"
#include "runtime_paths.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QSet>
#include <QVariant>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
QString text(const char16_t *value){return QString::fromUtf16(value);}
bool document(const QString &suffix){
    const auto mime=QMimeDatabase().mimeTypeForFile("new"+suffix,QMimeDatabase::MatchExtension);
    const auto name=mime.name();
    return mime.inherits("text/plain")||name=="application/pdf"||name.contains("document")||
        name.contains("office")||name.contains("msword")||name.contains("spreadsheet")||
        name.contains("presentation")||name.contains("ms-excel")||name.contains("ms-powerpoint")||name.contains("rtf");
}
QString templateDirectory(){
    return RuntimePaths::userTemplatesDirectory();
}
#ifdef Q_OS_WIN
class Registration final {
    HKEY m_key=nullptr;bool m_owned=false;
public:
    explicit Registration(const QString &path={}){
        if(path.isEmpty())m_key=HKEY_CLASSES_ROOT;
        else m_owned=RegOpenKeyExW(HKEY_CLASSES_ROOT,reinterpret_cast<LPCWSTR>(path.utf16()),0,KEY_READ,&m_key)==ERROR_SUCCESS;
    }
    ~Registration(){if(m_owned)RegCloseKey(m_key);}
    QStringList groups()const{
        QStringList result;if(!m_key)return result;
        for(DWORD index=0;index<16384;++index){wchar_t name[256];DWORD size=256;
            const auto status=RegEnumKeyExW(m_key,index,name,&size,nullptr,nullptr,nullptr,nullptr);
            if(status==ERROR_NO_MORE_ITEMS)break;if(status==ERROR_SUCCESS)result.append(QString::fromWCharArray(name,int(size)));
        }return result;
    }
    QVariant value(const wchar_t *name)const{
        if(!m_key)return {};DWORD type=0,size=0;
        if(RegQueryValueExW(m_key,name,nullptr,&type,nullptr,&size)!=ERROR_SUCCESS||size>256*1024)return {};
        QByteArray bytes(int(size+2),'\0');
        if(RegQueryValueExW(m_key,name,nullptr,&type,reinterpret_cast<BYTE *>(bytes.data()),&size)!=ERROR_SUCCESS)return {};
        if(type==REG_BINARY)return bytes.left(int(size));
        if(type==REG_SZ||type==REG_EXPAND_SZ)return QString::fromWCharArray(reinterpret_cast<const wchar_t *>(bytes.constData()));
        return {};
    }
};
QString expand(const QString &value){
    const auto size=ExpandEnvironmentStringsW(reinterpret_cast<LPCWSTR>(value.utf16()),nullptr,0);
    if(!size||size>32768)return {};
    std::wstring buffer(size,L'\0');
    if(!ExpandEnvironmentStringsW(reinterpret_cast<LPCWSTR>(value.utf16()),buffer.data(),size))return {};
    return QString::fromWCharArray(buffer.c_str());
}
QString registeredTemplate(const QString &value,const QString &templates){
    const auto path=expand(value);if(path.isEmpty())return {};
    if(QFileInfo(path).isAbsolute())return QFileInfo(path).isFile()?path:QString();
    const auto windows=qEnvironmentVariable("WINDIR");
    for(const auto &directory:{QDir(windows).filePath("ShellNew"),templates,
        QDir(qEnvironmentVariable("APPDATA")).filePath("Microsoft/Windows/Templates"),
        QDir(qEnvironmentVariable("PROGRAMDATA")).filePath("Microsoft/Windows/Templates")}){
        const auto candidate=QDir(directory).filePath(path);
        if(QFileInfo(candidate).isFile())return candidate;
    }
    return {};
}
#endif
}
QVector<FileCreation::Type> FileCreation::defaults(){
    return {{"folder",text(u"\u6587\u4ef6\u5939"),{},{},{},true},
            {"txt",text(u"TXT \u6587\u6863"),".txt",{},{},false}};
}
QVector<FileCreation::Type> FileCreation::discover(const QString &templateRoot){
    const auto templates=templateRoot.isEmpty()?templateDirectory():templateRoot;
    auto result=defaults();QSet<QString> known{"folder","txt"};qsizetype dataBytes=0;
#ifdef Q_OS_WIN
    Registration registry;
    for(const auto &extension:registry.groups()){
        if(result.size()>=128)break;
        if(!extension.startsWith('.')||extension.size()>32||!document(extension))continue;
        const auto id=extension.mid(1).toLower();if(known.contains(id))continue;
        Registration extensionKey(extension);const auto program=extensionKey.value(L"").toString();
        QStringList registrations{"ShellNew"};
        if(!program.isEmpty()&&!program.contains('/')&&!program.contains('\\'))registrations.append(program+"/ShellNew");
        for(const auto &group:registrations){
            Registration registration(extension+'\\'+QString(group).replace('/','\\'));Type type{id,extension.mid(1).toUpper()+text(u" \u6587\u6863"),extension};bool supported=false;
            if(registration.value(L"NullFile").isValid())supported=true;
            else if(registration.value(L"FileName").isValid()){type.source=registeredTemplate(registration.value(L"FileName").toString(),templates);supported=!type.source.isEmpty();}
            else if(registration.value(L"Data").isValid()){
                type.data=registration.value(L"Data").toByteArray();supported=type.data.size()<=256*1024&&dataBytes+type.data.size()<=4*1024*1024;
            }
            if(supported){dataBytes+=type.data.size();result.append(std::move(type));known.insert(id);break;}
        }
    }
#else
    const auto directory=templates;
    if(!directory.isEmpty())for(const auto &file:QDir(directory).entryInfoList(QDir::Files|QDir::Readable|QDir::NoSymLinks,QDir::Name)){
        if(result.size()>=128)break;
        const auto suffix='.'+file.suffix();if(!document(suffix))continue;
        result.append({"template-"+QString::number(result.size()),file.completeBaseName(),suffix,file.absoluteFilePath()});
    }
#endif
    return result;
}
QString FileCreation::create(const Type &type,const QString &directory,const QString &name){
    const QFileInfo parent(directory);
    if(!parent.isAbsolute()||!parent.isDir()||!parent.isWritable()||name.trimmed().isEmpty()||name=="."||name==".."||
       name.contains('/')||name.contains('\\')||name.contains(QChar::Null))return text(u"\u65e0\u6cd5\u65b0\u5efa\uff1a\u540d\u79f0\u6216\u76ee\u6807\u76ee\u5f55\u65e0\u6548");
#ifdef Q_OS_WIN
    const auto stem=name.section('.',0,0).toUpper();
    if(name.contains(':')||name.endsWith('.')||name.endsWith(' ')||stem=="CON"||stem=="PRN"||stem=="AUX"||stem=="NUL"||
       (stem.size()==4&&(stem.startsWith("COM")||stem.startsWith("LPT"))&&stem.back()>='1'&&stem.back()<='9'))
        return text(u"\u65e0\u6cd5\u65b0\u5efa\uff1a\u6587\u4ef6\u540d\u65e0\u6548");
#endif
    const auto target=QDir(parent.canonicalFilePath()).filePath(name);
    if(QFileInfo::exists(target)||QFileInfo(target).isSymLink())return text(u"\u65e0\u6cd5\u65b0\u5efa\uff1a\u540c\u540d\u6761\u76ee\u5df2\u5b58\u5728");
    if(type.folder){if(QDir(parent.canonicalFilePath()).mkdir(name))return {};}
    else if(!type.source.isEmpty()){
        if(QFileInfo(type.source).isFile()&&QFile::copy(type.source,target)){
            QFile::setPermissions(target,QFile::permissions(target)|QFileDevice::WriteOwner|QFileDevice::WriteUser);return {};
        }
    }else{
        QFile file(target);
        if(file.open(QIODevice::WriteOnly|QIODevice::NewOnly)){
            const bool written=file.write(type.data)==type.data.size()&&file.flush();file.close();
            if(written)return {};QFile::remove(target);
        }
    }
    return text(u"\u65b0\u5efa\u5931\u8d25\uff1a\u8bf7\u68c0\u67e5\u76ee\u5f55\u6743\u9650\u548c\u7cfb\u7edf\u6a21\u677f");
}
