#include "native_shadow_platform.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <shobjidl.h>
#endif

void NativeShadowPlatform::excludeFromTaskbar(quintptr window){
#ifdef Q_OS_WIN
    auto shadow=reinterpret_cast<HWND>(window);
    ITaskbarList *taskbar=nullptr;
    if(!shadow||FAILED(CoCreateInstance(CLSID_TaskbarList,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&taskbar)))||!taskbar)return;
    if(SUCCEEDED(taskbar->HrInit()))taskbar->DeleteTab(shadow);
    taskbar->Release();
#else
    Q_UNUSED(window)
#endif
}

bool NativeShadowPlatform::animationsEnabled(){
#ifdef Q_OS_WIN
    BOOL enabled=FALSE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0)&&enabled;
#else
    return false;
#endif
}
