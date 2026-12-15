#pragma once
int runFileShellWindowHost(int argc,char **argv);
int runFileShellBootstrapHost(int argc,char **argv);
class QProcess;
class QObject;
class QString;
QProcess *startFileShellBootstrap(const QString &directory,const QString &root,QObject *owner);
