// MatteBox：C++ 界面侧的 Python 桥客户端（唯一的桥 owner）。
//
// 规矩来源：
// - CRoundedFrame AGENTS.md：共享服务只有一个公开 owner，页面不许自己起进程；
//   有界、可诊断，不用定时器轮询掩盖问题；资源（这里是子进程 + 管道）的
//   生命周期、取消与退役要写清楚。
// - Win_box 的 docs/bridge.md：QProcess + NDJSON 走 stdin/stdout，日志走 stderr；
//   退出先关 stdin，等 2 秒，超时 terminate，再超时 kill；崩溃最多重启一次。
// - 协议见本仓库 docs/ARCHITECTURE.md：请求带 id，超时默认 30 秒；
//   超时只算这一次请求失败，不杀桥进程。
//
// 界面文字全部中文；桥方法名（ping / importVideo 等）是协议标识，
// 界面不向用户展示这些英文名。

#pragma once

#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QProcess>
#include <QTimer>

class MatteboxBridgeClient final : public QObject {
    Q_OBJECT
public:
    // appDir：MatteBox 的根目录（放 MatteBox.exe 的目录）。
    // pythonExecutable：源码模式传 python3/pythonw.exe 的完整路径；
    //   打包模式传 runtime/common 里的 Python。空字符串表示没找到，
    //   界面要明确提示，不静默。
    explicit MatteboxBridgeClient(const QString &appDir,
                                  const QString &pythonExecutable,
                                  QObject *parent = nullptr);
    ~MatteboxBridgeClient() override;

    // 启动桥进程。已在运行则直接返回 true。失败时发 bridgeError()。
    bool start();
    // 优雅停止：先关 stdin 让桥自己退出，等 2 秒，超时 terminate，再超时 kill。
    void stop();
    bool isRunning() const;
    // 意外退出后最多重启一次；第二次再断就停在错误提示上，不无限重启。
    // R23：上次启动后活了超过 10 秒才崩，计数归零、还能再重启一次
    // （一次崩溃最多重启一次，不是整个会话只重启一次）。
    // D-15：restartCount() 是死代码（没人调），已删掉，计数只在内部用。

