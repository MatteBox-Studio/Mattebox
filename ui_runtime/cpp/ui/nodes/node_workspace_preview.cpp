// 通用单帧实时预览：看单帧时任何节点不用手动跑，调参实时看
// 当前帧；全序列/导出才手动点开始。规划递归上游链：已跑完
// （Done）或预览缓存命中的复用，粗选/Roto/导入走各自单帧通道
// （打点预览/画笔预览/素材帧），其余节点逐步经桥 nodePreview
// 查询算当前帧。结果只进预览缓存，不写 node.outputs/state、
// 不 emit graphEdited、不锁参数。见 node_workspace.h 声明处。

#include "node_workspace.h"

#include "node_prompts.h"
#include "../controls/task_schedule.h"
#include "../pages/mattebox_page_utils.h"
#include "../pages/mattebox_timeline_bar.h"
#include "../../runtime/mattebox_bridge_client.h"
#include "../../runtime/mattebox_error_log.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace mattebox::nodes {
namespace {

QStringList entryFiles(const QJsonObject &entry)
{
    QStringList files;
    for (const QJsonValue &value :
         entry.value(QStringLiteral("files")).toArray())
        files.append(value.toString());
    return files;
}

int entryCount(const QJsonObject &entry, const QStringList &files)
{
    const int declared =
        entry.value(QStringLiteral("frame_count")).toInt(0);
    return declared > 0 ? declared : int(files.size());
}

QString entryPattern(const QJsonObject &entry)
{
    const QString dir = entry.value(QStringLiteral("dir")).toString();
    const QString pattern =
        entry.value(QStringLiteral("pattern")).toString();
    if (pattern.isEmpty() || dir.isEmpty()
        || pattern.contains(QLatin1Char('/')))
        return pattern;
    return QDir(dir).filePath(pattern);
}

// 一路 entry 在全局帧是否可用：整段覆盖该帧，或单帧广播
// （空背景 plate / 单帧蒙版）。文件必须真在。
bool entryCovers(const QJsonObject &entry, int origin, int globalFrame)
{
    const QStringList files = entryFiles(entry);
    if (files.isEmpty())
        return false;
    const int count = entryCount(entry, files);
    if (count <= 0)
        return false;
    const int index = count == 1 ? 0 : globalFrame - origin;
    if (index < 0 || index >= files.size())
        return false;
    return QFileInfo::exists(files.at(index));
}

// outputs 整体在全局帧是否可用：至少一路有图，且声明的每一路
// 都覆盖（导入节点只有 source 没 files 的不算，要走素材帧步）。
bool outputsCover(const NodeInstance &node, const QJsonObject &outputs,
                  int globalFrame)
{
    if (outputs.isEmpty())
        return false;
    const int origin = outputs.value(QStringLiteral("origin")).toInt();
    bool any = false;
    for (auto it = outputs.begin(); it != outputs.end(); ++it) {
        if (!it.value().isObject())
            continue;
        const QJsonObject entry = it.value().toObject();
        const bool declaredRoute = node.type()
            && node.type()->outputPort(it.key()) != nullptr;
        if (!declaredRoute
            && !entry.contains(QStringLiteral("files")))
            continue; // tracking 等非图路不参与
        if (!entryCovers(entry, origin, globalFrame))
            return false;
        any = true;
    }
    return any;
}

QString fileSig(const QString &path)
{
    const QFileInfo info(path);
    return path + QLatin1Char('|') + QString::number(info.size())
        + QLatin1Char('|')
        + QString::number(info.lastModified().toMSecsSinceEpoch());
}

QString hashParts(const QStringList &parts)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(parts.join(QLatin1Char('\n')).toUtf8(),
                                 QCryptographicHash::Sha1)
            .toHex());
}

QString compactJson(const QJsonObject &object)
{
    return QString::fromUtf8(
        QJsonDocument(object).toJson(QJsonDocument::Compact));
}

// 已有 outputs（Done 或粗选/Roto 旧结果）的指纹：参数 + 各路
// 首尾文件签名。上游重跑换了文件，下游 hash 跟着变、自动重算。
QString outputsHash(const NodeInstance &node, int globalFrame)
{
    QStringList parts{node.id, node.typeId, compactJson(node.params),
                      QString::number(globalFrame),
                      QStringLiteral("outputs")};
    for (auto it = node.outputs.begin(); it != node.outputs.end(); ++it) {
        if (!it.value().isObject())
            continue;
        const QStringList files = entryFiles(it.value().toObject());
        if (files.isEmpty())
            continue;
        parts.append(it.key() + QLatin1Char(':')
                     + QString::number(files.size()) + QLatin1Char(':')
                     + fileSig(files.first()) + QLatin1Char(':')
                     + fileSig(files.last()));
    }
    return hashParts(parts);
}

// 单个文件拼成一路 entry（粗选/Roto 预览回包只有文件路径）。
QJsonObject singleEntry(const QString &file)
{
    const QFileInfo info(file);
    QString stem = info.completeBaseName();
    QString digits;
    while (!stem.isEmpty() && stem.back().isDigit()) {
        digits.prepend(stem.back());
        stem.chop(1);
    }
    QJsonObject entry;
    entry[QStringLiteral("dir")] = info.absolutePath();
    entry[QStringLiteral("pattern")] =
        digits.isEmpty()
            ? info.fileName()
            : stem + QStringLiteral("%04d.") + info.suffix();
    entry[QStringLiteral("files")] = QJsonArray{file};
    entry[QStringLiteral("frame_count")] = 1;
    return entry;
}

// 把一路 entry 切成全局帧那一帧的单帧 entry（整段结果补 fg /
// 直通重映射时用，不然缓存 origin 钉当前帧、files 还是整段，
// 显示会拿第一帧冒充当前帧）。
QJsonObject sliceEntry(const QJsonObject &entry, int origin,
                       int globalFrame)
{
    const QStringList files = entryFiles(entry);
    if (files.isEmpty())
        return entry;
    const int count = entryCount(entry, files);
    const int index = count == 1 ? 0 : globalFrame - origin;
    QJsonObject sliced = singleEntry(files.value(qBound(0, index, int(files.size()) - 1)));
    const QJsonObject source =
        entry.value(QStringLiteral("source")).toObject();
    if (!source.isEmpty())
        sliced[QStringLiteral("source")] = source;
    return sliced;
}

bool outputsHaveRoute(const QJsonObject &outputs, const QString &route)
{
    return !entryFiles(outputs.value(route).toObject()).isEmpty();
}

// 桥回包归一化成预览 outputs：认 payload.outputs，origin 钉成
// 当前全局帧；只有 pattern 没 files 的路按第 0 帧补文件。
QJsonObject normalizePreviewOutputs(const QJsonObject &payload,
                                    int globalFrame)
{
    QJsonObject outputs =
        payload.value(QStringLiteral("outputs")).toObject();
    if (outputs.isEmpty())
        outputs = payload;
    bool any = false;
    for (auto it = outputs.begin(); it != outputs.end(); ++it) {
        if (!it.value().isObject())
            continue;
        QJsonObject entry = it.value().toObject();
        if (entryFiles(entry).isEmpty()) {
            const QString pattern = entryPattern(entry);
            if (!pattern.isEmpty()) {
                const QString file =
                    PageShared::frameFileName(pattern, 0);
                if (QFileInfo::exists(file)) {
                    entry[QStringLiteral("files")] = QJsonArray{file};
                    entry[QStringLiteral("frame_count")] = 1;
                    outputs[it.key()] = entry;
                }
            }
        }
        if (!entryFiles(outputs.value(it.key()).toObject()).isEmpty())
            any = true;
    }
    if (!any)
        return QJsonObject();
    outputs[QStringLiteral("origin")] = globalFrame;
    outputs[QStringLiteral("frame_count")] = 1;
    return outputs;
}

} // namespace

