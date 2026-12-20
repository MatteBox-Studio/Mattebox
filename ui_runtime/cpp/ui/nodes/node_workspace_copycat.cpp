// 样本学习工作区动作：标记样本帧/跳帧/开始续训/创建推理节点/
// 只读信息查询。从 node_workspace.cpp 拆出（单文件责任）。

#include "node_workspace.h"

#include "node_canvas.h"
#include "node_param_panel.h"
#include "../pages/mattebox_timeline_bar.h"
#include "../../runtime/mattebox_bridge_client.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QUrl>
#include <algorithm>

namespace mattebox::nodes {

void NodeWorkspace::setupCopycatConnections()
{
    connect(m_paramPanel, &NodeParamPanel::copycatMarkSampleRequested,
            this, &NodeWorkspace::onCopycatMarkSample);
    connect(m_paramPanel, &NodeParamPanel::copycatJumpSampleRequested,
            this, &NodeWorkspace::onCopycatJumpSample);
    connect(m_paramPanel,
            &NodeParamPanel::copycatStartTrainingRequested,
            this, &NodeWorkspace::onCopycatStartTraining);
    connect(m_paramPanel,
            &NodeParamPanel::copycatCreateInferenceRequested,
            this, &NodeWorkspace::onCopycatCreateInference);
    connect(m_paramPanel,
            &NodeParamPanel::copycatOpenDataDirRequested,
            this, &NodeWorkspace::onCopycatOpenDataDir);
    // 拖训练节点到推理节点/模型路径框填 latest 模型：
    // 画布判落点（节点本体自己判，路径框问参数面板）。
    connect(m_canvas, &NodeCanvas::copycatTrainDropped,
            this, &NodeWorkspace::onCopycatTrainDropped);
    m_canvas->setModelFileDropTarget(
        [this](const QPoint &globalPos) {
            return m_paramPanel->inferenceModelFileDropTarget(
                globalPos);
        });
}

void NodeWorkspace::requestCopycatInfo(const QString &nodeId)
{
    const NodeInstance *node = m_model.node(nodeId);
    if (!node || m_runner->isRunning())
        return;
    QJsonObject params;
    params[QStringLiteral("model_file")] =
        node->params.value(QStringLiteral("model_file")).toString();
    params[QStringLiteral("data_dir")] =
        node->typeId == QStringLiteral("copycatTrain")
            ? resolveCopycatDataDir(*node)
            : node->params.value(QStringLiteral("data_dir")).toString();
    m_copycatInfoNodeId = nodeId;
    m_copycatInfoRequest = m_bridge->sendQueryRequest(
        QStringLiteral("copycatInfo"), params, 60000);
}

namespace {
QString connectionKey(const Connection &conn)
{
    return conn.fromNode + QLatin1Char(':') + conn.fromPort
        + QStringLiteral("->") + conn.toNode + QLatin1Char(':')
        + conn.toPort;
}
} // namespace

void NodeWorkspace::rememberKnownConnections()
{
    m_knownConnections.clear();
    for (const Connection &conn : m_model.connections())
        m_knownConnections.insert(connectionKey(conn));
}

void NodeWorkspace::handleNewGroundTruthConnections()
{
    // 新接上的 Ground Truth 线：上游是稀疏 alpha 就按实际
    // 帧号自动标记样本，他不用在时间线上逐帧选。工程加载
    // 时不触发（标记已存工程，手动增删不能被覆盖）。
    if (m_loadingGraph)
        return;
    QSet<QString> current;
    for (const Connection &conn : m_model.connections()) {
        current.insert(connectionKey(conn));
        if (m_knownConnections.contains(connectionKey(conn))
            || conn.toPort != QStringLiteral("ground_truth"))
            continue;
        const NodeInstance *train = m_model.node(conn.toNode);
        if (train && train->typeId
                == QStringLiteral("copycatTrain"))
            syncCopycatSamplesFromGroundTruth(conn.toNode, true);
    }
    m_knownConnections = current;
}

void NodeWorkspace::syncCopycatSamplesFromGroundTruth(
    const QString &trainId, bool replace)
{
    const NodeInstance *train = m_model.node(trainId);
    if (!train || train->typeId != QStringLiteral("copycatTrain"))
        return;
    // 找 Ground Truth 上游的稀疏实际帧号（导入节点 outputs
    // 的 present_frames，时间线全局帧号）。
    QJsonArray present;
    for (const Connection &conn : m_model.connections()) {
        if (conn.toNode != trainId
            || conn.toPort != QStringLiteral("ground_truth"))
            continue;
        const NodeInstance *from = m_model.node(conn.fromNode);
        if (!from)
            return;
        const QJsonObject entry =
            from->outputs.value(conn.fromPort).toObject();
        if (!entry.value(QStringLiteral("sparse")).toBool())
            return; // 连续 alpha：样本由他手动挑，不自动全标
        present = entry.value(QStringLiteral("present_frames"))
                      .toArray();
        break;
    }
    if (present.isEmpty())
        return;
    QList<int> frames;
    for (const QJsonValue &value : present)
        frames.append(value.toInt());
    if (!replace) {
        // 导入完成触发：和现有标记取并集，补进新样本帧，
        // 不清掉他手动加的帧。
        for (const QJsonValue &value : train->params
                 .value(QStringLiteral("sample_frames")).toArray())
            if (!frames.contains(value.toInt()))
                frames.append(value.toInt());
    }
    std::sort(frames.begin(), frames.end());
    frames.erase(std::unique(frames.begin(), frames.end()),
                 frames.end());
    QJsonArray samples;
    QStringList labels;
    for (int frame : frames) {
        samples.append(frame);
        if (labels.size() < 12)
            labels.append(QString::number(frame));
    }
    if (samples == train->params
            .value(QStringLiteral("sample_frames")).toArray())
        return;
    m_model.setParam(trainId, QStringLiteral("sample_frames"),
                     samples);
    emit graphEdited();
    m_paramPanel->refresh();
    updateTracking(); // 时间线样本旗立刻出现
    showStatus(QStringLiteral(
        "已按导入的稀疏 alpha 自动标记 %1 帧样本（第 %2 帧），"
        "不用在时间线上选，直接点「开始训练」；想增删再用"
        "手动标记。").arg(frames.size())
        .arg(labels.join(QStringLiteral("、"))));
}

void NodeWorkspace::syncCopycatSamplesForLoader(
    const QString &loaderId)
{
    for (const Connection &conn : m_model.connections())
        if (conn.fromNode == loaderId
            && conn.toPort == QStringLiteral("ground_truth"))
            syncCopycatSamplesFromGroundTruth(conn.toNode, false);
}

void NodeWorkspace::onCopycatMarkSample(const QString &nodeId)
{
    if (guardRunning(QStringLiteral("标记样本帧")))
        return;
    const NodeInstance *node = m_model.node(nodeId);
    if (!node || node->typeId != QStringLiteral("copycatTrain"))
        return;
    const int frame = m_timeline->frame();
    QJsonArray samples =
        node->params.value(QStringLiteral("sample_frames")).toArray();
    QJsonArray kept;
    bool removed = false;
    for (const QJsonValue &value : samples) {
        if (value.toInt() == frame)
            removed = true;
        else
            kept.append(value);
    }
    if (!removed) {
        kept.append(frame);
        // 保持升序，面板列表和桥校验口径一致。
        QList<int> frames;
        for (const QJsonValue &value : kept)
            frames.append(value.toInt());
        std::sort(frames.begin(), frames.end());
        kept = QJsonArray();
        for (int f : frames)
            kept.append(f);
    }
    m_model.setParam(nodeId, QStringLiteral("sample_frames"), kept);
    emit graphEdited();
    m_paramPanel->refresh();
    updateTracking();
    showStatus(removed
        ? QStringLiteral("已取消第 %1 帧的样本标记（现有 %2 帧样本）。")
              .arg(frame).arg(kept.size())
        : QStringLiteral("第 %1 帧已标记为样本（现有 %2 帧样本，"
                         "至少 2 帧、建议 6 帧起步）。")
              .arg(frame).arg(kept.size()));
}

void NodeWorkspace::onCopycatJumpSample(const QString &nodeId, int frame)
{
    Q_UNUSED(nodeId)
    m_timeline->stopPlayback();
    m_timeline->setFrame(frame);
    onFrameChanged(m_timeline->frame());
}

void NodeWorkspace::onCopycatStartTraining(const QString &nodeId,
                                           bool resume)
{
    const NodeInstance *node = m_model.node(nodeId);
    if (!node)
        return;
    const int samples = node->params
        .value(QStringLiteral("sample_frames")).toArray().size();
    if (samples < 2) {
        showStatus(QStringLiteral(
            "样本太少：现在有 %1 帧，至少 2 帧才能训练"
            "（建议 6 帧起步）。导入稀疏 alpha 样本接 "
            "Ground Truth 会自动标记；连续 alpha 才需要"
            "手动标记代表帧。").arg(samples), true);
        return;
    }
    showStatus(resume
        ? QStringLiteral("继续训练「%1」：从最新检查点接着训，"
                         "进度看节点进度条，暂停/取消在节点小面板。")
              .arg(node->name)
        : QStringLiteral("开始训练「%1」：进度看节点进度条，"
                         "暂停/取消在节点小面板；取消后已存的"
                         "检查点保留。").arg(node->name));
    m_runner->runNodeWithParamOverrides(
        nodeId, {{QStringLiteral("resume_training"), resume}});
}

void NodeWorkspace::onCopycatCreateInference(const QString &nodeId)
{
    if (guardRunning(QStringLiteral("创建推理节点")))
        return;
    const NodeInstance *train = m_model.node(nodeId);
    if (!train || train->typeId != QStringLiteral("copycatTrain"))
        return;
    const QJsonObject copycat =
        train->outputs.value(QStringLiteral("copycat")).toObject();
    QString modelFile =
        copycat.value(QStringLiteral("latest_model_file")).toString();
    if (modelFile.isEmpty())
        modelFile =
            copycat.value(QStringLiteral("model_file")).toString();
    if (modelFile.isEmpty()) {
        showStatus(QStringLiteral(
            "「%1」还没训出模型：先开始训练，训出检查点后"
            "再点创建推理节点。").arg(train->name), true);
        return;
    }
    // 素材线：训练节点 image 口的上游原样接到推理节点 image 口。
    QString fromNode;
    QString fromPort;
    for (const Connection &conn : m_model.connections()) {
        if (conn.toNode == nodeId
            && conn.toPort == QStringLiteral("image")) {
            fromNode = conn.fromNode;
            fromPort = conn.fromPort;
            break;
        }
    }
    m_model.beginUndoGroup();
    QString error;
    const QString inferenceId = m_model.addNode(
        QStringLiteral("copycatInference"),
        train->position + QPointF(280, 120), &error);
    if (inferenceId.isEmpty()) {
        m_model.endUndoGroup();
        showStatus(error.isEmpty()
            ? QStringLiteral("创建推理节点失败。") : error, true);
        return;
    }
    m_model.setParam(inferenceId, QStringLiteral("model_file"),
                     modelFile);
    bool wired = false;
    if (!fromNode.isEmpty()) {
        QString wireError;
        wired = !m_model.connectNodes(
                     fromNode, fromPort, inferenceId,
                     QStringLiteral("image"), &wireError)
                     .isEmpty();
        if (!wired)
            showStatus(QStringLiteral(
                "推理节点已创建、模型文件已填，但素材线没接上：%1"
                "手动把素材接到它的素材口。").arg(wireError), true);
    }
    m_model.endUndoGroup();
    emit graphEdited();
    selectNode(inferenceId);
    if (wired)
        showStatus(QStringLiteral(
            "推理节点已创建：模型文件已填、素材线已接，"
            "当前帧 alpha 自动算上屏；跑序列/导出才全段。"));
    else if (fromNode.isEmpty())
        showStatus(QStringLiteral(
            "推理节点已创建、模型文件已填：训练节点素材口没接"
            "上游，手动把素材接到推理节点素材口。"), true);
}

QString NodeWorkspace::resolveCopycatDataDir(
    const NodeInstance &train, const QString &overrideText) const
{
    // 口径和桥一致：数据目录参数填了就用它；留空 =
    // 节点输出目录/copycat/<节点名>。outputs 里记的实际
    // 目录排在默认前面（改过名/换过工程位置时以实际为准）。
    QString dataDir = overrideText.trimmed();
    if (dataDir.isEmpty())
        dataDir = train.params.value(QStringLiteral("data_dir"))
                      .toString().trimmed();
    if (dataDir.isEmpty()) {
        const QJsonObject copycat =
            train.outputs.value(QStringLiteral("copycat")).toObject();
        dataDir = copycat.value(QStringLiteral("data_dir")).toString();
    }
    if (dataDir.isEmpty())
        dataDir = QDir(m_runner->nodeOutDir(train.id))
                      .filePath(QStringLiteral("copycat/%1")
                                    .arg(train.name));
    return QDir::cleanPath(dataDir);
}

void NodeWorkspace::onCopycatOpenDataDir(const QString &nodeId,
                                         const QString &dataDirText)
{
    const NodeInstance *train = m_model.node(nodeId);
    if (!train || train->typeId != QStringLiteral("copycatTrain"))
        return;
    const QString dataDir = resolveCopycatDataDir(*train, dataDirText);
    // 目录还不存在：先创建再打开（选了新目录还没训练时
    // 点开就能看/放文件）；创建失败（只读盘/无权限）给
    // 清楚中文提示，不点了没反应。
    bool created = false;
    if (!QFileInfo(dataDir).isDir()) {
        if (QFileInfo::exists(dataDir)) {
            showStatus(QStringLiteral(
                "打开模型路径失败：%1 不是文件夹（是个文件），"
                "点「选数据目录」换一个文件夹。").arg(dataDir),
                true);
            return;
        }
        if (!QDir().mkpath(dataDir)) {
            showStatus(QStringLiteral(
                "数据目录还不存在、也创建不了（可能只读或"
                "没权限）：%1。点「选数据目录」换个能写的"
                "位置，或先开始训练让它自己建。").arg(dataDir),
                true);
            return;
        }
        created = true;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(dataDir))) {
        showStatus(QStringLiteral(
            "打开模型路径失败：资源管理器没打开 %1，"
            "手动在资源管理器里进这个目录。").arg(dataDir),
            true);
        return;
    }
    showStatus(created
        ? QStringLiteral(
              "数据目录还不存在，已创建并在资源管理器打开：%1"
              "（训练出的模型 .mbcat 会存这里）。").arg(dataDir)
        : QStringLiteral("已在资源管理器打开模型路径：%1")
              .arg(dataDir));
}