    // 发一个请求。method 见 docs/ARCHITECTURE.md；timeoutMs 默认 30000。
    // 回包或超时后发 requestFinished(id, ok, resultOrError)。
    // 同一时间只发一个需要等结果的请求（调用方排队，Phase 1 调用量很小）。
    // 返回请求的 id，启动失败返回 -1。
    int sendRequest(const QString &method, const QJsonObject &params,
                    int timeoutMs = 30000);
    // 短查询请求：和正在跑的长任务并发发（桥主循环在长任务跑着时
    // 也继续读 stdin，短方法在主循环里直接回）。只许白名单里的
    // 短方法（读模型/模块/下载状态、下载的开始/暂停/取消等）；
    // 长任务不许走这里。回包同样走 requestFinished(id, ...)。
    // 任务跑着时打开模型管理、下载完刷新导航/下拉都靠它，
    // 不再被“上一个请求还没回”挡住。失败返回 -1（不弹桥错误，
    // 调用方自己在状态栏写人话）。
    int sendQueryRequest(const QString &method, const QJsonObject &params,
                         int timeoutMs = 30000);
    // 上一次成功读到的模型列表 / 下载状态（缓存）：模型管理打开时
    // 先用缓存把列表画出来，再发查询刷新，不用干等、任务跑着也能看。
    bool hasCachedModelStatus() const { return m_hasCachedModelStatus; }
    QJsonObject cachedModelStatus() const { return m_cachedModelStatus; }
    bool hasCachedDownloadStatus() const { return m_hasCachedDownloadStatus; }
    QJsonObject cachedDownloadStatus() const { return m_cachedDownloadStatus; }
    // 正在跑的长任务的中文名（“抠像”这种），没任务返回空。
    // 关窗口确认弹窗用它告诉用户关了会停什么。
    QString currentTaskDescription() const;
    // 正在下载/排队/暂停的模型（“名字（下载中）”这种中文描述）。
    QStringList activeDownloadDescriptions() const;
    bool hasActiveDownloads() const { return !m_activeDownloads.isEmpty(); }
    // 正在跑长任务（导入解帧 / 跟踪 / 抠像 / 精修 / 应用到导出 / 导出）
    // 时为 true。短请求（读模型列表、读预设、读压缩列表）不算长任务，
    // 不锁导航。见 taskRunningChanged。
    bool isTaskRunning() const { return m_taskRunning; }
    // 停掉当前正在跑的长任务（CC 2026-12-10 决定：加真实的“停止”按钮）。
    // stopTask 请求不走 sendRequest 的“一次只发一个请求”限制：
    // 长任务跑着的时候 m_pendingId 已经被它占了，停止必须能插队发出去，
    // 不然永远停不了。没任务在跑、或已经在停了，返回 false。
    // 回包（或 15 秒超时）后发 stopFinished。
    bool stopCurrentTask();
    bool isStopInProgress() const { return m_stopId != -1; }
    // 暂停 / 继续当前长任务（CC 2026-12-10 第 3 轮：时间轴行里的
    // “暂停”/“继续”按钮）。和 stopTask 一样插队发，不占 m_pendingId；
    // 桥在 Linux 下给 runner 发 SIGSTOP/SIGCONT 冻住/解冻，Windows
    // 下回 state:unsupported（没有 SIGSTOP）。回包后发 pauseFinished，
    // payload 是 result（paused/state/task/message）或 error。
    // 暂停不是取消：导航继续锁着，任务位还占着，继续后从冻住处接着跑。
    bool pauseCurrentTask();
    bool resumeCurrentTask();
    bool isPauseInProgress() const { return m_pauseId != -1; }
    // D-4：上一个请求超时了、但桥还在跑它（m_timedOutId != -1）。
    // 超时后 taskRunningChanged(false) 会解开导航，但停止按钮
    // 不能跟着变灰——超时旧任务仍然可以停。
    // D-15：errorLogDir() 是死代码（没人调），已删掉；日志目录的
    // 唯一 owner 是 MatteBoxErrorLog::logDir()，这里不再另有一份。
    bool hasTimedOutTask() const { return m_timedOutId != -1; }

signals:
    void bridgeStarted();
    // 长任务开始/结束时发。主窗口据此锁住/解开左导航：
    // 任务进行中不允许切页（CC 2026-12-10 决定），左导航锁住，
    // 等任务跑完/失败/超时/用户点“停止”再解开。
    // 解锁的兜底：回包、超时、桥退出、stop()、停止确认、停止超时
    // 都会清掉任务状态，超时定时器一定会到（最长 60 分钟），
    // 锁不会永久卡死。
    void taskRunningChanged(bool running);
    // 桥进程意外退出 / 启动失败 / 协议错误。message 是给用户看的中文。
    void bridgeError(const QString &message);
    void requestFinished(int id, bool ok, const QJsonObject &payload);
    // stopCurrentTask() 的结果：ok=true 是桥回了 stopTask，
    // payload 是它的 result（stopped/state/task/partial/message）；
    // ok=false 是 15 秒没回或桥退了（payload 带 code/message）。
    // 无论哪种，导航锁都已经解开（见实现里的 failsafe），不会永远锁死。
    void stopFinished(bool ok, const QJsonObject &payload);
    // pauseCurrentTask() / resumeCurrentTask() 的结果：ok=true 是桥回了
    // pauseTask / resumeTask，payload 是它的 result；ok=false 是 15 秒
    // 没回或桥退了。暂停/继续不解导航锁，失败了也只是按钮状态不变。
    void pauseFinished(bool ok, const QJsonObject &payload);
    // 桥主动推的事件（无 id 的行），如 downloadProgress / taskProgress。
    void bridgeEvent(const QString &name, const QJsonObject &data);
    // 某个模型刚下载完装好了：主窗口据此立刻刷新左导航置灰和
    // 当前页的模型下拉，不用重启、不用切页。
    void modelInstalledChanged(const QString &modelId);

private slots:
    void onReadyReadStdout();
    void onReadyReadStderr();
    void onProcessFinished(int exitCode, QProcess::ExitStatus status);
    void onProcessError(QProcess::ProcessError error);
    void onRequestTimeout();
    void onStopTimeout();
    void onPauseTimeout();
    // pauseTask / resumeTask 的插队发送（和 stopCurrentTask 一个写法，
    // 各走各的 id，互不抢占）。
    bool sendControlRequest(const QString &method, int &slotId, QTimer &timer);

private:
    QString bridgeScriptPath() const;
    void handleLine(const QByteArray &line);
    void failPending(const QString &message);
    // 长任务才算“任务进行中”：导入解帧 / 跟踪 / 抠像 / 精修 /
    // 应用到导出 / 导出。短请求（ping / listModules / getModelStatus /
    // getDefaults / listExrCompressions / getDownloadStatus）不算。
    // downloadModel 也不算：它立刻回“started”，下载本身在模型管理
    // 窗口里后台跑，切页不销毁那个窗口，所以不用锁导航。
    static bool isLongTaskMethod(const QString &method);
    static bool isQueryMethod(const QString &method);
    static QString taskDescriptionForMethod(const QString &method);
    // 任意一条请求（主请求/短查询）回包后统一收尾：更新缓存、
    // 下载状态。ok=false 时只清下载的乐观状态。
    void noteRequestResult(const QString &method, const QString &modelId,
                           bool ok, const QJsonObject &payload);
    void failQueries(const QString &message);
    void setTaskRunning(bool running);
    void clearTaskRunning();

