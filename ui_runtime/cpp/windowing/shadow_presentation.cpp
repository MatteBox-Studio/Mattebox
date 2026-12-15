#include "imported/external_shadow_controller.h"
#ifdef Q_OS_WIN
#include <windows.h>
#endif

void ExternalShadowController::retireIdleShadowWorkspace(){
#ifdef Q_OS_WIN
    // Native presentation already owns the committed window image. Retain CPU
    // scratch only while another frame in an active resize/fade can reuse it.
    for(auto it=m_nativeShadowByTarget.cbegin();it!=m_nativeShadowByTarget.cend();++it){
        const auto &state=it.value();
        if(!state.enabled)continue;
        if(state.openingFadeScheduled||state.hidingFadeScheduled||
           (state.shown&&(state.inSizeMove||state.sizing)))return;
    }
    m_shadowWorkspace.reset();
#endif
}

void ExternalShadowController::syncNativeShadowPosition(QObject *object){
#ifdef Q_OS_WIN
    auto *target=asWindow(object);if(!target)return;
    const auto id=target->winId();auto it=m_nativeShadowByTarget.find(id);if(it==m_nativeShadowByTarget.end())return;
    auto &state=it.value();if(!state.syncSuspended||!state.shown||!state.lastTargetRect.isValid()||!shouldShowNativeShadow(state))return;
    const auto current=nativeTargetRect(id);if(!current.isValid())return;
    // Position has already moved natively. Retain the admitted pixel footprint,
    // even while a larger content surface is still waiting for presentation.
    const QRect translated(current.topLeft(),state.lastTargetRect.size().boundedTo(current.size()));
    if(translated!=state.lastTargetRect)syncNativeRegisteredShadow(id,translated,true,false);
#else
    Q_UNUSED(object);
#endif
}

void ExternalShadowController::stackNativeShadow(QObject *object){
#ifdef Q_OS_WIN
    auto *targetWindow=asWindow(object);if(!targetWindow)return;
    const auto id=targetWindow->winId();auto it=m_nativeShadowByTarget.find(id);
    if(it==m_nativeShadowByTarget.end()||!it.value().shown)return;
    const auto shadow=reinterpret_cast<HWND>(it.value().shadowHwnd),target=reinterpret_cast<HWND>(id);
    if(!IsWindow(shadow)||!IsWindow(target)||!IsWindowVisible(shadow))return;
    const bool targetTopmost=(GetWindowLongPtrW(target,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0;
    const bool shadowTopmost=(GetWindowLongPtrW(shadow,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_NOSENDCHANGING;
    if(targetTopmost!=shadowTopmost)SetWindowPos(shadow,targetTopmost?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,flags|SWP_NOREDRAW);
    if(GetWindow(shadow,GW_HWNDPREV)!=target)SetWindowPos(shadow,target,0,0,0,0,flags);
#else
    Q_UNUSED(object)
#endif
}

void ExternalShadowController::contractNativeShadowToCommittedBounds(QObject *object){
#ifdef Q_OS_WIN
    auto *target=asWindow(object);
    if(!target)return;
    const WId id=target->winId();
    auto it=m_nativeShadowByTarget.find(id);
    if(it==m_nativeShadowByTarget.end())return;
    auto &state=it.value();
    if(!state.syncSuspended||!state.shown||!state.lastTargetRect.isValid()
        ||!shouldShowNativeShadow(state))return;
    const QRect committed=nativeTargetRect(id);
    if(!committed.isValid())return;
    // Native contraction clips the old content immediately, before Qt paints.
    // Intersect each edge: mixed-axis resize cannot publish unpainted growth.
    const QRect contracted=state.lastTargetRect.intersected(committed);
    if(contracted==state.lastTargetRect)return;
    if(!contracted.isValid()){hideNativeShadow(state);return;}
    syncNativeRegisteredShadow(id,contracted,true,false);
#else
    Q_UNUSED(object);
#endif
}
