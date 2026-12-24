#pragma once

// 节点工作区（节点化第三阶段主窗口整合）：一份壳 =
// 查看器（CompareViewer，含按节点换的竖工具栏）+ 节点面板
// （NodeCanvas，在查看器下方、时间线上方，分隔条调高度）+
// 时间线（TimelineBar，去掉开始主按钮）+ 右侧参数栏
// （NodeParamPanel，选中节点换参数，横向分隔条调宽度，
// CC 2026-12-12；宽度记住，下次打开恢复）。执行走 NodeRunner。
// 主窗口只管菜单/工程文件/全屏/模板演示切换，节点业务都在这里。

#include "graph_model.h"
#include "node_runner.h"

#include <QHash>
#include <QElapsedTimer>
#include <QList>
#include <QPair>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QPixmap>
#include <QSet>
#include <QWidget>

class ActionButton;
class QKeyEvent;
class QShortcut;
class QLabel;
class UiSchedule;
class MatteboxBridgeClient;
class QSplitter;

namespace PageShared {
class CompareViewer;
class TimelineBar;
}

namespace mattebox::nodes {

class NodeCanvas;
class NodeParamPanel;

class NodeWorkspace final : public QWidget {
    Q_OBJECT
public:
    explicit NodeWorkspace(MatteboxBridgeClient *bridge,
                           QWidget *parent = nullptr);

    GraphModel *model() { return &m_model; }
    NodeRunner *runner() { return m_runner; }
    NodeCanvas *canvas() { return m_canvas; }

    // 默认图：导入→粗选→抠像→精修→导出，双输入连好。
    void buildDefaultGraph();
    // 工程恢复：图 JSON + 查看器节点 + 时间线（fps/入/出）。
    bool loadProjectGraph(const QJsonObject &graph,
                          const QString &viewerNodeId,
                          const QJsonObject &timeline, QString *error);
    QJsonObject timelineJson() const;
    QString viewerNodeId() const { return m_viewerNodeId; }
    QString selectedNodeId() const { return m_selectedNodeId; }
    void selectNode(const QString &nodeId);
    void runSelectedNode();
    void runNodeWithDefaults(const QString &nodeId);

    void setProjectBaseDir(const QString &dir);
    void refreshModels(const QJsonArray &models);

