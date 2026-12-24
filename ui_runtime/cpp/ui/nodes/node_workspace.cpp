// 节点工作区实现（布局/选择/查看器）。见 node_workspace.h。

#include "node_workspace.h"

#include "node_canvas.h"
#include "node_param_panel.h"
#include "node_prompts.h"
#include "../controls/action_button.h"
#include "../controls/navigation_splitter.h"
#include "../controls/surface.h"
#include "../pages/mattebox_compare_viewer.h"
#include "../pages/mattebox_page_utils.h"
#include "../pages/mattebox_param_card.h"
#include "../pages/mattebox_timeline_bar.h"
#include "../theme/theme.h"
#include "../../runtime/mattebox_bridge_client.h"
#include "../../runtime/mattebox_error_log.h"
#include "../../runtime/runtime_paths.h"

#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QDir>
#include <QJsonArray>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QResizeEvent>
#include <QShowEvent>
#include <QSplitter>
#include <QSplitterHandle>
#include "../controls/task_schedule.h"
#include <QVBoxLayout>
#include <algorithm>

namespace mattebox::nodes {
namespace {

// 预览遮罩着色：mask 是单通道 0/255，转成「前景青绿、半透明」的
// ARGB 图叠在原片上。逐行按亮度给 alpha，背景完全不盖（不是整块
// 蒙一层色）。
QPixmap tintMaskPixmap(const QImage &mask, const QColor &color,
                       int strength)
{
    if (mask.isNull() || mask.size().isEmpty()) {
        return QPixmap();
    }
    QImage gray = mask.format() == QImage::Format_Grayscale8
                      ? mask
                      : mask.convertToFormat(QImage::Format_Grayscale8);
    QImage tinted(gray.size(), QImage::Format_ARGB32_Premultiplied);
    tinted.fill(Qt::transparent);
    const int alphaMax = qBound(0, strength, 255);
    for (int y = 0; y < gray.height(); ++y) {
        const uchar *src = gray.constScanLine(y);
        auto *dst = reinterpret_cast<QRgb *>(tinted.scanLine(y));
        for (int x = 0; x < gray.width(); ++x) {
            const int alpha = src[x] * alphaMax / 255;
            dst[x] = qPremultiply(qRgba(color.red(), color.green(), color.blue(), alpha));
        }
    }
    return QPixmap::fromImage(tinted);
}

// 改这些参数会改变当前帧遮罩，值得重算预览；别的（性能开关、
// 跟踪方向、原始数据格式）不重算。
bool affectsPointPreview(const QString &key)
{
    static const QStringList keys = {
        QStringLiteral("model"), QStringLiteral("frame_idx"), QStringLiteral("text_confidence"),
        QStringLiteral("prompts"),
        QStringLiteral("obj_id"), QStringLiteral("threshold"),
        QStringLiteral("fill_hole"), QStringLiteral("non_overlap_masks"),
        QStringLiteral("multimask_on_first_click"),
        QStringLiteral("precision"), QStringLiteral("points"),
        QStringLiteral("labels"), QStringLiteral("box")};
    return keys.contains(key);
}

// 预览提示集快照：连打时在飞请求回包后与当前提示比对，变了就
// 立刻按最新提示集重发，不靠 pending 标志（它会被清预览路径清掉，
// 2026-12-20 SAM3.1 连打三点预览不更新）。
QString previewSnapshot(const QJsonObject &params, int frame)
{
    QJsonObject snap;
    for (const char *key : {"model", "prompts", "obj_id", "threshold",
                            "fill_hole", "text_confidence",
                            "non_overlap_masks", "precision"})
        snap[QString::fromLatin1(key)] = params.value(QString::fromLatin1(key));
    snap[QStringLiteral("frame")] = frame;
    return QString::fromUtf8(
        QJsonDocument(snap).toJson(QJsonDocument::Compact));
}

} // namespace

NodeWorkspace::NodeWorkspace(MatteboxBridgeClient *bridge, QWidget *parent)
    : QWidget(parent), m_bridge(bridge)
{
    m_runner = new NodeRunner(&m_model, bridge, this);
    m_viewer = new PageShared::CompareViewer(this);
    m_viewer->setExportLogVisible(true);
    m_viewer->setPreviewSwitchVisible(true);
    m_canvas = new NodeCanvas(this);
    m_canvas->setModel(&m_model);
    m_canvas->setMinimumHeight(160);
    m_timeline = new PageShared::TimelineBar(this);
    // 时间线去掉开始主按钮：开始在每个节点上（悬浮小面板/参数栏）。
    m_timeline->setPrimaryState(PageShared::TimelineBar::PrimaryHidden);
    setupTrackingBar();
    m_paramPanel = new NodeParamPanel(&m_model, this);
    m_statusLabel = new QLabel(QStringLiteral("就绪"), this);
    PageShared::styleHintLabel(m_statusLabel);

    // 中间：查看器 / 分隔条 / 节点面板 / 时间线 / 状态行。
    m_splitter = NavigationSplitter::workspace(Qt::Vertical, this);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->addWidget(m_viewer);
    m_splitter->addWidget(m_canvas);
    m_splitter->setHandleWidth(Theme::dp(6));
    m_splitter->handle(1)->installEventFilter(this);
    m_splitter->setStretchFactor(0, 3);
    m_splitter->setStretchFactor(1, 2);
    m_splitter->setSizes({620, 320});
    auto *centreWidget = new QWidget(this);
    auto *centre = new QVBoxLayout(centreWidget);
    centre->setContentsMargins(0, 0, 0, 0);
    centre->setSpacing(0);
    centre->addWidget(m_splitter, 1);
    auto *edge = new Surface(Surface::Kind::Groove, centreWidget);
    edge->setFixedHeight(Theme::dp(6));
    centre->addWidget(edge);
    centre->addWidget(m_timeline);
    // 右侧参数面板宽度可拖（CC 2026-12-12，和节点面板高度
    // 分隔条同款 QSplitter）：拖动查看器随之变宽/变窄，窗口
    // 缩放只动中间区（stretch 1/0），参数宽保持。上下限在
    // 参数面板自己身上（240–560dp），这里记住上次宽度。
    {
        auto settings = RuntimePaths::settings();
        m_paramWidth = qBound(
            Theme::dp(240),
            settings
                .value(QStringLiteral("nodeWorkspace/paramPanelWidth"),
                       Theme::dp(300))
                .toInt(),
            Theme::dp(560));
    }
    m_paramSplitter = NavigationSplitter::workspace(Qt::Horizontal, this);
    m_paramSplitter->setHandleWidth(Theme::dp(6));
    m_paramSplitter->setChildrenCollapsible(false);
    m_paramSplitter->addWidget(centreWidget);
    m_paramSplitter->addWidget(m_paramPanel);
    m_paramSplitter->setStretchFactor(0, 1);
    m_paramSplitter->setStretchFactor(1, 0);
    if (QSplitterHandle *handle = m_paramSplitter->handle(1)) {
        handle->setToolTip(QStringLiteral(
            "拖动调整参数面板宽度，双击恢复默认宽度。"));
        handle->installEventFilter(this);
    }
    connect(m_paramSplitter, &QSplitter::splitterMoved, this,
            [this](int, int) {
                if (m_paramPanel->isVisible()
                    && m_paramPanel->width() > 0) {
                    m_paramWidth = m_paramPanel->width();
                    saveParamWidth();
                }
                positionFloatingBar();
            });
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_paramSplitter, 1);
    auto *status = new Surface(Surface::Kind::WorkspaceBar, this);
    auto *statusRow = new QHBoxLayout(status);
    statusRow->setContentsMargins(10, 4, 8, 3);
    m_statusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusRow->addWidget(m_statusLabel);
    layout->addWidget(status);

    // 视频面板小悬浮操作栏：节点面板藏起来时，左上角这颗按钮再打开。
    auto *showAction = new QAction(QStringLiteral("显示节点面板"), this);
    showAction->setToolTip(
        QStringLiteral("显示节点面板（F5）。节点面板右上角悬浮栏"
                       "的隐藏按钮可以再藏起来。"));
    m_showPanelButton = new ActionButton(showAction, QStringLiteral("chevron"),
                                         0, this,
                                         ActionButton::Appearance::Outline);
    m_showPanelButton->setVisible(false);
    connect(m_showPanelButton, &ActionButton::clicked, this, [this] {
        if (m_fullscreen)
            emit fullscreenRequested();
        setNodePanelVisible(true);
    });

