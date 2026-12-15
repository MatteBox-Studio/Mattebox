#pragma once
#include <QMimeDatabase>
#include <QMimeType>
#include <QStringView>
#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>
#include <algorithm>

// Filename classification is shared by presentation and every view's filter.
// MIME glob lookup never opens file contents or depends on an installed player.
namespace FileTypes {
inline bool textContent(QStringView text){
    return std::none_of(text.begin(),text.end(),[](QChar c){return c.unicode()<32&&c!='\n'&&c!='\r'&&c!='\t'&&c.unicode()!=12;});
}
// Worker-only applicability probe. Named MIME families need no content read;
// unknown names get one bounded prefix, never a GUI-thread full-file parse.
inline bool textAssociation(const QString &path){
    const QFileInfo info(path);if(!info.isFile())return false;
    const QMimeDatabase database;const auto mime=database.mimeTypeForFile(path,QMimeDatabase::MatchExtension);
    if(mime.inherits("text/plain"))return true;
    if(!mime.isDefault())return false;
    QFile file(path);if(!file.open(QIODevice::ReadOnly))return false;
    const auto bytes=file.read(4096);if(file.error()!=QFileDevice::NoError)return false;
    if(bytes.isEmpty())return file.atEnd();
    QStringDecoder decoder(QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8));const QString text=decoder.decode(bytes);
    if(!decoder.hasError())return textContent(text);
    return database.mimeTypeForData(bytes).inherits("text/plain");
}
enum Filter { All, Files, Folders, Videos, Images, Archives, Audio, Count };
enum class NativeImageCodec { None, Exr, Radiance };
inline NativeImageCodec nativeImageCodec(const QString &name){
    const auto extension=QStringView(name).mid(name.lastIndexOf('.')+1);
    if(extension.compare(QLatin1StringView("exr"),Qt::CaseInsensitive)==0)return NativeImageCodec::Exr;
    if(extension.compare(QLatin1StringView("hdr"),Qt::CaseInsensitive)==0||extension.compare(QLatin1StringView("rgbe"),Qt::CaseInsensitive)==0)return NativeImageCodec::Radiance;
    return NativeImageCodec::None;
}
inline bool nativeImageReader(const QString &name){return nativeImageCodec(name)!=NativeImageCodec::None;}
inline bool knownImageName(const QString &name){
    if(nativeImageReader(name))return true;
    const auto extension=QStringView(name).mid(name.lastIndexOf('.')+1);
    for(const auto *value:{"bmp","dib","gif","icns","ico","jfif","jpe","jpeg","jpg","pbm","pgm","png","ppm","svg","svgz","tga","tif","tiff","wbmp","webp","xbm","xpm"})
        if(extension.compare(QLatin1StringView(value),Qt::CaseInsensitive)==0)return true;
    return false;
}
inline bool knownVideoName(const QString &name){
    const auto extension=QStringView(name).mid(name.lastIndexOf('.')+1);
    for(const auto *value:{"3g2","3gp","asf","avi","flv","m2ts","m4v","mkv","mov","mp4","mpe","mpeg","mpg","mts","ogv","rm","rmvb","ts","vob","webm","wmv"})
        if(extension.compare(QLatin1StringView(value),Qt::CaseInsensitive)==0)return true;
    return false;
}
inline bool archiveName(const QString &name){
    const auto extension=QStringView(name).mid(name.lastIndexOf('.')+1);
    for(const auto *value:{"zip","zipx","7z","rar","tar","gz","gzip","bz2","bzip2","xz","zst","tgz","tpz","tbz","tbz2","txz","tzst","wim","cab","lz","lzma","lzma86"})
        if(extension.compare(QLatin1StringView(value),Qt::CaseInsensitive)==0)return true;
    return false;
}
inline bool definitelyNotMedia(const QString &name){
    if(archiveName(name))return true;
    const auto extension=QStringView(name).mid(name.lastIndexOf('.')+1);
    for(const auto *value:{"txt","text","md","markdown","rst","log","csv","tsv","json","jsonl","xml","yaml","yml","toml","ini","cfg","conf","properties","reg","sql","html","htm","css","js","mjs","cjs","ts","tsx","jsx","c","cc","cpp","cxx","h","hh","hpp","hxx","rs","go","py","pyw","java","kt","kts","cs","sh","bash","zsh","ps1","bat","cmd","cmake","gradle","pdf","doc","docx","odt","xls","xlsx","ods","ppt","pptx","odp","exe","dll","msi","lnk","url"})
        if(extension.compare(QLatin1StringView(value),Qt::CaseInsensitive)==0)return true;
    return false;
}
inline bool accepts(int filter,const QString &name,bool folder){
    if(filter==All)return true;
    if(filter==Files)return !folder;
    if(filter==Folders)return folder;
    if(folder)return false;
    if(filter==Archives)return archiveName(name);
    if(filter==Images&&knownImageName(name))return true;
    if(filter==Videos&&knownVideoName(name))return true;
    if(filter!=Videos&&filter!=Images&&filter!=Audio)return false;
    const auto prefix=filter==Videos?QLatin1StringView("video/"):filter==Audio?QLatin1StringView("audio/"):QLatin1StringView("image/");
    const QMimeDatabase database;
    for(const auto &type:database.mimeTypesForFileName(name))
        if(type.name().startsWith(prefix))return true;
    return false;
}
}
