// MatteBox：按窗口分的错误日志（CC 2026-12-10 决定）。
//
// 每个窗口一个文件：<appDir>/logs/<窗口>.log，和桥写的是同一个目录、
// 同一个格式（见 bridge/mattebox_bridge.py 的 _log_error）：
//   [2026-12-10 15:00:00] [抠像] [开始抠像] 错码=RUNNER_FAILED | 原因=……
// 只记出错的（error / 失败 / 出错相关的警告），成功的 info 不记，
// 文件小，好发给别人看。桥和 runner 的错按调它的窗口归类：
// 界面发请求时带 params["window"]，桥按它分文件；界面本地的
// 校验错（比如没选视频就点开始）由页面自己调 record() 记进来。
//
// 导出：每个窗口的“导出日志”按钮调 exportLog()，只导出这个窗口的
// 出错日志；一条都没有就回“没有出错日志”，不导出空文件。
// 文件名带窗口名 + 日期时间，比如“抠像_错误日志_20261210_150000.log”。

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <functional>

class QWidget;

namespace MatteBoxErrorLog {

// 窗口键名 → 中文名（文件用中文名，logs/<中文名>.log）。
// 注意：桥的 window 参数传 windowName(键名) 这个中文名，C++ 这边
// record/export 传键名，两边靠这张映射写进/读出同一个文件。
// 节点日志键名就是节点 typeId（如 matte → 抠像）。
QString windowName(const QString &key);
// D-15：keyForName() 是死代码（没人调），已删掉。

// 记一条出错日志。operation 是操作名（比如“开始抠像”），
// code 是错码（比如 RUNNER_FAILED / NO_VIDEO），message 是中文原因。
// message 里的换行会压成“；”，保证一行一条。
void record(const QString &windowKey, const QString &operation,
            const QString &code, const QString &message);
// 桥回包里错的快捷记法：从 error 对象里取 code/message 记进来。
// 页面在 onBridgeRequestFinished 的 !ok 分支里调这一行就行。
void recordError(const QString &windowKey, const QString &operation,
                 const QJsonObject &error);

// 这个窗口现在有几条出错日志（文件里有几行）。
int errorCount(const QString &windowKey);
// 这个窗口的出错日志行（已经是“时间 窗口 操作 错码 原因”的单行格式）。
QStringList errorLines(const QString &windowKey);

// 导出这个窗口的出错日志：弹保存框，默认文件名
// “<窗口>_错误日志_YYYYMMDD_HHMMSS.log”。
// 反馈导出结果，用户取消时不更新状态。
void exportLog(const QString &windowKey, QWidget *parent,
               std::function<void(QString)> report);

}  // namespace MatteBoxErrorLog
