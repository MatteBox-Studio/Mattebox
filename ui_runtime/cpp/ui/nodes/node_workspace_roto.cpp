// Roto 画笔节点在工作区的交互：笔触写入工程参数、单帧即时预览、
// 分段传播标记、精修/冻结工具动作。业务全走桥（rotoBrush*），这里
// 只做界面状态与参数同步。见 node_workspace_roto 相关声明。

#include "node_workspace.h"

#include "node_param_panel.h"
#include "../../runtime/mattebox_bridge_client.h"
#include "../../runtime/mattebox_error_log.h"
#include "../controls/task_schedule.h"
#include "../pages/mattebox_compare_viewer.h"
#include "../pages/mattebox_page_utils.h"
#include "../pages/mattebox_timeline_bar.h"
#include "../theme/mattebox_colors.h"
#include "../theme/theme.h"

#include <QDir>
#include <QJsonArray>
#include <QPainter>
#include <QPixmap>
#include <algorithm>

namespace mattebox::nodes {
namespace {

// 预览遮罩着色：把二值/软遮罩按亮度染成前景色叠在原片上，背景不盖。
QPixmap rotoTintPixmap(const QPixmap &source, const QImage &mask,
                       const QColor &color, int strength)
{
    if (mask.isNull() || mask.size().isEmpty())
        return QPixmap();
    QImage gray = mask.format() == QImage::Format_Grayscale8
                      ? mask
                      : mask.convertToFormat(QImage::Format_Grayscale8);
    QImage tinted(gray.size(), QImage::Format_ARGB32_Premultiplied);
    tinted.fill(Qt::transparent);
    const int maxAlpha = qBound(0, strength, 255);
    for (int y = 0; y < gray.height(); ++y) {
        const uchar *src = gray.constScanLine(y);
        auto *dst = reinterpret_cast<QRgb *>(tinted.scanLine(y));
        for (int x = 0; x < gray.width(); ++x) {
            const int alpha = src[x] * maxAlpha / 255;
            dst[x] = qPremultiply(
                qRgba(color.red(), color.green(), color.blue(), alpha));
        }
    }
    QPixmap base = source;
    if (base.isNull() || base.size() != gray.size()) {
        if (base.isNull()) {
            base = QPixmap(gray.size());
            base.fill(Qt::black);
        } else {
            base = base.scaled(gray.size(), Qt::IgnoreAspectRatio,
                               Qt::SmoothTransformation);
        }
    }
    QPainter painter(&base);
    painter.drawPixmap(0, 0, QPixmap::fromImage(tinted));
    return base;
}

bool strokeMatchesFrame(const QJsonArray &strokes, int frame, bool needFg,
                        bool *hasPrompt)
{
    bool prompt = false;
    bool fg = false;
    for (const QJsonValue &value : strokes) {
        const QJsonObject stroke = value.toObject();
        if (stroke.value(QStringLiteral("frame")).toInt(-999999) != frame)
            continue;
        const QString kind = stroke.value(QStringLiteral("kind")).toString();
        if (kind != QStringLiteral("fg") && kind != QStringLiteral("bg"))
            continue;
        prompt = true;
        if (kind == QStringLiteral("fg"))
            fg = true;
    }
    if (hasPrompt)
        *hasPrompt = prompt;
    return !needFg || fg;
}

// 轮廓视图：alpha=0.5 等值线描边叠原图（白晕+红线），边缘贴合
// 一眼可判；背景压暗：alpha 外压到 1/4 亮度，前景保持原样。
QPixmap rotoOverlayPixmap(const QPixmap &source, const QImage &mask,
                          int mode)
{
    if (source.isNull() || mask.isNull())
        return QPixmap();
    QImage base = source.toImage().convertToFormat(QImage::Format_RGB32);
    QImage gray = mask.format() == QImage::Format_Grayscale8
                      ? mask
                      : mask.convertToFormat(QImage::Format_Grayscale8);
    if (gray.size() != base.size())
        gray = gray.scaled(base.size(), Qt::IgnoreAspectRatio,
                           Qt::SmoothTransformation);
    const int w = base.width();
    const int h = base.height();
    if (mode == 2) {
        for (int y = 0; y < h; ++y) {
            auto *dst = reinterpret_cast<QRgb *>(base.scanLine(y));
            const uchar *a = gray.constScanLine(y);
            for (int x = 0; x < w; ++x) {
                const double f = 0.22 + 0.78 * (a[x] / 255.0);
                dst[x] = qRgb(int(qRed(dst[x]) * f),
                              int(qGreen(dst[x]) * f),
                              int(qBlue(dst[x]) * f));
            }
        }
        return QPixmap::fromImage(base);
    }
    QImage edge(w, h, QImage::Format_Grayscale8);
    edge.fill(0);
    for (int y = 0; y < h; ++y) {
        const uchar *row = gray.constScanLine(y);
        const uchar *up = gray.constScanLine(qMax(0, y - 1));
        const uchar *down = gray.constScanLine(qMin(h - 1, y + 1));
        uchar *out = edge.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const bool inside = row[x] >= 128;
            const bool cross =
                (x > 0 && (row[x - 1] >= 128) != inside)
                || (x + 1 < w && (row[x + 1] >= 128) != inside)
                || (up[x] >= 128) != inside
                || (down[x] >= 128) != inside;
            out[x] = cross ? 255 : 0;
        }
    }
    for (int y = 0; y < h; ++y) {
        auto *dst = reinterpret_cast<QRgb *>(base.scanLine(y));
        const uchar *e = edge.constScanLine(y);
        const uchar *up = edge.constScanLine(qMax(0, y - 1));
        const uchar *down = edge.constScanLine(qMin(h - 1, y + 1));
        for (int x = 0; x < w; ++x) {
            const bool halo = e[x] || up[x] || down[x]
                || (x > 0 && e[x - 1]) || (x + 1 < w && e[x + 1]);
            if (e[x])
                dst[x] = qRgb(255, 40, 90);
            else if (halo)
                dst[x] = qRgb(255, 255, 255);
        }
    }
    return QPixmap::fromImage(base);
}

bool isRotoPostKey(const QString &key)
{
    // 后处理类：冻结后可调、实时重套不重传播（对标 AE Freeze）。
    static const QStringList kPostKeys = {
        QStringLiteral("feather"), QStringLiteral("contrast"),
        QStringLiteral("shift_edge"), QStringLiteral("reduce_chatter"),
        QStringLiteral("despill"), QStringLiteral("despill_strength"),
        QStringLiteral("despill_radius"),
    };
    return kPostKeys.contains(key);
}

bool hasRefineStroke(const QJsonArray &strokes)
{
    for (const QJsonValue &value : strokes) {
        if (value.toObject().value(QStringLiteral("kind")).toString()
            == QStringLiteral("refine"))
            return true;
    }
    return false;
}

} // namespace

