// MatteBox：按窗口分的错误日志实现。见 mattebox_error_log.h。

#include "mattebox_error_log.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include "../ui/controls/app_dialog.h"
#include <QMap>
#include <QWidget>

namespace MatteBoxErrorLog {

namespace {

// 窗口键名 → 中文名。中文名同时是日志文件名（logs/<中文名>.log），
// 桥按请求里的 window 中文名写、C++ 按键名映射到同一中文名读，
// 两边必须一致：节点执行器发 window=windowName(typeId)，导出按
// typeId 找，靠这张表对齐（以前桥写节点名如“抠像1.log”、导出按
// typeId 找“抠像.log”，永远对不上）。中文名不带 / 等文件名禁用
// 字符（色域/转线性写成色域转线性），和桥的净化规则一致。
const QMap<QString, QString> &windowNames() {
    static const QMap<QString, QString> names = {
        {QStringLiteral("import"), QStringLiteral("导入")},
        {QStringLiteral("loader"), QStringLiteral("导入素材")},
        {QStringLiteral("select"), QStringLiteral("粗选跟踪")},
        {QStringLiteral("matte"), QStringLiteral("抠像")},
        {QStringLiteral("corridorkey"), QStringLiteral("CorridorKey抠像")},
        {QStringLiteral("refine"), QStringLiteral("精修")},
        {QStringLiteral("export"), QStringLiteral("导出")},
        {QStringLiteral("colorCorrector"), QStringLiteral("调色")},
        {QStringLiteral("ocioColorSpace"), QStringLiteral("OCIO色彩转换")},
        {QStringLiteral("gamut"), QStringLiteral("色域转线性")},
        {QStringLiteral("colorSpace"), QStringLiteral("通道模型")},
        {QStringLiteral("merge"), QStringLiteral("合成")},
        {QStringLiteral("erodeDilate"), QStringLiteral("边缘收缩扩张")},
        {QStringLiteral("copycatTrain"), QStringLiteral("样本训练")},
        {QStringLiteral("copycatInference"), QStringLiteral("样本推理")},
        {QStringLiteral("nodes"), QStringLiteral("节点")},
        {QStringLiteral("template"), QStringLiteral("模板演示")},
        {QStringLiteral("model"), QStringLiteral("模型管理")},
    };
    return names;
}

// 旧版日志文件名（统一键之前写的）：导出时一并读进来，不丢旧错。
// 旧桥按节点名写（导入素材1.log/粗选跟踪1.log…，序号不定，靠
// 前缀扫），旧 C++ 按旧映射写（导入.log/粗选.log/loader.log）。
QStringList legacyLogNames(const QString &windowKey) {
    if (windowKey == QStringLiteral("loader"))
        return {QStringLiteral("导入"), QStringLiteral("loader")};
    if (windowKey == QStringLiteral("select"))
        return {QStringLiteral("粗选")};
    return {};
}

// 日志目录：和桥写的是同一个（appDir/logs）。桥的 APP_DIR 是
// bridge 脚本的上两级，也就是 MatteBox 的根目录。
QString logDir() {
    return QDir(QCoreApplication::applicationDirPath())
        .filePath(QStringLiteral("logs"));
}

QString logFilePath(const QString &windowKey) {
    // 文件名用中文窗口名（和桥写的文件名一致）：logs/抠像.log。
    // 净化规则和桥 error_log.py 一致：/ \ : * ? " < > | 换成 _，
    // 万一中文名带了禁用字符，两边还是同一个文件。
    QString name = windowName(windowKey);
    for (QChar &c : name)
        if (QStringLiteral("/\\:*?\"<>|").contains(c))
            c = QLatin1Char('_');
    return QDir(logDir()).filePath(name + QStringLiteral(".log"));
}

QStringList readLines(const QString &path) {
    QStringList lines;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return lines;
    for (const QString &raw :
         QString::fromUtf8(file.readAll()).split('\n')) {
        const QString line = raw.trimmed();
        if (!line.isEmpty())
            lines.append(line);
    }
    return lines;
}

}  // namespace

QString windowName(const QString &key) {
    return windowNames().value(key, key);
}

void record(const QString &windowKey, const QString &operation,
            const QString &code, const QString &message) {
    const QString name = windowName(windowKey);
    const QString flat = QString(message).replace('\n', QStringLiteral("；"))
                             .replace('\r', QString())
                             .trimmed();
    const QString line = QStringLiteral("[%1] [%2] [%3] 错码=%4 | 原因=%5\n")
                             .arg(QDateTime::currentDateTime().toString(
                                 QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                 name, operation, code, flat);
    QDir().mkpath(logDir());
    // D-10：单个窗口的日志超过 1MB 时截到最后 1000 行——
    // 以前 C++ 侧没有截断，桥侧有（bridge/error_log.py），两边
    // 一个截一个不截，日志目录还是会被 C++ 写的撑满。
    // 截断在追加之前做：读出来、留最后 1000 行、写回去、再追加。
    const QString path = logFilePath(windowKey);
    QFile probe(path);
    if (probe.exists() && probe.size() > 1024 * 1024) {
        if (probe.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QStringList all =
                QString::fromUtf8(probe.readAll()).split(QChar('\n'));
            probe.close();
            QStringList kept;
            for (const QString &raw : all) {
                if (!raw.trimmed().isEmpty()) {
                    kept.append(raw);
                }
            }
            while (kept.size() > 1000) {
                kept.removeFirst();
            }
            QFile rewrite(path);
            if (rewrite.open(QIODevice::WriteOnly | QIODevice::Text)) {
                for (const QString &keptLine : kept) {
                    rewrite.write(keptLine.toUtf8() + "\n");
                }
                rewrite.close();
            }
        }
    }
    QFile file(path);
    if (!file.open(QIODevice::Append | QIODevice::Text)) {
        return;  // 日志写不进去不能把正事也拦下来。
    }
    // 直接写 UTF-8 字节：QTextStream::setCodec 在 Qt6 里没了，
    // 用 toUtf8() 写最稳，Windows 上也不会变成系统编码。
    file.write(line.toUtf8());
}

void recordError(const QString &windowKey, const QString &operation,
                 const QJsonObject &error) {
    const QString code = error.value(QStringLiteral("code")).toString();
    QString message = error.value(QStringLiteral("message")).toString();
    if (message.isEmpty()) {
        message = QStringLiteral("失败了，看桥日志。");
    }
    record(windowKey, operation, code.isEmpty() ? QStringLiteral("UNKNOWN")
                                                : code,
           message);
}

int errorCount(const QString &windowKey) {
    return errorLines(windowKey).size();
}

QStringList errorLines(const QString &windowKey) {
    // 主文件（统一键）+ 旧版文件（节点名/旧映射名）合并读，
    // 按行去重。旧文件只读不写，新错都进主文件。
    QStringList paths{logFilePath(windowKey)};
    for (const QString &legacy : legacyLogNames(windowKey)) {
        const QString path =
            QDir(logDir()).filePath(legacy + QStringLiteral(".log"));
        if (!paths.contains(path))
            paths.append(path);
    }
    // 旧桥按节点名写：<中文类型名><序号>.log，如抠像1.log。
    const QString prefix = windowName(windowKey);
    const QStringList siblings = QDir(logDir()).entryList(
        {prefix + QStringLiteral("*.log")}, QDir::Files, QDir::Name);
    for (const QString &sibling : siblings) {
        const QString path = QDir(logDir()).filePath(sibling);
        if (!paths.contains(path))
            paths.append(path);
    }
    QStringList lines;
    for (const QString &path : paths)
        for (const QString &line : readLines(path))
            if (!lines.contains(line))
                lines.append(line);
    return lines;
}

static QString writeLog(const QStringList &lines, const QString &path);

void exportLog(const QString &windowKey, QWidget *parent,
               std::function<void(QString)> report) {
    const QStringList lines = errorLines(windowKey);
    if (lines.isEmpty()) {
        // CC 的要求：没有出错日志就弹提示，别导出一个空文件。
        // 但要分清三种情况：文件根本不存在（真没有）vs 文件在但打不开
        // （被别的程序占住了）vs 文件在、能打开、就是空的（也没出过错）。
        // 以前只要文件在就说“打不开”，空文件也会误报——空日志是
        // “没有出错日志”，不是“打不开”。打不开就直说打不开，
        // 让他关掉占用的程序再试。
        if (QFile::exists(logFilePath(windowKey))) {
            QFile probe(logFilePath(windowKey));
            if (!probe.open(QIODevice::ReadOnly | QIODevice::Text)) {
                return report(QStringLiteral("导出失败：%1 的错误日志文件打不开，"
                                      "可能被别的程序占住了，关掉那个程序再试。")
                    .arg(windowName(windowKey)));
            }
            // 能打开但没行 = 空文件 = 真没出过错。
        }
        return report(QStringLiteral("这个窗口没有出错日志"));
    }
    const QString name = windowName(windowKey);
    const QString suggested =
        QStringLiteral("%1_错误日志_%2.log")
            .arg(name, QDateTime::currentDateTime().toString(
                           QStringLiteral("yyyyMMdd_HHmmss")));
    AppDialog::selectPaths(parent, AppDialog::FileSelection::SaveFile,
        QStringLiteral("导出%1的错误日志").arg(name),
        QDir::homePath() + QStringLiteral("/") + suggested,
        QStringLiteral("日志文件 (*.log);;文本文件 (*.txt)"),
        [report, lines](QStringList paths) { report(writeLog(lines, paths.first())); });
}

static QString writeLog(const QStringList &lines, const QString &path) {
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return QStringLiteral("导出失败：写不进 %1，换个地方再试。").arg(path);
    }
    // R19：以前写失败不检查——磁盘满了写到一半断了，还会回
    // “已导出 N 条”，用户拿着半截文件以为全导出来了。
    // 每行都查返回值，写完再 flush + 查 error()，失败就直说。
    // D-13：QFile::write 可能短写（返回的字节数比要写的少，不到 -1），
    // 以前只查 < 0，短写也被当成成功。现在按字节数查，少一个字节都报错。
    for (const QString &line : lines) {
        const QByteArray bytes = (line + QStringLiteral("\n")).toUtf8();
        qint64 written = 0;
        while (written < bytes.size()) {
            const qint64 n = out.write(bytes.constData() + written,
                                       bytes.size() - written);
            if (n <= 0) {
                out.close();
                return QStringLiteral("导出失败：写到 %1 时出错了（磁盘可能满了），"
                                      "文件不完整，腾点地方再试。").arg(path);
            }
            written += n;
        }
        if (written != bytes.size()) {
            out.close();
            return QStringLiteral("导出失败：写到 %1 时没写全（只写了 %2 / %3 字节），"
                                  "文件不完整，腾点地方再试。")
                .arg(path).arg(written).arg(bytes.size());
        }
    }
    if (!out.flush() || out.error() != QFile::NoError) {
        out.close();
        return QStringLiteral("导出失败：写到 %1 时出错了（磁盘可能满了），"
                              "文件不完整，腾点地方再试。").arg(path);
    }
    out.close();
    if (out.error() != QFile::NoError) {
        return QStringLiteral("导出失败：写到 %1 时出错了（磁盘可能满了），"
                              "文件不完整，腾点地方再试。").arg(path);
    }
    return QStringLiteral("已导出 %1 条出错日志到 %2")
        .arg(lines.size())
        .arg(path);
}

}  // namespace MatteBoxErrorLog
