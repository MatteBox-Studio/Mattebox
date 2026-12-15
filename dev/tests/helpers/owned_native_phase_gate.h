#pragma once
// Included only by the generated private test helper, never the product.
#include <QStringList>
#include <qt_windows.h>

namespace {
bool ownedNativePhaseSelected=false;
void ownedNativePhaseSelect(const QStringList &sources){
    ownedNativePhaseSelected=sources.size()==1&&sources.first().endsWith(QStringLiteral("/blocked.bin"),Qt::CaseInsensitive);
}
void ownedNativePhaseGate(const char *stage){
    if(!ownedNativePhaseSelected||qgetenv("FRAME_OWNED_NATIVE_PHASE")!=QByteArray(stage))return;
    const auto prefix=qEnvironmentVariable("FRAME_OWNED_NATIVE_GATE");if(prefix.isEmpty())return;
    const auto entered=prefix+QStringLiteral("-entered"),release=prefix+QStringLiteral("-release");
    HANDLE ready=OpenEventW(EVENT_MODIFY_STATE,FALSE,reinterpret_cast<LPCWSTR>(entered.utf16()));
    HANDLE resume=OpenEventW(SYNCHRONIZE,FALSE,reinterpret_cast<LPCWSTR>(release.utf16()));
    if(ready&&resume){SetEvent(ready);WaitForSingleObject(resume,20000);}
    if(ready)CloseHandle(ready);if(resume)CloseHandle(resume);
}
}