    // ---- 画布信号 → 执行器/参数面板/查看器 ----
    connect(m_canvas, &NodeCanvas::selectionChanged, this,
            &NodeWorkspace::onSelectionChanged);
    // 多选时参数栏/查看器跟 active 节点（黄框主选中），不是
    // 选中列表第一个；active 在同一组选中里换也要刷新。
    connect(m_canvas, &NodeCanvas::activeNodeChanged, this,
            [this](const QString &nodeId) {
                if (!nodeId.isEmpty() && nodeId != m_selectedNodeId)
                    onSelectionChanged(
                        m_canvas->selectedNodes());
            });
    connect(m_canvas, &NodeCanvas::viewNodeRequested, this,
            &NodeWorkspace::viewNode);
    connect(m_canvas, &NodeCanvas::runNodeRequested, this,
            &NodeWorkspace::runNodeWithDefaults);
    connect(m_canvas, &NodeCanvas::pauseNodeRequested, m_runner,
            &NodeRunner::pauseNode);
    connect(m_canvas, &NodeCanvas::cancelNodeRequested, m_runner,
            &NodeRunner::cancelNode);
    connect(m_canvas, &NodeCanvas::graphEdited, this,
            &NodeWorkspace::graphEdited);
    connect(m_canvas, &NodeCanvas::hidePanelRequested, this,
            [this] { setNodePanelVisible(false); });
    connect(m_canvas, &NodeCanvas::statusMessage, this,
            [this](const QString &text) { showStatus(text); });
    connect(m_canvas, &NodeCanvas::paramsRefreshRequested, this,
            [this](const QString &nodeId) {
                if (nodeId == m_selectedNodeId)
                    m_paramPanel->showNode(nodeId);
            });
    // 被查看的节点被删/撤销没了、但选中没变时，上面选择信号不发：
    // 这里兜底清查看器+时间轴，不留残影。
    connect(&m_model, &GraphModel::graphChanged, this, [this] {
        if (!m_viewerNodeId.isEmpty() && !m_model.node(m_viewerNodeId)) {
            // 被看的节点被删：回退到任一有结果的剩余节点不黑屏，
            // 一个都没有才清查看器。
            QString fallback;
            for (const NodeInstance &candidate : m_model.nodes()) {
                if (!candidate.outputs.isEmpty()) { fallback = candidate.id; break; }
            }
            if (!fallback.isEmpty()) viewNode(fallback);
            else {
                m_viewerNodeId.clear();
                m_canvas->setViewerNodeId(QString());
                m_frame = 0;
                refreshTimeline();
                refreshViewer();
            }
        }
        handleNewGroundTruthConnections();
        requestCorridorKeyAuto(); // 素材/连线变了自动档具体值跟着变
        scheduleNodePreview(); // 改图/改参：单帧预览防抖重算当前帧
    });

    // ---- 参数面板 ----
    connect(m_paramPanel, &NodeParamPanel::paramEdited, this,
            [this](const QString &) {
                emit graphEdited();
                scheduleRefreshViewer(); // 拖滑条逐 tick 防抖
            });
    connect(m_paramPanel, &NodeParamPanel::openModelManagerRequested,
            this, &NodeWorkspace::openModelManagerRequested);
    connect(m_paramPanel, &NodeParamPanel::statusMessage, this,
            &NodeWorkspace::showStatus);
    connect(m_paramPanel, &NodeParamPanel::exportNodeRequested,
            m_runner, &NodeRunner::exportNodeOutputs);
    connect(m_paramPanel, &NodeParamPanel::openNodeResultRequested,
            this, &NodeWorkspace::openNodeResultDir);
    setupCopycatConnections(); // 样本学习信号接线（copycat 文件）

    // ---- 执行器 ----
    connect(m_runner, &NodeRunner::statusMessage, this,
            &NodeWorkspace::showStatus);
    connect(m_runner, &NodeRunner::runningChanged, this,
            [this](bool running) {
                // 保留首帧预览直到模型写出新帧。已发出的旧预览不再接收。
                m_liveMasks.clear();
                const auto *active = m_model.node(m_runner->runningNodeId());
                m_followTracking = running && active && active->typeId == "select";
                if (running) {
                    m_viewer->setClickable(false);
                    m_timeline->stopPlayback();
                    if (m_previewTimer) m_previewTimer->stop();
                    m_previewPending = false;
                    m_previewNodeId.clear();
                }
                updateTracking();
                // 任务中防改图冲突：画布锁编辑（还能暂停/取消/选中），
                // 参数栏锁参数（暂停/取消走节点小面板）。
                m_canvas->setEditingLocked(running);
                m_paramPanel->setLocked(running);
                m_timeline->setRangeLocked(running);
                m_paramPanel->refresh();
                if (!running)
                    scheduleNodePreview(); // 任务结束：单帧预览恢复自动算
            });
    connect(m_runner, &NodeRunner::nodeRunFinished, this,
            [this](const QString &nodeId, bool ok) {
                Q_UNUSED(ok)
                clearPointPreview(); // 跑完了，直接看盘上的整段结果
                // 任务结束重建面板保留滚动位置（refresh 内部保）。
                m_paramPanel->refresh();
                // 正式结果已更新：该节点旧预览缓存作废，下游靠
                // hash 变化自动重算单帧。
                m_nodePreviewCache.remove(nodeId);
                m_nodePreviewFailedHash.remove(nodeId);
                m_nodePreviewFailedReason.remove(nodeId);
                if (ok)
                    syncCopycatSamplesForLoader(nodeId);
                if (nodeId == m_viewerNodeId
                    || nodeId == m_selectedNodeId)
                    viewNode(nodeId);
                refreshTimeline();
                emit graphEdited(); // 结果状态变了，工程要存
                scheduleNodePreview();
            });

    // ---- 查看器/时间线 ----
    connect(m_viewer, &PageShared::CompareViewer::fullscreenClicked,
            this, &NodeWorkspace::fullscreenRequested);
    connect(m_timeline, &PageShared::TimelineBar::frameChanged, this, [this](int frame) {
        m_followTracking = false;
        onFrameChanged(frame);
    });
    connect(m_timeline, &PageShared::TimelineBar::rangeChanged, this,
            [this](int inFrame, int outFrame) {
                // 时间线范围真生效：同步到全部导出节点的
                // in_frame/out_frame 参数 + 注入执行器（抠像
                // start/end、导出 in/out），tooltip 和实际一致。
                m_runner->setTimelineRange(inFrame, outFrame, true);
                bool exportShown = false;
                for (const NodeInstance &node : m_model.nodes()) {
                    if (node.typeId != QStringLiteral("export"))
                        continue;
                    m_model.setParam(node.id,
                                     QStringLiteral("in_frame"),
                                     inFrame);
                    m_model.setParam(node.id,
                                     QStringLiteral("out_frame"),
                                     outFrame);
                    if (node.id == m_selectedNodeId)
                        exportShown = true;
                }
                if (exportShown)
                    m_paramPanel->refresh();
                showStatus(QStringLiteral(
                               "渲染范围：第 %1 – %2 帧（播放、粗选、抠像、"
                               "调色/合成、导出都按这个范围）")
                               .arg(inFrame)
                               .arg(outFrame));
                emit graphEdited();
            });
    connect(m_viewer, &PageShared::CompareViewer::maskTintChanged, this, [this] {
        refreshViewer();
        restoreSelectMaskOverlay(); // 拨开叠加：遮罩已被清时自动重算
    });
    connect(m_paramPanel, &NodeParamPanel::maskTintStyleChanged, this, &NodeWorkspace::refreshViewer);
    connect(m_viewer, &PageShared::CompareViewer::viewChanged, this,
            [this](int) { refreshViewer(); restoreSelectMaskOverlay(); });
    connect(m_viewer, &PageShared::CompareViewer::toolActivated, this,
            &NodeWorkspace::onToolActivated);
    connect(m_viewer, &PageShared::CompareViewer::currentToolChanged,
            this, &NodeWorkspace::onToolChanged);
    connect(m_viewer, &PageShared::CompareViewer::pointClicked, this,
            &NodeWorkspace::onPointClicked);
    connect(m_viewer, &PageShared::CompareViewer::marqueeSelected, this,
            &NodeWorkspace::onMarqueeSelected);
    connect(m_viewer, &PageShared::CompareViewer::polygonShapeChanged,
            this, &NodeWorkspace::onPolygonShapeChanged);
    connect(m_viewer, &PageShared::CompareViewer::trimapChanged, this,
            &NodeWorkspace::onTrimapChanged);
    connect(m_viewer, &PageShared::CompareViewer::fileDropped, this,
            &NodeWorkspace::onFilesDropped);
    connect(m_viewer, &PageShared::CompareViewer::exportLogClicked,
            this, [this] {
                PageShared::exportLogFor(exportLogWindowKey(), this,
                                         m_statusLabel);
            });
    connect(m_viewer,
            &PageShared::CompareViewer::eyedropperPicked, this,
            &NodeWorkspace::onEyedropperPicked);
    connect(m_viewer, &PageShared::CompareViewer::lassoSelected, this,
            [this](const QPolygon &polygon) {
                // 套索转框选存进粗选节点（桥 sam2Track 只接点/框，
                // 不假装套索形状生效）。
                const QRect rect = polygon.boundingRect();
                if (!onMarqueeSelected(rect))
                    return; // 运行守卫/零面积已提示，不报假成功
                showStatus(
                    QStringLiteral("套索已按外接框存为框选（跟踪只接"
                                   "点/框）：(%1, %2) 到 (%3, %4)")
                        .arg(rect.left())
                        .arg(rect.top())
                        .arg(rect.right())
                        .arg(rect.bottom()));
            });