void NodeWorkspace::setupNodePreview()
{
    connect(m_bridge, &MatteboxBridgeClient::requestFinished, this,
            [this](int id, bool ok, const QJsonObject &payload) {
                if (id == m_nodePreviewRequestId)
                    onNodePreviewFinished(id, ok, payload);
            });
}

void NodeWorkspace::scheduleNodePreview(int delayMs)
{
    if (delayMs == 150)
        m_nodePreviewBusyRetries = 0; // 新触发：忙重试计数清零
    if (m_nodePreviewRequestId >= 0) {
        // 在飞请求不打断：记 pending，回包后丢弃后续链重新规划
        // （同 Roto 预览规矩，不清 requestId 防并发堆积）。
        m_nodePreviewPending = true;
        return;
    }
    if (!m_nodePreviewTimer) {
        m_nodePreviewTimer =
            new UiSchedule(this, [this] { planNodePreview(); });
    }
    m_nodePreviewFrame = m_timeline->frame();
    m_nodePreviewScheduled = true;
    m_nodePreviewTimer->start(qMax(0, delayMs));
}

void NodeWorkspace::setNodePreviewFailure(const QString &reason,
                                          const QString &viewerId,
                                          int globalFrame)
{
    m_nodePreviewFailure = reason;
    m_nodePreviewFailureViewerId = viewerId;
    m_nodePreviewFailureFrame = globalFrame;
    if (m_nodePreviewFailureShown != reason) {
        m_nodePreviewFailureShown = reason;
        showStatus(reason, true);
    }
}

void NodeWorkspace::planNodePreview()
{
    m_nodePreviewScheduled = false;
    if (m_timeline->isPlaying()) {
        // 播放中不算单帧：到点仍播放就再等 300ms，停下后自动算。
        if (m_nodePreviewRequestId >= 0)
            m_nodePreviewPending = true;
        else {
            m_nodePreviewScheduled = true;
            m_nodePreviewTimer->start(300);
        }
        return;
    }
    if (m_runner->isRunning() || m_bridge->isTaskRunning())
        return; // 长任务在跑不抢；nodeRunFinished/runningChanged 再触发
    if (m_nodePreviewRequestId >= 0) {
        m_nodePreviewPending = true;
        return;
    }
    const NodeInstance *viewer = m_model.node(m_viewerNodeId);
    if (!viewer)
        return;
    const int globalFrame = m_timeline->frame();
    // 导入/粗选/Roto 本身有专用单帧预览，不走通用链。
    if (viewer->typeId == QStringLiteral("loader")
        || viewer->typeId == QStringLiteral("select")
        || viewer->typeId == QStringLiteral("rotoBrush")
        || viewer->typeId == QStringLiteral("copycatTrain")) {
        // 样本训练不算单帧：查看器看三联预览图/素材，训练走长任务。
        m_nodePreviewFailure.clear();
        m_nodePreviewTargetId = viewer->id;
        m_nodePreviewFrame = globalFrame;
        if (viewer->typeId == QStringLiteral("select"))
            restoreSelectMaskOverlay(); // 播放停下后补算当前帧叠加
        return;
    }
    QString targetId = viewer->id;
    if (viewer->typeId == QStringLiteral("export")) {
        // 导出不算预览：算它前景（没连前景看 Alpha）上游的单帧。
        QString fromPort;
        if (!m_runner->resolvePreviewUpstream(
                *viewer, QStringLiteral("fg"), &targetId, &fromPort)
            && !m_runner->resolvePreviewUpstream(
                *viewer, QStringLiteral("alpha"), &targetId, &fromPort)) {
            setNodePreviewFailure(
                QStringLiteral(
                    "「%1」还没连前景/Alpha 上游：连上后单帧预览会"
                    "自动算上游当前帧，导出跑全段时再点开始。")
                    .arg(viewer->name),
                viewer->id, globalFrame);
            refreshViewer();
            return;
        }
        const NodeInstance *target = m_model.node(targetId);
        if (target
            && (target->typeId == QStringLiteral("loader")
                || target->typeId == QStringLiteral("select")
                || target->typeId == QStringLiteral("rotoBrush"))) {
            m_nodePreviewFailure.clear();
            m_nodePreviewTargetId = targetId;
            m_nodePreviewFrame = globalFrame;
            return; // 上游专用预览负责，显示走 upstreamFile/前景回退
        }
    }
    ++m_nodePreviewGeneration;
    m_nodePreviewTargetId = targetId;
    m_nodePreviewFrame = globalFrame;
    m_nodePreviewComputed = 0;
    m_nodePreviewTemporalNote = false;
    m_nodePreviewStaleNote.clear();
    QHash<QString, NodePreviewResolved> resolved;
    QList<NodePreviewStep> steps;
    QSet<QString> visiting;
    QString error;
    if (!resolveNodePreview(targetId, globalFrame, &resolved, &steps,
                            &visiting, &error)) {
        setNodePreviewFailure(error, viewer->id, globalFrame);
        refreshViewer();
        return;
    }
    m_nodePreviewFailure.clear();
    m_nodePreviewFailureShown.clear();
    if (steps.isEmpty()) {
        // 全复用（Done/缓存）：不刷状态栏，旧结果提示除外。
        if (!m_nodePreviewStaleNote.isEmpty())
            showStatus(m_nodePreviewStaleNote);
        refreshViewer();
        return;
    }
    m_nodePreviewQueue = steps;
    m_nodePreviewActive = true;
    m_nodePreviewClock.start();
    showStatus(QStringLiteral("正在自动算第 %1 帧单帧预览…")
                   .arg(globalFrame));
    refreshViewer();
    sendNextNodePreviewStep();
}

bool NodeWorkspace::previewOutputsCover(const NodeInstance &node,
                                        int globalFrame,
                                        bool requireDone) const
{
    if (requireDone && node.state != NodeState::Done)
        return false;
    return outputsCover(node, node.outputs, globalFrame);
}

bool NodeWorkspace::previewOutputsFor(const QString &nodeId,
                                      int globalFrame,
                                      QJsonObject *outputs) const
{
    const NodeInstance *node = m_model.node(nodeId);
    if (!node)
        return false;
    // 已跑完的正式结果优先于旧预览缓存；其余预览缓存优先
    // （比脏 outputs 新），再其次覆盖当前帧的旧 outputs。
    if (previewOutputsCover(*node, globalFrame, true)) {
        *outputs = node->outputs;
        return true;
    }
    const auto it = m_nodePreviewCache.constFind(nodeId);
    if (it != m_nodePreviewCache.constEnd()
        && it->globalFrame == globalFrame
        && outputsCover(*node, it->outputs, globalFrame)) {
        *outputs = it->outputs;
        return true;
    }
    if (previewOutputsCover(*node, globalFrame, false)) {
        *outputs = node->outputs;
        return true;
    }
    return false;
}

