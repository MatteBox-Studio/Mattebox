#include "window_shadow_policy.h"
#include <QByteArray>
#include <QString>
#include <QStringList>
#ifdef Q_OS_WIN
#include <windows.h>
#include <winternl.h>
#include <dwmapi.h>
#endif

QColor compositeNativeBorderColor(const QColor &outline,const QColor &background){
    const auto premultiplied=qPremultiply(outline.rgba());const int inverse=255-outline.alpha();
    const auto channel=[inverse](int foreground,int behind){const int value=behind*inverse;return foreground+((value+(value>>8)+128)>>8);};
    return QColor(channel(qRed(premultiplied),background.red()),channel(qGreen(premultiplied),background.green()),channel(qBlue(premultiplied),background.blue()));
}
QColor systemShadowContentColor(const QImage &field,const QColor &fallback){
    if(field.isNull())return fallback;
    return field.pixelColor(field.width()/2,qMin(1,field.height()-1));
}
bool systemShadowCandidate(const WindowShadowCapabilities &facts){
    return facts.assumeSystem||(facts.windows11&&!facts.displayFallback&&!facts.remoteSession&&facts.dwmComposition);
}
bool useSystemWindowShadow(const WindowShadowCapabilities &facts){
    if(facts.forceCustom)return false;
    if(facts.forceSystem)return true;
    // Capability admission does not prove that the compositor drew a shadow;
    // keep the underlying facts in diagnostics for real-machine verification.
    return systemShadowCandidate(facts);
}

WindowShadowCapabilities detectWindowShadowCapabilities(){
    WindowShadowCapabilities facts;
#ifdef Q_OS_WIN
    const auto flag=[](const char *name){const auto value=qgetenv(name).trimmed().toLower();return value=="1"||value=="true"||value=="yes";};
    facts.forceCustom=flag("FRAMELESS_FORCE_CUSTOM_SHADOW");
    facts.forceSystem=flag("FRAMELESS_FORCE_SYSTEM_SHADOW");
    facts.assumeSystem=flag("FRAMELESS_ASSUME_SYSTEM_CORNERS");
    facts.remoteSession=GetSystemMetrics(SM_REMOTESESSION)!=0;
    using Version=LONG(WINAPI *)(PRTL_OSVERSIONINFOW);
    RTL_OSVERSIONINFOW info={};info.dwOSVersionInfoSize=sizeof(info);
    const auto ntdll=GetModuleHandleW(L"ntdll.dll");
    const auto version=ntdll?reinterpret_cast<Version>(GetProcAddress(ntdll,"RtlGetVersion")):nullptr;
    facts.windows11=version&&version(&info)==0&&info.dwBuildNumber>=22000;
    QStringList displays;
    for(DWORD i=0;i<16;++i){DISPLAY_DEVICEW device={};device.cb=sizeof(device);
        if(!EnumDisplayDevicesW(nullptr,i,&device,0))break;
        displays<<QString::fromWCharArray(device.DeviceName)<<QString::fromWCharArray(device.DeviceString)<<QString::fromWCharArray(device.DeviceID);
    }
    const auto description=displays.join(' ').toLower();
    facts.displays=displays.join(" | ").left(1024);
    facts.displayFallback=description.contains("microsoft basic display");
    if(flag("FRAMELESS_WINDOWS_VM_CUSTOM_CHROME"))
        for(const auto *marker:{"vmware","virtualbox","hyper-v","parallels","virtio","qxl"})facts.displayFallback|=description.contains(QLatin1String(marker));
    if(facts.assumeSystem)facts.displayFallback=false;
    BOOL composition=FALSE;facts.dwmComposition=SUCCEEDED(DwmIsCompositionEnabled(&composition))&&composition;
#endif
    return facts;
}
const WindowShadowCapabilities &windowShadowCapabilities(){
    static const WindowShadowCapabilities facts=detectWindowShadowCapabilities();
    return facts;
}