    // 点选即时预览：参数只改了影响遮罩的那几项才重算（拖滑条靠
    // 内部防抖合并成一个请求）。回包按请求 id 对号，别和任务回包混。
    connect(m_paramPanel, &NodeParamPanel::paramEditedKey, this,
            &NodeWorkspace::onParamEditedKey);
    connect(m_bridge, &MatteboxBridgeClient::requestFinished, this,
            [this](int id, bool ok, const QJsonObject &payload) {
                if (id == m_inspectRequest) {
                    m_inspectRequest = -1;
                    showStatus(ok ? payload.value("message").toString() : PageShared::bridgeErrorText(payload),
                               !ok || payload.value("missing").toInt() > 0);
                    return;
                }
                if (id == m_copycatInfoRequest) {
                    m_copycatInfoRequest = -1;
                    if (ok && m_copycatInfoNodeId == m_selectedNodeId)
                        m_paramPanel->setCopycatInfo(payload);
                    return;
                }
                if (id == m_ckAutoRequest) {
                    m_ckAutoRequest = -1;
                    if (ok && m_ckAutoNodeId == m_selectedNodeId)
                        m_paramPanel->setCorridorKeyAuto(
                            m_ckAutoNodeId, payload);
                    else if (!ok)
                        m_ckAutoQuery = QJsonObject(); // 失败下次重试
                    return;
                }
                if (m_openRequests.contains(id)) {
                    const auto request = m_openRequests.take(id);
                    const auto *node = m_model.node(request.first);
                    if (!node || node->params != request.second || node->state == NodeState::Running)
                        return;
                    if (ok) {
                        m_model.setNodeOutputs(request.first, payload.value(QStringLiteral("outputs")).toObject());
                        m_model.setNodeState(request.first, NodeState::Done);
                        // 稀疏 alpha 导入完成：已接 Ground Truth
                        // 的训练节点自动标记样本帧。
                        syncCopycatSamplesForLoader(request.first);
                        const QString message = payload
                            .value(QStringLiteral("message")).toString();
                        if (!message.isEmpty())
                            showStatus(message);
                    } else {
                        const auto message = PageShared::bridgeErrorText(payload);
                        m_model.setNodeState(request.first, NodeState::Failed, message);
                        showStatus(message, true);
                    }
                    refreshTimeline();
                    refreshViewer();
                    // 素材打开完成：导入旧预览缓存作废，下游单帧
                    // 预览现在能算了。
                    m_nodePreviewCache.remove(request.first);
                    requestCorridorKeyAuto(); // 素材尺寸/帧数变了
                    scheduleNodePreview();
                    return;
                }
                if (id == m_sourceRequest) {
                    m_sourceRequest = -1;
                    if (m_sourceKey != m_wantedKey && (!m_followTracking
                        || m_sourceKey.section(':', 0, 0) != m_wantedKey.section(':', 0, 0))) {
                        refreshViewer();
                        return;
                    }
                    const QImage image(ok ? payload.value(QStringLiteral("preview")).toString() : QString());
                    if (image.isNull()) {
                        showStatus(ok ? QStringLiteral("无法读取预览帧") : PageShared::bridgeErrorText(payload), true);
                        return;
                    }
                    const auto pix = QPixmap::fromImage(image);
                    if (!m_videoOrder.isEmpty() && m_videoCache.value(m_videoOrder.last()).size() != pix.size()) {
                        m_videoCache.clear();
                        m_videoOrder.clear();
                    }
                    const int capacity = qBound(1, int((128LL << 20) / (4LL * pix.width() * pix.height())), 24);
                    while (m_videoOrder.size() >= capacity)
                        m_videoCache.remove(m_videoOrder.takeFirst());
                    m_videoOrder.append(m_sourceKey);
                    m_videoCache.insert(m_sourceKey, pix);
                    if (m_sourceKey != m_wantedKey && m_followTracking) {
                        // 后台比解码快时先展示返回的帧，再追到最新一帧。
                        const int target = m_frame;
                        seekTracking(m_sourceKey.section(':', -1).toInt());
                        seekTracking(target - m_timeline->origin());
                    } else refreshViewer();
                    return;
                }
                if (id == m_previewRequestId)
                    onPreviewFinished(id, ok, payload);
            });

    setupNodePreview();
    setupRoto();
    installShortcuts();
    buildDefaultGraph();
}

void NodeWorkspace::openMaterial(const QString &nodeId, bool reset)
{
    const auto *node = m_model.node(nodeId);
    if (!node || node->typeId != QStringLiteral("loader"))
        return;
    const auto params = node->params;
    const QString path = params.value(QStringLiteral("path")).toString();
    for (auto it = m_openRequests.begin(); it != m_openRequests.end();) {
        if (it.value().first == nodeId)
            it = m_openRequests.erase(it);
        else
            ++it;
    }
    const int start = qMax(0, params.value("global_in").toInt());
    if (reset || m_frame < start || (params.value("global_out").toInt(-1) >= 0
        && m_frame > params.value("global_out").toInt())) {
        m_frame = start;
        m_timeline->stopPlayback();
    }
    clearPointPreview();
    m_model.setNodeOutputs(nodeId, {});
    refreshTimeline();
    refreshViewer();
    if (path.isEmpty())
        return;
    bool hasEffect = false;
    for (const auto &edge : m_model.connections())
        if (edge.toNode == nodeId && edge.toPort == "effect_mask") hasEffect = true;
    if (params.value("missing_frames").toString() == "wait" || hasEffect) {
        m_runner->runNode(nodeId);
        return;
    }
    QJsonObject query = params;
    query.insert(QStringLiteral("node_id"), nodeId);
    const int id = m_bridge->sendQueryRequest(QStringLiteral("openSource"), query, 30000);
    if (id >= 0)
        m_openRequests.insert(id, qMakePair(nodeId, params));
    else
        showStatus(QStringLiteral("无法读取原片，请检查后台连接。"), true);
}

void NodeWorkspace::onParamEditedKey(const QString &nodeId,
                                     const QString &key)
{
    const auto *edited = m_model.node(nodeId);
    // 改时间感知/低显存/内部分辨率/模型后自动档具体值重查
    // （签名去重，其它参数改动不发查询）。
    if (edited && edited->typeId == QStringLiteral("corridorkey"))
        requestCorridorKeyAuto();
    if (edited && (edited->typeId == QStringLiteral("copycatTrain")
                   || edited->typeId
                          == QStringLiteral("copycatInference"))
        && (key == QStringLiteral("model_file")
            || key == QStringLiteral("data_dir")
            || key == QStringLiteral("sample_frames"))) {
        requestCopycatInfo(nodeId);
        updateTracking(); // 样本旗跟随标记
        if (key == QStringLiteral("sample_frames"))
            m_paramPanel->refresh();
    }
    if (edited && edited->typeId == QStringLiteral("loader")) {
        openMaterial(nodeId, key == QStringLiteral("path"));
        return;
    }
    if (handleRotoParamEdited(nodeId, key))
        return;
    if (key == QStringLiteral("preview_on_click")) {
        const NodeInstance *node = m_model.node(nodeId);
        if (node && node->params.value(key).toBool(true))
            schedulePointPreview();
        else {
            clearPointPreview();
            refreshViewer();
        }
        return;
    }
    if (!affectsPointPreview(key))
        return;
    if (nodeId != m_selectedNodeId)
        return;
    if (key == "obj_id" || key == "model" || key == "text_confidence" || key == "prompts") {
        m_viewer->clearPointSelection();
        clearPointPreview();
        refreshViewer();
    }
    if (key == QStringLiteral("frame_idx")) {
        // 手改打点帧：时间线跟过去，否则预览算的是第 N 帧、
        // 查看器还停在第 M 帧，遮罩贴错画面。
        const NodeInstance *node = m_model.node(nodeId);
        if (node && m_timeline) {
            const int frame = node->params.value(key).toInt(0);
            if (frame != m_timeline->localFrame()) {
                m_timeline->setFrame(frame + m_timeline->origin());
                onFrameChanged(m_timeline->frame());
                return;
            }
        }
    }
    schedulePointPreview();
}

void NodeWorkspace::schedulePointPreview(int delayMs)
{
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("select"))
        return;
    if (m_viewerNodeId != node->id)
        return;
    if (!node->params.value(QStringLiteral("preview_on_click")).toBool(true))
        return;
    if (m_runner->isRunning() || m_bridge->isTaskRunning())
        return;
    if (m_previewRequestId >= 0) {
        m_previewPending = true;
        return;
    }
    if (!m_previewTimer) {
        m_previewTimer = new UiSchedule(this, [this] { requestPointPreview(); });
    }
    m_previewTimer->start(qMax(0, delayMs));
}

