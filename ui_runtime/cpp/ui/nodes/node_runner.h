#pragma once

// 节点执行器（节点化第三阶段，规格见 docs/NODE_DESIGN.md「数据流与
// 执行模型」）：点哪个节点只跑哪个节点，不连带上游/下游；上游没跑/
// 脏/失败就中文说清缺什么，不假跑。负责：
//   - 上游 outputs → 下游桥 params 映射（每种节点一行，见 .cpp）
//   - 每节点独立输出目录 <工程目录>/mattebox_out/<节点id>_<类型>/
//   - taskProgress 按 node_id 回填节点进度条+百分比
//   - 暂停/取消真接桥 pauseTask/resumeTask/stopTask
//   - 算完绿标（Done）、脏橙、失败红+中文原因（状态在 GraphModel）
//   - 防重复跑：同一时间一个节点任务（桥本身也互斥，这里先拦）
// 精修节点是两步：vitmatteRefine 修关键帧 →（apply_to_sequence 时）
// applyRefined 把精修帧合并进上游 alpha 序列，和老精修页同一套桥方法。

#include "graph_model.h"
#include "progress_display.h"
#include "../controls/task_schedule.h"

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

class MatteboxBridgeClient;

namespace mattebox::nodes {

// buildParams 选项：默认整段手动跑；preview=true 时只算
// globalFrame 这一帧（窗口收成单帧、输出进 _preview 目录、
// 不写 sources/input_origin/input_count，见 .cpp）。
struct BuildOptions {
    bool preview = false;
    int globalFrame = 0;
};

class NodeRunner final : public QObject {
    Q_OBJECT
public:
    NodeRunner(GraphModel *model, MatteboxBridgeClient *bridge,
               QObject *parent = nullptr);

    // 工程目录（工程文件所在目录）；没存过工程时用文档目录下的
    // MatteBox 文件夹，节点输出不写到素材旁边乱放。
    void setProjectBaseDir(const QString &dir);
    QString projectBaseDir() const { return m_baseDir; }
    // 某节点的独立输出目录（不创建，桥/执行时建）。
    QString nodeOutDir(const QString &nodeId) const;
    // 某节点素材口（原片）在某一帧用的帧文件夹和图：当前帧预览要
    // 用它，和跑任务走同一条直通解析，界面不另写一份上游查找。
    // 失败返回 false，problem 是给用户看的中文原因（没接上游等）。
    bool inputFrameInfo(const NodeInstance &node, int frame,
                        QString *frameDir, QImage *frameImage,
                        QString *problem) const;

    // 时间线入/出点（工作区同步进来）：抠像 start/end 和
    // 导出 in/out 都按这个范围，不再整段跑。
    void setTimelineRange(int inFrame, int outFrame, bool hasRange);
    bool isRunning() const { return !m_runningNodeId.isEmpty(); }
    QString runningNodeId() const { return m_runningNodeId; }
    bool isPaused() const { return m_paused; }
    void runTracking(const QString &id, int frame, const QString &direction, bool step);
    // Roto 冻结：同一节点换桥方法 rotoBrushFreeze 跑（参数仍按节点 schema 发）。
    void runNodeWithMethod(const QString &nodeId, const QString &method);
    // 带一次性参数覆盖跑节点（样本训练开始/继续：resume_training
    // 不写进工程参数，免得下次点开始误续训）。
    void runNodeWithParamOverrides(const QString &nodeId,
                                   const QJsonObject &overrides);
    // 每节点独立导出：把该节点当前 outputs 直接导出 PNG 序列，
    // 不依赖下游导出节点；完成只报状态，不覆盖节点 outputs。
    void exportNodeOutputs(const QString &nodeId);

    // ---- 单帧实时预览（工作区递归规划用，不写 outputs/state）----
    // 一路已解析好的上游输入：单帧预览结果（count=1、origin=全局帧）
    // 或已跑完的整段结果（origin/count 是整段范围，桥按窗口切当前帧）。
    struct PreviewInput {
        QString pattern;    // 完整 pattern（dir + pattern）
        QStringList files;
        int origin = 0;     // files[0] 对应的时间线全局帧号
        int count = 0;      // 帧数（0 = 用 files.size()）
        bool connected = false;
        QJsonObject source; // 导入节点的视频源描述（有才填）
    };
    // 用预览输入构建桥内层请求（method + params），外层由工作区包
    // nodePreview 查询发。loader/select/rotoBrush/export 有专用预览
    // 或不预览，返回 false + 中文原因。不改节点状态，不留副作用
    // （m_outputOrigin 等构建期成员保存/恢复）。
    bool buildPreviewRequest(const NodeInstance &node, int globalFrame,
                             const QHash<QString, PreviewInput> &inputs,
                             QString *method, QJsonObject *innerParams,
                             QString *error);
    // 只看连线 + 直通解析找上游节点身份（不依赖上游 outputs，
    // 预览时上游可能还没跑过）。没连/直通没接输入返回 false。
    bool resolvePreviewUpstream(const NodeInstance &node,
                                const QString &portId,
                                QString *fromNodeId,
                                QString *fromPort) const;
    // 单帧预览独立输出目录（正式结果目录 + _preview，不互相覆盖）。
    QString previewOutDir(const QString &nodeId) const;

public slots:
    // 只跑这一个节点。暂停中的同一节点点开始 = 继续。
    void runNode(const QString &nodeId);
    void pauseNode(const QString &nodeId);
    void cancelNode(const QString &nodeId);

signals:
    // 状态栏文案（中文）；error=true 时主窗口用错误样式显示。
    void statusMessage(const QString &text, bool error);
    void nodeRunFinished(const QString &nodeId, bool ok);
    void runningChanged(bool running);
    void trackedFrame(int frame, const QString &mask);

private:
    struct Upstream {
        QString nodeId;
        QString nodeName;
        QString fromPort;
        QJsonObject entry;   // outputs 里的那一路 {dir,pattern,files}
        QString pattern;     // 完整 pattern（dir + pattern）
        QStringList files;
        int origin = 0;
        double fps = 0;
        QJsonObject source() const { return entry.value(QStringLiteral("source")).toObject(); }
        int count() const { return entry.value(QStringLiteral("frame_count")).toInt(int(files.size())); }
        bool connected = false;
    };

