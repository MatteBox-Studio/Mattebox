#include "runtime/file_share_properties.h"
#include <QTemporaryDir>
#include <QDir>
#include <QtTest>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <lm.h>
#include <aclapi.h>
#include <QtCore/qscopeguard.h>

namespace {
struct State {QString path,name;QByteArray security;bool shared=false,multiple=false;DWORD error=0;int changes=0;} state;
QByteArray relative(PSECURITY_DESCRIPTOR descriptor){
    DWORD bytes=0;MakeSelfRelativeSD(descriptor,nullptr,&bytes);QByteArray result(int(bytes),Qt::Uninitialized);
    if(!bytes||!MakeSelfRelativeSD(descriptor,result.data(),&bytes))return {};result.resize(int(bytes));return result;
}
ACCESS_MASK rights(WELL_KNOWN_SID_TYPE type){
    BYTE sid[SECURITY_MAX_SID_SIZE]{};DWORD length=sizeof(sid);if(!CreateWellKnownSid(type,nullptr,sid,&length))return 0;
    BOOL present=FALSE,defaulted=FALSE;PACL acl=nullptr;
    if(!GetSecurityDescriptorDacl(state.security.data(),&present,&acl,&defaulted)||!present||!acl)return 0;
    TRUSTEE_W trustee{};trustee.TrusteeForm=TRUSTEE_IS_SID;trustee.TrusteeType=TRUSTEE_IS_WELL_KNOWN_GROUP;trustee.ptstrName=reinterpret_cast<LPWSTR>(sid);
    ACCESS_MASK result=0;if(GetEffectiveRightsFromAclW(acl,&trustee,&result)!=ERROR_SUCCESS)return 0;return result;
}
bool addAdministrator(){
    BOOL present=FALSE,defaulted=FALSE;PACL old=nullptr;if(!GetSecurityDescriptorDacl(state.security.data(),&present,&old,&defaulted)||!present||!old)return false;
    BYTE sid[SECURITY_MAX_SID_SIZE]{};DWORD length=sizeof(sid);if(!CreateWellKnownSid(WinBuiltinAdministratorsSid,nullptr,sid,&length))return false;
    EXPLICIT_ACCESSW entry{};entry.grfAccessPermissions=FILE_ALL_ACCESS;entry.grfAccessMode=GRANT_ACCESS;
    entry.Trustee.TrusteeForm=TRUSTEE_IS_SID;entry.Trustee.TrusteeType=TRUSTEE_IS_WELL_KNOWN_GROUP;entry.Trustee.ptstrName=reinterpret_cast<LPWSTR>(sid);
    PACL acl=nullptr;if(SetEntriesInAclW(1,&entry,old,&acl)!=ERROR_SUCCESS)return false;const auto release=qScopeGuard([&]{LocalFree(acl);});
    SECURITY_DESCRIPTOR descriptor{};if(!InitializeSecurityDescriptor(&descriptor,SECURITY_DESCRIPTOR_REVISION)||!SetSecurityDescriptorDacl(&descriptor,TRUE,acl,FALSE))return false;
    state.security=relative(&descriptor);return !state.security.isEmpty();
}
}

extern "C" NET_API_STATUS NET_API_FUNCTION TestNetShareEnum(LMSTR,DWORD level,LPBYTE *buffer,DWORD,LPDWORD read,LPDWORD total,LPDWORD resume){
    if(state.error)return state.error;if(level!=2)return ERROR_INVALID_LEVEL;static SHARE_INFO_2 rows[2]{};rows[0]={};rows[1]={};
    const DWORD count=state.shared?(state.multiple?2:1):0;
    for(DWORD i=0;i<count;++i){rows[i].shi2_type=STYPE_DISKTREE;rows[i].shi2_path=reinterpret_cast<LPWSTR>(state.path.data());
        rows[i].shi2_netname=i?const_cast<LPWSTR>(L"second"):reinterpret_cast<LPWSTR>(state.name.data());}
    *buffer=count?reinterpret_cast<LPBYTE>(rows):nullptr;*read=count;*total=count;if(resume)*resume=0;return NERR_Success;
}
extern "C" NET_API_STATUS NET_API_FUNCTION TestNetShareGetInfo(LMSTR,LMSTR name,DWORD level,LPBYTE *buffer){
    if(state.error)return state.error;if(level!=502||!state.shared||QString::fromWCharArray(name)!=state.name)return NERR_NetNameNotFound;
    static SHARE_INFO_502 info{};info={};info.shi502_path=reinterpret_cast<LPWSTR>(state.path.data());info.shi502_security_descriptor=state.security.data();*buffer=reinterpret_cast<LPBYTE>(&info);return NERR_Success;
}
extern "C" NET_API_STATUS NET_API_FUNCTION TestNetShareAdd(LMSTR,DWORD level,LPBYTE buffer,LPDWORD){
    if(state.error)return state.error;if(level!=502||state.shared)return ERROR_INVALID_PARAMETER;const auto *info=reinterpret_cast<SHARE_INFO_502 *>(buffer);
    state.name=QString::fromWCharArray(info->shi502_netname);state.security=relative(info->shi502_security_descriptor);if(state.security.isEmpty())return ERROR_INVALID_SECURITY_DESCR;
    state.shared=true;++state.changes;return NERR_Success;
}
extern "C" NET_API_STATUS NET_API_FUNCTION TestNetShareSetInfo(LMSTR,LMSTR name,DWORD level,LPBYTE buffer,LPDWORD){
    if(state.error)return state.error;if(!state.shared||level!=1501||QString::fromWCharArray(name)!=state.name)return ERROR_INVALID_PARAMETER;
    state.security=relative(reinterpret_cast<SHARE_INFO_1501 *>(buffer)->shi1501_security_descriptor);if(state.security.isEmpty())return ERROR_INVALID_SECURITY_DESCR;
    ++state.changes;return NERR_Success;
}
extern "C" NET_API_STATUS NET_API_FUNCTION TestNetShareDel(LMSTR,LMSTR name,DWORD){
    if(state.error)return state.error;if(!state.shared||QString::fromWCharArray(name)!=state.name)return NERR_NetNameNotFound;
    state.shared=false;state.security.clear();++state.changes;return NERR_Success;
}
extern "C" NET_API_STATUS NET_API_FUNCTION TestNetApiBufferFree(LPVOID){return NERR_Success;}
#endif