    // 面板显隐：全屏 = 参数面板+节点面板都藏，只留视频+时间线。
    void setFullscreen(bool fullscreen);
    bool isFullscreen() const { return m_fullscreen; }
    void setNodePanelVisible(bool visible);
    bool nodePanelVisible() const;
    void setParamPanelVisible(bool visible);
    bool paramPanelVisible() const;
    // 参数面板当前宽度（像素，拖分隔条改，记住恢复）。
    int paramPanelWidth() const { return m_paramWidth; }
    void focusCanvas();
    void focusTimeline();
    void focusParamPanel();
    // 导出日志的窗口键（按选中节点类型分，和执行器记日志一致）。
    QString exportLogWindowKey() const;
    void showStatus(const QString &text, bool error = false);
    // 文件菜单「清理中间结果」：列各节点结果大小、勾选、进回收站。
    void cleanIntermediateResults();
    // 参数面板「打开结果路径」。
    void openNodeResultDir(const QString &nodeId);

signals:
    void graphEdited();      // 改图/改参：主窗口标未保存+自动保存
    void statusMessage(const QString &text, bool error);
    void openModelManagerRequested();
    void fullscreenRequested(); // 查看器全屏按钮（F4 同一动作）
    void sourceFrameShown(int frame);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    // 参数分隔条双击恢复默认宽。
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // node_workspace.cpp：布局/选择/查看器显示
    void onSelectionChanged(const QStringList &nodeIds);
    void refreshResultInfo(const QString &nodeId);
    void viewNode(const QString &nodeId);
    void refreshViewer();
    // 改参逐 tick 防抖刷新查看器（拖滑条不逐 tick 重读图）。
    void scheduleRefreshViewer();
    // 粗选点选即时预览（SAM2 只算当前帧）：防抖后问桥，回来把遮罩
    // 着色叠在原片上；换帧/换节点/开跑时清掉，不留上一帧的旧遮罩。
    void schedulePointPreview(int delayMs = 120);
    // 蒙版叠加开着时，切回粗选/拨开开关/切帧自动恢复当前帧叠加：
    // 有正式结果直接画，没有就重算点选预览，不用重新点选。
    void restoreSelectMaskOverlay();
    void requestPointPreview();
    void clearPointPreview();
    void onPreviewFinished(int id, bool ok, const QJsonObject &payload);
    void onParamEditedKey(const QString &nodeId, const QString &key);
    // 样本学习：标记样本帧/跳帧/开始续训/创建推理/只读信息查询。
    void setupCopycatConnections();
    void onCopycatMarkSample(const QString &nodeId);
    void onCopycatJumpSample(const QString &nodeId, int frame);
    void onCopycatStartTraining(const QString &nodeId, bool resume);
    void onCopycatCreateInference(const QString &nodeId);
    // 「打开模型路径」：资源管理器打开训练节点数据目录；
    // 目录不存在先创建再打开，失败中文提示。
    void onCopycatOpenDataDir(const QString &nodeId,
                              const QString &dataDirText);
    // 拖训练节点到推理节点/模型路径框：找数据目录下最新
    // *_latest.mbcat 填推理模型路径并重算单帧；找不到
    // 中文提示且不改原路径。
    void onCopycatTrainDropped(const QString &trainId,
                               const QString &inferenceId);
    // 训练节点数据目录解析：参数/路径框文字优先，其次
    // outputs 记录，最后节点输出目录/copycat/节点名。
    QString resolveCopycatDataDir(const NodeInstance &train,
                                  const QString &overrideText = {}) const;
    void requestCopycatInfo(const QString &nodeId);
    // CorridorKey 自动档具体值：选中 CK 节点/改参/素材变化时
    // 查桥 corridorKeyAuto（与 runner 同一解析函数），结果喂
    // 参数面板显示「自动（当前 N 帧）」。签名没变不重查，
    // 选中时 force 刷新显存口径。
    void requestCorridorKeyAuto(bool force = false);
    // 稀疏 alpha 接 Ground Truth / 导入完成后，按实际帧号
    // 自动标记样本帧（手动标记只作可选增删）。
    void syncCopycatSamplesFromGroundTruth(const QString &trainId,
                                           bool replace);
    void syncCopycatSamplesForLoader(const QString &loaderId);
    void rememberKnownConnections();
    void handleNewGroundTruthConnections();
    QSet<QString> m_knownConnections;
    bool m_loadingGraph = false;
    void openMaterial(const QString &nodeId, bool reset);
    QHash<int, QPair<QString, QJsonObject>> m_openRequests;
    int m_inspectRequest = -1;
    int m_copycatInfoRequest = -1;
    QString m_copycatInfoNodeId;
    int m_ckAutoRequest = -1;
    QString m_ckAutoNodeId;
    QJsonObject m_ckAutoQuery; // 上次查询签名（去重）
    void refreshTimeline();
    void onFrameChanged(int frame);
    void setupTrackingBar();
    void updateTracking();
    void seekTracking(int frame);
    void undoPointEdit();
    void onPointMoved(int pointIndex, const QPoint &to);
    QJsonObject currentTrack(const NodeInstance &node) const;
    QWidget *m_trackingBar = nullptr;
    QHash<QString, QAction *> m_trackActions;
    QHash<int, QString> m_liveMasks;
    bool m_followTracking = false;
    QElapsedTimer m_previewClock;
    QImage m_previewMask;
    void positionFloatingBar();
    // 按记住的宽度摆横向分隔条（首次显示/全屏退出/面板重开）。
    bool applyParamWidth();
    void saveParamWidth();
    QStringList routeFiles(const NodeInstance &node,
                           const QString &route) const;
    QString upstreamFile(const NodeInstance &node, const QString &portId,
                         int frame) const;
    // node_workspace_tools.cpp：工具栏/查看器交互/快捷键
    void setupToolsForNode(const NodeInstance *node);
    // 任务运行中改图守卫：true = 已拦下并中文提示，调用方直接返回。
    // 画布/参数栏已锁定，查看器打点/框选/画笔/拖放/选素材走这里拦。
    bool guardRunning(const QString &action);
    void onToolActivated(const QString &id);
    void onToolChanged(const QString &id);
    void onPolygonShapeChanged(const QPolygon &points, bool closed);
    void onPointClicked(const QPoint &pos, bool foreground);
    bool onMarqueeSelected(const QRect &rect); // false = 没存（守卫/零面积）
    // 清洁板/DK 吸色：吸管点选或框选平均色写入背景色参数
    // （bg_r/g/b），当前帧自动重算；其它节点只报 RGB。
    void onEyedropperPicked(const QColor &color, const QPoint &pos);
    // rangeLo/rangeHi 非空（各 3 个色度值）时把框选色度范围
    // 累积进节点（Ranges/Pre-Matte，M7）。
    bool applySampleColor(const QColor &color, const QString &how,
                          const QVector<double> &rangeLo = {},
                          const QVector<double> &rangeHi = {});
    QImage m_viewerSourceImage; // 当前帧原片（框选吸色取平均用）
    void onTrimapChanged();
    // trimap 画笔真正生效的节点：精修自己；抠像画的笔存到下游
    // 精修节点目录（执行器只读那里），没连精修返回空。
    QString trimapNodeIdFor(const NodeInstance &node) const;
    void onFilesDropped(const QStringList &paths);
    void chooseMaterial(bool sequenceFolder);
    void installShortcuts();
    void setView(int index);
    void setChannel(int channel);
    // node_workspace_roto.cpp：Roto 画笔笔触/即时预览/分段标记/冻结。
    void setupRoto();
    void onRotoStrokeFinished(int frame, const QString &kind, int radius,
                              const QJsonArray &points);
    void onRotoBrushRadiusChanged(int radius);
    void onRotoStrokeSelected(const QString &nodeId, const QString &strokeId);
    void onRotoStrokeUndoRequested(const QString &nodeId);
    bool handleRotoParamEdited(const QString &nodeId, const QString &key);
    void handleRotoToolAction(const QString &id);
    void scheduleRotoPreview(int delayMs = 0,
                             bool refinePreview = false);
    void requestRotoPreview();
    void onRotoPreviewFinished(int id, bool ok, const QJsonObject &payload);
    void clearRotoPreview();
    void syncRotoViewerState(const NodeInstance &node, int frame);
    void applyRotoImages(const NodeInstance &node, int frame, int view,
                         const QPixmap &aPix, QPixmap *bPix, QString *bLabel);
    void updateRotoTracking(const NodeInstance &node);
    void invalidateRotoFrozen(const QString &nodeId,
                              const QString &message = QString());
    // 后处理实时套用（冻结解耦）：防抖后问桥从基础 alpha 重套，
    // 不重传播；[]/H 快捷键随 Roto 工具激活状态开关。
    void scheduleRotoApplyPost();
    void requestRotoApplyPost();
    void updateRotoToolShortcuts();
    void toggleRotoStrokesVisible();
    bool handleRotoKeyEvent(QKeyEvent *key);
    QJsonObject rotoRequestParams(const NodeInstance &node, int frame,
                                  QString *problem);
    // node_workspace_preview.cpp：通用单帧实时预览。看单帧时任何
    // 节点不用手动跑：递归规划上游链（已跑完/缓存命中复用，
    // 粗选/Roto/导入走各自单帧通道），逐步经桥 nodePreview 查询
    // 算当前帧，结果只进预览缓存，不写 outputs/state、不锁参数。
    // 全序列/导出才手动点开始。
    struct NodePreviewEntry {
        int globalFrame = -1;
        QString hash;
        QJsonObject outputs; // 形状同节点 outputs（各路 entry + origin）
    };
    struct NodePreviewStep {
        QString nodeId;
        QString kind; // node 通用 / loader / select / roto / passthrough
        QString hash;
        // 输入口 → (上游节点, 上游输出口)：发送时现取上游
        // 缓存/Done outputs 构建请求，不在规划时钉死文件。
        QHash<QString, QPair<QString, QString>> inputNodes;
    };
    struct NodePreviewResolved {
        QJsonObject outputs; // 已知时填（Done/缓存复用）；待算步为空
        QString hash;
        bool known = false;
    };
    void setupNodePreview();
    // 触发单帧预览（防抖 150ms）：改图/改参/换节点/换帧/任务
    // 结束都调它；在飞请求存在只置 pending，回包后重新规划。
    void scheduleNodePreview(int delayMs = 150);
    void planNodePreview();
    bool resolveNodePreview(const QString &nodeId, int globalFrame,
                            QHash<QString, NodePreviewResolved> *resolved,
                            QList<NodePreviewStep> *steps,
                            QSet<QString> *visiting, QString *error);
    void sendNextNodePreviewStep();
    void onNodePreviewFinished(int id, bool ok,
                               const QJsonObject &payload);
    void finishNodePreviewChain();
    void failNodePreviewChain(const QString &reason,
                              bool recordHash = true);
    // 记失败原因（空文案显示）+ 状态栏报错（同一条不反复刷）。
    void setNodePreviewFailure(const QString &reason,
                               const QString &viewerId, int globalFrame);
    // 某节点在全局帧的预览缓存文件（route 路）；没缓存/帧不对/
    // 节点已跑完（正式结果优先）返回空。查看器显示用。
    QString previewCacheFile(const QString &nodeId, const QString &route,
                             int globalFrame) const;
    // 节点 outputs 在全局帧是否可用（各路覆盖且文件在；单帧路
    // 按广播算）。requireDone=false 时脏结果也算（粗选/Roto 上游）。
    bool previewOutputsCover(const NodeInstance &node, int globalFrame,
                             bool requireDone) const;
    // 发送时现取某上游节点在全局帧的 outputs：预览缓存优先
    // （节点已跑完时正式 outputs 优先），其次 outputs 覆盖当前帧。
    bool previewOutputsFor(const QString &nodeId, int globalFrame,
                           QJsonObject *outputs) const;
    // 查看器空状态文案（计算中/失败原因/暂不可用），refreshViewer 用。
    QString nodePreviewEmptyText(const NodeInstance &node) const;
    // 导出节点 B 图回退上游前景/Alpha 单帧，refreshViewer 用。
    bool nodePreviewExportFile(const NodeInstance &node, int view,
                               int frame, const QString &aFile,
                               QString *bFile, QString *bLabel) const;

