#include "application_identity.h"
#include "generated_application_info.h"
#include "generated_application_icon.h"
#include <algorithm>
#include <unordered_map>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#elif defined(FRAME_APPLICATION_HAS_X11)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#endif

namespace ApplicationIdentity {
namespace {
std::filesystem::path launcher;
#ifdef _WIN32
struct NativeIcons {
    HICON largeIcon = nullptr;
    HICON smallIcon = nullptr;
};
std::unordered_map<std::uintptr_t,NativeIcons> nativeIcons;
void destroy(NativeIcons icons) {
    if (icons.largeIcon) DestroyIcon(icons.largeIcon);
    if (icons.smallIcon) DestroyIcon(icons.smallIcon);
}
bool valid(HICON icon){
    if(!icon)return false;ICONINFO info{};if(!GetIconInfo(icon,&info))return false;
    if(info.hbmColor)DeleteObject(info.hbmColor);if(info.hbmMask)DeleteObject(info.hbmMask);return true;
}
bool configureStore(IPropertyStore *store,const std::filesystem::path &target){
    bool changed=false;
    const auto set=[&](REFPROPERTYKEY key,const std::wstring &text){
        PROPVARIANT current{};auto result=store->GetValue(key,&current);
        const bool matches=SUCCEEDED(result)&&current.vt==VT_LPWSTR&&current.pwszVal&&text==current.pwszVal;
        PropVariantClear(&current);
        if(FAILED(result)||matches)return result;
        PROPVARIANT value{};result=InitPropVariantFromString(text.c_str(),&value);
        if(SUCCEEDED(result)){
            result=store->SetValue(key,value);PropVariantClear(&value);
            if(SUCCEEDED(result))changed=true;
        }
        return result;
    };
    // AppUserModelID notifies Explorer immediately: publish its icon first.
    auto result=set(PKEY_AppUserModel_RelaunchIconResource,iconPathForLauncher(target).wstring()+L",0");
    auto commandTarget=target;commandTarget.make_preferred();
    if(SUCCEEDED(result))result=set(PKEY_AppUserModel_RelaunchCommand,L"\""+commandTarget.wstring()+L"\"");
    const auto name=product();
    if(SUCCEEDED(result))result=set(PKEY_AppUserModel_RelaunchDisplayNameResource,std::wstring(name.begin(),name.end()));
    if(SUCCEEDED(result))result=set(PKEY_AppUserModel_ID,taskbarId());
    if(SUCCEEDED(result)&&changed)result=store->Commit();return SUCCEEDED(result);
}
#endif
}
std::string product(){return ApplicationInfo::product;}
std::string desktopId(bool source){
    auto value=product();std::transform(value.begin(),value.end(),value.begin(),[](unsigned char ch){
        return ch>='A'&&ch<='Z'?char(ch+'a'-'A'):char(ch);
    });return value+(source?".source":"");
}
std::wstring taskbarId(){const auto name=product();return L"Frame."+std::wstring(name.begin(),name.end())+L".Runtime";}
void initializeProcess(){
#ifdef _WIN32
    SetCurrentProcessExplicitAppUserModelID(taskbarId().c_str());
#endif
}
void setLauncher(const std::filesystem::path &path){launcher=path;}
std::filesystem::path iconPathForLauncher(const std::filesystem::path &target){
    const auto icon=target.parent_path()/"runtime/branding/application.ico";std::error_code error;
    auto path=std::filesystem::is_regular_file(icon,error)&&!error?icon:target;path.make_preferred();return path;
}
bool applyWindowsWindow(std::uintptr_t handle){
#ifdef _WIN32
    const auto window=reinterpret_cast<HWND>(handle);if(!window)return false;
    const auto load=[](int width,int height){
        auto icon=static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101),IMAGE_ICON,width,height,0));
        if(icon||launcher.empty())return icon;
        const auto source=iconPathForLauncher(launcher).wstring();
        return static_cast<HICON>(LoadImageW(nullptr,source.c_str(),IMAGE_ICON,width,height,LR_LOADFROMFILE));
    };
    auto &icons=nativeIcons[handle];
    if(!valid(icons.largeIcon)||!valid(icons.smallIcon)){
        destroy(icons);icons.largeIcon=load(GetSystemMetrics(SM_CXICON),GetSystemMetrics(SM_CYICON));
        icons.smallIcon=load(GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON));
    }
    // Restore emits Show again. Keep the established HWND identity stable;
    // rewriting it asks Explorer to refresh the window during activation.
    if(icons.largeIcon&&SendMessageW(window,WM_GETICON,ICON_BIG,0)!=reinterpret_cast<LRESULT>(icons.largeIcon))
        SendMessageW(window,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(icons.largeIcon));
    if(icons.smallIcon&&SendMessageW(window,WM_GETICON,ICON_SMALL,0)!=reinterpret_cast<LRESULT>(icons.smallIcon))
        SendMessageW(window,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(icons.smallIcon));
    IPropertyStore *store=nullptr;
    if(FAILED(SHGetPropertyStoreForWindow(window,IID_PPV_ARGS(&store))))return false;
    auto executable=launcher;
    if(executable.empty()){
        std::vector<wchar_t> path(32768);const auto count=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
        if(count&&count<path.size())executable=std::wstring(path.data(),count);
    }
    const bool result=configureStore(store,executable);store->Release();return result;
