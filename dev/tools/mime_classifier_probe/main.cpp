#include "../../../ui_runtime/cpp/runtime/mime_classifier_host.h"
#include <QCoreApplication>
#include <cstring>
#include <cstdio>
int main(int argc,char **argv){
    if(argc==2&&std::strcmp(argv[1],"--hang")==0){QCoreApplication app(argc,argv);return app.exec();}
    if(argc==2&&std::strcmp(argv[1],"--truncated")==0){std::fputs("{\"flags\":[",stdout);return 0;}
    if(argc==2&&std::strcmp(argv[1],"--oversized")==0){for(int i=0;i<1024*1024+1;++i)std::fputc('x',stdout);return 0;}
    if(argc==2&&std::strcmp(argv[1],"--mime-classifier-session")==0)return runMimeClassifierSession(argc,argv);
    return runMimeClassifierHost(argc,argv);
}
