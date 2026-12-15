// Test-only parent. Keys and passwords belong to disposable fixtures; the
// preparation, extraction, readiness and handoff are the production entry.
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <cstdio>
#include "runtime/update/update_installation.h"
#include "runtime/update/retail_archive.h"

int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    const auto args=app.arguments();
    if(args.size()==7&&args[1]=="--verify-portable"){
        QFile key(args[5]);if(!key.open(QIODevice::ReadOnly)||key.size()>16384)return 3;
        const auto bytes=key.readAll();
#ifdef Q_OS_WIN
        const std::string profile="win-x64";
#else
        const std::string profile="linux-x64";
#endif
        const NativeUpdate::InstallIdentity id{"CRoundedFrame",profile,{bytes.begin(),bytes.end()}};
        NativeUpdate::ExtractedPackage extracted;QString error;
        const auto path=[](const QString &value){return std::filesystem::u8path(value.toUtf8().constData());};
        const auto result=UpdateProtocol::extractRetailArchive(path(args[2]),path(args[4]),path(args[3]),id,args[6],{},&extracted,&error,{},true);
        if(result!=UpdateProtocol::RetailResult::Success){std::fprintf(stderr,"%s\n",error.toUtf8().constData());return 8;}
        std::printf("Verified complete signed inventory: %zu files\n",extracted.package.files.size());return 0;
    }
    if(args.size()==1){
        QDir root(QFileInfo(app.applicationFilePath()).absolutePath());
        if(root.dirName()=="runtime")root.cdUp();
        QFile marker(root.filePath("config/restarted.txt"));
        return marker.open(QIODevice::WriteOnly)&&marker.write("restarted\n")==10?0:7;
    }
    const bool history=args.size()==4&&args[1]=="--history";
    if(!history&&args.size()!=6)return 2;
    UpdateProtocol::UpdateOptions options;
    options.product="CRoundedFrame";options.installRoot=history?args[2]:args[1];
    options.installed.currentVersion="0.2-release";
#ifdef Q_OS_WIN
    options.installed.profile="win-x64";
#else
    options.installed.profile="linux-x64";
#endif
    QFile key(options.installRoot+"/config/probe-public-key.der");
    if(history){
        if(!key.open(QIODevice::ReadOnly)||key.size()>16384)return 3;
        options.publicKeyDer=key.readAll();UpdateProtocol::UpdateSnapshot previous;
        const auto result=UpdateProtocol::prepareHistorySwitch(options,previous,args[3],std::make_shared<std::atomic_bool>(false));
        if(result.state==UpdateProtocol::UpdateSnapshot::State::Preparing)return 0;
        std::fprintf(stderr,"%s\n",result.error.toUtf8().constData());return 8;
    }
    options.archiveTool=args[4];
    const bool portable=args[5].startsWith("portable-");
    QFile manifest(args[2]);
    if(!key.open(QIODevice::ReadOnly)||key.size()>16384
        ||(!portable&&(!manifest.open(QIODevice::ReadOnly)||manifest.size()>256*1024)))return 3;
    options.publicKeyDer=key.readAll();
    UpdateProtocol::readInstalledIdentity(&options);
    UpdateProtocol::UpdateSnapshot downloaded;
    QString error;
    downloaded.portableOffline=portable;
    if(!portable&&!UpdateProtocol::verifyManifest(manifest.readAll(),options.publicKeyDer,
        options.installed,&downloaded.release,&error))return 4;
    downloaded.verifiedArchive=args[3];
    QFile input;if(!input.open(stdin,QIODevice::ReadOnly))return 5;
    auto password=input.read(1025);if(password.size()>1024)return 5;
    const auto cancelled=std::make_shared<std::atomic_bool>(args[5].endsWith("cancel"));
    const auto prepared=UpdateProtocol::prepareInstallation(options,downloaded,cancelled,nullptr,true,password);
    password.fill('\0');
    if(prepared.state==UpdateProtocol::UpdateSnapshot::State::Preparing)return 0;
    // Never emit password-bearing tool output or persist the private fixture.
    if(prepared.passwordRequired)return prepared.passwordIncorrect?7:6;
    std::fprintf(stderr,"%s\n",prepared.error.toUtf8().constData());
    return 8;
}