void NodeWorkspace::requestPointPreview()
{
    if (m_previewRequestId >= 0) {
        m_previewPending = true;  // 已有在飞请求：回包后按最新提示重发
        return;
    }
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("select")
        || m_viewerNodeId != node->id)
        return;
    if (!node->params.value(QStringLiteral("preview_on_click")).toBool(true))
        return;
    if (m_runner->isRunning() || m_bridge->isTaskRunning()) {
        clearPointPreview();
        return;
    }
    // 预览只算「时间线当前这一帧」的提示：补点修正是按帧来的，
    // 看哪一帧就算哪一帧。
    const int frame = m_timeline->localFrame();
    if (frame < 0 || frame >= m_timeline->totalFrames()) return;
    QVector<PromptFrame> prompts = activePrompts(node->params);
    if (promptIndex(prompts, frame, node->params) < 0) {
        clearPointPreview();
        return;
    }
    QString frameDir;
    QString problem;
    QImage frameImage;
    const auto source = videoSource(*node);
    if (source.isEmpty() && !m_runner->inputFrameInfo(*node, frame, &frameDir, &frameImage,
                                  &problem)) {
        clearPointPreview();
        if (!problem.isEmpty())
            showStatus(problem, true);
        return;
    }
    QJsonObject params = node->params;
    params.remove(QStringLiteral("preview_on_click"));
    params.remove(QStringLiteral("preset"));
    params.insert(QStringLiteral("frame_idx"), frame);
    prompts.removeIf([frame](const PromptFrame &p) { return p.frame != frame; });
    params.insert(QStringLiteral("prompts"), promptsToJson(prompts));
    params["previous_track"] = currentTrack(*node);
    params.remove(QStringLiteral("points"));
    params.remove(QStringLiteral("labels"));
    params.remove(QStringLiteral("box"));
    params.insert(QStringLiteral("frame_dir"), frameDir);
    if (!source.isEmpty())
        params.insert(QStringLiteral("video_source"), source);
    if (!frameImage.isNull()) {
        params.insert(QStringLiteral("video_width"), frameImage.width());
        params.insert(QStringLiteral("video_height"), frameImage.height());
    }
    params.insert(QStringLiteral("out_dir"), m_runner->nodeOutDir(node->id));
    params.insert(QStringLiteral("node_id"), node->id);
    params.insert(QStringLiteral("window"),
                  MatteBoxErrorLog::windowName(node->typeId));
    m_previewNodeId = node->id;
    m_previewRequestFrame = frame;
    m_previewSentSnapshot = previewSnapshot(node->params, frame);
    // 第一次要加载权重并预热（十几秒），给足超时；之后每次 0.1-0.5 秒。
    m_previewClock.start();
    const int id = m_bridge->sendQueryRequest(QStringLiteral("sam2Preview"),
                                              params, 300000);
    if (id < 0) {
        m_previewPending = false;
        showStatus(QStringLiteral("预览未发出，请检查后台连接。"), true);
        return;
    }
    m_previewRequestId = id;
    showStatus(QStringLiteral("正在准备第 %1 帧预览…").arg(m_timeline->frame()));
}

void NodeWorkspace::onPreviewFinished(int id, bool ok,
                                      const QJsonObject &payload)
{
    if (id != m_previewRequestId)
        return;
    m_previewRequestId = -1;
    // 连打竞态兜底：提示集在请求在飞期间变过（pending 可能已被
    // 清预览路径清掉），丢弃旧结果、立刻按最新提示集重发。
    const NodeInstance *current = m_model.node(m_selectedNodeId);
    const bool stale = current && current->typeId == QStringLiteral("select")
        && previewSnapshot(current->params, m_timeline->localFrame())
               != m_previewSentSnapshot;
    if (m_previewPending || stale) {
        m_previewPending = false;
        schedulePointPreview(0);
        return;
    }
    if (m_previewNodeId.isEmpty())
        return;
    if (!ok) {
        clearPointPreview();
        refreshViewer();
        const QString message = payload.value(QStringLiteral("message"))
                                    .toString();
        showStatus(message.isEmpty()
                       ? QStringLiteral("当前帧预览失败了，看节点右下角的"
                                        "红色状态和错误日志。")
                       : QStringLiteral("当前帧预览失败：%1").arg(message),
                   true);
        return;
    }
    const QString maskFile =
        payload.value(QStringLiteral("mask")).toString();
    QImage mask(maskFile);
    if (mask.isNull()) {
        clearPointPreview();
        showStatus(QStringLiteral("当前帧预览没出图：%1 读不出来。")
                       .arg(maskFile),
                   true);
        return;
    }
    // 回包可能在换帧/换节点之后才到：只认当前该显示的那一帧，不然
    // 会把旧遮罩贴在新画面上。
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    const int frame = m_timeline->localFrame();
    if (!node || node->id != m_previewNodeId
        || node->typeId != QStringLiteral("select")
        || m_viewerNodeId != node->id
        || frame != m_previewRequestFrame) {
        clearPointPreview();
        return;
    }
    m_previewFrame = payload.value(QStringLiteral("frame")).toInt(frame);
    m_previewMask = mask;
    refreshViewer();
    const double coverage =
        payload.value(QStringLiteral("coverage")).toDouble(0.0) * 100.0;
    showStatus(QStringLiteral(
                   "当前帧预览：第 %1 帧 · 占比 %2% · %3 毫秒%4。"
                   "可继续补点或选择跟踪方向。")
                    .arg(m_timeline->frame())
                   .arg(coverage, 0, 'f', 1)
                   .arg(m_previewClock.elapsed())
                   .arg(payload.value(QStringLiteral("session_resident"))
                                .toBool()
                            ? QStringLiteral("（模型常驻显存，未重加载）")
                            : QString()));
}

void NodeWorkspace::clearPointPreview()
{
    if (m_previewTimer)
        m_previewTimer->stop();
    m_previewPending = false;
    m_previewNodeId.clear();
    m_previewRequestFrame = -1;
    m_previewFrame = -1;
    m_previewMask = {};
}

void NodeWorkspace::buildDefaultGraph()
{
    m_model.clear();
    m_timeline->resetRange(); // 新工程不继承上个工程入/出点
    m_runner->setTimelineRange(0, -1, false);
    const QString loader = m_model.addNode(QStringLiteral("loader"),
                                           {20, 140});
    const QString select = m_model.addNode(QStringLiteral("select"),
                                           {300, 20});
    const QString matte = m_model.addNode(QStringLiteral("matte"),
                                          {580, 140});
    const QString refine = m_model.addNode(QStringLiteral("refine"),
                                           {860, 140});
    const QString exportNode =
        m_model.addNode(QStringLiteral("export"), {1140, 140});
    m_model.connectNodes(loader, QStringLiteral("image"), select,
                         QStringLiteral("image"));
    m_model.connectNodes(loader, QStringLiteral("image"), matte,
                         QStringLiteral("image"));
    m_model.connectNodes(select, QStringLiteral("mask"), matte,
                         QStringLiteral("mask"));
    m_model.connectNodes(loader, QStringLiteral("image"), refine,
                         QStringLiteral("image"));
    m_model.connectNodes(matte, QStringLiteral("alpha"), refine,
                         QStringLiteral("mask"));
    m_model.connectNodes(refine, QStringLiteral("fg"), exportNode,
                         QStringLiteral("fg"));
    m_model.connectNodes(refine, QStringLiteral("alpha"), exportNode,
                         QStringLiteral("alpha"));
    rememberKnownConnections();
    m_canvas->setModel(&m_model);
    selectNode(loader);
    m_canvas->fitView();
    showStatus(QStringLiteral(
        "默认流程已连好：导入素材 → 粗选跟踪 → 抠像 → 精修 → 导出。"
        "拖入视频或在导入节点选择素材即可预览。"));
}

bool NodeWorkspace::loadProjectGraph(const QJsonObject &graph,
                                     const QString &viewerNodeId,
                                     const QJsonObject &timeline,
                                     QString *error)
{
    m_loadingGraph = true;
    const bool loaded = m_model.fromJson(graph, error);
    m_loadingGraph = false;
    if (!loaded)
        return false;
    rememberKnownConnections();
    clearPointPreview();
    m_viewer->clearPointSelection();
    m_canvas->setModel(&m_model);
    m_projectFps = qBound(0.1,
                          timeline.value(QStringLiteral("fps"))
                              .toDouble(25),
                          240.0);
    const int inFrame =
        timeline.value(QStringLiteral("in_frame")).toInt(0);
    const int outFrame =
        timeline.value(QStringLiteral("out_frame")).toInt(-1);
    refreshTimeline();
    if (timeline.value("has_range").toBool(outFrame >= 0))
        m_timeline->setRange(inFrame, outFrame);
    else m_timeline->resetRange();
    m_runner->setTimelineRange(m_timeline->inFrame(), m_timeline->outFrame(), m_timeline->hasRange());
    m_frame = timeline.value("playhead").toInt(inFrame);
    QString target = viewerNodeId;
    if (target.isEmpty() || !m_model.node(target)) {
        target = m_model.nodes().isEmpty()
                     ? QString()
                     : m_model.nodes().first().id;
    }
    selectNode(target);
    m_canvas->fitView();
    return true;
}

QJsonObject NodeWorkspace::timelineJson() const
{
    return QJsonObject{
        {QStringLiteral("fps"), m_timeline->fps()},
        {QStringLiteral("has_range"), m_timeline->hasRange()},
        {QStringLiteral("playhead"), m_timeline->frame()},
        {QStringLiteral("in_frame"), m_timeline->inFrame()},
        {QStringLiteral("out_frame"), m_timeline->outFrame()},
    };
}

void NodeWorkspace::selectNode(const QString &nodeId)
{
    m_canvas->setSelectedNodes(
        nodeId.isEmpty() ? QStringList() : QStringList{nodeId});
    onSelectionChanged(
        nodeId.isEmpty() ? QStringList() : QStringList{nodeId});
}

void NodeWorkspace::runSelectedNode()
{
    if (m_selectedNodeId.isEmpty()) {
        showStatus(QStringLiteral("先在节点面板里选一个节点，再运行。"),
                   true);
        return;
    }
    runNodeWithDefaults(m_selectedNodeId);
}