void NodeWorkspace::setupRoto()
{
    connect(m_viewer, &PageShared::CompareViewer::rotoStrokeFinished,
            this, &NodeWorkspace::onRotoStrokeFinished);
    connect(m_viewer, &PageShared::CompareViewer::rotoBrushRadiusChanged,
            this, &NodeWorkspace::onRotoBrushRadiusChanged);
    connect(m_paramPanel, &NodeParamPanel::rotoStrokeSelected,
            this, &NodeWorkspace::onRotoStrokeSelected);
    connect(m_paramPanel, &NodeParamPanel::rotoStrokeUndoRequested,
            this, &NodeWorkspace::onRotoStrokeUndoRequested);
    connect(m_runner, &NodeRunner::runningChanged, this,
            [this](bool running) {
                clearRotoPreview();
                if (running) {
                    m_viewer->setRotoActive(false);
                } else {
                    refreshViewer();
                }
            });
    connect(m_runner, &NodeRunner::nodeRunFinished, this,
            [this](const QString &nodeId, bool) {
                clearRotoPreview();
                if (nodeId == m_selectedNodeId)
                    refreshViewer();
            });
    connect(m_bridge, &MatteboxBridgeClient::bridgeEvent, this,
            [this](const QString &name, const QJsonObject &data) {
                if (name != QStringLiteral("previewPhase")
                    || m_rotoPreviewNodeId.isEmpty())
                    return;
                if (data.value(QStringLiteral("node_id")).toString()
                        != m_rotoPreviewNodeId
                    || data.value(QStringLiteral("frame")).toInt(-1)
                        != m_rotoPreviewFrame)
                    return;
                showStatus(
                    data.value(QStringLiteral("phase")).toString()
                            == QStringLiteral("loading")
                        ? QStringLiteral("正在加载分割模型…")
                        : QStringLiteral("正在计算第 %1 帧分割预览…")
                              .arg(m_rotoPreviewFrame + m_timeline->origin()));
            });
    connect(m_bridge, &MatteboxBridgeClient::requestFinished, this,
            [this](int id, bool ok, const QJsonObject &payload) {
                if (id == m_rotoPreviewRequestId)
                    onRotoPreviewFinished(id, ok, payload);
                if (id == m_rotoPostRequestId) {
                    m_rotoPostRequestId = -1;
                    const NodeInstance *postNode =
                        m_model.node(m_selectedNodeId);
                    if (!ok) {
                        showStatus(
                            QStringLiteral("后处理套用失败：%1")
                                .arg(PageShared::bridgeErrorText(payload)),
                            true);
                    } else if (payload.value(QStringLiteral("applied"))
                                   .toBool()) {
                        if (postNode
                            && postNode->typeId
                                   == QStringLiteral("rotoBrush")) {
                            QJsonObject merged = postNode->outputs;
                            const QJsonObject returned =
                                payload.value(QStringLiteral("outputs"))
                                    .toObject();
                            for (auto it = returned.begin();
                                 it != returned.end(); ++it)
                                merged.insert(it.key(), it.value());
                            m_model.setNodeOutputs(postNode->id, merged);
                            m_model.setNodeState(postNode->id,
                                                 NodeState::Done);
                        }
                        m_pixmapCache.clear();
                        refreshViewer();
                        emit graphEdited();
                        showStatus(
                            QStringLiteral(
                                "后处理已实时套用（%1 毫秒，未重传播）："
                                "播放/导出读到的就是新效果。")
                                .arg(payload
                                         .value(QStringLiteral("ms"))
                                         .toDouble(),
                                     0, 'f', 0));
                    } else if (!payload.value(QStringLiteral("unchanged"))
                                    .toBool()) {
                        showStatus(payload
                                       .value(QStringLiteral("message"))
                                       .toString(),
                                   false);
                    }
                    if (m_rotoPostPending) {
                        m_rotoPostPending = false;
                        scheduleRotoApplyPost();
                    }
                    return;
                }
                if (!m_rotoUnfreezeRequests.contains(id))
                    return;
                const auto request = m_rotoUnfreezeRequests.take(id);
                const QString nodeId = request.first;
                m_rotoUnfreezePending.remove(nodeId);
                const NodeInstance *node = m_model.node(nodeId);
                if (!node)
                    return;
                if (!ok) {
                    showStatus(QStringLiteral("冻结缓存失效失败：%1")
                                   .arg(PageShared::bridgeErrorText(payload)),
                               true);
                    return;
                }
                // 以旧 outputs 为底、桥回包覆盖：桥只回部分字段时
                // 不能把 fg/alpha 文件列表和 frame_count 丢掉。
                QJsonObject merged = node->outputs;
                const QJsonObject returned =
                    payload.value(QStringLiteral("outputs")).toObject();
                for (auto it = returned.begin(); it != returned.end(); ++it)
                    merged.insert(it.key(), it.value());
                merged[QStringLiteral("frozen")] = false;
                m_model.setNodeOutputs(nodeId, merged);
                if (nodeId == m_selectedNodeId)
                    m_paramPanel->refresh();
                refreshViewer();
                refreshTimeline();
                emit graphEdited();
                showStatus(request.second.isEmpty()
                               ? QStringLiteral("笔触/参数改过：磁盘冻结缓存已失效，"
                                                "重跑并重新冻结后生效。")
                               : request.second,
                           false);
            });
}