class FileShareTests final:public QObject {
    Q_OBJECT
private slots:
    void createsUpdatesAndRemovesOnlyTheSelectedShare(){
#ifndef Q_OS_WIN
        QSKIP("Windows native share adapter");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());state={};state.path=QDir::toNativeSeparators(directory.path());
        auto current=FileShareProperties::inspect(directory.path());QVERIFY2(current.value("ok").toBool(),qPrintable(current.value("stage").toString()));QVERIFY(!current.value("shared").toBool());
        QVERIFY(FileShareProperties::update(directory.path(),{{"shared",false},{"permission","read"},{"proof",current.value("proof")}},false).value("ok").toBool());QCOMPARE(state.changes,0);
        QVariantMap change{{"shared",true},{"permission","read"},{"proof",current.value("proof")}};
        auto result=FileShareProperties::update(directory.path(),change,false);QVERIFY2(result.value("ok").toBool(),qPrintable(result.value("stage").toString()));
        current=FileShareProperties::inspect(directory.path());QVERIFY(current.value("shared").toBool());QCOMPARE(current.value("permission").toString(),QString("read"));
        QVERIFY(FileShareProperties::update(directory.path(),{{"shared",true},{"permission","read"},{"proof",current.value("proof")}},false).value("ok").toBool());QCOMPARE(state.changes,1);
        QVERIFY(addAdministrator());current=FileShareProperties::inspect(directory.path());const auto admin=rights(WinBuiltinAdministratorsSid);QVERIFY((admin&FILE_ALL_ACCESS)==FILE_ALL_ACCESS);
        change={{"shared",true},{"permission","full"},{"proof",current.value("proof")}};result=FileShareProperties::update(directory.path(),change,false);QVERIFY2(result.value("ok").toBool(),qPrintable(result.value("stage").toString()));
        current=FileShareProperties::inspect(directory.path());QCOMPARE(current.value("permission").toString(),QString("full"));QCOMPARE(rights(WinBuiltinAdministratorsSid),admin);
        const int changes=state.changes;QCOMPARE(FileShareProperties::update(directory.path(),change,false).value("stage").toString(),QString("share-changed"));QCOMPARE(state.changes,changes);
        change={{"shared",false},{"permission","full"},{"proof",current.value("proof")}};QVERIFY(FileShareProperties::update(directory.path(),change,false).value("ok").toBool());QVERIFY(!FileShareProperties::inspect(directory.path()).value("shared").toBool());
#endif
    }
    void multipleSharesAndDeniedAccessNeverMutate(){
#ifndef Q_OS_WIN
        QSKIP("Windows native share adapter");
#else
        QTemporaryDir directory;state={};state.path=QDir::toNativeSeparators(directory.path());state.shared=true;state.multiple=true;state.name="first";
        const auto multiple=FileShareProperties::inspect(directory.path());QVERIFY(multiple.value("ok").toBool());QVERIFY(!multiple.value("editable").toBool());
        const QVariantMap change{{"shared",false},{"permission","read"},{"proof",QString(64,'0')}};QVERIFY(!FileShareProperties::update(directory.path(),change,false).value("ok").toBool());QCOMPARE(state.changes,0);
        state.error=ERROR_ACCESS_DENIED;const auto denied=FileShareProperties::update(directory.path(),change,false);QCOMPARE(denied.value("code").toUInt(),quint32(ERROR_ACCESS_DENIED));QCOMPARE(state.changes,0);
#endif
    }
};
QTEST_GUILESS_MAIN(FileShareTests)
#include "file_share_test.moc"