QString NodeWorkspace::previewCacheFile(const QString &nodeId,
                                        const QString &route,
                                        int globalFrame) const
{
    const NodeInstance *node = m_model.node(nodeId);
    if (!node || node->state == NodeState::Done)
        return QString(); // 已跑完看正式结果，不用预览缓存
    const auto it = m_nodePreviewCache.constFind(nodeId);
    if (it == m_nodePreviewCache.constEnd()
        || it->globalFrame != globalFrame)
        return QString();
    const QStringList files =
        entryFiles(it->outputs.value(route).toObject());
    if (files.isEmpty() || !QFileInfo::exists(files.first()))
        return QString();
    return files.first();
}

bool NodeWorkspace::resolveNodePreview(
    const QString &nodeId, int globalFrame,
    QHash<QString, NodePreviewResolved> *resolved,
    QList<NodePreviewStep> *steps, QSet<QString> *visiting,
    QString *error)
{
    if (resolved->contains(nodeId))
        return true;
    const NodeInstance *node = m_model.node(nodeId);
    if (!node || !node->type()) {
        *error = QStringLiteral("上游节点不见了，重新连一次线再看单帧预览。");
        return false;
    }
    if (visiting->contains(nodeId)) {
        *error = QStringLiteral("「%1」的连线成环，单帧预览算不了：先把环断开。")
                     .arg(node->name);
        return false;
    }
    visiting->insert(nodeId);
    struct VisitingGuard {
        QSet<QString> *set;
        QString id;
        ~VisitingGuard() { set->remove(id); }
    } guard{visiting, nodeId};

    const auto cacheHit = [this, node, globalFrame](
                              const QString &hash,
                              NodePreviewResolved *out) {
        const auto it = m_nodePreviewCache.constFind(node->id);
        if (it == m_nodePreviewCache.constEnd()
            || it->globalFrame != globalFrame || it->hash != hash
            || !outputsCover(*node, it->outputs, globalFrame))
            return false;
        out->outputs = it->outputs;
        out->hash = hash;
        out->known = true;
        return true;
    };
    const auto failedBefore = [this, node](const QString &hash,
                                           QString *reason) {
        if (m_nodePreviewFailedHash.value(node->id) != hash)
            return false;
        *reason = m_nodePreviewFailedReason.value(
            node->id,
            QStringLiteral("「%1」单帧预览上次算失败了，改一下参数或换一帧再试。")
                .arg(node->name));
        return true;
    };
    // 可选上游规划失败时回滚它排的步/已解析项，当没连处理。
    struct Snapshot {
        int stepCount;
        QSet<QString> resolvedKeys;
        QString staleNote;
    };
    const auto snapshot = [this, resolved, steps] {
        Snapshot snap;
        snap.stepCount = int(steps->size());
        for (auto it = resolved->begin(); it != resolved->end(); ++it)
            snap.resolvedKeys.insert(it.key());
        snap.staleNote = m_nodePreviewStaleNote;
        return snap;
    };
    const auto rollback = [this, resolved, steps](const Snapshot &snap) {
        while (steps->size() > snap.stepCount)
            steps->removeLast();
        for (auto it = resolved->begin(); it != resolved->end();) {
            if (!snap.resolvedKeys.contains(it.key()))
                it = resolved->erase(it);
            else
                ++it;
        }
        m_nodePreviewStaleNote = snap.staleNote;
    };

    // 直通节点：不算，透传对应输入上游的单帧结果（路名重映射
    // 在执行步里做）。下游一般已被 resolvePreviewUpstream 绕过，
    // 这里主要管查看器正看着直通节点本身。
    if (node->passThrough) {
        QString firstError;
        for (const PortDef &port : node->type()->inputs) {
            QString upId;
            QString upPort;
            if (!m_runner->resolvePreviewUpstream(*node, port.id, &upId,
                                                  &upPort))
                continue;
            const Snapshot snap = snapshot();
            QString upError;
            if (!resolveNodePreview(upId, globalFrame, resolved, steps,
                                    visiting, &upError)) {
                rollback(snap);
                if (firstError.isEmpty())
                    firstError = upError;
                continue;
            }
            const QString hash = hashParts(
                {node->id, QStringLiteral("passthrough"),
                 resolved->value(upId).hash,
                 QString::number(globalFrame)});
            NodePreviewResolved out;
            if (cacheHit(hash, &out)) {
                resolved->insert(nodeId, out);
                return true;
            }
            NodePreviewStep step;
            step.nodeId = nodeId;
            step.kind = QStringLiteral("passthrough");
            step.hash = hash;
            step.inputNodes.insert(port.id, qMakePair(upId, upPort));
            steps->append(step);
            out.hash = hash;
            resolved->insert(nodeId, out);
            return true;
        }
        *error = firstError.isEmpty()
            ? QStringLiteral(
                  "「%1」是直通（Pass Through），但它的输入口没接"
                  "上游结果，直通不过来。给它接好输入，或选中它按"
                  "直通快捷键恢复计算。")
                  .arg(node->name)
            : firstError;
        return false;
    }

    // 已跑完且覆盖当前帧：直接用正式结果，不进预览缓存。
    if (previewOutputsCover(*node, globalFrame, true)) {
        NodePreviewResolved out;
        out.outputs = node->outputs;
        out.hash = outputsHash(*node, globalFrame);
        out.known = true;
        resolved->insert(nodeId, out);
        return true;
    }

    if (node->typeId == QStringLiteral("loader")) {
        // 脏但已有帧文件覆盖当前帧：先用旧帧（素材没打开完时
        // 打开完成会再触发重算）。
        if (previewOutputsCover(*node, globalFrame, false)) {
            NodePreviewResolved out;
            out.outputs = node->outputs;
            out.hash = outputsHash(*node, globalFrame);
            out.known = true;
            resolved->insert(nodeId, out);
            return true;
        }
        const QJsonObject source = node->outputs
                                       .value(QStringLiteral("image"))
                                       .toObject()
                                       .value(QStringLiteral("source"))
                                       .toObject();
        if (source.isEmpty()) {
            if (node->params.value(QStringLiteral("path"))
                    .toString()
                    .isEmpty()) {
                *error = QStringLiteral(
                             "导入节点「%1」还没选素材：选中它选视频"
                             "文件或图片序列文件夹，单帧预览会自动"
                             "算当前帧。")
                             .arg(node->name);
                return false;
            }
            // 素材选了但还没打开（打开工程后 outputs 没恢复/
            // 被标脏）：自动打开，不让用户先点导入节点跑一遍。
            // 同一份参数只自动打开一次，打开完成会再触发预览。
            const QString fingerprint = compactJson(node->params);
            bool opening = false;
            for (const auto &request : m_openRequests)
                if (request.first == nodeId)
                    opening = true;
            if (!opening
                && m_nodePreviewOpeningLoaders.value(nodeId)
                       != fingerprint) {
                m_nodePreviewOpeningLoaders.insert(nodeId,
                                                   fingerprint);
                openMaterial(nodeId, false);
            }
            *error = QStringLiteral(
                         "正在打开导入节点「%1」的素材，打开完成"
                         "单帧预览会自动算当前帧。")
                         .arg(node->name);
            return false;
        }
        const int sourceOrigin =
            source.value(QStringLiteral("origin"))
                .toInt(node->outputs.value(QStringLiteral("origin"))
                           .toInt());
        const int sourceCount =
            source.value(QStringLiteral("frame_count")).toInt(0);
        const int sourceFrame = globalFrame - sourceOrigin;
        if (sourceFrame < 0
            || (sourceCount > 0 && sourceFrame >= sourceCount)) {
            *error = QStringLiteral(
                         "第 %1 帧不在导入素材「%2」范围内%3，"
                         "单帧预览算不了这一帧。")
                         .arg(globalFrame)
                         .arg(node->name,
                              sourceCount > 0
                                  ? QStringLiteral("（共 %1 帧）")
                                        .arg(sourceCount)
                                  : QString());
            return false;
        }
        const QString hash = hashParts(
            {node->id, node->typeId, compactJson(node->params),
             QString::number(globalFrame), compactJson(source)});
        NodePreviewResolved out;
        if (cacheHit(hash, &out)) {
            resolved->insert(nodeId, out);
            return true;
        }
        if (failedBefore(hash, error))
            return false;
        NodePreviewStep step;
        step.nodeId = nodeId;
        step.kind = QStringLiteral("loader");
        step.hash = hash;
        steps->append(step);
        out.hash = hash;
        resolved->insert(nodeId, out);
        return true;
    }

    if (node->typeId == QStringLiteral("copycatTrain")) {
        *error = QStringLiteral(
            "上游「%1」是样本训练节点，没有图像输出："
            "下游接样本推理节点的 fg/alpha。")
            .arg(node->name);
        return false;
    }
    if (node->typeId == QStringLiteral("export")) {
        *error = QStringLiteral(
                     "上游「%1」是导出节点，还没跑完：单帧预览不算"
                     "导出，先点它的开始跑完，或改看它上游前景节点。")
                     .arg(node->name);
        return false;
    }

    // 粗选 / Roto 上游：先递归素材口，再决定复用旧结果还是
    // 发各自的单帧预览步（当前帧要有打点/笔触）。
    if (node->typeId == QStringLiteral("select")
        || node->typeId == QStringLiteral("rotoBrush")) {
        const bool selecting = node->typeId == QStringLiteral("select");
        QString upId;
        QString upPort;
        if (!m_runner->resolvePreviewUpstream(
                *node, QStringLiteral("image"), &upId, &upPort)) {
            *error = QStringLiteral(
                         "「%1」的素材口还没连线：先把导入节点接到"
                         "它的素材口，单帧预览会自动算。")
                         .arg(node->name);
            return false;
        }
        if (!resolveNodePreview(upId, globalFrame, resolved, steps,
                                visiting, error))
            return false;
        // 已有结果覆盖当前帧就复用（哪怕脏），状态栏提示旧结果。
        if (previewOutputsCover(*node, globalFrame, false)) {
            NodePreviewResolved out;
            out.outputs = node->outputs;
            out.hash = outputsHash(*node, globalFrame);
            out.known = true;
            resolved->insert(nodeId, out);
            if (node->state != NodeState::Done
                && m_nodePreviewStaleNote.isEmpty()) {
                m_nodePreviewStaleNote = QStringLiteral(
                    "单帧预览：上游「%1」用的是旧结果（参数/接线"
                    "已改，跑完整段后更新）。")
                    .arg(node->name);
            }
            return true;
        }
        // 打点/笔触帧号口径：上游整段已知时是段内下标；上游是
        // 单帧预览时按时间线本地帧（打点时存的就是这个口径）。
        const NodePreviewResolved imageResolved = resolved->value(upId);
        int localFrame = globalFrame - m_timeline->origin();
        if (imageResolved.known) {
            const QJsonObject entry =
                imageResolved.outputs.value(upPort).toObject();
            const QJsonObject source =
                entry.value(QStringLiteral("source")).toObject();
            const int count = entryCount(entry, entryFiles(entry));
            if (!source.isEmpty()) {
                localFrame = globalFrame
                    - source.value(QStringLiteral("origin"))
                          .toInt(imageResolved.outputs
                                     .value(QStringLiteral("origin"))
                                     .toInt());
            } else if (count > 1) {
                localFrame = globalFrame
                    - imageResolved.outputs
                          .value(QStringLiteral("origin"))
                          .toInt();
            }
        }
        QJsonObject hashParams = node->params;
        bool hasPrompt = false;
        if (selecting) {
            QVector<PromptFrame> prompts =
                activePrompts(node->params);
            prompts.removeIf([localFrame](const PromptFrame &p) {
                return p.frame != localFrame;
            });
            hasPrompt = !prompts.isEmpty();
            hashParams[QStringLiteral("prompts")] =
                promptsToJson(prompts);
            hashParams.remove(QStringLiteral("points"));
            hashParams.remove(QStringLiteral("labels"));
            hashParams.remove(QStringLiteral("box"));
            hashParams.remove(QStringLiteral("frame_idx"));
        } else {
            QJsonArray strokes;
            for (const QJsonValue &value :
                 node->params.value(QStringLiteral("strokes"))
                     .toArray()) {
                const QJsonObject stroke = value.toObject();
                if (stroke.value(QStringLiteral("frame")).toInt(-1)
                    != localFrame)
                    continue;
                const QString kind =
                    stroke.value(QStringLiteral("kind")).toString();
                if (kind == QStringLiteral("fg")
                    || kind == QStringLiteral("bg")
                    || kind == QStringLiteral("refine")) {
                    hasPrompt = true;
                    strokes.append(stroke);
                }
            }
            hashParams[QStringLiteral("strokes")] = strokes;
        }
        const QString hash = hashParts(
            {node->id, node->typeId, compactJson(hashParams),
             QString::number(globalFrame), imageResolved.hash});
        NodePreviewResolved out;
        if (cacheHit(hash, &out)) {
            resolved->insert(nodeId, out);
            return true;
        }
        if (failedBefore(hash, error))
            return false;
        if (!hasPrompt) {
            *error = selecting
                ? QStringLiteral(
                      "上游「%1」还没打点：粗选单帧预览要在当前帧"
                      "打点，或先跑跟踪看序列。")
                      .arg(node->name)
                : QStringLiteral(
                      "上游「%1」当前帧还没画笔：Roto 单帧预览要"
                      "在当前帧画笔，或先跑传播看序列。")
                      .arg(node->name);
            return false;
        }
        NodePreviewStep step;
        step.nodeId = nodeId;
        step.kind = selecting ? QStringLiteral("select")
                              : QStringLiteral("roto");
        step.hash = hash;
        step.inputNodes.insert(QStringLiteral("image"),
                               qMakePair(upId, upPort));
        steps->append(step);
        out.hash = hash;
        resolved->insert(nodeId, out);
        return true;
    }

    // 通用节点：逐输入口递归上游；可选口上游不可用当没连，
    // 必填口报错传播（原因里已写清缺什么）。
    NodePreviewStep step;
    step.nodeId = nodeId;
    step.kind = QStringLiteral("node");
    QStringList inputParts;
    QString firstOptionalError;
    for (const PortDef &port : node->type()->inputs) {
        QString upId;
        QString upPort;
        if (!m_runner->resolvePreviewUpstream(*node, port.id, &upId,
                                              &upPort)) {
            if (port.optional)
                continue;
            bool wired = false;
            for (const Connection &conn : m_model.connections())
                if (conn.toNode == node->id && conn.toPort == port.id)
                    wired = true;
            *error = wired
                ? QStringLiteral(
                      "「%1」的「%2」口接的是直通节点，但直通的"
                      "输入没接上游结果：给直通接好输入，或恢复"
                      "它计算，单帧预览会自动算。")
                      .arg(node->name, port.name)
                : QStringLiteral(
                      "「%1」的「%2」口还没连线：先连上游，"
                      "调参会自动算单帧预览。")
                      .arg(node->name, port.name);
            return false;
        }
        const Snapshot snap = snapshot();
        QString upError;
        if (!resolveNodePreview(upId, globalFrame, resolved, steps,
                                visiting, &upError)) {
            if (port.optional) {
                rollback(snap);
                if (firstOptionalError.isEmpty())
                    firstOptionalError = upError;
                continue;
            }
            *error = upError;
            return false;
        }
        step.inputNodes.insert(port.id, qMakePair(upId, upPort));
        inputParts.append(port.id + QLatin1Char(':')
                          + resolved->value(upId).hash);
    }
    if (node->typeId == QStringLiteral("erodeDilate")
        && !step.inputNodes.contains(QStringLiteral("fg"))
        && !step.inputNodes.contains(QStringLiteral("alpha"))) {
        *error = firstOptionalError.isEmpty()
            ? QStringLiteral(
                  "「%1」的 fg 和 alpha 都没接好上游：至少接"
                  "一条路径，单帧预览会自动算。")
                  .arg(node->name)
            : firstOptionalError;
        return false;
    }
    QJsonObject hashParams = node->params;
    if (node->typeId == QStringLiteral("refine")) {
        // 预览帧由查看器决定，关键帧/合并开关不影响单帧结果。
        hashParams.remove(QStringLiteral("frame"));
        hashParams.remove(QStringLiteral("apply_to_sequence"));
    }
    if (node->typeId == QStringLiteral("polygon")
        || node->typeId == QStringLiteral("ellipse")
        || node->typeId == QStringLiteral("rectangle"))
        hashParams.remove(QStringLiteral("frame_count"));
    if ((node->typeId == QStringLiteral("matte")
         || node->typeId == QStringLiteral("autoMatte"))
        && hashParams.contains(QStringLiteral("warmup"))) {
        hashParams[QStringLiteral("warmup")] =
            qMin(hashParams.value(QStringLiteral("warmup")).toInt(0), 2);
    }
    QStringList parts{node->id, node->typeId, compactJson(hashParams),
                      QString::number(globalFrame)};
    parts.append(inputParts);
    if (node->typeId == QStringLiteral("copycatInference")) {
        // 换模型文件（同路径重训覆盖）也要重算单帧：文件签名进 hash。
        const QString modelFile = node->params
            .value(QStringLiteral("model_file")).toString();
        parts.append(QFileInfo::exists(modelFile)
                         ? fileSig(modelFile)
                         : QStringLiteral("no-model"));
    }
    if (node->typeId == QStringLiteral("refine")) {
        // trimap 画笔覆盖层不在 params 里：文件签名进 hash，
        // 画一笔就重算当前帧（覆盖层按时间线本地帧命名）。
        const QString overlay =
            QDir(m_runner->nodeOutDir(node->id))
                .filePath(QStringLiteral("trimap/%1").arg(
                    PageShared::frameFileName(
                        QStringLiteral("trimap_overlay_%04d.png"),
                        globalFrame - m_timeline->origin())));
        parts.append(QFileInfo::exists(overlay) ? fileSig(overlay)
                                                : QStringLiteral("no-overlay"));
    }
    const QString hash = hashParts(parts);
    NodePreviewResolved out;
    if (cacheHit(hash, &out)) {
        resolved->insert(nodeId, out);
        return true;
    }
    if (failedBefore(hash, error))
        return false;
    step.hash = hash;
    steps->append(step);
    out.hash = hash;
    resolved->insert(nodeId, out);
    return true;
}

