#include "launcher_theme.h"
#include "native_io.h"
#include <array>
#include <codecvt>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace NativeUpdate {
namespace {
LauncherTheme &current(){static LauncherTheme value;return value;}
std::filesystem::path file(const std::filesystem::path &root){return root/"config/runtime/updates/launcher-theme";}
std::array<LauncherRgb *,7> colors(LauncherTheme &value){
    return {&value.background,&value.border,&value.track,&value.accent,&value.text,&value.muted,&value.status};
}
bool validFont(const std::string &font){
    if(font.empty()||font.size()>512)return false;
    for(unsigned char ch:font)if(ch<32||ch==127||ch==':'||ch=='=')return false;
    return true;
}
}
const LauncherTheme &launcherTheme(){return current();}
void configureLauncherTheme(const std::filesystem::path &root){
    LauncherTheme value;std::string bytes;
    if(readBounded(file(root),4096,&bytes,nullptr)){
        std::istringstream stream(bytes);int schema=0;bool valid=bool(stream>>schema)&&schema==1;
        for(auto *color:colors(value)){
            int r=0,g=0,b=0;
            if(!(stream>>r>>g>>b)||r<0||r>255||g<0||g>255||b<0||b>255){valid=false;break;}
            *color={static_cast<unsigned char>(r),static_cast<unsigned char>(g),static_cast<unsigned char>(b)};
        }
        std::string extra;
        valid=valid&&bool(stream>>std::quoted(value.font))&&validFont(value.font)&&!(stream>>extra);
        if(valid){current()=std::move(value);return;}
    }
    current()=LauncherTheme{};
}
bool saveLauncherTheme(const std::filesystem::path &root,const LauncherTheme &source,std::string *error){
    if(!validFont(source.font))return false;
    auto value=source;std::ostringstream stream;stream<<"1\n";
    for(const auto *color:colors(value))stream<<int(color->red)<<' '<<int(color->green)<<' '<<int(color->blue)<<'\n';
    stream<<std::quoted(value.font)<<'\n';
    const auto target=file(root);std::string previous;
    if(readBounded(target,4096,&previous,nullptr)&&previous==stream.str())return true;
    return makeDirectory(target.parent_path(),error)&&durableWrite(target,stream.str(),error);
}
std::wstring launcherWindowsFont(){
    return launcherText(current().font.substr(0,current().font.find(',')));
}
std::wstring launcherText(const std::string &utf8){
    try {
#ifdef _WIN32
        return std::wstring_convert<std::codecvt_utf8_utf16<wchar_t>>().from_bytes(utf8);
#else
        return std::wstring_convert<std::codecvt_utf8<wchar_t>>().from_bytes(utf8);
#endif
    }catch(const std::range_error &){return L"\u66f4\u65b0\u672a\u5b8c\u6210";}
}
std::wstring launcherFailureText(const std::string &detail){
    if(detail.find("runtime")!=std::string::npos || detail.find("parent")!=std::string::npos)
        return L"\u66f4\u65b0\u672a\u5b8c\u6210\uff1a\u672c\u8f6f\u4ef6\u8fd8\u6709\u7a97\u53e3\u6216\u540e\u53f0\u4efb\u52a1\u672a\u9000\u51fa\uff0c\u8bf7\u5173\u95ed\u540e\u91cd\u8bd5\u3002";
    if(detail.find("busy")!=std::string::npos)
        return L"\u66f4\u65b0\u672a\u5b8c\u6210\uff1a\u53e6\u4e00\u9879\u66f4\u65b0\u6b63\u5728\u8fdb\u884c\uff0c\u8bf7\u7a0d\u540e\u91cd\u8bd5\u3002";
    if(detail.find("signature")!=std::string::npos || detail.find("identity")!=std::string::npos || detail.find("payload")!=std::string::npos)
        return L"\u66f4\u65b0\u672a\u5b8c\u6210\uff1a\u66f4\u65b0\u5305\u6821\u9a8c\u672a\u901a\u8fc7\uff0c\u8bf7\u91cd\u65b0\u4e0b\u8f7d\u3002";
    return L"\u66f4\u65b0\u672a\u5b8c\u6210\uff0c\u8bf7\u91cd\u8bd5\uff1b\u5982\u679c\u4ecd\u5931\u8d25\uff0c\u8bf7\u5bfc\u51fa\u65e5\u5fd7\u3002";
}
}