void NodeWorkspace::runNodeWithDefaults(const QString &nodeId)
{
    const NodeInstance *node = m_model.node(nodeId);
    if (node && (node->typeId == QStringLiteral("polygon")
                 || node->typeId == QStringLiteral("ellipse")
                 || node->typeId == QStringLiteral("rectangle"))) {
        // 形状蒙版默认只输出 1 帧；时间线上有 N 帧素材时，接下游合成/精修
        // 会报“效果蒙版 1 帧、背景 N 帧”。运行时自动把输出帧数补到时间线
        // 长度（用户手动填的更大值保留不动）。
        const int frames = m_timeline->totalFrames();
        if (frames > 1 && node->params.value(QStringLiteral("frame_count")).toInt(1) < frames) {
            m_model.setParam(nodeId, QStringLiteral("frame_count"), frames);
            m_paramPanel->refresh();
            showStatus(QStringLiteral("蒙版输出帧数已跟时间线对齐为 %1 帧。").arg(frames));
        }
    }
    m_runner->runNode(nodeId);
}

void NodeWorkspace::setProjectBaseDir(const QString &dir)
{
    m_runner->setProjectBaseDir(dir);
}

void NodeWorkspace::refreshModels(const QJsonArray &models)
{
    m_paramPanel->setModels(models);
}

void NodeWorkspace::showStatus(const QString &text, bool error)
{
    m_statusLabel->setText(text);
    emit statusMessage(text, error);
}

QString NodeWorkspace::exportLogWindowKey() const
{
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    return node ? node->typeId : QStringLiteral("nodes");
}

// ---- 面板显隐 ----

bool NodeWorkspace::applyParamWidth()
{
    if (!m_paramSplitter || !m_paramPanel->isVisible()
        || m_paramSplitter->width() <= 0)
        return false;
    const int param = qBound(m_paramPanel->minimumWidth(), m_paramWidth,
                             m_paramPanel->maximumWidth());
    const int centre = qMax(0, m_paramSplitter->width() - param
                                   - m_paramSplitter->handleWidth());
    m_paramSplitter->setSizes({centre, param});
    return true;
}

void NodeWorkspace::saveParamWidth()
{
    auto settings = RuntimePaths::settings();
    settings.setValue(QStringLiteral("nodeWorkspace/paramPanelWidth"),
                      m_paramWidth);
}

bool NodeWorkspace::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        // Delete/Backspace 删选中连线兜底：点连线后焦点常被
        // 参数面板/查看器抢走，画布 keyPressEvent 收不到键
        // （2026-12-20 实测 Delete 删不掉连线）。输入框打字
        // 时不抢，节点删除仍走画布快捷键。
        if ((key->key() == Qt::Key_Delete
             || key->key() == Qt::Key_Backspace)
            && !(key->modifiers()
                 & (Qt::ControlModifier | Qt::AltModifier
                    | Qt::MetaModifier))
            && m_canvas && m_canvas->hasSelectedConnection()) {
            QWidget *focus = QApplication::focusWidget();
            if (!qobject_cast<QLineEdit *>(focus)
                && !qobject_cast<QAbstractSpinBox *>(focus)) {
                m_canvas->deleteSelection();
                return true;
            }
        }
        if (handleRotoKeyEvent(key))
            return true;
    }
    if (event->type() == QEvent::Paint) {
        if (auto *handle = qobject_cast<QSplitterHandle *>(watched)) {
            QPainter painter(handle);
            Surface::paintGroove(painter, handle->rect(), handle->orientation(), handle->underMouse(), true);
            return true;
        }
    }
    // 参数分隔条双击恢复默认 300dp（拖过头不用慢慢拖回来）。
    if (m_paramSplitter && watched == m_paramSplitter->handle(1)
        && event->type() == QEvent::MouseButtonDblClick) {
        m_paramWidth = Theme::dp(300);
        applyParamWidth();
        saveParamWidth();
        showStatus(QStringLiteral("参数面板宽度已恢复默认。"));
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void NodeWorkspace::setFullscreen(bool fullscreen)
{
    if (m_fullscreen == fullscreen)
        return;
    m_fullscreen = fullscreen;
    if (fullscreen) {
        m_nodePanelWanted = m_canvas->isVisible();
        m_paramPanelWanted = m_paramPanel->isVisible();
        if (m_paramPanel->isVisible() && m_paramPanel->width() > 0)
            m_paramWidth = m_paramPanel->width();
        m_canvas->setVisible(false);
        m_paramPanel->setVisible(false);
    } else {
        m_canvas->setVisible(m_nodePanelWanted);
        m_paramPanel->setVisible(m_paramPanelWanted);
        // 退出全屏参数面板回来时宽度还是进全屏前那个，分隔条
        // 随面板一起回来（面板藏着时 QSplitter 不画把手）。
        applyParamWidth();
    }
    m_viewer->setFullscreenState(fullscreen);
    positionFloatingBar();
    showStatus(fullscreen
                   ? QStringLiteral("全屏查看：参数面板和节点面板已隐藏，"
                                    "按 F4 或点左上角「显示节点面板」回来。")
                   : QStringLiteral("已退出全屏。"));
}

void NodeWorkspace::setNodePanelVisible(bool visible)
{
    if (m_fullscreen && visible) {
        // 全屏时点悬浮栏打开节点面板 = 先退出全屏。
        m_nodePanelWanted = true;
        emit fullscreenRequested();
        return;
    }
    m_nodePanelWanted = visible;
    m_canvas->setVisible(visible);
    positionFloatingBar();
}

bool NodeWorkspace::nodePanelVisible() const
{
    return m_canvas->isVisible();
}

void NodeWorkspace::setParamPanelVisible(bool visible)
{
    m_paramPanelWanted = visible;
    if (!m_fullscreen) {
        if (!visible && m_paramPanel->isVisible()
            && m_paramPanel->width() > 0)
            m_paramWidth = m_paramPanel->width();
        m_paramPanel->setVisible(visible);
        if (visible)
            applyParamWidth();
    }
}

bool NodeWorkspace::paramPanelVisible() const
{
    return m_paramPanel->isVisible();
}

void NodeWorkspace::focusCanvas()
{
    setNodePanelVisible(true);
    m_canvas->setFocus();
}

void NodeWorkspace::focusTimeline()
{
    m_timeline->setFocus();
}

void NodeWorkspace::focusParamPanel()
{
    setParamPanelVisible(true);
    m_paramPanel->focusFirstControl();
}

void NodeWorkspace::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!m_paramWidthApplied && isVisible() && applyParamWidth())
        m_paramWidthApplied = true;
    positionFloatingBar();
}

void NodeWorkspace::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // 首次显示才知道总宽：按记住的宽度摆参数分隔条（构造时
    // 总宽为 0，setSizes 会被比例缩放挤坏）。
    if (!m_paramWidthApplied && applyParamWidth())
        m_paramWidthApplied = true;
    // 构造/resize 时画布还没显示，isVisible 是假的，悬浮按钮会
    // 误显示；真正显示后再按画布显隐定一次。
    positionFloatingBar();
}

void NodeWorkspace::positionFloatingBar()
{
    if (!m_showPanelButton)
        return;
    const bool show = !m_canvas->isVisible();
    m_showPanelButton->setVisible(show);
    if (show) {
        // 视频面板左上角小悬浮操作栏（查看器顶栏下面）。
        const QPoint topLeft = m_viewer->mapTo(this, QPoint(12, 12));
        m_showPanelButton->move(topLeft);
        m_showPanelButton->raise();
    }
}

// ---- 选择 / 查看器 ----

void NodeWorkspace::requestCorridorKeyAuto(bool force)
{
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    // 只对 2.0 有意义（1.0 不用时间感知/低显存），1.0 不查不显。
    if (!node || node->typeId != QStringLiteral("corridorkey")
        || !node->params.value(QStringLiteral("model")).toString()
                .contains(QStringLiteral("v2"))
        || m_runner->isRunning())
        return;
    QJsonObject query;
    query.insert(QStringLiteral("time_awareness"),
                 node->params.value(QStringLiteral("time_awareness"))
                     .toString(QStringLiteral("auto")));
    query.insert(QStringLiteral("low_gpu_memory"),
                 node->params.value(QStringLiteral("low_gpu_memory"))
                     .toString(QStringLiteral("auto")));
    query.insert(QStringLiteral("internal_resolution"),
                 node->params.value(
                     QStringLiteral("internal_resolution"))
                     .toString(QStringLiteral("1")));
    // 上游素材首帧+帧数：分辨率变化靠首帧路径/帧数签名感知。
    QString firstFrame;
    int frameCount = 0;
    int sourceWidth = 0;
    int sourceHeight = 0;
    for (const Connection &conn : m_model.connections()) {
        if (conn.toNode != node->id
            || conn.toPort != QStringLiteral("image"))
            continue;
        if (const NodeInstance *from = m_model.node(conn.fromNode)) {
            const QStringList files = routeFiles(*from, conn.fromPort);
            frameCount = int(files.size());
            if (!files.isEmpty())
                firstFrame = files.first();
            // 导入节点是稀疏输出（无 files 列表，只有 source
            // 描述）：routeFiles 为空时直接用 source 的宽高/帧数，
            // 不然首帧路径永远空、面板永远「连上素材后显示」
            // （2026-12-23 GUI 实测抓到）。
            const QJsonObject entry =
                from->outputs.value(conn.fromPort).toObject();
            const QJsonObject source =
                entry.value(QStringLiteral("source")).toObject();
            sourceWidth = source.value(QStringLiteral("width")).toInt();
            sourceHeight =
                source.value(QStringLiteral("height")).toInt();
            if (!frameCount)
                frameCount = entry.value(QStringLiteral("frame_count"))
                                 .toInt(source.value(
                                            QStringLiteral("frame_count"))
                                            .toInt());
        }
        break;
    }
    query.insert(QStringLiteral("first_frame"), firstFrame);
    query.insert(QStringLiteral("frame_count"), frameCount);
    if (sourceWidth > 0 && sourceHeight > 0) {
        query.insert(QStringLiteral("width"), sourceWidth);
        query.insert(QStringLiteral("height"), sourceHeight);
    }
    if (!force && m_ckAutoNodeId == node->id && query == m_ckAutoQuery)
        return;
    m_ckAutoNodeId = node->id;
    m_ckAutoQuery = query;
    m_ckAutoRequest = m_bridge->sendQueryRequest(
        QStringLiteral("corridorKeyAuto"), query, 30000);
}

