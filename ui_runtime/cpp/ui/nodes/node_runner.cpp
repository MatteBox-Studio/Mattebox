// 节点执行器实现。见 node_runner.h。

#include "node_runner.h"

#include "node_prompts.h"

#include "../pages/mattebox_page_utils.h"
#include "../../runtime/mattebox_bridge_client.h"
#include "../../runtime/mattebox_error_log.h"

#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QStandardPaths>

namespace mattebox::nodes {
namespace {

// 不发给桥的参数：界面/预设类，或桥 runner 还没接通的（参数面板里
// 已置灰说明；发过去被忽略等于假装生效，所以不发）。
const QStringList &bridgeParamBlocklist()
{
    static const QStringList keys = {
        QStringLiteral("preset"), // 预设在参数面板套成具体值
        // 只在界面层用：点选即时预览的开关，桥不认识也不用认识。
        QStringLiteral("preview_on_click"),
        QStringLiteral("memory_frames"),
        QStringLiteral("long_term_memory"),
        QStringLiteral("anchor_every_n_frames"),
        QStringLiteral("deflicker_radius"),
    };
    return keys;
}

// 几H几M几S（2026-12-23 Hashimoto：04:28 这种看不明白）。
// 统一走 progress_display 纯逻辑，已用/预计剩余/总耗时同一格式。
QString formatDuration(qint64 ms)
{
    return QString::fromStdString(
        progress_display::formatDurationMs(ms));
}

QString stateText(NodeState state)
{
    switch (state) {
    case NodeState::Idle: return QStringLiteral("还没跑过");
    case NodeState::Dirty: return QStringLiteral("参数/接线改过，需要重跑");
    case NodeState::Running: return QStringLiteral("正在跑");
    case NodeState::Paused: return QStringLiteral("暂停中");
    case NodeState::Done: return QStringLiteral("已算完");
    case NodeState::Failed: return QStringLiteral("上次跑失败了");
    }
    return QString();
}

// outputs 的一路 → {dir, pattern, files, frame_count}（和桥
// node_outputs.sequence_entry 同形状，精修两步合并时本地拼）。
QJsonObject sequenceEntry(const QStringList &files)
{
    QJsonObject entry;
    if (files.isEmpty())
        return entry;
    const QFileInfo first(files.first());
    QString stem = first.completeBaseName();
    QString digits;
    while (!stem.isEmpty() && stem.back().isDigit()) {
        digits.prepend(stem.back());
        stem.chop(1);
    }
    entry[QStringLiteral("dir")] = first.absolutePath();
    entry[QStringLiteral("pattern")] =
        digits.isEmpty() ? first.fileName()
                         : stem + QStringLiteral("%04d.") + first.suffix();
    QJsonArray array;
    for (const QString &file : files)
        array.append(file);
    entry[QStringLiteral("files")] = array;
    entry[QStringLiteral("frame_count")] = files.size();
    return entry;
}

// 结果完整性校验：每一路 files 的帧数记录、首尾帧、每个文件都在
// 才算完整。桥说成功但缺帧时返回中文原因，调用方标脏不标 Done。
// fg/alpha 两路都在时帧数还得一致（精修单帧 alpha 除外：它只有
// 1 帧、fg 是整段，那是正常形状，靠 stage 判断不在这里拦）。
// 序列帧号连续性真查：文件名尾部数字应严格逐帧 +1
// （自然序首尾对得上）。缺号/重号/乱序返回中文原因。
QString sequenceGapProblem(const QStringList &files)
{
    QVector<qint64> numbers;
    for (const QString &file : files) {
        const QString stem = QFileInfo(file).completeBaseName();
        int start = stem.size();
        while (start > 0 && stem.at(start - 1).isDigit())
            --start;
        if (start == stem.size())
            return QString(); // 没帧号的命名不判缺帧
        bool ok = false;
        const qint64 number = stem.mid(start).toLongLong(&ok);
        if (!ok)
            return QString();
        numbers.append(number);
    }
    for (int i = 1; i < numbers.size(); ++i) {
        if (numbers.at(i) == numbers.at(i - 1))
            return QStringLiteral("第 %1 帧号重复了（%2）")
                .arg(i).arg(numbers.at(i));
        if (numbers.at(i) < numbers.at(i - 1))
            return QStringLiteral(
                       "帧号顺序乱了：第 %1 个是 %2，前一个是 %3")
                .arg(i).arg(numbers.at(i)).arg(numbers.at(i - 1));
        if (numbers.at(i) > numbers.at(i - 1) + 1)
            return QStringLiteral("缺帧：%1 后面直接跳到 %2，"
                                  "中间缺 %3 帧")
                .arg(numbers.at(i - 1)).arg(numbers.at(i))
                .arg(numbers.at(i) - numbers.at(i - 1) - 1);
    }
    return QString();
}

QString outputsProblem(const QJsonObject &outputs)
{
    QHash<QString, int> routeCounts;
    for (auto it = outputs.begin(); it != outputs.end(); ++it) {
        if (!it.value().isObject())
            continue;
        const QJsonObject entry = it.value().toObject();
        if (!entry.contains(QStringLiteral("files")))
            continue;
        QStringList files;
        for (const QJsonValue &value :
             entry.value(QStringLiteral("files")).toArray())
            files.append(value.toString());
        if (files.isEmpty())
            return QStringLiteral("「%1」这一路没有文件").arg(it.key());
        const int declared =
            entry.value(QStringLiteral("frame_count")).toInt(-1);
        if (declared >= 0 && declared != files.size())
            return QStringLiteral("「%1」记录 %2 帧，实际只有 %3 个文件")
                .arg(it.key())
                .arg(declared)
                .arg(files.size());
        for (int i = 0; i < files.size(); ++i)
            if (!QFileInfo::exists(files.at(i)))
                return QStringLiteral("「%1」第 %2 个文件不在了：%3")
                    .arg(it.key())
                    .arg(i)
                    .arg(files.at(i));
        // 导出清单可同时含前景、Alpha 和预览视频，每帧有多个文件。
        const QString gap = it.key() == "files" ? QString() : sequenceGapProblem(files);
        if (!gap.isEmpty())
            return QStringLiteral("「%1」这一路%2").arg(it.key(), gap);
        routeCounts.insert(it.key(), files.size());
    }
    const int fg = routeCounts.value(QStringLiteral("fg"), -1);
    const int alpha = routeCounts.value(QStringLiteral("alpha"), -1);
    if (fg > 1 && alpha > 1 && fg != alpha)
        return QStringLiteral("前景 %1 帧、Alpha %2 帧，对不上")
            .arg(fg)
            .arg(alpha);
    return QString();
}

QStringList expandPattern(const QString &pattern)
{
    // pattern 形如 /dir/alpha_%04d.png：按帧号从 0 往上数到断号为止
    // （和桥 _expand_pattern 同口径，不用裸 glob 数备份文件）。
    QStringList files;
    for (int i = 0;; ++i) {
        const QString path = PageShared::frameFileName(pattern, i);
        if (!QFileInfo::exists(path))
            break;
        files.append(path);
    }
    return files;
}

} // namespace

NodeRunner::NodeRunner(GraphModel *model, MatteboxBridgeClient *bridge,
                       QObject *parent)
    : QObject(parent), m_model(model), m_bridge(bridge)
{
    const QString docs =
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_baseDir = QDir(docs.isEmpty() ? QDir::homePath() : docs)
                    .filePath(QStringLiteral("MatteBox"));
    connect(m_bridge, &MatteboxBridgeClient::requestFinished, this,
            &NodeRunner::onRequestFinished);
    connect(m_bridge, &MatteboxBridgeClient::bridgeEvent, this,
            &NodeRunner::onBridgeEvent);
    connect(m_bridge, &MatteboxBridgeClient::pauseFinished, this,
            &NodeRunner::onPauseFinished);
    connect(m_bridge, &MatteboxBridgeClient::stopFinished, this,
            &NodeRunner::onStopFinished);
    // 进度心跳：运行中每秒重发状态，已用持续走、百分比平滑推进，
    // 不等桥的稀疏事件（见 onProgressHeartbeat）。
    m_progressHeartbeat = new UiSchedule(
        this, [this] { onProgressHeartbeat(); }, true);
}

void NodeRunner::setProjectBaseDir(const QString &dir)
{
    if (!dir.isEmpty())
        m_baseDir = dir;
}

QString NodeRunner::nodeOutDir(const QString &nodeId) const
{
    const NodeInstance *node = m_model ? m_model->node(nodeId) : nullptr;
    const QString type = node ? node->typeId : QStringLiteral("node");
    return QDir(m_baseDir)
        .filePath(QStringLiteral("mattebox_out/%1_%2").arg(nodeId, type));
}

QString NodeRunner::previewOutDir(const QString &nodeId) const
{
    return nodeOutDir(nodeId) + QStringLiteral("_preview");
}

bool NodeRunner::inputFrameInfo(const NodeInstance &node, int frame,
                                QString *frameDir, QImage *frameImage,
                                QString *problem) const
{
    QStringList visited;
    const Upstream up = resolveUpstream(
        node, QStringLiteral("image"), &visited);
    if (!up.connected) {
        *problem = QStringLiteral(
                       "「%1」的素材口没接上游：把导入节点（或色彩节点）"
                       "的图接到它的橙色素材口，跑完上游再打点。")
                       .arg(node.name);
        return false;
    }
    if (up.files.isEmpty()) {
        *problem = QStringLiteral(
                       "「%1」的素材口上游「%2」还没有结果：先点「%2」上的"
                       "开始跑完，再来打点预览。")
                       .arg(node.name, up.nodeName);
        return false;
    }
    const QString file = up.files.at(qBound(0, frame, up.files.size() - 1));
    if (!QFileInfo::exists(file)) {
        *problem = QStringLiteral("「%1」要看的那一帧不在了：%2\n"
                                  "重新跑一次上游「%3」。")
                       .arg(node.name, file, up.nodeName);
        return false;
    }
    *frameDir = QFileInfo(file).absolutePath();
    *frameImage = QImage(file);
    problem->clear();
    return true;
}

NodeRunner::Upstream NodeRunner::upstreamFor(const NodeInstance &node,
                                             const QString &portId) const
{
    Upstream up;
    for (const Connection &conn : m_model->connections()) {
        if (conn.toNode != node.id || conn.toPort != portId)
            continue;
        up.connected = true;
        up.nodeId = conn.fromNode;
        up.fromPort = conn.fromPort;
        const NodeInstance *from = m_model->node(conn.fromNode);
        if (!from)
            return up;
        up.nodeName = from->name;
        up.entry = from->outputs.value(conn.fromPort).toObject();
        up.origin = from->outputs.value("origin").toInt();
        up.fps = from->outputs.value("fps").toDouble(up.source().value("fps").toDouble());
        const QString dir =
            up.entry.value(QStringLiteral("dir")).toString();
        const QString pattern =
            up.entry.value(QStringLiteral("pattern")).toString();
        up.pattern = dir.isEmpty() || pattern.contains(QLatin1Char('/'))
                         ? pattern
                         : QDir(dir).filePath(pattern);
        for (const QJsonValue &value :
             up.entry.value(QStringLiteral("files")).toArray())
            up.files.append(value.toString());
        if (up.pattern.isEmpty() && up.source().value(
                QStringLiteral("sequence")).toBool()) {
            // 导入节点的序列输出只有 source{path,prefix,codec}，
            // 没有 dir/pattern/files：下游（抠像/自动抠像/擦除）
            // 拿不到帧 pattern 就跑不起来，这里补出来。
            const QJsonObject src = up.source();
            const QString ext = src.value(QStringLiteral("codec"))
                .toString(QStringLiteral("png"));
            // path 可能是文件夹，也可能是序列里选中的一帧文件：
            // 是文件就取它所在目录，别拼成 文件名/前缀%04d。
            const QFileInfo srcInfo(
                src.value(QStringLiteral("path")).toString());
            const QString srcDir = srcInfo.isDir()
                ? srcInfo.absoluteFilePath()
                : srcInfo.absolutePath();
            up.pattern = QDir(srcDir)
                .filePath(src.value(QStringLiteral("prefix")).toString()
                          + QStringLiteral("%04d.") + ext);
            if (up.files.isEmpty())
                up.files = expandPattern(up.pattern);
        }
        return up;
    }
    return up;
}

void NodeRunner::setTimelineRange(int inFrame, int outFrame,
                                  bool hasRange)
{
    m_timelineIn = qMax(0, inFrame);
    m_timelineOut = outFrame;
    m_timelineHasRange = hasRange;
}

NodeRunner::Upstream NodeRunner::resolveUpstream(
    const NodeInstance &node, const QString &portId,
    QStringList *visited) const
{
    Upstream up = upstreamFor(node, portId);
    if (!up.connected)
        return up;
    const NodeInstance *from = m_model->node(up.nodeId);
    if (!from || !from->passThrough || !from->type())
        return up;
    // 真直通：被直通节点的输出口对应哪个输入口，按端口
    // 语义打分挑（主图→主图、蒙版→蒙版），递归解析到
    // 真正算出结果的那个上游。防环：访问过的直通节点
    // 不再进。
    if (visited->contains(from->id))
        return up;
    visited->append(from->id);
    const PortDef *outPort = from->type()->outputPort(up.fromPort);
    const NodeInstance *target = &node;
    const PortDef *downIn = target->type()
        ? target->type()->inputPort(portId) : nullptr;
    if (!outPort || !downIn)
        return up;
    QString bestInput;
    int bestScore = -1000;
    for (const Connection &conn : m_model->connections()) {
        if (conn.toNode != from->id)
            continue;
        const NodeInstance *src = m_model->node(conn.fromNode);
        const PortDef *srcOut = src && src->type()
            ? src->type()->outputPort(conn.fromPort) : nullptr;
        const PortDef *delIn = from->type()->inputPort(conn.toPort);
        if (!srcOut || !delIn)
            continue;
        const int score =
            bridgePairScore(*srcOut, *delIn, *outPort, *downIn);
        if (score > bestScore) {
            bestScore = score;
            bestInput = conn.toPort;
        }
    }
    if (bestInput.isEmpty() || bestScore <= -1000)
        return up; // 直通但没接输入：validateInputs 会报清
    return resolveUpstream(*from, bestInput, visited);
}

QString NodeRunner::validateInputs(
    const NodeInstance &node, QHash<QString, Upstream> *inputs)
{
    const NodeTypeDef *type = node.type();
    if (!type)
        return QStringLiteral("不认识这个节点类型：%1。").arg(node.typeId);
    for (const PortDef &port : type->inputs) {
        QStringList visited;
        const Upstream up = resolveUpstream(node, port.id, &visited);
        inputs->insert(port.id, up);
        if (!up.connected) {
            if (!port.optional)
                return QStringLiteral(
                           "「%1」的「%2」口还没连线：先把上游节点的输出"
                           "接到这个口，再点开始。")
                    .arg(node.name, port.name);
            continue;
        }
        const NodeInstance *from = m_model->node(up.nodeId);
        if (!from)
            return QStringLiteral("「%1」的「%2」口连的上游节点不见了，"
                                  "重新连一次线。")
                .arg(node.name, port.name);
        if (from->passThrough)
            return QStringLiteral(
                       "上游「%1」是直通（Pass Through），但它对应"
                       "的输入口没接上游结果，直通不过来。给「%1」"
                       "接好输入，或选中它按直通快捷键恢复计算"
                       "并跑完，再跑「%2」。")
                .arg(from->name, node.name);
        if (from->state == NodeState::Done && !up.source().isEmpty() && up.count() > 0) {
            if (!QFileInfo::exists(up.source().value(QStringLiteral("path")).toString()))
                return QStringLiteral("原始素材找不到了，请重新选择素材。");
            continue;
        }
        if (from->state != NodeState::Done || up.files.isEmpty()) {
            // 可选口连着还没跑的上游：当没连处理（桥自动生成
            // 蒙版/hint），不逼用户先跑上游或断线。
            // 例外（2026-12-22 Hashimoto 实测）：边缘收缩/扩张的
            // fg/alpha 是主输入、只是二选一才标可选。连了却把
            // 连线吞掉，下游会误报「两个口都没接」，明明线在。
            // 这两口连了就必须等上游结果，报错点名上游没跑。
            const bool mainRoute = node.typeId == QStringLiteral("erodeDilate")
                && (port.id == QStringLiteral("fg")
                    || port.id == QStringLiteral("alpha"));
            if (port.optional && !mainRoute) {
                inputs->insert(port.id, Upstream());
                continue;
            }
            return QStringLiteral(
                       "上游「%1」%2：「%3」的「%4」口要它的结果，"
                       "先点「%1」上的开始跑完它，再跑这个节点。")
                .arg(from->name, stateText(from->state), node.name,
                     port.name);
        }
        // 首帧/尾帧/帧数都查：只查首帧会把截断的序列当完整结果
        // 喂下去，下游算到一半才崩。缺帧把上游标脏，提示重跑。
        const int declared =
            up.entry.value(QStringLiteral("frame_count")).toInt(-1);
        QString missing;
        if (declared >= 0 && declared != up.files.size())
            missing = QStringLiteral("记录里 %1 帧，文件列表只有 %2 个")
                          .arg(declared)
                          .arg(up.files.size());
        else if (!QFileInfo::exists(up.files.first()))
            missing = QStringLiteral("首帧文件不在了：%1")
                          .arg(up.files.first());
        else if (!QFileInfo::exists(up.files.last()))
            missing = QStringLiteral("尾帧文件不在了：%1")
                          .arg(up.files.last());
        else
            missing = sequenceGapProblem(up.files);
        if (!missing.isEmpty()) {
            m_model->markDirtyFrom(from->id);
            return QStringLiteral(
                       "上游「%1」的结果缺帧（%2），已把它标脏。"
                       "先重跑「%1」补全，再跑「%3」。")
                .arg(from->name, missing, node.name);
        }
    }
    return QString();
}

bool NodeRunner::buildParams(const NodeInstance &node,
                             const QHash<QString, Upstream> &inputs,
                             QString *method, QJsonObject *params,
                             QString *error, const BuildOptions &options)
{
    const bool preview = options.preview;
    const NodeTypeDef *type = node.type();
    *method = type->bridgeMethod;
    QJsonObject p = node.params;
    for (const QString &key : bridgeParamBlocklist())
        p.remove(key);
    p[QStringLiteral("node_id")] = node.id;
    // 日志键统一：桥按 window 写 logs/<window>.log，导出按 typeId
    // 经映射找同一文件，所以发中文类型名，不发节点名（抠像1）。
    p[QStringLiteral("window")] = MatteBoxErrorLog::windowName(node.typeId);
    // 单帧预览写独立目录，绝不覆盖正式整段结果。
    const QString outDir = preview ? previewOutDir(node.id)
                                   : nodeOutDir(node.id);
    p[QStringLiteral("out_dir")] = outDir;
    if (preview && (node.typeId == QStringLiteral("matte")
                    || node.typeId == QStringLiteral("autoMatte"))
        && p.contains(QStringLiteral("warmup"))) {
        // 时序模型单帧没有前后帧记忆，预热帧数封顶，免得为一帧
        // 预览白算十帧预热（序列结果以跑完为准，界面会注明）。
        p[QStringLiteral("warmup")] =
            qMin(p.value(QStringLiteral("warmup")).toInt(0), 2);
    }

    const auto input = [&inputs](const char *port) {
        return inputs.value(QString::fromLatin1(port));
    };
    const auto unsupported = [&node, error](const QString &what) {
        *error = QStringLiteral(
                     "「%1」的%2连了，但这个节点暂时不支持它（色彩/合成"
                     "节点支持效果蒙版）。先断开这条线再跑，免得以为"
                     "生效了其实没生效。")
                     .arg(node.name, what);
        return false;
    };

    QJsonObject sources;
    for (auto it = inputs.cbegin(); it != inputs.cend(); ++it)
        if (!it->source().isEmpty())
            sources.insert(it.key(), it->source());
    // 预览不写 sources：上游已是单帧文件/整段 pattern，桥按
    // pattern + 窗口切当前帧，不再走视频源透传（免得它把整段
    // 视频当输入重算）。timeline_in/out + input_origins 照常发。
    if (!sources.isEmpty() && !preview)
        p[QStringLiteral("sources")] = sources;
    // 每个输入口第 0 个文件对应的时间线全局帧号：多路输入（粗蒙版/
    // 前景/效果蒙版）各自的编号起点可能不同，桥按这个把同一段全局
    // 范围切到每一路自己的下标，别拿主输入的下标硬套。
    QJsonObject origins;
    for (auto it = inputs.cbegin(); it != inputs.cend(); ++it)
        if (it->connected)
            origins.insert(it.key(), it->origin);
    if (!origins.isEmpty())
        p[QStringLiteral("input_origins")] = origins;
    const auto primary = node.typeId == "merge" ? input("background")
        : node.typeId == "cleanplate" ? input("image")
        : node.typeId == "refine"
              ? (input("mask").connected ? input("mask") : input("image"))
        : node.typeId == "export" || node.typeId == "erodeDilate"
              ? (input("fg").connected ? input("fg") : input("alpha"))
        : input("image");
    m_outputOrigin = primary.origin;
    m_inputFps = primary.fps;
    if (primary.connected && !preview) {
        p["input_origin"] = primary.origin;
        p["input_count"] = primary.count();
    }
    const bool exporting = node.typeId == "export";
    // 时间线入/出点是工程渲染范围：所有按序列跑的节点都只算这一段
    // （CC 2026-12-16：粗选/色彩/合成以前整段跑，入/出点不起作用）。
    // 抠像/CorridorKey/导出本来就走这条；粗选跟踪在桥里按窗口跟，
    // 色彩/合成在桥里按窗口切输入；输出都从 0 重新编号，帧号起点
    // 记在节点结果的 origin 里。
    const bool sequenceNode =
        exporting || node.typeId == "matte" || node.typeId == "corridorkey"
        || node.typeId == "cleanplate"
        || node.typeId == "deltaKeyer"
        || node.typeId == "rotoBrush"
        || node.typeId == "select" || node.typeId == "merge"
        || node.typeId == "refine"
        || node.typeId == "colorCorrector" || node.typeId == "colorSpace"
        || node.typeId == "gamut" || node.typeId == "ocioColorSpace"
        || node.typeId == "autoMatte" || node.typeId == "refFrame"
        || node.typeId == "inpaint"
        || node.typeId == "erodeDilate"
        || node.typeId == "copycatInference";
    if (sequenceNode) {
        // 单帧预览：窗口收成当前全局帧一帧（入=出=globalFrame），
        // 不看时间线入/出点——看哪一帧就算哪一帧。
        const int in = preview ? options.globalFrame
            : m_timelineHasRange ? m_timelineIn : (exporting ? p.value("in_frame").toInt() : 0);
        const int out = preview ? options.globalFrame
            : m_timelineHasRange ? m_timelineOut : (exporting ? p.value("out_frame").toInt(-1) : -1);
        const int first = qMax(0, in - primary.origin);
        const int last = out < 0 ? primary.count() - 1 : qMin(primary.count() - 1, out - primary.origin);
        if (primary.connected && first > last) {
            *error = preview
                ? tr("第 %1 帧不在上游结果范围 %2–%3 内，单帧预览算不了这一帧。")
                      .arg(options.globalFrame).arg(primary.origin)
                      .arg(primary.origin + primary.count() - 1)
                : tr("时间线入点和出点与素材范围 %1–%2 没有交集，请调整范围。")
                      .arg(primary.origin).arg(primary.origin + primary.count() - 1);
            return false;
        }
        p[exporting ? "in_frame" : "start_frame"] = first;
        p[exporting ? "out_frame" : "end_frame"] = last;
        // 全局范围原样发一份：多路输入的节点（粗蒙版/前景/效果蒙版）
        // 各有自己的 origin，桥按 origin 各切各的，不能共用主输入下标。
        p[QStringLiteral("timeline_in")] = in;
        p[QStringLiteral("timeline_out")] = out;
        m_outputOrigin += first;
    }
    if (node.typeId == QStringLiteral("loader")) {
        p[QStringLiteral("direct_source")] = true;
        const auto effect = input("effect_mask");
        if (!effect.files.isEmpty()) {
            p["effect_files"] = QJsonArray::fromStringList(effect.files);
            p["effect_origin"] = effect.origin;
        }
        if (p.value(QStringLiteral("path")).toString().isEmpty()) {
            *error = QStringLiteral(
                         "「%1」还没选素材：选中它，在右边参数里选视频"
                         "文件或图片序列文件夹，再点开始。")
                         .arg(node.name);
            return false;
        }
    } else if (node.typeId == QStringLiteral("select")) {
        if (input("effect_mask").connected)
            return unsupported(QStringLiteral("效果蒙版口"));
        if (input("mask").connected)
            return unsupported(QStringLiteral("初始蒙版口"));
        const Upstream image = input("image");
        const QVector<PromptFrame> prompts = activePrompts(p);
        if (prompts.isEmpty()) {
            *error = QStringLiteral(
                         "「%1」缺少提示。请在查看器打点、框选，或选用 SAM3 系列输入文字。")
                         .arg(node.name);
            return false;
        }
        for (const PromptFrame &entry : prompts) {
            if (entry.frame < 0 || entry.frame >= image.count()) {
                *error = QStringLiteral(
                             "第 %1 帧有提示，但上游素材只有 %2 帧"
                             "（0 到 %3）。先把那帧的提示清掉，或重跑"
                             "上游补齐帧。")
                             .arg(entry.frame)
                             .arg(image.count())
                             .arg(image.count() - 1);
                return false;
            }
        }
        // sam2Track 要帧文件夹（frame_%04d.png）：上游图像路就是这个
        // 命名（导入/色彩/合成节点都这么写）。
        if (image.source().isEmpty()) {
            p[QStringLiteral("frame_dir")] = QFileInfo(image.files.first()).absolutePath();
            const QImage first(image.files.first());
            if (!first.isNull()) {
                p[QStringLiteral("video_width")] = first.width();
                p[QStringLiteral("video_height")] = first.height();
            }
        }
        // 跟踪起点必须是打点帧：播放头停在无提示帧时吸附到最近
        // 打点帧（SAM3.1 从无提示帧传播会报 No existing output，
        // 不该靠用户记着挪指针）。±1 步进靠旧结果种子，保留播放头。
        p[QStringLiteral("prompts")] = promptsToJson(prompts);
        int start = prompts.first().frame;
        for (const auto &entry : prompts)
            if (entry.frame == p.value("frame_idx").toInt(-1)) start = entry.frame;
        const int requested =
            m_trackOptions.value("track_start").toInt(start);
        if (m_trackOptions.value("track_step").toBool()) {
            start = requested;
        } else {
            start = prompts.first().frame;
            for (const auto &entry : prompts)
                if (qAbs(entry.frame - requested) < qAbs(start - requested))
                    start = entry.frame;
        }
        p["frame_idx"] = start;
        p["track_start"] = start;
        p["track_step"] = m_trackOptions.value("track_step").toBool();
        if (m_trackOptions.contains("track_direction"))
            p["track_direction"] = m_trackOptions.value("track_direction");
        p["previous_track"] = node.outputs.value("tracking").toObject();
        p.remove(QStringLiteral("points"));
        p.remove(QStringLiteral("labels"));
        p.remove(QStringLiteral("box"));
    } else if (node.typeId == QStringLiteral("rotoBrush")) {
        if (input("effect_mask").connected)
            return unsupported(QStringLiteral("效果蒙版口"));
        const Upstream image = input("image");
        // 视频源走 run_with_sources 透传 video_source；序列输入回退帧文件夹。
        if (image.source().isEmpty() && !image.files.isEmpty())
            p[QStringLiteral("frame_dir")] = QFileInfo(image.files.first()).absolutePath();
        // 冻结要把跟踪记录原样带回 outputs（时间轴锚点/跟丢标记不丢）。
        if (node.outputs.contains(QStringLiteral("tracking")))
            p[QStringLiteral("tracking")] = node.outputs.value(QStringLiteral("tracking"));
    } else if (node.typeId == QStringLiteral("matte")) {
        if (input("effect_mask").connected)
            return unsupported(QStringLiteral("效果蒙版口"));
        const Upstream image = input("image");
        const Upstream mask = input("mask");
        const QString matteModel = p.value(QStringLiteral("model")).toString();
        const bool legacyMatte = matteModel == QStringLiteral("matanyone")
            || matteModel == QStringLiteral("matanyone2") || matteModel.isEmpty();
        if (legacyMatte && image.source().isEmpty() && !QFileInfo(image.pattern).fileName().startsWith(
                QStringLiteral("frame_"))) {
            *error = QStringLiteral(
                         "「%1」的素材口接的不是帧序列（%2）：抠像要 "
                         "frame_ 帧序列。中间加一个导入/色彩节点转一下，"
                         "再连过来。")
                         .arg(node.name, image.pattern);
            return false;
        }
        // 序列输入：frame_dir + 整段范围，桥会把帧拼成临时视频喂
        // MatAnyone2（和老抠像页截取段同一条路）。
        p[QStringLiteral("video")] = QString();
        p[QStringLiteral("image_pattern")] = image.pattern;
        // 预览不发 sources，素材只能走帧文件：source 还在也给 frame_dir。
        if ((preview || image.source().isEmpty()) && !image.files.isEmpty())
            p[QStringLiteral("frame_dir")] = QFileInfo(image.files.first()).absolutePath();
        if (mask.connected) {
            const int maskFrame = mask.count() == 1 ? 0 : m_outputOrigin - mask.origin;
            if (maskFrame < 0 || maskFrame >= mask.count()) {
                *error = tr("全局第 %1 帧没有起始蒙版，请检查蒙版范围。").arg(m_outputOrigin);
                return false;
            }
            p["mask"] = mask.files.value(maskFrame);
        } else {
            p["mask"] = QString(); // 没连蒙版：桥自动生成首帧蒙版
        }
        if (!p.contains(QStringLiteral("fps")))
            p[QStringLiteral("fps")] = image.fps > 0 ? image.fps : 25.0;
    } else if (node.typeId == QStringLiteral("corridorkey")) {
        if (input("effect_mask").connected)
            return unsupported(QStringLiteral("效果蒙版口"));
        const Upstream image = input("image");
        const Upstream mask = input("mask");
        p[QStringLiteral("image_pattern")] = image.pattern;
        p[QStringLiteral("mask_pattern")] = mask.pattern;
    } else if (node.typeId == QStringLiteral("refine")) {
        if (input("effect_mask").connected)
            return unsupported(QStringLiteral("效果蒙版口"));
        const Upstream image = input("image");
        const Upstream mask = input("mask");
        // 预览算查看器当前帧，不看参数里的关键帧：frame 换算成
        // 蒙版（没连蒙版时素材）序列内的下标。
        const int frame = preview
            ? options.globalFrame
                  - (mask.connected ? mask.origin : image.origin)
            : p.value(QStringLiteral("frame")).toInt(0);
        const int imageFrame = mask.connected
            ? mask.origin + frame - image.origin : frame;
        const int globalFrame = mask.connected ? mask.origin + frame
                                               : image.origin + frame;
        if (!preview && m_timelineHasRange
            && (globalFrame < m_timelineIn || globalFrame > m_timelineOut)) {
            *error = tr("精修关键帧（全局第 %1 帧）不在时间线入/出点"
                        "范围（第 %2–%3 帧）内，请调整关键帧或范围。")
                .arg(globalFrame).arg(m_timelineIn).arg(m_timelineOut);
            return false;
        }
        if (frame < 0 || (mask.connected && frame >= mask.count())
            || imageFrame < 0 || imageFrame >= image.count()) {
            *error = preview
                ? QStringLiteral(
                      "第 %1 帧不在上游结果里：素材 %2 帧、蒙版 %3 帧，"
                      "单帧预览算不了这一帧。")
                      .arg(options.globalFrame)
                      .arg(image.count())
                      .arg(mask.count())
                : QStringLiteral(
                      "关键帧 %1 超出范围：素材 %2 帧、蒙版 %3 帧。"
                      "在右边参数里改关键帧。")
                      .arg(frame)
                      .arg(image.count())
                      .arg(mask.count());
            return false;
        }
        const QString refinedDir =
            QDir(outDir).filePath(QStringLiteral("refined"));
        QDir().mkpath(refinedDir);
        // 精修模式：全序列逐帧（默认）/ 只修关键帧。旧工程只有
        // apply_to_sequence：true 按全序列修（修硬边根因），
        // false 按只修关键帧。预览恒单帧。
        QString refineMode = p.value(QStringLiteral("refine_mode"))
                                 .toString(QStringLiteral("sequence"));
        if (!p.contains(QStringLiteral("refine_mode"))
            && p.contains(QStringLiteral("apply_to_sequence"))
            && !p.value(QStringLiteral("apply_to_sequence")).toBool(true))
            refineMode = QStringLiteral("keyframe");
        if (preview)
            refineMode = QStringLiteral("keyframe");
        p[QStringLiteral("refine_mode")] = refineMode;
        if (refineMode == QStringLiteral("sequence")) {
            p[QStringLiteral("image_pattern")] = image.pattern;
            p[QStringLiteral("mask_pattern")] =
                mask.connected ? mask.pattern : QString();
        }
        p[QStringLiteral("image")] = image.files.value(imageFrame);
        p[QStringLiteral("source_frame")] = frame;
        p[QStringLiteral("mask")] = mask.connected
            ? mask.files.value(frame) : QString();
        const QString outPath =
            QDir(refinedDir)
                .filePath(PageShared::frameFileName(
                    QStringLiteral("alpha_%04d.png"), frame));
        p[QStringLiteral("out")] = outPath;
        // 撤销备份在精修之前做（老精修页同一规矩）；预览写的是
        // _preview 目录里的临时帧，不备份、不合并回序列。
        if (!preview && QFileInfo::exists(outPath)) {
            QFile::remove(outPath + QStringLiteral(".bak"));
            QFile::copy(outPath, outPath + QStringLiteral(".bak"));
        }
        // 画笔 trimap 覆盖层：查看器画笔存在节点正式输出目录下；
        // 预览时工作区把当前帧覆盖层对齐帧名放进 _preview/trimap
        // （单帧蒙版下标是 0、覆盖层按时间线本地帧命名），先看那里。
        QString overlay =
            QDir(outDir).filePath(QStringLiteral("trimap/%1").arg(
                PageShared::frameFileName(
                    QStringLiteral("trimap_overlay_%04d.png"), frame)));
        if (!QFileInfo::exists(overlay)) {
            overlay = QDir(nodeOutDir(node.id))
                          .filePath(QStringLiteral("trimap/%1").arg(
                              PageShared::frameFileName(
                                  QStringLiteral(
                                      "trimap_overlay_%04d.png"),
                                  frame)));
        }
        if (QFileInfo::exists(overlay))
            p[QStringLiteral("trimap_overlay")] = overlay;
        // 第二步合并要用的上下文。
        // 只修关键帧的合并底：优先抠像节点的软 alpha，绝不用
        // 粗选硬 mask 当底（2026-12-20 硬边根因）。图里没有
        // 抠像结果时才退回蒙版输入，并在状态里明说。
        QString mergeBase = mask.connected ? mask.pattern : image.pattern;
        QString mergeBaseName = mask.connected
            ? QStringLiteral("蒙版输入") : QStringLiteral("素材");
        if (m_model) {
            for (const NodeInstance &other : m_model->nodes()) {
                if (other.typeId != QStringLiteral("matte"))
                    continue;
                const QJsonObject entry = other.outputs
                    .value(QStringLiteral("alpha")).toObject();
                const QString dir =
                    entry.value(QStringLiteral("dir")).toString();
                const QString pattern =
                    entry.value(QStringLiteral("pattern")).toString();
                if (!pattern.isEmpty()) {
                    mergeBase = dir.isEmpty()
                        || pattern.contains(QLatin1Char('/'))
                        ? pattern : QDir(dir).filePath(pattern);
                    mergeBaseName = other.name + QStringLiteral("的软 Alpha");
                    break;
                }
            }
        }
        m_refineContext = QJsonObject{
            {QStringLiteral("alpha_pattern"), mergeBase},
            {QStringLiteral("merge_base_name"), mergeBaseName},
            {QStringLiteral("refine_mode"), refineMode},
            {QStringLiteral("fg_pattern"), image.pattern},
            {QStringLiteral("refined_dir"), refinedDir},
            {QStringLiteral("out_dir"), outDir},
            {QStringLiteral("apply"),
             !preview && refineMode == QStringLiteral("keyframe")
                 && mask.connected && mask.count() > 1},
            {"input_origin", mask.connected ? mask.origin : image.origin},
            {"input_count", mask.connected ? mask.count() : image.count()},
            {"start_frame", p.value("start_frame").toInt(0)},
            {"end_frame", p.value("end_frame").toInt(-1)},
            {QStringLiteral("frame"), frame},
            {QStringLiteral("image_file"), image.files.value(imageFrame)},
            {QStringLiteral("sources"), sources},
        };
        if (!m_refineContext.value("apply").toBool()
            && refineMode != QStringLiteral("sequence"))
            m_outputOrigin = globalFrame;
        p.remove(QStringLiteral("frame"));
        p.remove(QStringLiteral("apply_to_sequence"));
    } else if (node.typeId == QStringLiteral("autoMatte")
               || node.typeId == QStringLiteral("refFrame")
               || node.typeId == QStringLiteral("inpaint")) {
        if (input("effect_mask").connected)
            return unsupported(QStringLiteral("效果蒙版口"));
        p[QStringLiteral("image_pattern")] = input("image").pattern;
        p[QStringLiteral("mask_pattern")] = input("mask").connected
            ? input("mask").pattern : QString();
        p[QStringLiteral("background_pattern")] =
            input("background").connected ? input("background").pattern
                                          : QString();
    } else if (node.typeId == QStringLiteral("export")) {
        p[QStringLiteral("fg_pattern")] = input("fg").pattern;
        p[QStringLiteral("alpha_pattern")] = input("alpha").pattern;
        // 导出目录：参数里填了就用填的，没填用节点自己的输出目录，
        // 不偷偷写到素材旁边。
        const QString userDir =
            node.params.value(QStringLiteral("out_dir")).toString();
        p[QStringLiteral("out_dir")] = userDir.isEmpty() ? outDir : userDir;
    } else if (node.typeId == QStringLiteral("erodeDilate")) {
        // fg/alpha 分路：接了哪条传哪条，没接不传（桥侧不出那条）；
        // 两条都没接直接报错，不跑空任务。
        if (!input("fg").connected && !input("alpha").connected) {
            *error = QStringLiteral(
                         "「%1」的 fg 和 alpha 两个口都没接：至少接一条"
                         "路径（只接 alpha 就只出 alpha），接上并跑"
                         "上游再来。")
                         .arg(node.name);
            return false;
        }
        if (input("fg").connected)
            p[QStringLiteral("fg_pattern")] = input("fg").pattern;
        if (input("alpha").connected)
            p[QStringLiteral("alpha_pattern")] = input("alpha").pattern;
        if (input("strength").connected)
            p[QStringLiteral("strength_pattern")] =
                input("strength").pattern;
        if (input("effect_mask").connected)
            p[QStringLiteral("effect_mask_pattern")] =
                input("effect_mask").pattern;
    } else if (node.typeId == QStringLiteral("copycatTrain")) {
        // 样本训练：三路 pattern + 节点名（数据目录/检查点命名用）。
        // 样本帧号是时间线全局帧，桥按 input_origins 换算各路下标。
        p[QStringLiteral("image_pattern")] = input("image").pattern;
        p[QStringLiteral("ground_truth_pattern")] =
            input("ground_truth").pattern;
        // 防呆（2026-12-19 Hashimoto 实测）：灰度 mask 的真
        // alpha 在 RGB 里、文件 A 通道全 255，导入节点 Alpha
        // 口输出的是全白 A 通道，接 Ground Truth 会报全白。
        // GT 接的是导入节点 Alpha 口时，改读同一批文件的
        // image 路（去掉 source 的 channel='alpha'，pattern
        // 换 image 路），桥 _alpha_of 照常提取 RGB 灰度，
        // 两种接法结果一致。只对导入节点映射：抠像等节点
        // 输出的真 alpha 文件接 GT 不受影响。
        const Upstream gt = input("ground_truth");
        const NodeInstance *gtFrom =
            m_model ? m_model->node(gt.nodeId) : nullptr;
        if (gtFrom
            && gtFrom->typeId == QStringLiteral("loader")
            && gt.fromPort == QStringLiteral("alpha")) {
            QJsonObject sourcesObj =
                p.value(QStringLiteral("sources")).toObject();
            QJsonObject gtSource = sourcesObj
                .value(QStringLiteral("ground_truth")).toObject();
            if (!gtSource.isEmpty()) {
                gtSource.remove(QStringLiteral("channel"));
                sourcesObj[QStringLiteral("ground_truth")] =
                    gtSource;
                p[QStringLiteral("sources")] = sourcesObj;
            }
            const QJsonObject imageEntry = gtFrom->outputs
                .value(QStringLiteral("image")).toObject();
            const QString dir = imageEntry
                .value(QStringLiteral("dir")).toString();
            const QString pattern = imageEntry
                .value(QStringLiteral("pattern")).toString();
            const QString imagePattern =
                dir.isEmpty() || pattern.contains(QLatin1Char('/'))
                    ? pattern
                    : QDir(dir).filePath(pattern);
            if (!imagePattern.isEmpty())
                p[QStringLiteral("ground_truth_pattern")] =
                    imagePattern;
        }
        if (input("preview").connected)
            p[QStringLiteral("preview_pattern")] =
                input("preview").pattern;
        // 稀疏上游发实际帧号给桥按帧号取样（不能按下标）。
        for (const char *port : {"image", "ground_truth", "preview"}) {
            const Upstream up = input(port);
            const QJsonArray present = up.entry
                .value(QStringLiteral("present_frames")).toArray();
            if (up.entry.value(QStringLiteral("sparse")).toBool()
                && !present.isEmpty())
                p[QStringLiteral("%1_present_frames")
                      .arg(QString::fromLatin1(port))] = present;
        }
        p[QStringLiteral("node_name")] = node.name;
        p.remove(QStringLiteral("loss_smoothness"));
        p.remove(QStringLiteral("loss_log_scale"));
        p.remove(QStringLiteral("loss_show_original"));
    } else if (node.typeId == QStringLiteral("copycatInference")) {
        p[QStringLiteral("image_pattern")] = input("image").pattern;
        if (input("effect_mask").connected)
            p[QStringLiteral("effect_mask_pattern")] =
                input("effect_mask").pattern;
    } else if (node.typeId == QStringLiteral("merge")) {
        p[QStringLiteral("background_pattern")] =
            input("background").pattern;
        p[QStringLiteral("foreground_pattern")] =
            input("foreground").pattern;
        if (input("effect_mask").connected)
            p[QStringLiteral("effect_mask_pattern")] =
                input("effect_mask").pattern;
    } else if (node.typeId == QStringLiteral("cleanplate")) {
        const Upstream image = input("image");
        p[QStringLiteral("image_pattern")] = image.pattern;
        // 单帧预览窗口只有当前帧，Hold 定格帧在窗口外：把上游
        // 原片源给桥按源取定格帧（M3，GUI 实测补）。
        if (preview
            && p.value(QStringLiteral("time_mode")).toString()
                   == QStringLiteral("hold_frame")
            && !image.source().isEmpty())
            p[QStringLiteral("hold_source")] = image.source();
        if (input("garbage_mask").connected)
            p[QStringLiteral("garbage_pattern")] = input("garbage_mask").pattern;
        if (input("effect_mask").connected)
            p[QStringLiteral("effect_mask_pattern")] =
                input("effect_mask").pattern;
    } else if (node.typeId == QStringLiteral("deltaKeyer")) {
        p[QStringLiteral("image_pattern")] = input("image").pattern;
        if (input("clean_plate").connected)
            p[QStringLiteral("clean_plate_pattern")] =
                input("clean_plate").pattern;
        if (input("garbage_mask").connected)
            p[QStringLiteral("garbage_pattern")] =
                input("garbage_mask").pattern;
        if (input("solid_mask").connected)
            p[QStringLiteral("solid_pattern")] =
                input("solid_mask").pattern;
        if (input("effect_mask").connected)
            p[QStringLiteral("effect_mask_pattern")] =
                input("effect_mask").pattern;
    } else if (node.typeId == QStringLiteral("polygon")
               || node.typeId == QStringLiteral("ellipse")
               || node.typeId == QStringLiteral("rectangle")) {
        // Standalone Fusion masks use explicit output size and duration until
        // Viewer shape editing can bind geometry to the timeline.
        // 单帧预览只出一帧，不按参数里的整段帧数生成。
        p[QStringLiteral("frame_count")] = preview
            ? 1
            : qMax(1, p.value(QStringLiteral("frame_count")).toInt(1));
        if (input("effect_mask").connected)
            p[QStringLiteral("effect_mask_pattern")] =
                input("effect_mask").pattern;
    } else {
        // 四个色彩节点：image + 可选 effect_mask（+ 调色的 Match 参考）。
        p[QStringLiteral("input_pattern")] = input("image").pattern;
        if (input("effect_mask").connected)
            p[QStringLiteral("effect_mask_pattern")] =
                input("effect_mask").pattern;
        if (node.typeId == QStringLiteral("colorCorrector")) {
            if (input("match_mask").connected)
                return unsupported(QStringLiteral("Match 蒙版口"));
            if (input("match_reference").connected)
                p[QStringLiteral("reference_pattern")] =
                    input("match_reference").pattern;
        }
    }
    *params = p;
    return true;
}

bool NodeRunner::resolvePreviewUpstream(const NodeInstance &node,
                                        const QString &portId,
                                        QString *fromNodeId,
                                        QString *fromPort) const
{
    // resolveUpstream 的身份部分只看连线 + 直通端口打分，不依赖
    // 上游 outputs（outputs 只填 entry/files，预览时可能为空）；
    // 这里只要节点身份，直接借它。直通但没接输入时它会把直通
    // 节点自己返回——那不算有上游，报没连。
    QStringList visited;
    const Upstream up = resolveUpstream(node, portId, &visited);
    if (!up.connected)
        return false;
    const NodeInstance *from = m_model ? m_model->node(up.nodeId) : nullptr;
    if (!from || from->passThrough)
        return false;
    *fromNodeId = up.nodeId;
    *fromPort = up.fromPort;
    return true;
}

bool NodeRunner::buildPreviewRequest(
    const NodeInstance &node, int globalFrame,
    const QHash<QString, PreviewInput> &inputs, QString *method,
    QJsonObject *innerParams, QString *error)
{
    const NodeTypeDef *type = node.type();
    if (!type) {
        *error = QStringLiteral("不认识这个节点类型：%1。").arg(node.typeId);
        return false;
    }
    // 这四种不走通用单帧预览：导入看素材帧、粗选看打点预览、
    // Roto 看画笔预览、导出只在跑全段时算（看上游前景预览）。
    if (node.typeId == QStringLiteral("loader")) {
        *error = QStringLiteral(
            "「%1」是导入节点：单帧预览直接看素材帧，不用通用预览。")
            .arg(node.name);
        return false;
    }
    if (node.typeId == QStringLiteral("select")) {
        *error = QStringLiteral(
            "「%1」是粗选节点：单帧预览走打点预览，不用通用预览。")
            .arg(node.name);
        return false;
    }
    if (node.typeId == QStringLiteral("rotoBrush")) {
        *error = QStringLiteral(
            "「%1」是 Roto 画笔节点：单帧预览走画笔预览，不用通用预览。")
            .arg(node.name);
        return false;
    }
    if (node.typeId == QStringLiteral("export")) {
        *error = QStringLiteral(
            "「%1」是导出节点，不算单帧预览：看它上游前景节点的"
            "单帧预览，导出跑全段时再点开始。")
            .arg(node.name);
        return false;
    }
    if (node.typeId == QStringLiteral("copycatTrain")) {
        *error = QStringLiteral(
            "「%1」是样本训练节点，不算单帧预览：训练是长任务，"
            "在参数栏点开始训练；查看器显示三联预览图。")
            .arg(node.name);
        return false;
    }
    QHash<QString, Upstream> upstream;
    for (const PortDef &port : type->inputs) {
        const auto it = inputs.constFind(port.id);
        if (it == inputs.constEnd() || !it->connected) {
            if (!port.optional) {
                *error = QStringLiteral(
                             "「%1」的「%2」口还没连好上游，单帧预览"
                             "算不了：先连线，调参会自动算单帧。")
                             .arg(node.name, port.name);
                return false;
            }
            upstream.insert(port.id, Upstream());
            continue;
        }
        Upstream up;
        up.connected = true;
        up.pattern = it->pattern;
        up.files = it->files;
        up.origin = it->origin;
        up.fps = it->source.value(QStringLiteral("fps")).toDouble(0);
        QJsonObject entry;
        entry[QStringLiteral("pattern")] = it->pattern;
        entry[QStringLiteral("files")] =
            QJsonArray::fromStringList(it->files);
        entry[QStringLiteral("frame_count")] =
            it->count > 0 ? it->count : int(it->files.size());
        if (!it->source.isEmpty())
            entry[QStringLiteral("source")] = it->source;
        up.entry = entry;
        upstream.insert(port.id, up);
    }
    // buildParams 会写 m_outputOrigin/m_inputFps/m_refineContext
    // （整段跑的收尾要用）：预览构建保存/恢复，不留副作用。
    const int savedOrigin = m_outputOrigin;
    const double savedFps = m_inputFps;
    const QJsonObject savedRefine = m_refineContext;
    BuildOptions options;
    options.preview = true;
    options.globalFrame = globalFrame;
    const bool ok = buildParams(node, upstream, method, innerParams,
                                error, options);
    m_outputOrigin = savedOrigin;
    m_inputFps = savedFps;
    m_refineContext = savedRefine;
    return ok;
}

qint64 NodeRunner::runElapsedMs() const
{
    if (!m_runTimer.isValid())
        return 0;
    qint64 elapsed = m_runTimer.elapsed() - m_pausedAccumMs;
    if (m_pauseStartMs >= 0)
        elapsed -= m_runTimer.elapsed() - m_pauseStartMs;
    return qMax<qint64>(0, elapsed);
}

QString NodeRunner::timingSuffix(double percent) const
{
    const qint64 elapsed = runElapsedMs();
    if (percent >= 100.0)
        return QStringLiteral(" · 已用 %1 · 收尾中")
            .arg(formatDuration(elapsed));
    if (percent > 0.5 && percent < 100.0) {
        const qint64 eta = qint64(elapsed * (100.0 - percent) / percent);
        return QStringLiteral(" · 已用 %1 · 预计剩余 %2")
            .arg(formatDuration(elapsed), formatDuration(eta));
    }
    return QStringLiteral(" · 已用 %1").arg(formatDuration(elapsed));
}

QString NodeRunner::totalTimingSuffix() const
{
    return QStringLiteral(" · 总耗时 %1")
        .arg(formatDuration(runElapsedMs()));
}

void NodeRunner::setRunning(const QString &nodeId)
{
    const bool was = isRunning();
    if (!was && !nodeId.isEmpty()) {
        m_runTimer.start();
        m_pausedAccumMs = 0;
        m_pauseStartMs = -1;
        m_progressInterp.reset();
        m_progressKind = ProgressKind::Initial;
        m_progressPrefix.clear();
        m_progressStage.clear();
        m_progressWaiting.clear();
        m_progressFrame = 0;
        m_progressTotal = 0;
        m_progressHasPercent = false;
        m_progressHeartbeat->start(1000);
    }
    if (nodeId.isEmpty())
        m_progressHeartbeat->stop();
    m_runningNodeId = nodeId;
    // 任务结束（跑完/失败/取消）必须清暂停标志：连点暂停时
    // 任务可能在暂停确认回来前就跑完，标志残留会让界面以为
    // 还暂停着（Round3 探针实测 paused=1 running=0）。
    if (nodeId.isEmpty())
        m_paused = false;
    if (was != isRunning())
        emit runningChanged(isRunning());
}

// 按最近一条进度上下文拼状态栏文案。displayPercent 是显示值
// （真实事件时=真实值，心跳时=插值值）；整数百分比向下取整，
// 插值逼近里程碑不提前显示到下一格。已用/预计剩余在
// timingSuffix 里按当前时刻现算，心跳每秒重发即每秒更新。
void NodeRunner::emitProgressStatus(double displayPercent)
{
    const NodeInstance *node = m_model ? m_model->node(m_runningNodeId)
                                       : nullptr;
    if (!node)
        return;
    const int shown = progress_display::displayPercentInt(displayPercent);
    QString text;
    switch (m_progressKind) {
    case ProgressKind::Initial:
        text = m_progressPrefix.isEmpty()
            ? QStringLiteral("正在跑「%1」…").arg(node->name)
            : m_progressPrefix;
        break;
    case ProgressKind::Waiting:
        text = tr("正在等待补帧，%1。可在节点上取消。")
                   .arg(m_progressWaiting);
        break;
    case ProgressKind::Tracking:
        text = QStringLiteral(
                   "%1跟踪 · 原片第 %2 帧 · 已完成 %3 / %4（%5%）")
                   .arg(m_progressReverse ? QStringLiteral("向后")
                                          : QStringLiteral("向前"))
                   .arg(m_progressSourceFrame + m_outputOrigin)
                   .arg(m_progressFrame)
                   .arg(m_progressTotal)
                   .arg(shown);
        break;
    case ProgressKind::Generic:
        text = m_progressStage.isEmpty()
            ? QStringLiteral("正在跑「%1」…第 %2 / %3 帧（%4%）")
                  .arg(node->name)
                  .arg(m_progressFrame)
                  .arg(m_progressTotal)
                  .arg(shown)
            : QStringLiteral("正在跑「%1」…%2（%3%）")
                  .arg(node->name, m_progressStage)
                  .arg(shown);
        break;
    }
    emit statusMessage(
        text + timingSuffix(m_progressHasPercent ? displayPercent : -1),
        false);
}

void NodeRunner::onProgressHeartbeat()
{
    if (!isRunning() || m_paused)
        return; // 暂停时已用冻结，不覆盖暂停文案
    const double display = m_progressHasPercent
        ? m_progressInterp.displayAt(runElapsedMs())
        : -1;
    if (display >= 0)
        m_model->setNodeProgress(m_runningNodeId, display);
    emitProgressStatus(display);
}

void NodeRunner::runTracking(const QString &id, int frame, const QString &direction, bool step)
{
    m_trackOptions = {{"track_start", frame}, {"track_direction", direction}, {"track_step", step}};
    runNode(id);
    m_trackOptions = {};
}

void NodeRunner::runNodeWithMethod(const QString &nodeId, const QString &method)
{
    m_methodOverride = method;
    runNode(nodeId);
    m_methodOverride.clear();
}

void NodeRunner::runNodeWithParamOverrides(
    const QString &nodeId, const QJsonObject &overrides)
{
    m_paramOverrides = overrides;
    runNode(nodeId);
    m_paramOverrides = QJsonObject();
}


void NodeRunner::exportNodeOutputs(const QString &nodeId)
{
    const NodeInstance *node = m_model ? m_model->node(nodeId) : nullptr;
    if (!node)
        return;
    if (isRunning() || m_bridge->isTaskRunning()) {
        emit statusMessage(
            QStringLiteral("有任务正在跑，等它结束再导出「%1」。")
                .arg(node->name),
            true);
        return;
    }
    const auto patternOf = [&node](const char *route) {
        const QJsonObject entry =
            node->outputs.value(QString::fromLatin1(route)).toObject();
        const QString dir = entry.value(QStringLiteral("dir")).toString();
        const QString pattern =
            entry.value(QStringLiteral("pattern")).toString();
        if (pattern.isEmpty())
            return QString();
        return dir.isEmpty() || pattern.contains(QLatin1Char('/'))
                   ? pattern
                   : QDir(dir).filePath(pattern);
    };
    QString fgPattern = patternOf("fg");
    if (fgPattern.isEmpty())
        fgPattern = patternOf("image");
    QString alphaPattern = patternOf("alpha");
    if (alphaPattern.isEmpty())
        alphaPattern = patternOf("mask");
    if (fgPattern.isEmpty() && alphaPattern.isEmpty()) {
        emit statusMessage(
            QStringLiteral("「%1」还没有结果可导出：先点它的开始跑完，"
                           "再点导出本节点。")
                .arg(node->name),
            true);
        return;
    }
    const QString outDir = nodeOutDir(nodeId) + QStringLiteral("_export");
    QDir().mkpath(outDir);
    // 节点名当文件名前缀：名字里带 / 等字符（边缘收缩/扩张、
    // 色域/转线性）会让桥的导出校验直接拒绝，清洗成下划线。
    QString prefix = node->name;
    for (const QChar bad : QStringLiteral("/\\:*?\"<>|"))
        prefix.replace(bad, QLatin1Char('_'));
    QJsonObject params{
        {QStringLiteral("node_id"), nodeId},
        {QStringLiteral("window"),
         MatteBoxErrorLog::windowName(node->typeId)},
        {QStringLiteral("fg_pattern"), fgPattern},
        {QStringLiteral("alpha_pattern"), alphaPattern},
        {QStringLiteral("out_dir"), outDir},
        {QStringLiteral("format"), QStringLiteral("png_sequence")},
        {QStringLiteral("prefix"), prefix},
        {QStringLiteral("fps"),
         node->outputs.value(QStringLiteral("fps")).toDouble(25.0)},
        {QStringLiteral("export_fg"), !fgPattern.isEmpty()},
        {QStringLiteral("export_alpha"), !alphaPattern.isEmpty()},
        {QStringLiteral("in_frame"), 0},
        {QStringLiteral("out_frame"), -1},
    };
    m_exportingNodeId = nodeId;
    m_stage = 1;
    m_paused = false;
    m_cancelRequested = false;
    setRunning(nodeId);
    m_progressPrefix = QStringLiteral("正在导出「%1」的当前结果到 %2 …")
                           .arg(node->name, outDir);
    emit statusMessage(m_progressPrefix, false);
    sendStage(QStringLiteral("export"), params, 3600000);
}

void NodeRunner::runNode(const QString &nodeId)
{
    const QString methodOverride = m_methodOverride;
    const NodeInstance *node = m_model ? m_model->node(nodeId) : nullptr;
    if (!node)
        return;
    if (isRunning()) {
        if (m_runningNodeId == nodeId && m_paused) {
            // 暂停中的同一节点点开始 = 继续。
            if (!m_bridge->resumeCurrentTask())
                emit statusMessage(
                    QStringLiteral("没有暂停的任务，不用继续。"), false);
            return;
        }
        const NodeInstance *running = m_model->node(m_runningNodeId);
        emit statusMessage(
            QStringLiteral("「%1」正在跑：同一时间只能跑一个节点，"
                           "等它跑完或点它的取消，再跑「%2」。")
                .arg(running ? running->name : m_runningNodeId, node->name),
            true);
        return;
    }
    if (m_bridge->isTaskRunning()) {
        emit statusMessage(
            QStringLiteral("桥上还有任务在跑（%1）：等它结束再点开始。")
                .arg(m_bridge->currentTaskDescription()),
            true);
        return;
    }
    if (node->passThrough) {
        emit statusMessage(
            QStringLiteral("「%1」是直通（Pass Through），不用跑："
                           "下游直接用它的上游结果。想让它真算，"
                           "选中它按直通快捷键恢复计算。")
                .arg(node->name),
            false);
        return;
    }
    QHash<QString, Upstream> inputs;
    const QString invalid = validateInputs(*node, &inputs);
    if (!invalid.isEmpty()) {
        emit statusMessage(invalid, true);
        return;
    }
    QString method;
    QJsonObject params;
    QString error;
    if (!buildParams(*node, inputs, &method, &params, &error)) {
        emit statusMessage(error, true);
        return;
    }
    if (!methodOverride.isEmpty())
        method = methodOverride;
    for (auto it = m_paramOverrides.begin();
         it != m_paramOverrides.end(); ++it)
        params[it.key()] = it.value();
    QDir().mkpath(nodeOutDir(nodeId));
    m_stage = 1;
    m_paused = false;
    m_cancelRequested = false;
    if (node->typeId == "select" && node->outputs.contains("tracking"))
        m_model->pushUndoSnapshot();
    setRunning(nodeId);
    m_model->setNodeState(nodeId, NodeState::Running);
    m_model->setNodeProgress(nodeId, 0);
    m_progressPrefix = QStringLiteral("正在跑「%1」…").arg(node->name);
    emit statusMessage(m_progressPrefix, false);
    const bool waiting = node->typeId == "loader" && params.value("missing_frames").toString() == "wait";
    sendStage(method, params, waiting ? 0 : 3600000);
}

void NodeRunner::sendStage(const QString &method,
                           const QJsonObject &params, int timeoutMs)
{
    m_pendingRequest = m_bridge->sendRequest(method, params, timeoutMs);
    if (m_pendingRequest == -1) {
        // 桥没起来/正忙：节点标失败并说清，不假装在跑。
        const QString nodeId = m_runningNodeId;
        const NodeInstance *node = m_model->node(nodeId);
        const QString message =
            QStringLiteral("「%1」没发出去：桥没起来或正忙，"
                           "等一下再点开始。")
                .arg(node ? node->name : nodeId);
        m_model->setNodeState(nodeId, NodeState::Failed, message);
        setRunning(QString());
        emit statusMessage(message, true);
        emit nodeRunFinished(nodeId, false);
    }
}

void NodeRunner::pauseNode(const QString &nodeId)
{
    if (!isRunning() || m_runningNodeId != nodeId) {
        emit statusMessage(
            QStringLiteral("这个节点没在跑，不用暂停。"), false);
        return;
    }
    if (m_paused) {
        if (!m_bridge->resumeCurrentTask())
            emit statusMessage(
                QStringLiteral("没有暂停的任务，不用继续。"), false);
        return;
    }
    if (!m_bridge->pauseCurrentTask())
        emit statusMessage(
            QStringLiteral("没有正在跑的任务，不用暂停。"), false);
}

void NodeRunner::cancelNode(const QString &nodeId)
{
    if (!isRunning() || m_runningNodeId != nodeId) {
        emit statusMessage(
            QStringLiteral("这个节点没在跑，不用取消。"), false);
        return;
    }
    m_cancelRequested = true;
    if (!m_bridge->stopCurrentTask()) {
        m_cancelRequested = false;
        emit statusMessage(
            QStringLiteral("停止没发出去：可能已经在停了，等一下。"),
            true);
    }
}

void NodeRunner::onBridgeEvent(const QString &name,
                               const QJsonObject &data)
{
    if (name != QStringLiteral("taskProgress") || !isRunning())
        return;
    const QString nodeId =
        data.value(QStringLiteral("node_id")).toString();
    if (!nodeId.isEmpty() && nodeId != m_runningNodeId)
        return;
    const double percent =
        data.value(QStringLiteral("percent")).toDouble(-1);
    const int frame = data.value(QStringLiteral("frame")).toInt(0);
    const int total = data.value(QStringLiteral("total")).toInt(0);
    // 真实事件锚定插值器并对齐显示；心跳在事件之间平滑推进。
    if (percent >= 0) {
        m_progressHasPercent = true;
        m_progressInterp.observe(percent, runElapsedMs(), frame, total);
        m_model->setNodeProgress(m_runningNodeId,
                                 qBound(0.0, percent, 100.0));
    }
    m_progressFrame = frame;
    m_progressTotal = total;
    if (data.contains("waiting")) {
        m_progressKind = ProgressKind::Waiting;
        m_progressWaiting = data.value("waiting").toString();
        emitProgressStatus(percent);
        return;
    }
    if (data.contains("source_frame")) {
        const int source = data.value("source_frame").toInt();
        emit trackedFrame(source, data.value("mask").toString());
        m_progressKind = ProgressKind::Tracking;
        m_progressSourceFrame = source;
        m_progressReverse = data.value("reverse").toBool();
        emitProgressStatus(percent);
        return;
    }
    const NodeInstance *node = m_model->node(m_runningNodeId);
    if (node && (total > 1 || percent >= 0)) {
        m_progressKind = ProgressKind::Generic;
        m_progressStage = data.value(QStringLiteral("stage")).toString();
        emitProgressStatus(percent);
    }
}

void NodeRunner::onPauseFinished(bool ok, const QJsonObject &payload)
{
    if (!isRunning())
        return;
    const QString state =
        payload.value(QStringLiteral("state")).toString();
    const QString message = PageShared::displayText(
        payload.value(QStringLiteral("message")).toString());
    if (ok && state == QStringLiteral("paused")) {
        m_paused = true;
        if (m_pauseStartMs < 0 && m_runTimer.isValid())
            m_pauseStartMs = m_runTimer.elapsed();
        m_model->setNodeState(m_runningNodeId, NodeState::Paused);
    } else if (ok && state == QStringLiteral("running")) {
        m_paused = false;
        if (m_pauseStartMs >= 0 && m_runTimer.isValid()) {
            m_pausedAccumMs += m_runTimer.elapsed() - m_pauseStartMs;
            m_pauseStartMs = -1;
        }
        m_model->setNodeState(m_runningNodeId, NodeState::Running);
    }
    if (!message.isEmpty())
        emit statusMessage(message, !ok);
    else if (!ok)
        emit statusMessage(
            QStringLiteral("暂停/继续没确认，再点一次试试。"), true);
}

void NodeRunner::onStopFinished(bool ok, const QJsonObject &payload)
{
    Q_UNUSED(ok)
    Q_UNUSED(payload)
    // 停止的收尾在任务自己的回包里（TASK_STOPPED），这里只兜底：
    // 任务回包已经先到了的话 isRunning() 为假，什么都不做。
}

void NodeRunner::onRequestFinished(int id, bool ok,
                                   const QJsonObject &payload)
{
    if (id != m_pendingRequest || !isRunning())
        return;
    m_pendingRequest = -1;
    const QString nodeId = m_runningNodeId;
    const NodeInstance *node = m_model->node(nodeId);
    if (!node) {
        setRunning(QString());
        return;
    }
    if (!ok && !m_exportingNodeId.isEmpty()) {
        const QString message = PageShared::bridgeErrorText(payload);
        m_exportingNodeId.clear();
        setRunning(QString());
        emit statusMessage(
            QStringLiteral("「%1」导出失败：%2").arg(node->name, message),
            true);
        return;
    }
    if (!ok) {
        const QString code =
            payload.value(QStringLiteral("code")).toString();
        if (code == QStringLiteral("TASK_STOPPED")
            || m_cancelRequested) {
            if (node->typeId == "select") {
                const auto partial = payload.value("partial").toObject().value("outputs").toObject();
                if (!partial.isEmpty()) {
                    finishRun(false, {{"outputs", partial}});
                    return;
                }
                const auto message = QStringLiteral("已停止跟踪，保留上次结果。");
                m_model->setNodeState(nodeId, NodeState::Dirty, message);
                setRunning({});
                emit statusMessage(message, false);
                emit nodeRunFinished(nodeId, false);
                return;
            }
            const QString message =
                QStringLiteral("已取消「%1」：没跑完，半成品不完整，"
                               "别当正式结果用。")
                    .arg(node->name);
            m_model->setNodeState(nodeId, NodeState::Dirty, message);
            setRunning(QString());
            emit statusMessage(message, false);
            emit nodeRunFinished(nodeId, false);
            return;
        }
        const QString message = PageShared::bridgeErrorText(payload);
        MatteBoxErrorLog::recordError(
            node->typeId, QStringLiteral("运行节点「%1」").arg(node->name),
            payload);
        m_model->setNodeState(nodeId, NodeState::Failed, message);
        setRunning(QString());
        emit statusMessage(
            QStringLiteral("「%1」跑失败：%2").arg(node->name, message),
            true);
        emit nodeRunFinished(nodeId, false);
        return;
    }
    if (!m_exportingNodeId.isEmpty()) {
        const QString outDir = nodeOutDir(nodeId) + QStringLiteral("_export");
        m_exportingNodeId.clear();
        setRunning(QString());
        emit statusMessage(
            QStringLiteral("「%1」已导出到 %2（不依赖下游导出节点）。")
                .arg(node->name, outDir),
            false);
        return;
    }
    // 精修第一步完成：要应用到全序列就发第二步合并。
    if (node->typeId == QStringLiteral("refine") && m_stage == 1
        && m_refineContext.value(QStringLiteral("apply")).toBool()) {
        m_stage = 2;
        QJsonObject params{
            {QStringLiteral("node_id"), nodeId},
            {QStringLiteral("window"),
             MatteBoxErrorLog::windowName(node->typeId)},
            {QStringLiteral("alpha_pattern"),
             m_refineContext.value(QStringLiteral("alpha_pattern"))},
            {QStringLiteral("fg_pattern"),
             m_refineContext.value(QStringLiteral("fg_pattern"))},
            {QStringLiteral("refined_dir"),
             m_refineContext.value(QStringLiteral("refined_dir"))},
            {QStringLiteral("out_dir"),
             m_refineContext.value(QStringLiteral("out_dir"))},
        };
        params["input_origin"] = m_refineContext.value("input_origin");
        params["input_count"] = m_refineContext.value("input_count");
        params["start_frame"] = m_refineContext.value("start_frame");
        params["end_frame"] = m_refineContext.value("end_frame");
        if (!m_refineContext.value(QStringLiteral("sources")).toObject().isEmpty())
            params[QStringLiteral("sources")] = m_refineContext.value(QStringLiteral("sources"));
        emit statusMessage(
            QStringLiteral("「%1」只修关键帧模式：关键帧修完，正在合并"
                           "1 帧到%2…")
                .arg(node->name,
                     m_refineContext.value(QStringLiteral("merge_base_name"))
                         .toString(QStringLiteral("上游 Alpha")))
                + timingSuffix(99),
            false);
        sendStage(QStringLiteral("applyRefined"), params, 600000);
        return;
    }
    finishRun(true, payload);
}

void NodeRunner::finishRun(bool ok, const QJsonObject &payload)
{
    const QString nodeId = m_runningNodeId;
    const NodeInstance *node = m_model->node(nodeId);
    QJsonObject outputs =
        payload.value(QStringLiteral("outputs")).toObject();
    if (node && node->typeId == QStringLiteral("refine")) {
        // 精修 outputs 本地拼：alpha 是合并后序列（或单帧），
        // fg 是合并后的前景（没去溢色时就是素材序列本身）。
        QJsonObject built;
        built[QStringLiteral("node_id")] = nodeId;
        built[QStringLiteral("out_dir")] = nodeOutDir(nodeId);
        QStringList alphaFiles;
        QStringList fgFiles;
        const QJsonArray payloadAlpha =
            payload.value(QStringLiteral("alpha")).toArray();
        if (payloadAlpha.size() > 1) {
            for (const QJsonValue &v : payloadAlpha)
                alphaFiles.append(v.toString());
            for (const QJsonValue &v :
                 payload.value(QStringLiteral("fg")).toArray())
                fgFiles.append(v.toString());
        } else if (m_stage == 2) {
            alphaFiles = expandPattern(
                payload.value(QStringLiteral("alpha_pattern")).toString());
            const QString fgPattern =
                payload.value(QStringLiteral("fg_pattern")).toString();
            fgFiles = fgPattern.isEmpty()
                          ? expandPattern(m_refineContext
                                              .value(QStringLiteral(
                                                  "fg_pattern"))
                                              .toString())
                          : expandPattern(fgPattern);
        } else {
            const int frame =
                m_refineContext.value(QStringLiteral("frame")).toInt(0);
            const QString alpha =
                QDir(m_refineContext
                         .value(QStringLiteral("refined_dir"))
                         .toString())
                    .filePath(PageShared::frameFileName(
                        QStringLiteral("alpha_%04d.png"), frame));
            if (QFileInfo::exists(alpha))
                alphaFiles = {alpha};
            const QString imageFile = payload.value(QStringLiteral("source_file")).toString(
                m_refineContext.value(QStringLiteral("image_file")).toString());
            if (!imageFile.isEmpty())
                fgFiles = {imageFile};
        }
        if (!alphaFiles.isEmpty())
            built[QStringLiteral("alpha")] = sequenceEntry(alphaFiles);
        if (!fgFiles.isEmpty())
            built[QStringLiteral("fg")] = sequenceEntry(fgFiles);
        built[QStringLiteral("frame_count")] =
            qMax(alphaFiles.size(), fgFiles.size());
        outputs = built;
    }
    if (outputs.isEmpty()) {
        // 桥说成功却没给 outputs：不假装有结果，标失败说清。
        const QString message =
            QStringLiteral("「%1」桥回了成功但没给结果文件，"
                           "结果不可用。再点一次开始，还这样就看桥日志。")
                .arg(node ? node->name : nodeId);
        m_model->setNodeState(nodeId, NodeState::Failed, message);
        setRunning(QString());
        emit statusMessage(message, true);
        emit nodeRunFinished(nodeId, false);
        return;
    }
    if (!outputs.contains("origin")) outputs["origin"] = m_outputOrigin;
    if (node && node->typeId == "export" && payload.contains("frames"))
        outputs["frame_count"] = payload.value("frames");
    if (m_inputFps > 0 && !outputs.contains("fps")) outputs["fps"] = m_inputFps;
    m_model->setNodeOutputs(nodeId, outputs);
    // 下游已有结果和新结果对不上：标脏提醒重跑（不自动跑）。
    for (const QString &down : m_model->allDownstream(nodeId)) {
        const NodeInstance *downNode = m_model->node(down);
        if (downNode && downNode->state == NodeState::Done)
            m_model->markDirtyFrom(down);
    }
    // 缺帧/帧数对不上：结果保留可看，但标脏不标 Done，别当完整
    // 结果喂下游（下游校验也会拦，这里先说清）。
    const QString problem = outputsProblem(outputs);
    // 运行中被改参/改线波及（守卫漏网的保险）：这份结果是旧参数
    // 算的，标脏不标 Done。
    const bool changedWhileRunning =
        m_model->consumeDirtyWhileRunning(nodeId);
    const auto tracking = outputs.value("tracking").toObject();
    if (!tracking.isEmpty() && (!ok || !outputs.contains("mask"))
        && node && node->typeId == "select") {
        const auto message = QStringLiteral("%1 · 已更新 %2 / %3 帧，可回看、补点或继续跟踪。")
            .arg(ok ? QStringLiteral("区间跟踪完成") : QStringLiteral("已停止跟踪"))
            .arg(tracking.value("frames").toArray().size() - tracking.value("pending").toArray().size())
            .arg(outputs.value("frame_count").toInt());
        m_model->setNodeState(nodeId, NodeState::Dirty, message);
        setRunning({});
        emit statusMessage(message, false);
        emit nodeRunFinished(nodeId, false);
        return;
    }
    if (!problem.isEmpty() || changedWhileRunning) {
        const QString message =
            !problem.isEmpty()
                ? QStringLiteral("「%1」跑完了但结果缺帧：%2。"
                                 "已标脏，重跑这个节点补全，"
                                 "别拿这份结果跑下游。")
                      .arg(node ? node->name : nodeId, problem)
                : QStringLiteral("「%1」跑完了，但运行中参数/接线"
                                 "被改过，这份结果是旧参数算的，"
                                 "已标脏。再点一次开始按新参数重跑。")
                      .arg(node ? node->name : nodeId);
        m_model->setNodeState(nodeId, NodeState::Dirty, message);
        setRunning(QString());
        emit statusMessage(message, true);
        emit nodeRunFinished(nodeId, false);
        return;
    }
    m_model->setNodeState(nodeId, NodeState::Done);
    QString warning = PageShared::displayText(
        payload.value(QStringLiteral("warning")).toString());
    if (warning.isEmpty()) {
        // 桥回 warnings 数组（坏板/视图/重叠等警告）：拼起来
        // 上状态栏，别静默吞掉（第二轮 S8）。
        QStringList warnings;
        for (const QJsonValue &item :
             payload.value(QStringLiteral("warnings")).toArray())
            warnings.append(PageShared::displayText(item.toString()));
        warning = warnings.join(QStringLiteral(" "));
    }
    if (warning.isEmpty()) // 稀疏导入等桥 message 也要上状态栏
        warning = PageShared::displayText(
            payload.value(QStringLiteral("message")).toString());
    const bool rotoFrozen = node && node->typeId == "rotoBrush"
        && payload.value(QStringLiteral("frozen")).toBool();
    const QString totalTiming = totalTimingSuffix();
    setRunning(QString());
    emit statusMessage(
        (rotoFrozen
            ? QStringLiteral("「%1」已冻结整段（%2 帧）：Alpha 缓存到磁盘，"
                             "播放/导出直接读缓存；改笔触或解冻后缓存失效。")
                  .arg(node ? node->name : nodeId)
                  .arg(outputs.value(QStringLiteral("frame_count"))
                           .toInt())
        : warning.isEmpty()
            ? QStringLiteral("「%1」跑完了（%2 帧）。点节点能在查看器"
                             "里看结果，下游节点点开始接着跑。")
                  .arg(node ? node->name : nodeId)
                  .arg(outputs.value(QStringLiteral("frame_count"))
                           .toInt())
            : QStringLiteral("「%1」跑完了。注意：%2")
                  .arg(node ? node->name : nodeId, warning))
            + totalTiming,
        false);
    emit nodeRunFinished(nodeId, true);
}

} // namespace mattebox::nodes