void NodeWorkspace::onRotoStrokeFinished(int frame, const QString &kind,
                                         int radius,
                                         const QJsonArray &points)
{
    if (guardRunning(QStringLiteral("画 Roto 笔触")))
        return;
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("rotoBrush")
        || m_viewerNodeId != node->id || points.isEmpty())
        return;
    QJsonArray strokes = node->params.value(QStringLiteral("strokes")).toArray();
    QSet<QString> used;
    int nextId = 1;
    int firstPointerFrame = -1;
    bool baseHasStroke = false;
    const int oldBase = node->params.value(QStringLiteral("base_frame")).toInt(-1);
    for (const QJsonValue &value : strokes) {
        const QJsonObject stroke = value.toObject();
        const QString id = stroke.value(QStringLiteral("id")).toString();
        if (!id.isEmpty()) {
            used.insert(id);
            if (id.startsWith(QLatin1Char('s'))) {
                bool ok = false;
                const int number = id.mid(1).toInt(&ok);
                if (ok)
                    nextId = qMax(nextId, number + 1);
            }
        }
        const QString strokeKind = stroke.value(QStringLiteral("kind")).toString();
        if (strokeKind == QStringLiteral("fg")
            || strokeKind == QStringLiteral("bg")) {
            const int strokeFrame = stroke.value(QStringLiteral("frame")).toInt(-1);
            if (firstPointerFrame < 0)
                firstPointerFrame = strokeFrame;
            if (strokeFrame == oldBase)
                baseHasStroke = true;
        }
    }
    const bool pointerStroke = kind == QStringLiteral("fg")
        || kind == QStringLiteral("bg");
    if (pointerStroke) {
        if (firstPointerFrame < 0)
            firstPointerFrame = frame;
        if (frame == oldBase)
            baseHasStroke = true;
    }
    QString strokeId;
    do {
        strokeId = QStringLiteral("s%1").arg(nextId++);
    } while (used.contains(strokeId));
    const QJsonObject stroke{
        {QStringLiteral("id"), strokeId},
        {QStringLiteral("frame"), frame},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("radius"), qBound(1, radius, 500)},
        {QStringLiteral("points"), points},
    };
    strokes.append(stroke);
    int newBase = oldBase;
    if (pointerStroke && (oldBase < 0 || !baseHasStroke) && firstPointerFrame >= 0)
        newBase = firstPointerFrame;
    m_model.beginUndoGroup();
    m_model.setParam(node->id, QStringLiteral("strokes"), strokes);
    if (newBase != oldBase)
        m_model.setParam(node->id, QStringLiteral("base_frame"), newBase);
    m_model.endUndoGroup();
    m_rotoSelectedStroke = strokeId;
    m_paramPanel->setRotoSelectedStroke(strokeId);
    // 精修/擦除笔不改变单帧分割预览，别把已有轮廓清掉。
    if (kind != QStringLiteral("refine")
        && kind != QStringLiteral("refine_erase"))
        clearRotoPreview();
    invalidateRotoFrozen(node->id);
    emit graphEdited();
    m_paramPanel->refresh();
    refreshViewer();
    const QString kindText = kind == QStringLiteral("fg") ? QStringLiteral("前景")
        : kind == QStringLiteral("bg") ? QStringLiteral("背景")
        : kind == QStringLiteral("refine_erase")
            ? QStringLiteral("精修擦除")
            : QStringLiteral("精修");
    if (kind == QStringLiteral("refine")
        || kind == QStringLiteral("refine_erase")) {
        scheduleRotoPreview(0, true);
        showStatus(QStringLiteral("第 %1 帧已加%2笔（半径 %3）："
                                  "正在计算单帧精修预览（软 alpha）…"
                                  "Ctrl+Z 可撤销。")
                       .arg(m_timeline->frame())
                       .arg(kindText)
                       .arg(qBound(1, radius, 500)));
    } else {
        scheduleRotoPreview(0);
        showStatus(QStringLiteral("第 %1 帧已画%2笔（半径 %3）：正在计算分割预览…")
                       .arg(m_timeline->frame())
                       .arg(kindText)
                       .arg(qBound(1, radius, 500)));
    }
}

void NodeWorkspace::onRotoBrushRadiusChanged(int radius)
{
    if (guardRunning(QStringLiteral("调笔刷大小")))
        return;
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("rotoBrush"))
        return;
    const int value = qBound(1, radius, 200);
    if (m_model.setParam(node->id, QStringLiteral("brush_radius"), value))
        emit graphEdited();
    showStatus(QStringLiteral("笔刷半径：%1 像素（Ctrl+上下拖动或 [ ] 调整）")
                   .arg(value));
}

void NodeWorkspace::onRotoStrokeSelected(const QString &nodeId,
                                         const QString &strokeId)
{
    const NodeInstance *node = m_model.node(nodeId);
    if (!node || node->typeId != QStringLiteral("rotoBrush"))
        return;
    m_rotoSelectedStroke = strokeId;
    int frame = -1;
    int index = 0;
    for (const QJsonValue &value :
         node->params.value(QStringLiteral("strokes")).toArray()) {
        const QJsonObject stroke = value.toObject();
        if (stroke.value(QStringLiteral("id")).toString() == strokeId) {
            frame = stroke.value(QStringLiteral("frame")).toInt(-1);
            break;
        }
        ++index;
    }
    if (m_selectedNodeId != nodeId)
        selectNode(nodeId);
    if (m_viewerNodeId != nodeId)
        viewNode(nodeId);
    if (frame >= 0) {
        const int globalFrame = frame + m_timeline->origin();
        if (m_timeline->frame() != globalFrame) {
            m_timeline->stopPlayback();
            m_timeline->setFrame(globalFrame);
            onFrameChanged(m_timeline->frame());
        }
    }
    refreshViewer();
    m_viewer->setRotoSelectedStroke(strokeId);
    showStatus(QStringLiteral("已选中第 %1 笔（第 %2 帧）；按参数栏删除键可删。")
                   .arg(index + 1)
                   .arg(frame >= 0 ? frame + m_timeline->origin() : 0));
}

