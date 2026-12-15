#include <cstdlib>
#include <fstream>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    wchar_t marker[32768]{};const auto count=GetEnvironmentVariableW(L"CRF_OPEN_PROBE_MARKER",marker,32768);
    if(!count||count>=32768)return 2;
    std::ofstream file{std::filesystem::path(marker)};file<<"opened";return file?0:3;
}
#else
int main(){
    const auto *marker=std::getenv("CRF_OPEN_PROBE_MARKER");if(!marker)return 2;
    std::ofstream file(marker);file<<"opened";return file?0:3;
}
#endif