#else
    (void)handle;return true;
#endif
}
bool applyWindowsShortcut(void *shellLink,const std::filesystem::path &target){
#ifdef _WIN32
    if(!shellLink)return false;IPropertyStore *store=nullptr;
    if(FAILED(static_cast<IShellLinkW *>(shellLink)->QueryInterface(IID_PPV_ARGS(&store))))return false;
    const bool result=configureStore(store,target);store->Release();return result;
#else
    (void)shellLink;(void)target;return true;
#endif
}
bool ownsWindowsShortcut(void *shellLink){
#ifdef _WIN32
    if(!shellLink)return false;IPropertyStore *store=nullptr;
    if(FAILED(static_cast<IShellLinkW *>(shellLink)->QueryInterface(IID_PPV_ARGS(&store))))return false;
    PROPVARIANT value{};const auto status=store->GetValue(PKEY_AppUserModel_ID,&value);
    const bool result=SUCCEEDED(status)&&value.vt==VT_LPWSTR&&value.pwszVal&&taskbarId()==value.pwszVal;
    PropVariantClear(&value);store->Release();return result;
#else
    (void)shellLink;return true;
#endif
}
void clearWindowsWindow(std::uintptr_t handle){
#ifdef _WIN32
    const auto window=reinterpret_cast<HWND>(handle);if(!window)return;
    IPropertyStore *store=nullptr;
    if(SUCCEEDED(SHGetPropertyStoreForWindow(window,IID_PPV_ARGS(&store)))){
        PROPVARIANT empty{};store->SetValue(PKEY_AppUserModel_ID,empty);
        store->SetValue(PKEY_AppUserModel_RelaunchCommand,empty);
        store->SetValue(PKEY_AppUserModel_RelaunchDisplayNameResource,empty);
        store->SetValue(PKEY_AppUserModel_RelaunchIconResource,empty);store->Commit();store->Release();
    }
    if(const auto found=nativeIcons.find(handle);found!=nativeIcons.end()){
        SendMessageW(window,WM_SETICON,ICON_BIG,0);SendMessageW(window,WM_SETICON,ICON_SMALL,0);
        destroy(found->second);nativeIcons.erase(found);
    }
#else
    (void)handle;
#endif
}
bool matchesWindowsShortcut(void *shellLink,const std::filesystem::path &target){
#ifdef _WIN32
    if(!shellLink)return false;IPropertyStore *store=nullptr;
    if(FAILED(static_cast<IShellLinkW *>(shellLink)->QueryInterface(IID_PPV_ARGS(&store))))return false;
    const auto matches=[&](REFPROPERTYKEY key,const std::wstring &expected){
        PROPVARIANT value{};const auto status=store->GetValue(key,&value);
        const bool equal=SUCCEEDED(status)&&value.vt==VT_LPWSTR&&value.pwszVal&&expected==value.pwszVal;
        PropVariantClear(&value);return equal;
    };
    auto commandTarget=target;commandTarget.make_preferred();const auto name=product();
    const bool result=matches(PKEY_AppUserModel_RelaunchIconResource,iconPathForLauncher(target).wstring()+L",0")&&
        matches(PKEY_AppUserModel_RelaunchCommand,L"\""+commandTarget.wstring()+L"\"")&&
        matches(PKEY_AppUserModel_RelaunchDisplayNameResource,std::wstring(name.begin(),name.end()))&&matches(PKEY_AppUserModel_ID,taskbarId());
    store->Release();return result;
#else
    (void)shellLink;(void)target;return true;
#endif
}
void applyX11Window(void *connection,unsigned long window){
#if defined(FRAME_APPLICATION_HAS_X11) && !defined(_WIN32)
    auto *display=static_cast<Display *>(connection);if(!display||!window)return;
    const std::vector<unsigned long> pixels(std::begin(ApplicationIconData::pixels),std::end(ApplicationIconData::pixels));
    XChangeProperty(display,window,XInternAtom(display,"_NET_WM_ICON",False),XA_CARDINAL,32,PropModeReplace,
        reinterpret_cast<const unsigned char *>(pixels.data()),int(pixels.size()));
    auto name=desktopId(),application=product();XClassHint hint{const_cast<char *>(name.c_str()),const_cast<char *>(application.c_str())};
    XSetClassHint(display,window,&hint);
#else
    (void)connection;(void)window;
#endif
}
}
