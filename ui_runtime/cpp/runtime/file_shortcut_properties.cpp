#include "file_shortcut_properties.h"
#include "generated_application_info.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shobjidl.h>
#include <wrl/client.h>
#endif

namespace {
QVariantMap failure(const char *stage,qulonglong code=0){return {{"ok",false},{"stage",QString::fromLatin1(stage)},{"code",QVariant::fromValue(code)}};}
QByteArray proof(const QString &path){
    QFile input(path);if(!input.open(QIODevice::ReadOnly)||input.size()<1||input.size()>1024*1024)return {};
    const auto bytes=input.readAll();if(bytes.size()!=input.size())return {};
    return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex();
}
#ifdef Q_OS_WIN
using Microsoft::WRL::ComPtr;
bool validText(const QString &text){return text.size()<=32767&&!text.contains(QChar::Null)&&!text.contains('\r')&&!text.contains('\n');}
QVariantMap operate(const QString &path,const QVariantMap *change){
    const QFileInfo info(path);const auto native=QDir::toNativeSeparators(path);
    const DWORD attributes=GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if(info.suffix().compare("lnk",Qt::CaseInsensitive)||attributes==INVALID_FILE_ATTRIBUTES||
       (attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return failure("shortcut-path");
    const auto initial=proof(path);if(initial.isEmpty())return failure("shortcut-read");
    if(change&&initial!=change->value("proof").toByteArray())return failure("shortcut-changed");
    const HRESULT initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(initialized)&&initialized!=RPC_E_CHANGED_MODE)return failure("shortcut-com",quint32(initialized));
    const auto uninitialize=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
    ComPtr<IShellLinkW> link;HRESULT status=CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(link.GetAddressOf()));
    if(FAILED(status))return failure("shortcut-create",quint32(status));
    ComPtr<IPersistFile> persist;status=link.As(&persist);if(FAILED(status))return failure("shortcut-interface",quint32(status));
    status=persist->Load(reinterpret_cast<LPCOLESTR>(native.utf16()),STGM_READ);
    if(FAILED(status))return failure("shortcut-load",quint32(status));
    wchar_t target[32768]{},working[32768]{},arguments[32768]{};
    if(FAILED(status=link->GetPath(target,32768,nullptr,SLGP_RAWPATH))||FAILED(status=link->GetWorkingDirectory(working,32768))||
       FAILED(status=link->GetArguments(arguments,32768)))return failure("shortcut-fields",quint32(status));
    if(change){
        const auto nextTarget=change->value("target").toString(),nextWorking=change->value("working").toString(),nextArguments=change->value("arguments").toString();
        const auto previousTarget=QString::fromWCharArray(target),previousWorking=QString::fromWCharArray(working),previousArguments=QString::fromWCharArray(arguments);
        if(!validText(nextTarget)||!validText(nextWorking)||!validText(nextArguments)||(nextTarget.isEmpty()&&!previousTarget.isEmpty()))return failure("shortcut-input");
        if((nextTarget!=previousTarget&&FAILED(status=link->SetPath(reinterpret_cast<LPCWSTR>(nextTarget.utf16()))))||
           (nextWorking!=previousWorking&&FAILED(status=link->SetWorkingDirectory(reinterpret_cast<LPCWSTR>(nextWorking.utf16()))))||
           (nextArguments!=previousArguments&&FAILED(status=link->SetArguments(reinterpret_cast<LPCWSTR>(nextArguments.utf16())))))return failure("shortcut-configure",quint32(status));
        QString staged;
        {
            QTemporaryFile temporary(info.absoluteDir().filePath("."+QString::fromLatin1(ApplicationInfo::product)+"-link-XXXXXX.lnk"));
            if(!temporary.open())return failure("shortcut-stage");
            staged=temporary.fileName();temporary.setAutoRemove(false);
        }
        const auto removeStage=qScopeGuard([&]{QFile::remove(staged);});
        const auto stageNative=QDir::toNativeSeparators(staged);status=persist->Save(reinterpret_cast<LPCOLESTR>(stageNative.utf16()),TRUE);
        if(FAILED(status))return failure("shortcut-save",quint32(status));
        HANDLE locked=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(locked==INVALID_HANDLE_VALUE)return failure("shortcut-lock",GetLastError());
        const auto unlock=qScopeGuard([&]{CloseHandle(locked);});
        if(proof(path)!=initial)return failure("shortcut-changed");
        if(!ReplaceFileW(reinterpret_cast<LPCWSTR>(native.utf16()),reinterpret_cast<LPCWSTR>(stageNative.utf16()),nullptr,0,nullptr,nullptr))return failure("shortcut-replace",GetLastError());
        return {{"ok",true}};
    }
    QString resolved=QString::fromWCharArray(target);wchar_t expanded[32768]{};
    const DWORD count=ExpandEnvironmentStringsW(target,expanded,32768);if(count&&count<=32768)resolved=QString::fromWCharArray(expanded);
    const auto workingText=QString::fromWCharArray(working);
    if(!resolved.isEmpty()&&QDir::isRelativePath(resolved)&&!workingText.isEmpty())resolved=QDir(workingText).absoluteFilePath(resolved);
    return {{"ok",true},{"target",QString::fromWCharArray(target)},{"working",workingText},
            {"arguments",QString::fromWCharArray(arguments)},{"resolved",resolved.isEmpty()?QString():QDir::cleanPath(resolved)},{"proof",QString::fromLatin1(initial)}};
}
#endif
}
QVariantMap FileShortcutProperties::inspect(const QString &path){
#ifdef Q_OS_WIN
    return operate(path,nullptr);
#else
    Q_UNUSED(path);return failure("unsupported");
#endif
}
QVariantMap FileShortcutProperties::update(const QString &path,const QVariantMap &request){
#ifdef Q_OS_WIN
    return operate(path,&request);
#else
    Q_UNUSED(path);Q_UNUSED(request);return failure("unsupported");
#endif
}