    GraphModel m_model;
    MatteboxBridgeClient *m_bridge = nullptr;
    NodeRunner *m_runner = nullptr;
    PageShared::CompareViewer *m_viewer = nullptr;
    PageShared::TimelineBar *m_timeline = nullptr;
    NodeCanvas *m_canvas = nullptr;
    NodeParamPanel *m_paramPanel = nullptr;
    QSplitter *m_splitter = nullptr;      // 查看器/节点面板（竖）
    QSplitter *m_paramSplitter = nullptr; // 中间区/参数面板（横）
    int m_paramWidth = 0;                 // 记住的参数面板宽（像素）
    bool m_paramWidthApplied = false;     // 首次显示已按记住宽度摆过
    ActionButton *m_showPanelButton = nullptr; // 视频面板悬浮栏
    QLabel *m_statusLabel = nullptr;
    QString m_selectedNodeId;
    QString m_viewerNodeId;
    QString m_polygonNodeId;
    bool m_polygonClosed = false;
    bool m_fullscreen = false;
    bool m_nodePanelWanted = true;  // 全屏前的节点面板显隐
    bool m_paramPanelWanted = true;
    int m_frame = 0;
    double m_projectFps = 25.0; // 工程时间线帧率（打开工程恢复）
    UiSchedule *m_refreshTimer = nullptr;
    UiSchedule *m_previewTimer = nullptr;
    int m_previewRequestId = -1;      // 等回包的预览请求（-1 = 没有）
    QString m_previewNodeId;          // 遮罩属于哪个粗选节点
    int m_previewRequestFrame = -1;   // 这次请求算的是哪一帧
    int m_previewFrame = -1;          // 遮罩是哪一帧的
    bool m_previewPending = false;
    QString m_previewSentSnapshot;    // 在飞预览的提示集快照（连打竞态比对）
    UiSchedule *m_rotoPreviewTimer = nullptr;
    int m_rotoPreviewRequestId = -1;
    bool m_rotoPreviewPending = false;
    int m_rotoPreviewGeneration = 0;
    int m_rotoPreviewRequestGeneration = -1;
    QString m_rotoPreviewNodeId;
    int m_rotoPreviewFrame = -1;
    QImage m_rotoPreviewMask;
    QImage m_rotoPreviewFg;
    QString m_rotoPreviewMaskFile;
    bool m_rotoPreviewIsRefine = false;
    bool m_rotoRefinePreviewWanted = false;
    double m_rotoLastCoverage = -1.0;
    int m_rotoLastCoverageFrame = -1;
    QElapsedTimer m_rotoPreviewClock;
    QString m_rotoSelectedStroke;
    bool m_rotoStrokesVisible = true;
    int m_rotoOverlayMode = 0;  // 0 无 / 1 alpha 轮廓线 / 2 背景压暗
    UiSchedule *m_rotoPostTimer = nullptr;
    int m_rotoPostRequestId = -1;
    bool m_rotoPostPending = false;
    QShortcut *m_rotoBracketLeft = nullptr;
    QShortcut *m_rotoBracketRight = nullptr;
    QShortcut *m_rotoStrokesShortcut = nullptr;
    QHash<int, QPair<QString, QString>> m_rotoUnfreezeRequests;
    QSet<QString> m_rotoUnfreezePending;
    // 通用单帧预览状态（仿粗选/Roto 预览字段）：缓存按节点一份
    // （当前帧那一份，换帧覆盖）；链逐步串行发，在飞只一份，
    // pending 表示回包后要按最新图/帧重新规划，generation 作废
    // 旧回包（不清 requestId，防并发堆积，同 Roto 预览规矩）。
    QHash<QString, NodePreviewEntry> m_nodePreviewCache;
    QHash<QString, QString> m_nodePreviewFailedHash; // 同 hash 不重试
    QHash<QString, QString> m_nodePreviewFailedReason;
    QHash<QString, QString> m_nodePreviewOpeningLoaders; // 已自动打开的导入节点 params 指纹，防重复打开
    UiSchedule *m_nodePreviewTimer = nullptr;
    QList<NodePreviewStep> m_nodePreviewQueue;
    NodePreviewStep m_nodePreviewCurrent;
    bool m_nodePreviewActive = false;    // 链执行中（含步间）
    bool m_nodePreviewScheduled = false; // 防抖计时中（空文案用）
    bool m_nodePreviewPending = false;
    int m_nodePreviewRequestId = -1;
    int m_nodePreviewGeneration = 0;
    int m_nodePreviewRequestGeneration = -1;
    QString m_nodePreviewTargetId; // 本次链要算到的节点（导出=其上游）
    int m_nodePreviewFrame = -1;   // 本次链的全局帧
    int m_nodePreviewComputed = 0; // 本次链真算了几步
    int m_nodePreviewBusyRetries = 0;
    bool m_nodePreviewTemporalNote = false; // 算了抠像（时序模型）
    QString m_nodePreviewStaleNote; // 上游用了旧结果时的提示
    QString m_nodePreviewFailure;   // 最近失败原因（空文案/状态栏）
    QString m_nodePreviewFailureViewerId;
    int m_nodePreviewFailureFrame = -1;
    QString m_nodePreviewFailureShown; // 防同一失败反复刷状态栏
    QElapsedTimer m_nodePreviewClock;
    // 查看器图片缓存（路径+大小+修改时间）：同帧反复刷新
    // 不重读盘；文件变了（重跑）靠 mtime 失效。
    QHash<QString, QPixmap> m_pixmapCache;
    QJsonObject videoSource(const NodeInstance &node) const;
    int m_sourceRequest = -1;
    QString m_sourceKey, m_wantedKey;
    QHash<QString, QPixmap> m_videoCache;
    QList<QString> m_videoOrder;
};

} // namespace mattebox::nodes
