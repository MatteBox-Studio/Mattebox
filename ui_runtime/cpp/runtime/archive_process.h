#pragma once
#include <QByteArray>
#include <QStringList>
#include <QMap>
#include <functional>
#include <atomic>
#include <memory>

namespace ArchiveProcess {
enum class Result { Success, PasswordRequired, WrongPassword, Failed };
struct Progress {
    int percent=-1;
    qint64 inputBytes=-1,files=-1,filesProcessed=-1,outputBytes=-1,activeMilliseconds=0;
    QString item;
    bool canPause=false,paused=false;
};
bool supportsPause();
struct Options {
    QString workingDirectory;
    qint64 timeoutMs = 180000;
    quint64 outputLimit = 33554432;
    int passwordLines = 1;
    bool allowWarnings = false;
    std::function<void(int)> progress;
    std::function<void(const Progress &)> details;
    std::shared_ptr<std::atomic_bool> pause;
    QString stagingOutput;
};
bool verifyTool(const QString &tool,const char *sha256,const char *companion,const char *companionSha256,
                const std::function<bool()> &cancelled = {});
Result run(const QString &tool, QStringList arguments, const QByteArray &password,
           QByteArray *output, QString *error, const std::function<bool()> &cancelled = {},
           const Options &options = {});
bool readRecords(const QByteArray &output,const std::function<bool(const QMap<QString,QString> &)> &accept);
}