void NodeWorkspace::sendNextNodePreviewStep()
{
    if (m_runner->isRunning() || m_bridge->isTaskRunning()) {
        // 链中途手动跑了全段：停链不抢桥，已算步进缓存，
        // nodeRunFinished 会重新触发规划续算剩余步。
        m_nodePreviewActive = false;
        m_nodePreviewQueue.clear();
        return;
    }
    const int globalFrame = m_nodePreviewFrame;
    while (!m_nodePreviewQueue.isEmpty()) {
        m_nodePreviewCurrent = m_nodePreviewQueue.takeFirst();
        const NodeInstance *node =
            m_model.node(m_nodePreviewCurrent.nodeId);
        if (!node) {
            failNodePreviewChain(
                QStringLiteral("单帧预览的节点不见了，重新选一个节点再看。"),
                false);
            return;
        }
        if (node->typeId == QStringLiteral("matte"))
            m_nodePreviewTemporalNote = true;

        // 直通步本地执行：上游结果路名重映射成本节点输出路。
        if (m_nodePreviewCurrent.kind
            == QStringLiteral("passthrough")) {
            const auto input =
                m_nodePreviewCurrent.inputNodes.constBegin();
            QJsonObject upstreamOutputs;
            if (input == m_nodePreviewCurrent.inputNodes.constEnd()
                || !previewOutputsFor(input.value().first, globalFrame,
                                      &upstreamOutputs)) {
                failNodePreviewChain(
                    QStringLiteral(
                        "「%1」直通的上游单帧结果还没准备好，稍后再试。")
                        .arg(node->name),
                    false);
                return;
            }
            QJsonObject outputs;
            outputs[QStringLiteral("origin")] = globalFrame;
            outputs[QStringLiteral("frame_count")] = 1;
            for (const PortDef &port : node->type()->outputs) {
                QJsonObject entry =
                    upstreamOutputs.value(port.id).toObject();
                if (entryFiles(entry).isEmpty()) {
                    const QStringList candidates =
                        (port.type == PortType::Image
                         || port.type == PortType::Fg)
                        ? QStringList{QStringLiteral("fg"),
                                      QStringLiteral("image")}
                        : QStringList{QStringLiteral("alpha"),
                                      QStringLiteral("mask")};
                    for (const QString &route : candidates) {
                        entry =
                            upstreamOutputs.value(route).toObject();
                        if (!entryFiles(entry).isEmpty())
                            break;
                    }
                }
                if (!entryFiles(entry).isEmpty()) {
                    outputs[port.id] = sliceEntry(
                        entry,
                        upstreamOutputs
                            .value(QStringLiteral("origin"))
                            .toInt(),
                        globalFrame);
                }
            }
            if (!outputsCover(*node, outputs, globalFrame)) {
                failNodePreviewChain(
                    QStringLiteral(
                        "「%1」直通过来的单帧结果对不上它的输出口。")
                        .arg(node->name),
                    false);
                return;
            }
            m_nodePreviewCache.insert(
                node->id,
                NodePreviewEntry{globalFrame,
                                 m_nodePreviewCurrent.hash, outputs});
            ++m_nodePreviewComputed;
            continue;
        }

        int requestId = -1;
        if (m_nodePreviewCurrent.kind == QStringLiteral("loader")) {
            const QJsonObject source =
                node->outputs.value(QStringLiteral("image"))
                    .toObject()
                    .value(QStringLiteral("source"))
                    .toObject();
            if (source.isEmpty()) {
                failNodePreviewChain(
                    QStringLiteral(
                        "导入节点「%1」的素材还没打开，单帧预览等它"
                        "打开完成会自动算。")
                        .arg(node->name),
                    false);
                return;
            }
            const int sourceOrigin =
                source.value(QStringLiteral("origin"))
                    .toInt(node->outputs
                               .value(QStringLiteral("origin"))
                               .toInt());
            QDir().mkpath(m_runner->previewOutDir(node->id));
            const QJsonObject inner{
                {QStringLiteral("source"), source},
                {QStringLiteral("frame"), globalFrame - sourceOrigin},
                {QStringLiteral("out_dir"),
                 m_runner->previewOutDir(node->id)},
                {QStringLiteral("node_id"), node->id},
            };
            requestId = m_bridge->sendQueryRequest(
                QStringLiteral("nodePreview"),
                QJsonObject{
                    {QStringLiteral("method"),
                     QStringLiteral("loaderFrame")},
                    {QStringLiteral("params"), inner}},
                600000);
        } else if (m_nodePreviewCurrent.kind
                       == QStringLiteral("select")
                   || m_nodePreviewCurrent.kind
                       == QStringLiteral("roto")) {
            const bool selecting =
                m_nodePreviewCurrent.kind == QStringLiteral("select");
            const auto input = m_nodePreviewCurrent.inputNodes.value(
                QStringLiteral("image"));
            QJsonObject imageOutputs;
            if (!previewOutputsFor(input.first, globalFrame,
                                   &imageOutputs)) {
                failNodePreviewChain(
                    QStringLiteral(
                        "「%1」的素材单帧还没准备好，稍后再试。")
                        .arg(node->name),
                    false);
                return;
            }
            const QJsonObject entry =
                imageOutputs.value(input.second).toObject();
            const QStringList files = entryFiles(entry);
            const int count = entryCount(entry, files);
            const QJsonObject source =
                entry.value(QStringLiteral("source")).toObject();
            const int outputsOrigin =
                imageOutputs.value(QStringLiteral("origin")).toInt();
            // 视频源优先（整段源、帧号用段内下标）；上游单帧时
            // frame_idx=0、提示/笔触帧改 0，frame_dir 指单帧目录。
            int frameIdx = 0;
            int localFrame = globalFrame - m_timeline->origin();
            QString frameDir;
            if (!source.isEmpty()) {
                frameIdx = globalFrame
                    - source.value(QStringLiteral("origin"))
                          .toInt(outputsOrigin);
                localFrame = frameIdx;
            } else if (count == 1) {
                frameIdx = 0;
                frameDir = QFileInfo(files.first()).absolutePath();
            } else {
                frameIdx = globalFrame - outputsOrigin;
                localFrame = frameIdx;
                frameDir =
                    QFileInfo(files.value(frameIdx)).absolutePath();
            }
            QJsonObject params = node->params;
            params.remove(QStringLiteral("preview_on_click"));
            params.remove(QStringLiteral("preset"));
            params.insert(QStringLiteral("frame_idx"), frameIdx);
            params.insert(QStringLiteral("node_id"), node->id);
            params.insert(QStringLiteral("window"),
                          MatteBoxErrorLog::windowName(node->typeId));
            if (!source.isEmpty()) {
                params.insert(QStringLiteral("video_source"), source);
                params.remove(QStringLiteral("frame_dir"));
            } else {
                params.insert(QStringLiteral("frame_dir"), frameDir);
            }
            QString method;
            if (selecting) {
                QVector<PromptFrame> prompts =
                    activePrompts(node->params);
                prompts.removeIf(
                    [localFrame](const PromptFrame &p) {
                        return p.frame != localFrame;
                    });
                if (prompts.isEmpty()) {
                    failNodePreviewChain(
                        QStringLiteral(
                            "上游「%1」还没打点：粗选单帧预览要在"
                            "当前帧打点，或先跑跟踪看序列。")
                            .arg(node->name),
                        false);
                    return;
                }
                for (PromptFrame &prompt : prompts)
                    prompt.frame = frameIdx;
                params.insert(QStringLiteral("prompts"),
                              promptsToJson(prompts));
                params[QStringLiteral("previous_track")] =
                    currentTrack(*node);
                params.remove(QStringLiteral("points"));
                params.remove(QStringLiteral("labels"));
                params.remove(QStringLiteral("box"));
                QDir().mkpath(m_runner->previewOutDir(node->id));
                params.insert(QStringLiteral("out_dir"),
                              m_runner->previewOutDir(node->id));
                method = QStringLiteral("sam2Preview");
            } else {
                // Roto 预览写正式输出目录（精修缓存整段跑时复用，
                // 同画笔预览规矩）；参数仿 rotoRequestParams，
                // 素材来源换成链上解析好的上游单帧/整段。
                params.insert(QStringLiteral("out_dir"),
                              m_runner->nodeOutDir(node->id));
                bool refineWanted = false;
                if (source.isEmpty() && count == 1) {
                    QJsonArray strokes;
                    for (const QJsonValue &value :
                         node->params
                             .value(QStringLiteral("strokes"))
                             .toArray()) {
                        QJsonObject stroke = value.toObject();
                        if (stroke.value(QStringLiteral("frame"))
                                .toInt(-1)
                            != localFrame)
                            continue;
                        stroke[QStringLiteral("frame")] = 0;
                        if (stroke.value(QStringLiteral("kind"))
                                .toString()
                            == QStringLiteral("refine"))
                            refineWanted = true;
                        strokes.append(stroke);
                    }
                    params[QStringLiteral("strokes")] = strokes;
                } else {
                    for (const QJsonValue &value :
                         node->params
                             .value(QStringLiteral("strokes"))
                             .toArray()) {
                        const QJsonObject stroke = value.toObject();
                        if (stroke.value(QStringLiteral("frame"))
                                    .toInt(-1)
                                == localFrame
                            && stroke.value(QStringLiteral("kind"))
                                       .toString()
                                   == QStringLiteral("refine"))
                            refineWanted = true;
                    }
                }
                // 已有结果 alpha 作种子/精修基础（同画笔预览）。
                const QJsonObject alphaEntry =
                    node->outputs.value(QStringLiteral("alpha"))
                        .toObject();
                const int nodeOrigin =
                    node->outputs.value(QStringLiteral("origin"))
                        .toInt();
                if (entryCovers(alphaEntry, nodeOrigin, globalFrame)) {
                    const QStringList alphaFiles =
                        entryFiles(alphaEntry);
                    const int alphaCount =
                        entryCount(alphaEntry, alphaFiles);
                    const QString seed = alphaFiles.value(
                        alphaCount == 1 ? 0
                                        : globalFrame - nodeOrigin);
                    if (!seed.isEmpty()) {
                        params.insert(
                            QStringLiteral("seed_mask_path"), seed);
                        params.insert(
                            QStringLiteral("base_mask_path"), seed);
                    }
                }
                // 精修笔走精修预览（出软 alpha+fg）；只有前景/
                // 背景笔时桥的精修预览会因没精修笔报错，走分割
                // 预览出 mask，fg 用素材帧补（显示层标签区分）。
                method = refineWanted
                    ? QStringLiteral("rotoBrushRefinePreview")
                    : QStringLiteral("rotoBrushPreview");
            }
            requestId =
                m_bridge->sendQueryRequest(method, params, 300000);
        } else {
            // 通用节点：输入 entry 从缓存/Done outputs 现取构建。
            QHash<QString, NodeRunner::PreviewInput> inputs;
            QString inputProblem;
            for (auto it = m_nodePreviewCurrent.inputNodes.begin();
                 it != m_nodePreviewCurrent.inputNodes.end(); ++it) {
                QJsonObject upstreamOutputs;
                if (!previewOutputsFor(it.value().first, globalFrame,
                                       &upstreamOutputs)) {
                    const NodeInstance *up =
                        m_model.node(it.value().first);
                    inputProblem = QStringLiteral(
                                       "上游「%1」的单帧结果还没准备"
                                       "好，稍后再试。")
                                       .arg(up ? up->name
                                               : it.value().first);
                    break;
                }
                const QJsonObject entry =
                    upstreamOutputs.value(it.value().second).toObject();
                const QStringList files = entryFiles(entry);
                if (files.isEmpty()) {
                    const NodeInstance *up =
                        m_model.node(it.value().first);
                    inputProblem = QStringLiteral(
                                       "上游「%1」的「%2」路没有单帧"
                                       "结果，单帧预览算不了。")
                                       .arg(up ? up->name
                                               : it.value().first,
                                            it.value().second);
                    break;
                }
                NodeRunner::PreviewInput input;
                input.pattern = entryPattern(entry);
                if (input.pattern.isEmpty())
                    input.pattern =
                        singleEntry(files.first())
                            .value(QStringLiteral("pattern"))
                            .toString();
                input.files = files;
                input.count = entryCount(entry, files);
                // 单帧广播路 origin 钉当前帧，窗口下标才是 0。
                input.origin = input.count == 1
                    ? globalFrame
                    : upstreamOutputs
                          .value(QStringLiteral("origin"))
                          .toInt();
                input.connected = true;
                input.source =
                    entry.value(QStringLiteral("source")).toObject();
                inputs.insert(it.key(), input);
            }
            if (!inputProblem.isEmpty()) {
                failNodePreviewChain(inputProblem, false);
                return;
            }
            if (node->typeId == QStringLiteral("refine")) {
                // 覆盖层按时间线本地帧命名，精修预览帧下标按蒙版
                // （没连蒙版按素材）origin 换算：把当前帧覆盖层
                // 对齐帧名复制进 _preview/trimap，构建时先读那里。
                const auto maskInput =
                    inputs.value(QStringLiteral("mask"));
                const auto imageInput =
                    inputs.value(QStringLiteral("image"));
                const int frameIdx = globalFrame
                    - (maskInput.connected ? maskInput.origin
                                           : imageInput.origin);
                const QString overlaySrc =
                    QDir(m_runner->nodeOutDir(node->id))
                        .filePath(QStringLiteral("trimap/%1").arg(
                            PageShared::frameFileName(
                                QStringLiteral(
                                    "trimap_overlay_%04d.png"),
                                globalFrame - m_timeline->origin())));
                const QString overlayDir =
                    QDir(m_runner->previewOutDir(node->id))
                        .filePath(QStringLiteral("trimap"));
                const QString overlayDst =
                    QDir(overlayDir).filePath(
                        PageShared::frameFileName(
                            QStringLiteral("trimap_overlay_%04d.png"),
                            frameIdx));
                QFile::remove(overlayDst);
                if (QFileInfo::exists(overlaySrc)) {
                    QDir().mkpath(overlayDir);
                    QFile::copy(overlaySrc, overlayDst);
                }
            }
            QString method;
            QJsonObject inner;
            QString error;
            if (!m_runner->buildPreviewRequest(*node, globalFrame,
                                               inputs, &method, &inner,
                                               &error)) {
                failNodePreviewChain(error);
                return;
            }
            QDir().mkpath(m_runner->previewOutDir(node->id));
            requestId = m_bridge->sendQueryRequest(
                QStringLiteral("nodePreview"),
                QJsonObject{{QStringLiteral("method"), method},
                            {QStringLiteral("params"), inner}},
                600000);
        }
        if (requestId < 0) {
            failNodePreviewChain(
                QStringLiteral(
                    "单帧预览没发出去：桥没起来或正忙，稍后再试。"),
                false);
            return;
        }
        m_nodePreviewRequestId = requestId;
        m_nodePreviewRequestGeneration = m_nodePreviewGeneration;
        return;
    }
    finishNodePreviewChain();
}