    QString m_appDir;
    QString m_pythonExecutable;
    QProcess *m_process = nullptr;
    int m_nextId = 1;
    int m_pendingId = -1;
    // B15：超时后桥还在跑旧任务（桥是单线程顺序处理，重发的请求排在
    // stdin 里，等第一遍跑完再跑第二遍，第一遍结果还被丢弃）。
    // 超时后先把这个 id 记下来：旧任务的回包到了才放行重发，
    // 在此之前 sendRequest 直接拒掉并讲清楚，别让用户白跑一遍 60 分钟。
    // R19：桥退出时必须清掉——旧任务跟着桥一起死了，再也不会回包，
    // 不清的话桥重启后 sendRequest 永远拒掉新请求，只能重启软件。
    int m_timedOutId = -1;
    int m_pendingTimeoutMs = 30000;  // 当前等的那次请求的超时（报错里要写对秒数）
    QString m_pendingMethod;   // 当前主请求的方法名（缓存/任务名靠它）
    QString m_pendingModelId;  // 主请求是下载类时带的 model_id
    // 并发短查询：id → 方法/模型/超时定时器。回包按 id 对号。
    struct Query {
        QString method;
        QString modelId;
        QTimer *timer = nullptr;
    };
    QMap<int, Query> m_queries;
    // 模型列表/下载状态缓存（见 hasCachedModelStatus）。
    QJsonObject m_cachedModelStatus;
    bool m_hasCachedModelStatus = false;
    QJsonObject m_cachedDownloadStatus;
    bool m_hasCachedDownloadStatus = false;
    QMap<QString, QString> m_modelNames;       // model_id → 显示名
    QMap<QString, QString> m_activeDownloads;  // model_id → 状态
    // 长任务进行中（见 taskRunningChanged）：只在长任务请求发出后置 true，
    // 回包/超时/桥退出/stop() 时清掉。短请求不碰它。
    bool m_taskRunning = false;
    QTimer m_timeoutTimer;
    // 正在等的 stopTask 请求的 id（-1 表示没有）。stop 请求不占
    // m_pendingId，所以长任务的回包和 stop 的回包各走各的 id。
    int m_stopId = -1;
    // 正在等的 pauseTask / resumeTask 请求的 id（-1 表示没有）。
    // 暂停和继续共用这一个槽：界面一次只会点一个，不会同时发两个。
    int m_pauseId = -1;
    // 停止的超时：15 秒。桥的 stopTask 最多等工作线程 10 秒收尾，
    // 15 秒足够；超过就按“停不下来”处理，解开导航，不让界面卡住。
    QTimer m_stopTimer;
    // 暂停/继续的超时：也是 15 秒；超时只算这次操作没确认，
    // 任务本身还在跑（冻住或没冻住以桥为准），导航锁不动。
    QTimer m_pauseTimer;
    QByteArray m_stdoutBuffer;
    bool m_stopping = false;
    int m_restarts = 0;
    // R23：上次成功启动桥的时间（毫秒，0 表示还没启动过）。
    // 桥活了超过 10 秒才崩，重启计数归零；10 秒内就崩不归零，
    // 防启动就崩时无限重启。
    qint64 m_bridgeStartedAtMs = 0;
};