void NodeWorkspace::onRotoStrokeUndoRequested(const QString &nodeId)
{
    if (guardRunning(QStringLiteral("撤销")))
        return;
    if (!m_model.undo()) {
        showStatus(QStringLiteral("没有可撤销的操作了。"), false);
        return;
    }
    clearRotoPreview();
    m_viewer->clearPointSelection();
    if (m_model.node(nodeId))
        selectNode(nodeId);
    invalidateRotoFrozen(nodeId);
    m_paramPanel->refresh();
    emit graphEdited();
    refreshViewer();
    const NodeInstance *node = m_model.node(nodeId);
    if (node && node->typeId == QStringLiteral("rotoBrush")) {
        const int frame = m_timeline->localFrame();
        const QJsonArray strokes =
            node->params.value(QStringLiteral("strokes")).toArray();
        if (hasRefineStroke(strokes))
            scheduleRotoPreview(0, true);
        else if (strokeMatchesFrame(strokes, frame, false, nullptr))
            scheduleRotoPreview(0);
    }
    showStatus(QStringLiteral("已撤销上一步编辑（笔触/参数已还原）。"));
}

bool NodeWorkspace::handleRotoParamEdited(const QString &nodeId,
                                          const QString &key)
{
    const NodeInstance *node = m_model.node(nodeId);
    if (!node || node->typeId != QStringLiteral("rotoBrush"))
        return false;
    if (key == QStringLiteral("brush_radius")) {
        const int radius = qBound(
            1, node->params.value(QStringLiteral("brush_radius")).toInt(24), 200);
        if (m_viewer->brushRadius() != radius)
            m_viewer->setBrushRadius(radius);
        showStatus(QStringLiteral("笔刷半径：%1 像素").arg(radius));
        return true;
    }
    if (key == QStringLiteral("strokes")) {
        // 删笔后基准帧可能已无前景/背景笔：移到剩余第一笔，
        // 删空则回到 -1，避免时间轴标记与实际传播基准不一致。
        const QJsonArray strokes =
            node->params.value(QStringLiteral("strokes")).toArray();
        const int base =
            node->params.value(QStringLiteral("base_frame")).toInt(-1);
        int firstPointerFrame = -1;
        bool baseHasStroke = false;
        for (const QJsonValue &value : strokes) {
            const QJsonObject stroke = value.toObject();
            const QString kind = stroke.value(QStringLiteral("kind")).toString();
            if (kind != QStringLiteral("fg") && kind != QStringLiteral("bg"))
                continue;
            const int frame = stroke.value(QStringLiteral("frame")).toInt(-1);
            if (firstPointerFrame < 0)
                firstPointerFrame = frame;
            if (frame == base)
                baseHasStroke = true;
        }
        const int newBase = baseHasStroke ? base : firstPointerFrame;
        if (newBase != base)
            m_model.setParam(nodeId, QStringLiteral("base_frame"), newBase);
    }
    if (isRotoPostKey(key)) {
        // 冻结解耦：后处理改动不失效冻结、不重传播，防抖后从
        // 基础 alpha 实时重套（播放/导出随之更新）。
        scheduleRotoApplyPost();
        return true;
    }
    invalidateRotoFrozen(nodeId);
    static const QStringList kPreviewKeys = {
        QStringLiteral("strokes"), QStringLiteral("base_frame"),
        QStringLiteral("model"), QStringLiteral("threshold"),
        QStringLiteral("fill_hole"), QStringLiteral("precision"),
    };
    static const QStringList kRefinePreviewKeys = {
        QStringLiteral("refine_enable"), QStringLiteral("refine_model"),
        QStringLiteral("trimap_erode"), QStringLiteral("trimap_dilate"),
        QStringLiteral("refine_band"),
    };
    if (kPreviewKeys.contains(key) || kRefinePreviewKeys.contains(key)) {
        clearRotoPreview();
        if (nodeId == m_selectedNodeId && m_viewerNodeId == nodeId)
            scheduleRotoPreview(
                80, kRefinePreviewKeys.contains(key)
                        || hasRefineStroke(node->params
                                               .value(QStringLiteral("strokes"))
                                               .toArray()));
    }
    return true;
}