void NodeWorkspace::finishNodePreviewChain()
{
    m_nodePreviewActive = false;
    m_nodePreviewBusyRetries = 0;
    m_nodePreviewFailure.clear();
    m_nodePreviewFailureShown.clear();
    refreshViewer();
    QString text = QStringLiteral("单帧预览已更新（%1 ms）")
                       .arg(m_nodePreviewClock.elapsed());
    if (m_nodePreviewTemporalNote) {
        text += QStringLiteral(
            "。时序模型单帧预览，无前后帧记忆，序列结果以跑完为准");
    }
    if (!m_nodePreviewStaleNote.isEmpty())
        text += QStringLiteral("。") + m_nodePreviewStaleNote;
    showStatus(text);
}

void NodeWorkspace::failNodePreviewChain(const QString &reason,
                                         bool recordHash)
{
    m_nodePreviewActive = false;
    m_nodePreviewQueue.clear();
    if (recordHash && !m_nodePreviewCurrent.nodeId.isEmpty()
        && !m_nodePreviewCurrent.hash.isEmpty()) {
        // 同 hash 不重试，防失败刷屏；改参/换帧 hash 变了再算。
        m_nodePreviewFailedHash.insert(m_nodePreviewCurrent.nodeId,
                                       m_nodePreviewCurrent.hash);
        m_nodePreviewFailedReason.insert(m_nodePreviewCurrent.nodeId,
                                         reason);
    }
    // 保留旧预览图：缓存不动，查看器继续显示上一张。
    setNodePreviewFailure(reason, m_viewerNodeId, m_nodePreviewFrame);
    refreshViewer();
}