void NodeWorkspace::onSelectionChanged(const QStringList &nodeIds)
{
    const QString active = m_canvas->activeNodeId();
    m_selectedNodeId = nodeIds.contains(active)
                           ? active
                           : (nodeIds.isEmpty() ? QString()
                                                : nodeIds.first());
    m_paramPanel->showNode(m_selectedNodeId);
    refreshResultInfo(m_selectedNodeId);
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (node && (node->typeId == QStringLiteral("copycatTrain")
                 || node->typeId == QStringLiteral("copycatInference")))
        requestCopycatInfo(node->id);
    if (node && node->typeId == QStringLiteral("corridorkey"))
        requestCorridorKeyAuto(true);
    setupToolsForNode(node);
    if (!m_selectedNodeId.isEmpty()) {
        viewNode(m_selectedNodeId);
    } else if (!m_viewerNodeId.isEmpty() && m_model.node(m_viewerNodeId)) {
        // 点空白取消选中：画面一直显示最后选中/查看的节点效果，
        // 不黑屏、不复位帧和时间轴（硬要求 3）。参数面板已清空。
        refreshViewer();
    } else {
        m_viewerNodeId.clear();
        m_canvas->setViewerNodeId(QString());
        m_frame = 0;
        refreshTimeline();
        refreshViewer();
    }
}

void NodeWorkspace::viewNode(const QString &nodeId)
{
    const auto *node = m_model.node(nodeId);
    const bool selecting = node && node->typeId == "select";
    const bool roto = node && node->typeId == "rotoBrush";
    if (nodeId != m_viewerNodeId) {
        m_viewer->clearPointSelection();
        clearRotoPreview();
        if (selecting || roto) {
            m_viewer->setMode(PageShared::CompareViewer::Single);
            m_viewer->setViewMode(0);
            showStatus(selecting
                ? tr("左键加选，右键减选。左键点绿点或红点选中，按 Delete 删除。重叠时再点可切换。")
                : tr("Roto 画笔：左键画绿色前景笔、Alt+左键画红色背景笔；精修笔在左栏切换。"));
        }
    }
    m_viewer->setSelectionEditing(selecting);
    if (m_previewNodeId != nodeId)
        clearPointPreview(); // 换节点：上一节点的预览遮罩不能留着
    m_viewerNodeId = nodeId;
    m_canvas->setViewerNodeId(nodeId);
    refreshTimeline();
    refreshViewer();
    restoreSelectMaskOverlay(); // 切回粗选：叠加开着就自动恢复
    scheduleNodePreview(); // 换看的节点：自动算它的当前帧单帧
}

QStringList NodeWorkspace::routeFiles(const NodeInstance &node,
                                      const QString &route) const
{
    QStringList files;
    const QJsonObject entry = node.outputs.value(route).toObject();
    for (const QJsonValue &value :
         entry.value(QStringLiteral("files")).toArray())
        files.append(value.toString());
    if (files.isEmpty() && route == QStringLiteral("image")) {
        // 导出节点 outputs 是 files 路（导出文件列表）。
        const QJsonObject filesEntry =
            node.outputs.value(QStringLiteral("files")).toObject();
        for (const QJsonValue &value :
             filesEntry.value(QStringLiteral("files")).toArray())
            files.append(value.toString());
    }
    return files;
}

QString NodeWorkspace::upstreamFile(const NodeInstance &node,
                                    const QString &portId, int frame) const
{
    for (const Connection &conn : m_model.connections()) {
        if (conn.toNode != node.id || conn.toPort != portId)
            continue;
        const NodeInstance *from = m_model.node(conn.fromNode);
        if (!from)
            return QString();
        // 上游单帧预览缓存优先（帧精确对上、且上游没跑完正式
        // 结果时）：下游还没算时 A 图先看上游当前帧预览。
        const QString previewFile = previewCacheFile(
            from->id, conn.fromPort, frame + m_timeline->origin());
        if (!previewFile.isEmpty())
            return previewFile;
        const QStringList files = routeFiles(*from, conn.fromPort);
        if (files.isEmpty())
            return QString();
        return files.value(frame + m_timeline->origin() - from->outputs.value("origin").toInt());
    }
    return QString();
}

QJsonObject NodeWorkspace::videoSource(const NodeInstance &node) const
{
    const NodeInstance *input = &node;
    QString route = "image";
    if (node.typeId != QStringLiteral("loader")) {
        input = nullptr;
        for (const auto &edge : m_model.connections()) {
            if (edge.toNode == node.id && (edge.toPort == QStringLiteral("image")
                || edge.toPort == QStringLiteral("background") || edge.toPort == "fg")) {
                input = m_model.node(edge.fromNode);
                route = edge.fromPort;
                break;
            }
        }
    }
    if (!input || input->state != NodeState::Done)
        return {};
    return input->outputs.value(route).toObject().value(QStringLiteral("source")).toObject();
}

void NodeWorkspace::refreshTimeline()
{
    const NodeInstance *node = m_model.node(m_viewerNodeId);
    int total = 0;
    QString frameDir;
    double fps = m_projectFps;
    int origin = 0;
    if (node) {
        origin = node->outputs.value("origin").toInt();
        fps = node->outputs.value("fps").toDouble(fps);
        total = node->outputs.value(QStringLiteral("frame_count")).toInt();
        QStringList image = routeFiles(*node, QStringLiteral("image"));
        // 还没有输出时沿用主输入的时间范围，粗选/Roto 始终以素材为准。
        if (!total || node->typeId == "select" || node->typeId == "rotoBrush"
            || node->typeId == "copycatTrain") {
            const auto port = node->typeId == "merge" ? "background" : node->typeId == "export" ? "fg"
                : node->typeId == "erodeDilate" ? "alpha"
                : node->typeId == "refine" ? "mask" : "image";
            for (const Connection &conn : m_model.connections()) {
                if (conn.toNode != node->id || conn.toPort != port)
                    continue;
                if (const auto *source = m_model.node(conn.fromNode)) {
                    image = routeFiles(*source, conn.fromPort);
                    origin = source->outputs.value("origin").toInt();
                    fps = source->outputs.value("fps").toDouble(fps);
                    total = source->outputs.value(conn.fromPort).toObject().value("frame_count").toInt(int(image.size()));
                }
                break;
            }
        }
        if (!total) {
            // 单帧预览时代：上游链都没跑过时，沿连线往上找
            // 第一个有帧数记录的祖先（通常是已打开素材的导入
            // 节点），时间线才有帧可切、预览才知道算哪一帧。
            QStringList queue{node->id};
            QSet<QString> seen{node->id};
            while (!queue.isEmpty() && !total) {
                const QString current = queue.takeFirst();
                for (const Connection &conn : m_model.connections()) {
                    if (conn.toNode != current
                        || seen.contains(conn.fromNode))
                        continue;
                    seen.insert(conn.fromNode);
                    queue.append(conn.fromNode);
                    const auto *ancestor = m_model.node(conn.fromNode);
                    if (!ancestor)
                        continue;
                    const QJsonObject entry = ancestor->outputs
                        .value(conn.fromPort).toObject();
                    const int count = entry
                        .value(QStringLiteral("frame_count")).toInt();
                    if (count > 0) {
                        total = count;
                        origin = ancestor->outputs
                                     .value(QStringLiteral("origin"))
                                     .toInt(entry.value(QStringLiteral("source"))
                                                .toObject()
                                                .value(QStringLiteral("origin"))
                                                .toInt());
                        fps = ancestor->outputs
                                  .value(QStringLiteral("fps"))
                                  .toDouble(fps);
                        break;
                    }
                }
            }
        }
        if (!image.isEmpty())
            frameDir = QFileInfo(image.first()).absolutePath();
        if (node->typeId == QStringLiteral("loader"))
            fps = node->params.value(QStringLiteral("fps")).toDouble(25);
        const auto source = videoSource(*node);
        if (!source.isEmpty()) {
            if (!total || node->typeId == "select" || node->typeId == "rotoBrush") {
                total = source.value(QStringLiteral("frame_count")).toInt();
                origin = source.value("origin").toInt();
            }
            fps = source.value(QStringLiteral("fps")).toDouble(fps);
        }
    }
    m_timeline->setFrames(total, frameDir, fps, origin);
    m_timeline->setFrame(m_frame);
}

