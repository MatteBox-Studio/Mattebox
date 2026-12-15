#include <QCoreApplication>
#include <QFile>

int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    const auto destination=qEnvironmentVariable("FRAME_SHORTCUT_PROBE_OUTPUT");
    if(destination.isEmpty())return 2;
    QFile output(destination);
    if(!output.open(QIODevice::WriteOnly))return 3;
    const auto path=QCoreApplication::applicationFilePath().toUtf8();
    if(output.write(path)!=path.size()||!output.flush())return 4;
    return 0;
}