void NodeWorkspace::onCopycatTrainDropped(const QString &trainId,
                                          const QString &inferenceId)
{
    if (guardRunning(QStringLiteral("拖训练节点填模型"))) {
        selectNode(trainId); // 画布选中与参数栏对齐
        return;
    }
    const NodeInstance *train = m_model.node(trainId);
    const NodeInstance *inference = m_model.node(inferenceId);
    if (!train || train->typeId != QStringLiteral("copycatTrain")
        || !inference
        || inference->typeId != QStringLiteral("copycatInference"))
        return;
    const QString trainName = train->name;
    const QString inferenceName = inference->name;
    const QString dataDir = resolveCopycatDataDir(*train);
    // 只认 *_latest.mbcat（训练产出的最新模型）；中间
    // 检查点 *_000100.mbcat 不算。多个 latest 取最新
    // 修改的，并在状态栏说明填的是哪个文件。
    QFileInfoList latest;
    if (QFileInfo(dataDir).isDir()) {
        const QFileInfoList files = QDir(dataDir).entryInfoList(
            {QStringLiteral("*.mbcat")}, QDir::Files);
        for (const QFileInfo &file : files)
            if (file.fileName().endsWith(
                    QStringLiteral("_latest.mbcat"),
                    Qt::CaseInsensitive))
                latest.append(file);
        std::sort(latest.begin(), latest.end(),
                  [](const QFileInfo &a, const QFileInfo &b) {
                      return a.lastModified() > b.lastModified();
                  });
    }
    if (latest.isEmpty()) {
        // 没训过/目录空：清楚提示，原模型路径一个字不改。
        showStatus(QStringLiteral(
            "「%1」还没训出模型：数据目录 %2 里没有 "
            "*_latest.mbcat，「%3」的模型路径没改。"
            "先开始训练一次，再把训练节点拖过来。")
            .arg(trainName, dataDir, inferenceName), true);
        selectNode(trainId); // 参数栏切回训练节点看数据目录
        return;
    }
    const QString modelFile =
        QDir::cleanPath(latest.first().absoluteFilePath());
    // 同一文件重复拖入：setParam 同值返回 false，但用户
    // 意图明确，按成功处理并重算单帧（照 .mbcat 拖拽）。
    const bool samePath =
        inference->params.value(QStringLiteral("model_file"))
                .toString()
            == modelFile;
    if (!samePath
        && !m_model.setParam(inferenceId,
                             QStringLiteral("model_file"), modelFile)) {
        showStatus(QStringLiteral("模型路径没填上：%1").arg(modelFile),
                   true);
        return;
    }
    emit graphEdited(); // 标未保存
    selectNode(inferenceId); // 参数栏切推理节点、查看器切过来
    // 拖到路径框时参数栏本来就显示推理节点，showNode
    // 同节点不重建，路径框文字会停在旧路径：强制刷新，
    // 填进去的路径立刻看得见（2026-12-19 界面实测）。
    m_paramPanel->refresh();
    requestCopycatInfo(inferenceId); // 模型信息刷新
    // 单帧重算：改参已触发 graphChanged 防抖预览，选中
    // 推理节点后查看器显示它，当前帧 alpha 自动算上屏。
    if (latest.size() > 1)
        showStatus(QStringLiteral(
            "数据目录里有 %1 个 *_latest.mbcat，已取最新"
            "修改的填入「%2」：%3。当前帧自动重算。")
            .arg(latest.size()).arg(inferenceName, modelFile));
    else
        showStatus(QStringLiteral(
            "已把「%1」训好的模型填入「%2」：%3。"
            "当前帧自动重算。")
            .arg(trainName, inferenceName, modelFile));
}

} // namespace mattebox::nodes