void NodeWorkspace::onFrameChanged(int frame)
{
    if (frame != m_frame) m_viewer->clearPointSelection();
    m_frame = frame;
    if ((m_previewFrame >= 0 && m_previewFrame != m_timeline->localFrame())
        || (m_previewRequestFrame >= 0 && m_previewRequestFrame != m_timeline->localFrame()))
        clearPointPreview(); // 预览遮罩只对打点那一帧有效
    refreshViewer();
    // 切帧只是预览，不写 frame_idx/frame 参数（以前切帧就
    // 改参：工程莫名标未保存、打点归属还被悄悄改掉）。
    // 打点/框选/画笔时才把当前帧写进参数（见 tools）。
    const auto *node = m_model.node(m_viewerNodeId);
    if (!m_timeline->isPlaying() && node && node->state != NodeState::Done
        && currentTrack(*node).value("prompts").toArray() != node->params.value("prompts").toArray())
        schedulePointPreview();
    restoreSelectMaskOverlay(); // 切帧：叠加跟随当前帧（播放中不触发）
    scheduleNodePreview(); // 换帧自动算新帧单帧（播放中到点 re-arm）
}

void NodeWorkspace::scheduleRefreshViewer()
{
    if (!m_refreshTimer) {
        m_refreshTimer = new UiSchedule(this, [this] { refreshViewer(); });
    }
    m_refreshTimer->start(80);
}

void NodeWorkspace::refreshViewer()
{
    updateTracking();
    m_wantedKey.clear();
    const NodeInstance *node = m_model.node(m_viewerNodeId);
    if (!node) {
        m_viewer->setSelectionEditing(false);
        m_viewer->setRotoActive(false);
        m_viewer->setSourceImage(QPixmap());
        m_viewer->setResultImage(QPixmap(), QString());
        m_viewer->setEmptyText(
            QStringLiteral("先在下面节点面板里选一个节点"));
        m_viewer->setFrameText(QString());
        return;
    }
    if (node->typeId == QStringLiteral("polygon")) {
        m_viewer->setImageSize(QSize(
            node->params.value(QStringLiteral("width_px")).toInt(1920),
            node->params.value(QStringLiteral("height_px")).toInt(1080)));
    }
    const int frame = m_timeline->localFrame();
    syncRotoViewerState(*node, frame);
    // A：上游素材（image/background 口）；B：本节点结果。
    if (frame < 0 || (frame >= m_timeline->totalFrames() && (frame > 0 || m_timeline->totalFrames() > 0))) {
        m_viewer->setPoints({});
        m_viewer->setTrimapOverlay({});
        m_viewer->setSourceImage({});
        m_viewer->setResultImage({}, {});
        m_viewer->setClickable(false);
        m_viewer->setEmptyText({});
        m_viewer->setFrameText(QStringLiteral("第 %1 帧").arg(m_timeline->frame()));
        return;
    }
    QString aFile = upstreamFile(*node, QStringLiteral("image"), frame);
    if (aFile.isEmpty())
        aFile = upstreamFile(*node, QStringLiteral("background"), frame);
    if (aFile.isEmpty() && node->typeId == QStringLiteral("export"))
        aFile = upstreamFile(*node, QStringLiteral("fg"), frame);
    if (aFile.isEmpty() && node->typeId == QStringLiteral("erodeDilate")) {
        aFile = upstreamFile(*node, QStringLiteral("alpha"), frame);
        if (aFile.isEmpty())
            aFile = upstreamFile(*node, QStringLiteral("fg"), frame);
    }

    QJsonObject polygonSource;
    if (node->typeId == QStringLiteral("polygon")) {
        // Polygon 是独立遮罩，没有 image 输入。它连到合成/精修等下游后，
        // 用下游已有的素材上下文显示底图；独立使用时用工程中的首个 loader。
        for (const Connection &edge : m_model.connections()) {
            if (edge.fromNode != node->id) continue;
            const NodeInstance *consumer = m_model.node(edge.toNode);
            if (!consumer) continue;
            polygonSource = videoSource(*consumer);
            if (aFile.isEmpty()) {
                aFile = upstreamFile(*consumer, QStringLiteral("image"), frame);
                if (aFile.isEmpty())
                    aFile = upstreamFile(*consumer, QStringLiteral("background"), frame);
            }
            if (!polygonSource.isEmpty() || !aFile.isEmpty()) break;
        }
        if (polygonSource.isEmpty() && aFile.isEmpty()) {
            for (const NodeInstance &candidate : m_model.nodes()) {
                if (candidate.typeId != QStringLiteral("loader")) continue;
                polygonSource = videoSource(candidate);
                const QStringList files = routeFiles(candidate, QStringLiteral("image"));
                if (!files.isEmpty()) aFile = files.value(qBound(0, frame, files.size() - 1));
                if (!polygonSource.isEmpty() || !aFile.isEmpty()) break;
            }
        }
    }

    // B 按预览切换：0 原片（只看 A）/ 1 前景 / 2 Alpha / 3 合成。
    const int view = m_viewer->viewMode();
    QString bFile;
    QString bLabel;
    const auto pick = [this, node, frame](const QString &route,
                                          const QString &label,
                                          QString *file, QString *text) {
        // 单帧预览缓存优先（全局帧精确对上；节点已跑完未脏时
        // previewCacheFile 返回空，走正式结果不加后缀）。
        const QString previewFile = previewCacheFile(
            node->id, route, m_timeline->frame());
        if (!previewFile.isEmpty()) {
            *file = previewFile;
            *text = label + QStringLiteral("·单帧预览");
            return true;
        }
        const QStringList files = routeFiles(*node, route);
        if (!files.isEmpty()) {
            *file = files.at(qBound(0, frame, files.size() - 1));
            *text = label;
            return true;
        }
        return false;
    };
    const bool selecting = node->typeId == "select";
    if (selecting) {
        const auto track = currentTrack(*node);
        if (m_runner->runningNodeId() == node->id) bFile = m_liveMasks.value(frame);
        if (bFile.isEmpty() && track.value("frames").toArray().contains(frame))
            bFile = QDir(track.value("dir").toString()).filePath(
                PageShared::frameFileName(QStringLiteral("mask_%04d.png"), frame));
        if (bFile.isEmpty() && !node->outputs.contains("tracking"))
            pick("mask", QStringLiteral("蒙版"), &bFile, &bLabel);
    } else if (view == 1) {
        if (!pick(QStringLiteral("fg"), QStringLiteral("前景"), &bFile,
                  &bLabel))
            pick(QStringLiteral("image"), QStringLiteral("图像"), &bFile,
                 &bLabel);
    } else if (view == 2) {
        if (!pick(QStringLiteral("alpha"), QStringLiteral("Alpha"),
                  &bFile, &bLabel))
            pick(QStringLiteral("mask"), QStringLiteral("蒙版"), &bFile,
                 &bLabel);
    } else if (view == 3 || view == 0) {
        // 合成/默认：本节点主输出。
        if (!pick(QStringLiteral("fg"), QStringLiteral("前景"), &bFile,
                  &bLabel)
            && !pick(QStringLiteral("image"), QStringLiteral("图像"),
                     &bFile, &bLabel)
            && !pick(QStringLiteral("mask"), QStringLiteral("蒙版"),
                     &bFile, &bLabel))
            pick(QStringLiteral("alpha"), QStringLiteral("Alpha"), &bFile,
                 &bLabel);
    }
    if (bFile.isEmpty())
        nodePreviewExportFile(*node, view, frame, aFile, &bFile, &bLabel);
    const auto loadCached = [this](const QString &file) {
        if (file.isEmpty())
            return QPixmap();
        const QFileInfo info(file);
        const QString key = file + QLatin1Char('|')
            + QString::number(info.size()) + QLatin1Char('|')
            + QString::number(
                  info.lastModified().toMSecsSinceEpoch());
        const auto it = m_pixmapCache.constFind(key);
        if (it != m_pixmapCache.constEnd())
            return it.value();
        QPixmap pixmap(file);
        if (m_pixmapCache.size() > 32)
            m_pixmapCache.clear();
        m_pixmapCache.insert(key, pixmap);
        return pixmap;
    };
    QPixmap aPix = loadCached(aFile);
    QPixmap bPix = loadCached(bFile);
    const auto source = !polygonSource.isEmpty() ? polygonSource : videoSource(*node);
    if (!source.isEmpty()) {
        const int index = m_timeline->frame() - source.value("origin").toInt();
        m_wantedKey = source.value("id").toString() + source.value("channel").toString() + ':' + QString::number(index);
        aPix = m_videoCache.value(m_wantedKey);
        if (aPix.isNull()) {
            m_viewer->setClickable(false);
            if (m_sourceRequest < 0) {
                m_sourceKey = m_wantedKey;
                m_sourceRequest = m_bridge->sendQueryRequest(QStringLiteral("sourceFrame"),
                    {{QStringLiteral("source"), source}, {QStringLiteral("frame"), index}}, 30000);
                if (m_sourceRequest < 0)
                    showStatus(QStringLiteral("无法请求原片预览，请检查后台连接。"), true);
            }
            return;
        }
        if (node->typeId == QStringLiteral("loader")) {
            bPix = aPix;
            bLabel = QStringLiteral("原片");
            if (view == 2) {
                auto alpha = aPix.toImage().convertToFormat(QImage::Format_Alpha8);
                alpha.reinterpretAsFormat(QImage::Format_Grayscale8);
                bPix = QPixmap::fromImage(alpha);
                bLabel = QStringLiteral("Alpha");
            }
        }
    }
    if (node->typeId == QStringLiteral("polygon")) {
        const QSize polygonSize(
            node->params.value(QStringLiteral("width_px")).toInt(1920),
            node->params.value(QStringLiteral("height_px")).toInt(1080));
        m_viewer->setImageSize(polygonSize);
    }
    // 导入节点没有上游：原片就是它自己的结果，A/B 都给它，
    // 不然查看器拿不到源图尺寸，画面一片黑（全屏实测）。
    if (selecting) {
        const QImage mask = m_previewFrame == frame && !m_liveMasks.contains(frame)
            ? m_previewMask : bPix.toImage();
        bPix = aPix;
        bLabel = QStringLiteral("原片");
        if (view == 2) {
            bPix = QPixmap::fromImage(mask);
            if (bPix.isNull() && !aPix.isNull()) {
                bPix = QPixmap(aPix.size());
                bPix.fill(Qt::black);
            }
            bLabel = QStringLiteral("Alpha");
        } else if (view == 1 && !aPix.isNull()) {
            QImage foreground = aPix.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            if (mask.isNull()) foreground.fill(Qt::transparent);
            else foreground.setAlphaChannel(mask.convertToFormat(QImage::Format_Grayscale8));
            bPix = QPixmap::fromImage(foreground);
            bLabel = QStringLiteral("前景");
        } else if (view == 0 && m_viewer->maskTintEnabled() && !mask.isNull() && !aPix.isNull()) {
            const auto color = m_paramPanel->maskTintColor();
            QPainter painter(&bPix);
            painter.drawPixmap(bPix.rect(), tintMaskPixmap(mask, color, color.alpha()));
        }
    }
    if (aPix.isNull() && !bPix.isNull())
        aPix = bPix;
    if (node->typeId == QStringLiteral("polygon") && !aPix.isNull()
        && node->params.value(QStringLiteral("points")).toArray().isEmpty()
        && node->params.value(QStringLiteral("width_px")).toInt(1920) == 1920
        && node->params.value(QStringLiteral("height_px")).toInt(1080) == 1080
        && aPix.size() != QSize(1920, 1080)) {
        // 素材不是 1920x1080 时，新建 Polygon 的默认画布和下游合成
        // 对不上（合成会报“效果蒙版尺寸和背景对不上”）。还没画点时
        // 自动跟素材对齐；画过点之后不再改，避免已画的坐标错位。
        m_model.setParam(node->id, QStringLiteral("width_px"), aPix.width());
        m_model.setParam(node->id, QStringLiteral("height_px"), aPix.height());
        showStatus(QStringLiteral("多边形画布已按素材尺寸设为 %1×%2。")
                       .arg(aPix.width()).arg(aPix.height()));
    }
    applyRotoImages(*node, frame, view, aPix, &bPix, &bLabel);
    m_viewerSourceImage = aPix.toImage();
    m_viewer->setSourceImage(aPix);
    m_viewer->setResultImage(bPix, bLabel);
    const QSize imageSize = node->typeId == QStringLiteral("polygon")
        ? QSize(node->params.value(QStringLiteral("width_px")).toInt(1920),
                node->params.value(QStringLiteral("height_px")).toInt(1080))
        : (!aPix.isNull() ? aPix.size() : bPix.size());
    m_viewer->setImageSize(imageSize);
    if (aPix.isNull() && bPix.isNull()) {
        // 分清“真没跑”和“跑完了但当前预览路没图”：导入节点切
        // Alpha 时它没有 Alpha 输出，不能误报还没跑。
        if (node->hasResult() && view == 2) {
            m_viewer->setEmptyText(
                QStringLiteral("「%1」已跑完，但它没有 Alpha/蒙版"
                               "输出。切到原片或前景看结果。")
                    .arg(node->name));
        } else if (node->hasResult()) {
            m_viewer->setEmptyText(
                QStringLiteral("「%1」已跑完，但当前预览这一路没有"
                               "图。换个预览（原片/前景/Alpha）看。")
                    .arg(node->name));
        } else if (node->typeId == QStringLiteral("polygon")) {
            m_viewer->setEmptyText(
                QStringLiteral("Polygon 没有图像输入：可直接在空画布绘制；连接下游或导入素材后会显示底图。"));
        } else if (node->typeId == QStringLiteral("loader")) {
            m_viewer->setEmptyText(
                QStringLiteral("「%1」拖入视频或在右侧选择素材即可预览。")
                    .arg(node->name));
        } else {
            m_viewer->setEmptyText(nodePreviewEmptyText(*node));
        }
    } else {
        m_viewer->setEmptyText(QString()); // 有图就清旧空状态文案
    }
    m_viewer->setFrameText(
        QStringLiteral("%1 · 第 %2 帧").arg(node->name).arg(m_timeline->frame()));
    if (node->typeId == QStringLiteral("polygon")) {
        QPolygon shape;
        const QJsonArray points = node->params.value(QStringLiteral("points")).toArray();
        for (const QJsonValue &value : points) {
            const QJsonArray pair = value.toArray();
            if (pair.size() == 2) shape << QPoint(pair.at(0).toInt(), pair.at(1).toInt());
        }
        if (m_polygonNodeId != node->id) {
            m_polygonNodeId = node->id;
            m_polygonClosed = shape.size() >= 3;
        }
        m_viewer->setPolygonShape(shape, m_polygonClosed);
    } else {
        m_polygonNodeId.clear();
        m_polygonClosed = false;
        m_viewer->setPolygonShape({}, false);
    }
    if (!source.isEmpty())
        emit sourceFrameShown(m_timeline->frame());
    // 粗选打点显示：只画当前这一帧的提示，别的帧的提示不贴在画面上。
    if (node->typeId == QStringLiteral("select")) {
        QList<PageShared::CompareViewer::PromptPoint> points;
        for (const PromptFrame &entry : promptsOf(node->params)) {
            if (entry.frame != frame || entry.objId != node->params.value(
                    QStringLiteral("obj_id")).toInt(1))
                continue;
            for (int i = 0; i < entry.points.size(); ++i) {
                const QJsonArray pair = entry.points.at(i).toArray();
                if (pair.size() != 2)
                    continue;
                const QPoint point(pair.at(0).toInt(), pair.at(1).toInt());
                points.append({point, entry.labels.at(i).toInt() != 0});
            }
        }
        m_viewer->setPoints(points);
        m_viewer->setClickable(!aPix.isNull() && !m_runner->isRunning());
    } else {
        m_viewer->setPoints({});
        m_viewer->setClickable(node->typeId == QStringLiteral("refine")
                               || node->typeId == QStringLiteral("matte"));
    }
    // 精修/抠像 trimap 画笔覆盖层：按帧读回（抠像读下游精修
    // 目录，和存笔位置一致，不然画了切回来不见）。
    const QString trimapNode = trimapNodeIdFor(*node);
    if (!trimapNode.isEmpty()) {
        const QString overlay =
            QDir(m_runner->nodeOutDir(trimapNode))
                .filePath(QStringLiteral("trimap/%1").arg(
                    PageShared::frameFileName(
                        QStringLiteral("trimap_overlay_%04d.png"),
                        frame)));
        m_viewer->setTrimapOverlay(PageShared::loadTrimapOverlay(overlay));
    } else {
        m_viewer->setTrimapOverlay(QImage());
    }
}