    Upstream upstreamFor(const NodeInstance &node,
                         const QString &portId) const;
    // 直通解析：上游是直通节点时，按端口语义找到它对应的
    // 输入上游，递归解析（防环），下游直接用那份结果。
    Upstream resolveUpstream(const NodeInstance &node,
                             const QString &portId,
                             QStringList *visited) const;
    // 校验必填输入口：没连/上游没跑/脏/失败/结果缺路/缺帧 → 中文
    // 原因；查出上游缺帧时把上游标脏（非 const 就是为这个）。
    QString validateInputs(const NodeInstance &node,
                           QHash<QString, Upstream> *inputs);
    bool buildParams(const NodeInstance &node,
                     const QHash<QString, Upstream> &inputs,
                     QString *method, QJsonObject *params,
                     QString *error,
                     const BuildOptions &options = BuildOptions());
    void sendStage(const QString &method, const QJsonObject &params,
                   int timeoutMs);
    void finishRun(bool ok, const QJsonObject &payload);
    void onRequestFinished(int id, bool ok, const QJsonObject &payload);
    void onBridgeEvent(const QString &name, const QJsonObject &data);
    void onPauseFinished(bool ok, const QJsonObject &payload);
    void onStopFinished(bool ok, const QJsonObject &payload);
    void setRunning(const QString &nodeId);
    // 状态栏耗时：运行中「已用 + 预计剩余」，跑完「总耗时」。
    qint64 runElapsedMs() const;
    QString timingSuffix(double percent) const;
    QString totalTimingSuffix() const;
    // 进度心跳（2026-12-23）：桥事件稀疏时状态栏已用/百分比
    // 一节一跳。UI 本地 1 秒定时器重发最近一条进度状态：已用
    // 每秒走、预计剩余每秒重算、百分比在真实点之间平滑推进
    // （封顶不越过推断的下一真实里程碑，见 progress_display.h）。
    void onProgressHeartbeat();
    void emitProgressStatus(double displayPercent);

    GraphModel *m_model = nullptr;
    MatteboxBridgeClient *m_bridge = nullptr;
    QString m_baseDir;
    QString m_runningNodeId;
    int m_pendingRequest = -1;
    int m_stage = 0; // 精修：1 修关键帧，2 合并到序列；其余节点恒 1
    bool m_paused = false;
    bool m_cancelRequested = false;
    // 精修第二步要用的上下文（第一步发请求时记下）。
    QJsonObject m_refineContext;
    QJsonObject m_trackOptions;
    QString m_methodOverride;
    QJsonObject m_paramOverrides;
    QString m_exportingNodeId; // 独立导出中：回包只报状态不写 outputs
    int m_outputOrigin = 0;
    double m_inputFps = 0;
    QElapsedTimer m_runTimer;
    qint64 m_pausedAccumMs = 0;
    qint64 m_pauseStartMs = -1;
    // 进度心跳状态：最近一条桥进度事件的文案上下文，心跳按它重发。
    UiSchedule *m_progressHeartbeat = nullptr; // shared lifecycle owner (task_schedule.h)
    progress_display::ProgressInterpolator m_progressInterp;
    enum class ProgressKind { Initial, Generic, Waiting, Tracking };
    ProgressKind m_progressKind = ProgressKind::Initial;
    QString m_progressPrefix; // Initial：整句前缀（正在跑/正在导出…）
    QString m_progressStage;  // Generic：桥 stage 文案（可空）
    QString m_progressWaiting; // Waiting：等待补帧说明
    int m_progressFrame = 0;
    int m_progressTotal = 0;
    int m_progressSourceFrame = 0;
    bool m_progressReverse = false;
    bool m_progressHasPercent = false;
    int m_timelineIn = 0;
    int m_timelineOut = -1;
    bool m_timelineHasRange = false;
};

} // namespace mattebox::nodes