void NodeWorkspace::handleRotoToolAction(const QString &id)
{
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("rotoBrush"))
        return;
    if (id == QStringLiteral("roto-clear")) {
        if (guardRunning(QStringLiteral("清除 Roto 笔触")))
            return;
        const int count =
            node->params.value(QStringLiteral("strokes")).toArray().size();
        if (count == 0) {
            showStatus(QStringLiteral("还没有笔触可清。"), false);
            return;
        }
        m_model.beginUndoGroup();
        m_model.setParam(node->id, QStringLiteral("strokes"), QJsonArray());
        m_model.setParam(node->id, QStringLiteral("base_frame"), -1);
        m_model.endUndoGroup();
        m_rotoSelectedStroke.clear();
        m_paramPanel->setRotoSelectedStroke(QString());
        clearRotoPreview();
        invalidateRotoFrozen(node->id);
        m_paramPanel->refresh();
        emit graphEdited();
        refreshViewer();
        showStatus(QStringLiteral("已清除全部 %1 笔笔触（Ctrl+Z 可撤销）。")
                       .arg(count));
        return;
    }
    if (id == QStringLiteral("roto-freeze")) {
        if (guardRunning(QStringLiteral("冻结 Roto 画面")))
            return;
        if (node->state != NodeState::Done
            || node->outputs.value(QStringLiteral("frame_count")).toInt() <= 0) {
            showStatus(QStringLiteral("还没有可冻结的完整结果：参数/笔触改过的话，"
                                      "先点节点上的开始重跑传播，再点冻结。"),
                       true);
            return;
        }
        if (node->outputs.value(QStringLiteral("frozen")).toBool()) {
            showStatus(QStringLiteral(
                           "整段已经冻结（只锁基础 alpha）：Feather/对比/"
                           "边缘偏移/减抖/去溢色可直接调、实时生效不重传播；"
                           "改笔触或分割参数才会失效。"),
                       false);
            return;
        }
        m_runner->runNodeWithMethod(node->id, QStringLiteral("rotoBrushFreeze"));
        return;
    }
    if (id == QStringLiteral("roto-strokes")) {
        toggleRotoStrokesVisible();
        return;
    }
    if (id == QStringLiteral("roto-contour")
        || id == QStringLiteral("roto-dim")) {
        const int mode = id == QStringLiteral("roto-contour") ? 1 : 2;
        m_rotoOverlayMode = m_rotoOverlayMode == mode ? 0 : mode;
        refreshViewer();
        showStatus(m_rotoOverlayMode == 1
                       ? QStringLiteral("轮廓视图：红线是 alpha=0.5 "
                                        "等值线，贴不贴边缘一眼可判；"
                                        "再点一次关闭。")
                   : m_rotoOverlayMode == 2
                       ? QStringLiteral("背景压暗视图：前景保持原样、"
                                        "背景压暗，检查边缘漏选/误选；"
                                        "再点一次关闭。")
                       : QStringLiteral("已关闭轮廓/压暗视图。"));
        return;
    }
    if (id == QStringLiteral("roto-unfreeze")) {
        if (guardRunning(QStringLiteral("解冻 Roto 画面")))
            return;
        if (!node->outputs.value(QStringLiteral("frozen")).toBool()) {
            showStatus(QStringLiteral("当前没有冻结缓存，不用解冻。"), false);
            return;
        }
        invalidateRotoFrozen(
            node->id,
            QStringLiteral("已解冻：磁盘冻结缓存已清除，播放/导出改读节点自己的输出帧。"));
        return;
    }
}

void NodeWorkspace::toggleRotoStrokesVisible()
{
    m_rotoStrokesVisible = !m_rotoStrokesVisible;
    refreshViewer();
    showStatus(m_rotoStrokesVisible
                   ? QStringLiteral("笔触已显示（H 隐藏）。")
                   : QStringLiteral("笔触已隐藏：检查轮廓不遮画面"
                                    "（H 显示，画新笔仍可见）。"));
}

void NodeWorkspace::scheduleRotoApplyPost()
{
    if (!m_rotoPostTimer) {
        m_rotoPostTimer =
            new UiSchedule(this, [this] { requestRotoApplyPost(); });
    }
    m_rotoPostTimer->start(400);
}

void NodeWorkspace::requestRotoApplyPost()
{
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("rotoBrush"))
        return;
    if (m_runner->isRunning() || m_bridge->isTaskRunning())
        return;
    if (m_rotoPostRequestId >= 0) {
        m_rotoPostPending = true;
        return;
    }
    QJsonObject params = node->params;
    params.remove(QStringLiteral("preview_on_click"));
    params.remove(QStringLiteral("preset"));
    params.insert(QStringLiteral("node_id"), node->id);
    params.insert(QStringLiteral("out_dir"),
                  m_runner->nodeOutDir(node->id));
    params.insert(QStringLiteral("window"),
                  MatteBoxErrorLog::windowName(node->typeId));
    const int count =
        node->outputs.value(QStringLiteral("frame_count")).toInt();
    params.insert(QStringLiteral("start_frame"), 0);
    params.insert(QStringLiteral("end_frame"), count > 0 ? count - 1 : -1);
    if (node->outputs.contains(QStringLiteral("tracking")))
        params.insert(QStringLiteral("tracking"),
                      node->outputs.value(QStringLiteral("tracking")));
    const int id = m_bridge->sendQueryRequest(
        QStringLiteral("rotoBrushApplyPost"), params, 180000);
    if (id < 0) {
        showStatus(QStringLiteral("后处理套用请求没发出去："
                                  "请检查后台连接。"),
                   true);
        return;
    }
    m_rotoPostRequestId = id;
}

void NodeWorkspace::invalidateRotoFrozen(const QString &nodeId,
                                         const QString &message)
{
    const NodeInstance *node = m_model.node(nodeId);
    if (!node || node->typeId != QStringLiteral("rotoBrush"))
        return;
    const QString outDir = m_runner->nodeOutDir(nodeId);
    const bool frozenFlag = node->outputs.value(QStringLiteral("frozen")).toBool();
    if (!frozenFlag && !QDir(outDir).exists(QStringLiteral("frozen"))) {
        if (!message.isEmpty())
            showStatus(message, false);
        return;
    }
    if (m_rotoUnfreezePending.contains(nodeId))
        return;
    const QJsonObject params{
        {QStringLiteral("out_dir"), outDir},
        {QStringLiteral("node_id"), nodeId},
        {QStringLiteral("window"), MatteBoxErrorLog::windowName(QStringLiteral("rotoBrush"))},
    };
    const int id = m_bridge->sendQueryRequest(
        QStringLiteral("rotoBrushUnfreeze"), params, 30000);
    if (id < 0) {
        if (!message.isEmpty())
            showStatus(QStringLiteral("解冻请求没发出去：请检查后台连接。"), true);
        return;
    }
    m_rotoUnfreezePending.insert(nodeId);
    m_rotoUnfreezeRequests.insert(id, qMakePair(nodeId, message));
}

void NodeWorkspace::scheduleRotoPreview(int delayMs, bool refinePreview)
{
    m_rotoRefinePreviewWanted = refinePreview;
    if (!m_rotoPreviewTimer) {
        m_rotoPreviewTimer =
            new UiSchedule(this, [this] { requestRotoPreview(); });
    }
    m_rotoPreviewTimer->start(qMax(0, delayMs));
}