void NodeWorkspace::onPolygonShapeChanged(const QPolygon &points, bool closed)
{
    if (guardRunning(QStringLiteral("编辑多边形蒙版"))) {
        // 画布上已经改了点，但工程里还是旧点：按工程恢复，别让两边对不上。
        scheduleRefreshViewer();
        return;
    }
    // 写回“正在查看的节点”而不是“选中的节点”：查看器可以单独切节点看
    // （viewNodeRequested），两者不一致时以前会把形状写进另一个 Polygon。
    const QString nodeId = m_viewerNodeId.isEmpty() ? m_selectedNodeId
                                                    : m_viewerNodeId;
    const NodeInstance *node = m_model.node(nodeId);
    if (!node || node->typeId != QStringLiteral("polygon")) return;
    m_polygonClosed = closed;
    QJsonArray values;
    for (const QPoint &point : points)
        values.append(QJsonArray{point.x(), point.y()});
    m_model.setParam(node->id, QStringLiteral("points"), values);
    emit graphEdited();
    showStatus(closed ? QStringLiteral("多边形已闭合；可切到“插入并修改”调整顶点。")
                      : QStringLiteral("多边形已更新：%1 个顶点。").arg(points.size()));
}


QString NodeWorkspace::trimapNodeIdFor(const NodeInstance &node) const
{
    if (node.typeId == QStringLiteral("refine"))
        return node.id;
    if (node.typeId != QStringLiteral("matte"))
        return QString();
    for (const Connection &conn : m_model.connections()) {
        if (conn.fromNode != node.id)
            continue;
        const NodeInstance *to = m_model.node(conn.toNode);
        if (to && to->typeId == QStringLiteral("refine"))
            return to->id;
    }
    return QString();
}

} // namespace mattebox::nodes