void NodeWorkspace::onNodePreviewFinished(int id, bool ok,
                                          const QJsonObject &payload)
{
    if (id != m_nodePreviewRequestId)
        return;
    m_nodePreviewRequestId = -1;
    const NodePreviewStep step = m_nodePreviewCurrent;
    const int globalFrame = m_nodePreviewFrame;
    const NodeInstance *node = m_model.node(step.nodeId);

    // 先存这一步结果（hash 对得上才进缓存）：pending 时后续链
    // 丢弃重新规划，这一步算好的不浪费。
    QString storeProblem;
    if (ok && node
        && m_nodePreviewRequestGeneration == m_nodePreviewGeneration) {
        QJsonObject outputs;
        if (step.kind == QStringLiteral("select")) {
            const QString mask =
                payload.value(QStringLiteral("mask")).toString();
            if (mask.isEmpty() || !QFileInfo::exists(mask)) {
                storeProblem = QStringLiteral(
                    "上游「%1」粗选单帧预览没出图，稍后再试。")
                    .arg(node->name);
            } else {
                outputs[QStringLiteral("mask")] = singleEntry(mask);
                outputs[QStringLiteral("origin")] = globalFrame;
                outputs[QStringLiteral("frame_count")] = 1;
            }
        } else if (step.kind == QStringLiteral("roto")) {
            const QString mask =
                payload.value(QStringLiteral("mask")).toString();
            if (mask.isEmpty() || !QFileInfo::exists(mask)) {
                storeProblem = QStringLiteral(
                    "上游「%1」Roto 单帧预览没出图，稍后再试。")
                    .arg(node->name);
            } else {
                outputs[QStringLiteral("alpha")] = singleEntry(mask);
                const QString fg =
                    payload.value(QStringLiteral("fg")).toString();
                if (!fg.isEmpty() && QFileInfo::exists(fg)) {
                    outputs[QStringLiteral("fg")] = singleEntry(fg);
                } else {
                    // 分割预览只回 mask：fg 用素材帧补，alpha
                    // 才是真结果（显示标签靠查看器区分）。
                    const auto input =
                        step.inputNodes.value(QStringLiteral("image"));
                    QJsonObject imageOutputs;
                    if (previewOutputsFor(input.first, globalFrame,
                                          &imageOutputs)) {
                        outputs[QStringLiteral("fg")] = sliceEntry(
                            imageOutputs.value(input.second).toObject(),
                            imageOutputs
                                .value(QStringLiteral("origin"))
                                .toInt(),
                            globalFrame);
                    }
                }
                outputs[QStringLiteral("origin")] = globalFrame;
                outputs[QStringLiteral("frame_count")] = 1;
            }
        } else {
            outputs = normalizePreviewOutputs(payload, globalFrame);
            if (outputs.isEmpty()) {
                storeProblem = QStringLiteral(
                    "「%1」单帧预览没回结果图，稍后再试。")
                    .arg(node->name);
            } else if (node->typeId == QStringLiteral("refine")
                       && !outputsHaveRoute(outputs,
                                            QStringLiteral("fg"))) {
                // 精修桥只回 alpha：fg 补素材输入那一路，查看器
                // 前景视图才有图（标签会带单帧预览后缀）。
                const auto input =
                    step.inputNodes.value(QStringLiteral("image"));
                QJsonObject imageOutputs;
                if (previewOutputsFor(input.first, globalFrame,
                                      &imageOutputs)) {
                    outputs[QStringLiteral("fg")] = sliceEntry(
                        imageOutputs.value(input.second).toObject(),
                        imageOutputs.value(QStringLiteral("origin"))
                            .toInt(),
                        globalFrame);
                }
            }
        }
        if (storeProblem.isEmpty() && !outputs.isEmpty()) {
            m_nodePreviewCache.insert(
                step.nodeId,
                NodePreviewEntry{globalFrame, step.hash, outputs});
            m_nodePreviewFailedHash.remove(step.nodeId);
            m_nodePreviewFailedReason.remove(step.nodeId);
        }
    }

    if (m_nodePreviewPending) {
        m_nodePreviewPending = false;
        m_nodePreviewActive = false;
        m_nodePreviewQueue.clear();
        scheduleNodePreview(0); // 按最新图/帧重新规划
        return;
    }
    if (m_nodePreviewRequestGeneration != m_nodePreviewGeneration) {
        m_nodePreviewActive = false;
        m_nodePreviewQueue.clear();
        return; // 旧代次回包丢弃
    }
    if (!ok) {
        const QString code =
            payload.value(QStringLiteral("code")).toString();
        if (code == QStringLiteral("TASK_ALREADY_RUNNING")
            || code == QStringLiteral("PREVIEW_BUSY")) {
            // 长任务/别的预览在跑：不记失败，稍后重试（长任务
            // 结束的 nodeRunFinished 也会重新触发）。
            m_nodePreviewActive = false;
            m_nodePreviewQueue.clear();
            if (m_nodePreviewBusyRetries < 10) {
                ++m_nodePreviewBusyRetries;
                scheduleNodePreview(500);
            } else {
                setNodePreviewFailure(
                    QStringLiteral(
                        "单帧预览一直忙（有任务或别的预览在跑），"
                        "等它结束会自动再算。"),
                    m_viewerNodeId, globalFrame);
                refreshViewer();
            }
            return;
        }
        const QString message = PageShared::bridgeErrorText(payload);
        failNodePreviewChain(
            QStringLiteral("「%1」单帧预览失败：%2")
                .arg(node ? node->name : step.nodeId, message));
        return;
    }
    if (!storeProblem.isEmpty()) {
        failNodePreviewChain(storeProblem);
        return;
    }
    // 桥 warnings（坏板/非 Final 视图等）上状态栏（S8）：
    // 单帧预览是调参主路径，警告不能只在全段跑时才出现。
    {
        QStringList warnings;
        for (const QJsonValue &item :
             payload.value(QStringLiteral("warnings")).toArray())
            warnings.append(item.toString());
        if (!warnings.isEmpty() && node)
            showStatus(QStringLiteral("「%1」%2")
                           .arg(node->name,
                                warnings.join(QStringLiteral(" "))),
                       true);
    }
    ++m_nodePreviewComputed;
    sendNextNodePreviewStep();
}