QJsonObject NodeWorkspace::rotoRequestParams(const NodeInstance &node,
                                             int frame, QString *problem)
{
    problem->clear();
    QJsonObject params = node.params;
    params.remove(QStringLiteral("preview_on_click"));
    params.remove(QStringLiteral("preset"));
    params.insert(QStringLiteral("frame_idx"), frame);
    params.insert(QStringLiteral("node_id"), node.id);
    params.insert(QStringLiteral("out_dir"), m_runner->nodeOutDir(node.id));
    params.insert(QStringLiteral("window"),
                  MatteBoxErrorLog::windowName(node.typeId));
    const auto source = videoSource(node);
    if (!source.isEmpty()) {
        params.insert(QStringLiteral("video_source"), source);
        params.remove(QStringLiteral("frame_dir"));
    } else {
        QString frameDir;
        QImage frameImage;
        if (!m_runner->inputFrameInfo(node, frame, &frameDir, &frameImage,
                                      problem))
            return QJsonObject();
        params.insert(QStringLiteral("frame_dir"), frameDir);
        if (!frameImage.isNull()) {
            params.insert(QStringLiteral("video_width"), frameImage.width());
            params.insert(QStringLiteral("video_height"), frameImage.height());
        }
    }
    return params;
}

void NodeWorkspace::requestRotoPreview()
{
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("rotoBrush")
        || m_viewerNodeId != node->id)
        return;
    if (m_runner->isRunning() || m_bridge->isTaskRunning())
        return;
    if (m_rotoPreviewRequestId >= 0) {
        // 在飞预览不阻塞画下一笔：记 pending，回包后只补发最新一份，
        // 代次号作废过期结果。
        m_rotoPreviewPending = true;
        return;
    }
    const int frame = m_timeline->localFrame();
    if (frame < 0 || frame >= m_timeline->totalFrames())
        return;
    const QJsonArray strokes =
        node->params.value(QStringLiteral("strokes")).toArray();
    bool hasPrompt = false;
    const bool hasFg = strokeMatchesFrame(strokes, frame, true, &hasPrompt);
    const bool refineWanted = m_rotoRefinePreviewWanted
        && hasRefineStroke(strokes);
    if (!refineWanted && !hasPrompt) {
        clearRotoPreview();
        refreshViewer();
        return;
    }
    QString problem;
    QJsonObject params = rotoRequestParams(*node, frame, &problem);
    if (!problem.isEmpty()) {
        showStatus(problem, true);
        return;
    }
    // 已有结果 alpha 可作 bg-only 修正/精修预览的种子与基础。
    const int offset =
        node->outputs.value(QStringLiteral("origin")).toInt()
        - m_timeline->origin();
    const int outIndex = frame - offset;
    const QJsonArray alphaFiles = node->outputs
                                      .value(QStringLiteral("alpha"))
                                      .toObject()
                                      .value(QStringLiteral("files"))
                                      .toArray();
    QString resultAlpha;
    if (outIndex >= 0 && outIndex < alphaFiles.size())
        resultAlpha = alphaFiles.at(outIndex).toString();
    if (!resultAlpha.isEmpty())
        params.insert(QStringLiteral("seed_mask_path"), resultAlpha);
    if (refineWanted && m_rotoPreviewNodeId == node->id
        && m_rotoPreviewFrame == frame && !m_rotoPreviewIsRefine
        && !m_rotoPreviewMaskFile.isEmpty())
        params.insert(QStringLiteral("base_mask_path"),
                      m_rotoPreviewMaskFile);
    else if (refineWanted && !resultAlpha.isEmpty())
        params.insert(QStringLiteral("base_mask_path"), resultAlpha);
    if (m_rotoLastCoverageFrame == frame && m_rotoLastCoverage >= 0.0)
        params.insert(QStringLiteral("prev_coverage"), m_rotoLastCoverage);
    const QString keepMaskFile = m_rotoPreviewMaskFile;
    const QImage keepMask = m_rotoPreviewMask;
    clearRotoPreview();
    if (refineWanted && !keepMask.isNull()) {
        // 精修预览算着的时候先保留上一张分割轮廓，不闪空。
        m_rotoPreviewMask = keepMask;
        m_rotoPreviewMaskFile = keepMaskFile;
    }
    m_rotoPreviewNodeId = node->id;
    m_rotoPreviewFrame = frame;
    m_rotoPreviewIsRefine = refineWanted;
    m_rotoPreviewClock.start();
    const int id = m_bridge->sendQueryRequest(
        refineWanted ? QStringLiteral("rotoBrushRefinePreview")
                     : QStringLiteral("rotoBrushPreview"),
        params, 300000);
    if (id < 0) {
        clearRotoPreview();
        showStatus(QStringLiteral("预览未发出，请检查后台连接。"), true);
        return;
    }
    m_rotoPreviewRequestId = id;
    m_rotoPreviewRequestGeneration = m_rotoPreviewGeneration;
    showStatus(refineWanted
                   ? QStringLiteral("正在计算第 %1 帧精修预览（软 alpha）…")
                         .arg(m_timeline->frame())
                   : hasFg
                         ? QStringLiteral("正在计算第 %1 帧分割预览…")
                               .arg(m_timeline->frame())
                         : QStringLiteral("正在以已有传播结果为种子，"
                                          "计算第 %1 帧背景笔修正预览…")
                               .arg(m_timeline->frame()));
}

