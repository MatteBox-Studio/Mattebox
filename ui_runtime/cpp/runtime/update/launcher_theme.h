#pragma once
#include <filesystem>
#include <string>

namespace NativeUpdate {
struct LauncherRgb { unsigned char red,green,blue; };
struct LauncherTheme {
    LauncherRgb background{252,252,252},border{190,190,190},track{237,235,233},
        accent{16,110,190},text{48,47,46},muted{81,80,79},status{81,80,79};
    std::string font="Segoe UI,Microsoft YaHei UI,Noto Sans CJK SC,sans-serif";
};
// One immutable presentation snapshot per native launcher process. No Qt or
// loaded application libraries may be held open during program replacement.
const LauncherTheme &launcherTheme();
void configureLauncherTheme(const std::filesystem::path &root);
bool saveLauncherTheme(const std::filesystem::path &root,const LauncherTheme &,std::string *error=nullptr);
std::wstring launcherWindowsFont();
std::wstring launcherText(const std::string &utf8);
std::wstring launcherFailureText(const std::string &detail);
}
