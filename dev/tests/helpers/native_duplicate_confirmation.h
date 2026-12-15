#pragma once

#ifdef Q_OS_LINUX
#include <QFile>
#include <QProcess>
#include <QRegularExpression>

inline bool chooseOwnedThunarDuplicateName() {
    const auto display=qEnvironmentVariable("DISPLAY");
    const auto server=qEnvironmentVariableIntValue("WIDGETS_OWNED_XEPHYR_PID");
    if(server<=0||display.isEmpty()||display!=qEnvironmentVariable("WIDGETS_OWNED_X11_DISPLAY"))return false;
    QFile identity(QString("/proc/%1/comm").arg(server));
    if(!identity.open(QIODevice::ReadOnly)||identity.readAll().trimmed()!="Xephyr")return false;
    const auto call=[](const QString &program,const QStringList &arguments){
        QProcess tool;tool.start(program,arguments);
        if(!tool.waitForFinished(5000)){tool.kill();tool.waitForFinished();return QByteArray();}
        return tool.exitStatus()==QProcess::NormalExit&&tool.exitCode()==0?tool.readAllStandardOutput():QByteArray();
    };
    const auto window=QString::fromLatin1(call("xdotool",{"search","--sync","--onlyvisible","--limit","1","--name","^Confirm to replace files$"}).trimmed());
    if(window.isEmpty()||!call("xprop",{"-id",window,"WM_CLASS"}).contains("Thunar"))return false;
    const auto geometry=QString::fromLatin1(call("xdotool",{"getwindowgeometry","--shell",window}));
    const auto size=QRegularExpression("WIDTH=(\\d+)\\s+HEIGHT=(\\d+)").match(geometry);
    if(!size.hasMatch())return false;
    const int width=size.captured(1).toInt(),height=size.captured(2).toInt();
    if(width<600||height<180)return false;
    // Thunar 4.18's seven native conflict actions share the bottom row.
    // The last action is Rename. Verify the actual duplicate on disk afterward.
    call("xdotool",{"windowactivate","--sync",window,"mousemove","--window",window,QString::number(width-width/14),QString::number(height-21),"click","1"});
    return true;
}
#endif