QString NodeWorkspace::nodePreviewEmptyText(const NodeInstance &node) const
{
    if ((m_nodePreviewActive || m_nodePreviewScheduled)
        && m_nodePreviewFrame == m_timeline->frame())
        return QStringLiteral("正在自动算单帧预览…");
    if (!m_nodePreviewFailure.isEmpty()
        && m_nodePreviewFailureViewerId == node.id
        && m_nodePreviewFailureFrame == m_timeline->frame())
        return m_nodePreviewFailure;
    return QStringLiteral(
               "「%1」单帧预览暂不可用：先连好上游/选素材，"
               "调参会自动算单帧；看序列效果再点开始跑全段。")
        .arg(node.name);
}

bool NodeWorkspace::nodePreviewExportFile(const NodeInstance &node,
                                          int view, int frame,
                                          const QString &aFile,
                                          QString *bFile,
                                          QString *bLabel) const
{
    if (node.typeId != QStringLiteral("export"))
        return false;
    // 导出没跑过也没有自己的单帧：B 直接看上游前景单帧
    // （Alpha 视图看上游 Alpha），不用先跑导出。
    if (view == 2) {
        *bFile = upstreamFile(node, QStringLiteral("alpha"), frame);
        if (!bFile->isEmpty()) {
            *bLabel = QStringLiteral("Alpha");
            return true;
        }
        return false;
    }
    if (aFile.isEmpty())
        return false;
    *bFile = aFile;
    *bLabel = QStringLiteral("前景");
    return true;
}

} // namespace mattebox::nodes
