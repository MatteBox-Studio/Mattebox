#pragma once
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <sherrors.h>

namespace NativeFileOperations::Status {
inline bool userCancelled(HRESULT status){
    return status==COPYENGINE_E_USER_CANCELLED||status==HRESULT_FROM_WIN32(ERROR_CANCELLED)||
        status==HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED)||status==E_ABORT;
}
inline HRESULT callbackResult(HRESULT status){
    return userCancelled(status)||status==COPYENGINE_E_CANCELLED?status:S_OK;
}
inline HRESULT operationStatus(HRESULT status,HRESULT abortQueryStatus){
    return SUCCEEDED(status)&&FAILED(abortQueryStatus)?abortQueryStatus:status;
}
inline bool canReconcileElevation(HRESULT finalStatus,HRESULT itemStatus,bool aborted,bool cancelled){
    return finalStatus==S_OK&&itemStatus==COPYENGINE_E_REQUIRES_ELEVATION&&!aborted&&!cancelled;
}
inline bool acceptDirectoryReceipt(HRESULT finalStatus,HRESULT itemStatus,bool aborted,bool cancelled,bool proven){
    if(aborted||cancelled)return false;
    return (SUCCEEDED(finalStatus)&&SUCCEEDED(itemStatus))||
        (canReconcileElevation(finalStatus,itemStatus,false,false)&&proven);
}
}
#endif