void NodeWorkspace::onRotoPreviewFinished(int id, bool ok,
                                          const QJsonObject &payload)
{
    if (id != m_rotoPreviewRequestId)
        return;
    m_rotoPreviewRequestId = -1;
    if (m_rotoPreviewPending) {
        m_rotoPreviewPending = false;
        scheduleRotoPreview(0);
        return;
    }
    if (m_rotoPreviewRequestGeneration != m_rotoPreviewGeneration)
        return;
    const QString nodeId = m_rotoPreviewNodeId;
    const int requestFrame = m_rotoPreviewFrame;
    if (nodeId.isEmpty())
        return;
    if (!ok) {
        const QString message = payload.value(QStringLiteral("message")).toString();
        clearRotoPreview();
        refreshViewer();
        showStatus(
            message.isEmpty()
                ? QStringLiteral("当前帧预览失败了，看节点右下角的红色状态和错误日志。")
                : QStringLiteral("当前帧预览失败：%1").arg(message),
            true);
        return;
    }
    const QString maskFile = payload.value(QStringLiteral("mask")).toString();
    const QImage mask(maskFile);
    const NodeInstance *node = m_model.node(nodeId);
    const int frame = m_timeline->localFrame();
    if (!node || node->typeId != QStringLiteral("rotoBrush")
        || m_selectedNodeId != nodeId || m_viewerNodeId != nodeId
        || frame != requestFrame) {
        clearRotoPreview();
        return;
    }
    if (mask.isNull()) {
        clearRotoPreview();
        showStatus(QStringLiteral("当前帧预览没出图：%1 读不出来。").arg(maskFile),
                   true);
        return;
    }
    m_rotoPreviewMask = mask;
    m_rotoPreviewMaskFile = maskFile;
    m_rotoPreviewIsRefine =
        payload.value(QStringLiteral("refine_preview")).toBool();
    const QString fgFile = payload.value(QStringLiteral("fg")).toString();
    m_rotoPreviewFg = fgFile.isEmpty() ? QImage() : QImage(fgFile);
    refreshViewer();
    const double coverageRaw =
        payload.value(QStringLiteral("coverage")).toDouble(0.0);
    m_rotoLastCoverage = coverageRaw;
    m_rotoLastCoverageFrame = requestFrame;
    const double coverage = coverageRaw * 100.0;
    const QString warning =
        payload.value(QStringLiteral("warning")).toString();
    if (m_rotoPreviewIsRefine) {
        showStatus(
            QStringLiteral("第 %1 帧精修预览：占比 %2% · 软像素 %3 · "
                           "%4 毫秒 · 精修缓存%5。切 Alpha/前景视图看"
                           "发丝软边，可继续补精修笔。%6")
                .arg(m_timeline->frame())
                .arg(coverage, 0, 'f', 1)
                .arg(payload.value(QStringLiteral("soft_pixels")).toInt())
                .arg(m_rotoPreviewClock.elapsed())
                .arg(payload.value(QStringLiteral("cache_hit")).toBool()
                         ? QStringLiteral("命中（整段跑时这一帧直接复用）")
                         : QStringLiteral("已写入（整段跑时这一帧直接复用）"))
                .arg(warning.isEmpty() ? QString()
                                       : QStringLiteral(" ") + warning),
            !warning.isEmpty());
        return;
    }
    showStatus(QStringLiteral("第 %1 帧%2预览：占比 %3% · %4 毫秒 · 特征缓存%5。"
                              "可继续补笔（Alt=背景），或点节点开始传播整段。%6")
                   .arg(m_timeline->frame())
                   .arg(payload.value(QStringLiteral("bg_only")).toBool()
                            ? QStringLiteral("背景笔修正")
                            : QStringLiteral("分割"))
                   .arg(coverage, 0, 'f', 1)
                   .arg(m_rotoPreviewClock.elapsed())
                   .arg(payload.value(QStringLiteral("cache_hit")).toBool()
                            ? QStringLiteral("命中（只解码，不重新编码）")
                            : QStringLiteral("首次编码"))
                   .arg(warning.isEmpty() ? QString()
                                          : QStringLiteral(" ") + warning),
               !warning.isEmpty());
}

void NodeWorkspace::clearRotoPreview()
{
    if (m_rotoPreviewTimer)
        m_rotoPreviewTimer->stop();
    m_rotoPreviewPending = false;
    // 不忘记在飞请求：清掉 ID 会让下一次预览误以为没请求在跑，
    // 并发发出多份过期预览把桥队列堵住。代次号负责作废旧回包，
    // 在飞请求回来后由 pending 机制只补发最新一份。
    ++m_rotoPreviewGeneration;
    m_rotoPreviewNodeId.clear();
    m_rotoPreviewFrame = -1;
    m_rotoPreviewMask = QImage();
    m_rotoPreviewFg = QImage();
    m_rotoPreviewMaskFile.clear();
    m_rotoPreviewIsRefine = false;
}

void NodeWorkspace::syncRotoViewerState(const NodeInstance &node, int frame)
{
    const bool roto = node.typeId == QStringLiteral("rotoBrush");
    const bool valid = frame >= 0 && frame < m_timeline->totalFrames();
    if (!roto || !valid) {
        m_viewer->setRotoActive(false);
        return;
    }
    m_viewer->setRotoActive(true);
    const QJsonArray strokes =
        node.params.value(QStringLiteral("strokes")).toArray();
    if (!m_rotoSelectedStroke.isEmpty()) {
        bool found = false;
        for (const QJsonValue &value : strokes) {
            if (value.toObject().value(QStringLiteral("id")).toString()
                == m_rotoSelectedStroke) {
                found = true;
                break;
            }
        }
        if (!found)
            m_rotoSelectedStroke.clear();
    }
    const int radius = qBound(
        1, node.params.value(QStringLiteral("brush_radius")).toInt(24), 200);
    if (m_viewer->brushRadius() != radius)
        m_viewer->setBrushRadius(radius);
    m_viewer->setRotoState(strokes, frame, m_rotoSelectedStroke);
    // 预览/结果已出图时笔触自动变淡细线，选中笔保持高亮。
    const bool previewHere = m_rotoPreviewNodeId == node.id
        && m_rotoPreviewFrame == frame && !m_rotoPreviewMask.isNull();
    const int outIndex = frame
        - (node.outputs.value(QStringLiteral("origin")).toInt()
           - m_timeline->origin());
    const bool resultHere = outIndex >= 0
        && outIndex < node.outputs.value(QStringLiteral("alpha"))
                          .toObject()
                          .value(QStringLiteral("files"))
                          .toArray()
                          .size();
    m_viewer->setRotoDisplay(m_rotoStrokesVisible,
                             previewHere || resultHere);
}

