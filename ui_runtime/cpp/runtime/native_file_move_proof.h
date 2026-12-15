#pragma once
#ifdef Q_OS_WIN
#include <QString>
#include <QDir>
#include <qt_windows.h>
#include <sherrors.h>
namespace NativeFileOperations {
inline bool definitelyMissing(const QString &path){
    const auto native=QDir::toNativeSeparators(path);
    if(GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()))!=INVALID_FILE_ATTRIBUTES)return false;
    const auto error=GetLastError();return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND;
}
struct MoveProof {
    QString source,target;
    WIN32_FILE_ATTRIBUTE_DATA before{};
    bool eligible=false;
    static bool missing(const QString &path){
        return definitelyMissing(path);
    }
    static MoveProof capture(const QString &source,const QString &target,const WIN32_FILE_ATTRIBUTE_DATA &before){
        MoveProof proof;proof.source=source;proof.target=target;
        proof.before=before;
        proof.eligible=!(before.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&missing(target);
        return proof;
    }
    static MoveProof capture(const QString &source,const QString &target){
        const auto native=QDir::toNativeSeparators(source);
        WIN32_FILE_ATTRIBUTE_DATA before{};
        if(!GetFileAttributesExW(reinterpret_cast<LPCWSTR>(native.utf16()),GetFileExInfoStandard,&before)){
            MoveProof proof;proof.source=source;proof.target=target;return proof;
        }
        return capture(source,target,before);
    }
    bool completed()const{
        if(!eligible||!missing(source))return false;
        WIN32_FILE_ATTRIBUTE_DATA after{};
        const auto native=QDir::toNativeSeparators(target);
        return GetFileAttributesExW(reinterpret_cast<LPCWSTR>(native.utf16()),GetFileExInfoStandard,&after)
            && !(after.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
            && (after.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==(before.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)
            && ((before.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||
                (after.nFileSizeHigh==before.nFileSizeHigh&&after.nFileSizeLow==before.nFileSizeLow))
            && CompareFileTime(&after.ftLastWriteTime,&before.ftLastWriteTime)==0;
    }
    bool completed(HRESULT finalStatus,HRESULT itemStatus,bool aborted,bool throughAlias)const{
        // A missing source and a successful aggregate status do not establish
        // where a move went. A source can disappear independently of this job.
        if(aborted||throughAlias)return false;
        if(completed())return true;
        // Cross-volume Shell directory moves can preserve creation time while
        // changing directory write time as children are created. Only accept
        // this additional proof after an unambiguous successful Shell result.
        if(finalStatus!=S_OK||itemStatus!=S_OK||!eligible||
           !(before.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||
           (!before.ftCreationTime.dwHighDateTime&&!before.ftCreationTime.dwLowDateTime)||!missing(source))return false;
        WIN32_FILE_ATTRIBUTE_DATA after{};
        const auto native=QDir::toNativeSeparators(target);
        return GetFileAttributesExW(reinterpret_cast<LPCWSTR>(native.utf16()),GetFileExInfoStandard,&after)
            && (after.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)
            && !(after.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
            && CompareFileTime(&after.ftCreationTime,&before.ftCreationTime)==0;
    }
};
}
#endif