void NodeWorkspace::applyRotoImages(const NodeInstance &node, int frame,
                                    int view, const QPixmap &aPix,
                                    QPixmap *bPix, QString *bLabel)
{
    if (node.typeId != QStringLiteral("rotoBrush"))
        return;
    const bool previewHere = m_rotoPreviewNodeId == node.id
        && m_rotoPreviewFrame == frame && !m_rotoPreviewMask.isNull();
    if (m_rotoOverlayMode != 0 && !aPix.isNull()) {
        QImage alpha;
        if (previewHere) {
            alpha = m_rotoPreviewMask;
        } else {
            const int idx = frame
                - (node.outputs.value(QStringLiteral("origin")).toInt()
                   - m_timeline->origin());
            const QJsonArray files = node.outputs
                                         .value(QStringLiteral("alpha"))
                                         .toObject()
                                         .value(QStringLiteral("files"))
                                         .toArray();
            if (idx >= 0 && idx < files.size())
                alpha = QImage(files.at(idx).toString());
        }
        if (!alpha.isNull()) {
            *bPix = rotoOverlayPixmap(aPix, alpha, m_rotoOverlayMode);
            *bLabel = m_rotoOverlayMode == 1
                ? QStringLiteral("轮廓视图")
                : QStringLiteral("背景压暗");
            return;
        }
    }
    if (previewHere) {
        const QImage gray =
            m_rotoPreviewMask.format() == QImage::Format_Grayscale8
                ? m_rotoPreviewMask
                : m_rotoPreviewMask.convertToFormat(QImage::Format_Grayscale8);
        if (view == 2) {
            *bPix = QPixmap::fromImage(gray);
            *bLabel = m_rotoPreviewIsRefine
                ? QStringLiteral("精修 Alpha 预览")
                : QStringLiteral("Alpha 预览");
        } else if (view == 1 && !m_rotoPreviewFg.isNull()) {
            *bPix = QPixmap::fromImage(m_rotoPreviewFg);
            *bLabel = QStringLiteral("精修前景预览");
        } else if (view == 1 && !aPix.isNull()) {
            QImage foreground =
                aPix.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            QImage scaled = gray;
            if (scaled.size() != foreground.size())
                scaled = scaled.scaled(foreground.size(), Qt::IgnoreAspectRatio,
                                       Qt::SmoothTransformation);
            foreground.setAlphaChannel(scaled);
            *bPix = QPixmap::fromImage(foreground);
            *bLabel = QStringLiteral("前景预览");
        } else {
            *bPix = rotoTintPixmap(aPix, gray, Theme::foregroundPoint(), 120);
            *bLabel = m_rotoPreviewIsRefine
                ? QStringLiteral("精修预览")
                : QStringLiteral("分割预览");
        }
        return;
    }
    const int offset =
        node.outputs.value(QStringLiteral("origin")).toInt() - m_timeline->origin();
    const int outIndex = frame - offset;
    if (outIndex < 0)
        return;
    const QString route =
        view == 2 ? QStringLiteral("alpha") : QStringLiteral("fg");
    const QJsonArray files = node.outputs.value(route).toObject()
                                 .value(QStringLiteral("files")).toArray();
    if (outIndex >= files.size())
        return;
    QPixmap loaded(files.at(outIndex).toString());
    if (loaded.isNull())
        return;
    *bPix = loaded;
    *bLabel = view == 2 ? QStringLiteral("Alpha") : QStringLiteral("前景");
}

void NodeWorkspace::updateRotoTracking(const NodeInstance &node)
{
    QList<int> anchors;
    int firstDrawn = -1;
    const int baseParam = node.params.value(QStringLiteral("base_frame")).toInt(-1);
    for (const QJsonValue &value :
         node.params.value(QStringLiteral("strokes")).toArray()) {
        const QJsonObject stroke = value.toObject();
        const QString kind = stroke.value(QStringLiteral("kind")).toString();
        if (kind != QStringLiteral("fg") && kind != QStringLiteral("bg"))
            continue;
        const int frame = stroke.value(QStringLiteral("frame")).toInt(-1);
        if (frame < 0)
            continue;
        if (firstDrawn < 0)
            firstDrawn = frame;
        if (!anchors.contains(frame))
            anchors.append(frame);
    }
    std::sort(anchors.begin(), anchors.end());
    const int reference = anchors.contains(baseParam) ? baseParam : firstDrawn;
    QList<int> tracked, lost;
    QList<QPair<int, int>> segments;
    const QJsonObject track = node.outputs.value(QStringLiteral("tracking")).toObject();
    const int offset =
        node.outputs.value(QStringLiteral("origin")).toInt() - m_timeline->origin();
    if (!track.isEmpty()) {
        for (const QJsonValue &value : track.value(QStringLiteral("frames")).toArray())
            tracked.append(value.toInt() + offset);
        for (const QJsonValue &value : track.value(QStringLiteral("lost")).toArray())
            lost.append(value.toInt() + offset);
        for (const QJsonValue &value :
             track.value(QStringLiteral("segments")).toArray()) {
            const QJsonObject seg = value.toObject();
            segments.append({seg.value(QStringLiteral("lo")).toInt() + offset,
                             seg.value(QStringLiteral("hi")).toInt() + offset});
        }
    }
    if (segments.isEmpty() && !anchors.isEmpty()) {
        // 还没跑：按锚点预估段范围先把色带画出来，跑完以实际段为准。
        const int total = qMax(1, m_timeline->totalFrames());
        for (int i = 0; i < anchors.size(); ++i) {
            const int lo = i == 0 ? 0 : anchors.at(i);
            const int hi = i + 1 < anchors.size() ? anchors.at(i + 1) - 1
                                                  : total - 1;
            if (hi >= lo)
                segments.append({lo, hi});
        }
    }
    m_timeline->setTracking(tracked, anchors, reference, QSet<int>(), lost,
                            segments);
}

} // namespace mattebox::nodes
