#include "node_workspace.h"
#include "../controls/surface.h"
#include "node_param_panel.h"
#include "node_prompts.h"
#include "../pages/mattebox_compare_viewer.h"
#include "../pages/mattebox_timeline_bar.h"
#include "../controls/action_button.h"
#include "../theme/theme.h"
#include "../../runtime/mattebox_bridge_client.h"
#include <QAction>
#include <QFileInfo>
#include <QHBoxLayout>

namespace mattebox::nodes {

QJsonObject NodeWorkspace::currentTrack(const NodeInstance &node) const
{
    const auto track = node.outputs.value("tracking").toObject();
    if (track.isEmpty()) return {};
    const auto settings = track.value("settings").toObject();
    const auto fallback = QStringLiteral("sam2.1_hiera_base_plus");
    if (settings.value("model").toString(fallback) != node.params.value("model").toString(fallback)
        || (supportsTextPrompt(node.params) && settings.value("text_confidence").toDouble(.5)
                != node.params.value("text_confidence").toDouble(.5))) return {};
    auto key = videoSource(node).value("id").toString();
    if (key.isEmpty()) {
        const auto file = upstreamFile(node, "image", 0);
        if (!file.isEmpty()) key = QFileInfo(file).absolutePath();
    }
    return !key.isEmpty() && track.value("source").toString() == key ? track : QJsonObject{};
}

void NodeWorkspace::setupTrackingBar()
{
    using Viewer = PageShared::CompareViewer;
    m_trackingBar = new Surface(Surface::Kind::TrackingBar, m_viewer);
    auto *row = new QHBoxLayout(m_trackingBar);
    row->setContentsMargins(4, 5, 4, 4);
    row->setSpacing(2);
    row->addStretch();
    auto add = [this, row](QString id, QString label, QString tip, auto callback) {
        auto *action = new QAction(label, m_trackingBar);
        action->setToolTip(tip);
        m_trackActions.insert(id, action);
        auto *button = new ActionButton(action, {}, 0, m_trackingBar,
            id == "both" ? ActionButton::Appearance::Primary : ActionButton::Appearance::Plain,
            ActionButton::Density::Compact);
        button->setObjectName("track-" + id);
        button->setProperty("labelPixels", Theme::bodyFontPixels());
        button->setDesignHeight(29);
        row->addWidget(button);
        connect(action, &QAction::triggered, this, callback);
    };
    auto jump = [this](QString key) {
        auto *action = m_trackActions.value(key);
        const int target = action->data().toInt();
        m_followTracking = false;
        m_timeline->stopPlayback();
        seekTracking(target);
    };
    add("reference", tr("参考帧"), tr("回到首次打点帧（绿色）"), [jump]{ jump("reference"); });
    add("previous", tr("上一点"), tr("上一处打点或框选"), [jump]{ jump("previous"); });
    add("next", tr("下一点"), tr("下一处打点或框选"), [jump]{ jump("next"); });
    row->addSpacing(8);
    auto run = [this](const QString &direction, bool step = false) {
        m_runner->runTracking(m_viewerNodeId, m_timeline->localFrame(), direction, step);
    };
    add("backward", tr("向后跟踪"), tr("从当前帧跟到片头"), [run]{ run("backward"); });
    add("prevFrame", tr("−1 帧"), tr("向片头跟踪一帧"), [run]{ run("backward", true); });
    add("both", tr("双向跟踪"), tr("从当前帧向片尾和片头跟踪"), [run]{ run("both"); });
    add("stop", tr("停止"), tr("停止并保留已完成的帧"), [this]{ m_runner->cancelNode(m_viewerNodeId); });
    add("nextFrame", tr("+1 帧"), tr("向片尾跟踪一帧"), [run]{ run("forward", true); });
    add("forward", tr("向前跟踪"), tr("从当前帧跟到片尾"), [run]{ run("forward"); });
    row->addSpacing(8);
    add("undo", tr("撤销"), tr("撤销上一步编辑（Ctrl+Z）"), [this]{ undoPointEdit(); });
    row->addStretch();
    m_viewer->layout()->addWidget(m_trackingBar);
    m_trackingBar->hide();
    connect(m_viewer, &Viewer::pointSelected, this, [this](int index, bool foreground) {
        showStatus(tr("已选中第 %1 个点（%2）。按 Delete 或点「删除点」删除，按 Esc 取消选中。")
                       .arg(index + 1).arg(foreground ? tr("绿点，加选") : tr("红点，减选")));
    });
    connect(m_viewer, &Viewer::pointMoved, this, &NodeWorkspace::onPointMoved);
    connect(m_viewer, &Viewer::deletePointRequested, this, [this]{ onToolActivated("delete-point"); });
    connect(m_viewer, &Viewer::undoPointRequested, this, &NodeWorkspace::undoPointEdit);
    connect(m_runner, &NodeRunner::trackedFrame, this, [this](int frame, const QString &path) {
        m_liveMasks.insert(frame, path);
        if (m_runner->runningNodeId() != m_viewerNodeId) return;
        if (m_followTracking) seekTracking(frame);
        else if (m_timeline->localFrame() == frame) refreshViewer();
        else updateTracking();
    });
    connect(m_bridge, &MatteboxBridgeClient::bridgeEvent, this,
            [this](const QString &name, const QJsonObject &data) {
        if (name != "previewPhase" || data.value("node_id").toString() != m_previewNodeId
            || data.value("frame").toInt(-1) != m_previewRequestFrame) return;
        const QString phase = data.value("phase").toString();
        showStatus(phase == "loading" ? tr("正在加载模型…")
            : phase == "resident"
                ? tr("模型已在显存，直接计算第 %1 帧选区…")
                      .arg(m_previewRequestFrame + m_timeline->origin())
                : tr("正在计算第 %1 帧选区…")
                      .arg(m_previewRequestFrame + m_timeline->origin()));
    });
}

void NodeWorkspace::seekTracking(int frame)
{
    m_timeline->setFrame(frame + m_timeline->origin());
    onFrameChanged(m_timeline->frame());
}

void NodeWorkspace::updateTracking()
{
    const auto *node = m_model.node(m_viewerNodeId);
    const bool active = node && node->typeId == "select" && node->id == m_selectedNodeId;
    m_trackingBar->setVisible(active);
    if (node && node->typeId == "rotoBrush") {
        updateRotoTracking(*node);
        return;
    }
    if (node && node->typeId == "copycatTrain"
        && node->id == m_selectedNodeId) {
        // 样本旗：复用锚点旗显示（本地帧口径，和 Roto 一致）。
        QList<int> marks;
        for (const QJsonValue &value : node->params
                 .value(QStringLiteral("sample_frames")).toArray())
            marks.append(value.toInt() - m_timeline->origin());
        m_timeline->setTracking({}, marks, marks.value(0, -1), {});
        return;
    }
    if (!active) {
        m_timeline->setTracking({}, {}, -1, {});
        return;
    }
    const auto prompts = activePrompts(node->params);
    const auto track = currentTrack(*node);
    const int frame = m_timeline->localFrame();
    const int count = m_timeline->totalFrames();
    m_paramPanel->setPromptFrame(frame >= 0 && frame < count ? frame : -1);
    const bool running = m_runner->isRunning();
    QList<int> marks, tracked;
    int previous = -1, next = -1;
    for (const auto &prompt : prompts) {
        if (marks.isEmpty() || marks.last() != prompt.frame) marks.append(prompt.frame);
        if (prompt.frame < frame) previous = prompt.frame;
        if (prompt.frame > frame && next < 0) next = prompt.frame;
    }
    int reference = node->params.value("reference_frame").toInt(-1);
    if (!marks.contains(reference)) reference = marks.value(0, -1);
    auto destination = [this, frame](const QString &key, int target) {
        auto *action = m_trackActions.value(key);
        action->setData(target);
        action->setEnabled(target >= 0 && frame != target);
    };
    destination("previous", previous);
    destination("next", next);
    destination("reference", reference);
    for (const auto &f : track.value("frames").toArray()) tracked.append(f.toInt());
    // 整段/单向重跑不要求播放头停在打点帧：起点会自动吸附最近
    // 打点帧（换模型后旧 track 失效、非打点帧按钮全灰就是这么来
    // 的）。±1 步进靠当前帧已有选区往外走一帧，仍要求打点/已有。
    const bool ready = !running && frame >= 0 && frame < count && !prompts.isEmpty();
    const bool readyStep = ready && (marks.contains(frame) || tracked.contains(frame));
    for (const auto &key : {"forward", "backward", "nextFrame", "prevFrame", "both"}) {
        const bool backward = key == QStringLiteral("backward") || key == QStringLiteral("prevFrame");
        const bool step = key == QStringLiteral("nextFrame") || key == QStringLiteral("prevFrame");
        const bool canMove = key == QStringLiteral("both") || (backward ? frame > 0 : frame+1 < count);
        m_trackActions.value(key)->setEnabled((step ? readyStep : ready) && canMove);
    }
    m_trackActions.value("stop")->setEnabled(m_runner->runningNodeId() == node->id);
    m_trackActions.value("undo")->setEnabled(!running && m_model.canUndo());
    QSet<int> pending;
    for (const auto &f : track.value("pending").toArray()) pending.insert(f.toInt());
    const auto previousPrompts = track.value("prompts").toArray();
    const auto editedPrompts = promptsToJson(prompts);
    if (!track.isEmpty() && editedPrompts != previousPrompts) {
        // 选方向之前，从修正帧向远离参考帧的一侧提示可能需要更新的区间。
        int head = -1, tail = count;
        const auto changes = [&](const QJsonArray &from, const QJsonArray &to) {
            for (const auto &entry : from) {
                if (to.contains(entry)) continue;
                const int f = entry.toObject().value("frame").toInt();
                if (f <= reference) head = qMax(head, f);
                if (f >= reference) tail = qMin(tail, f);
            }
        };
        changes(previousPrompts, editedPrompts);
        changes(editedPrompts, previousPrompts);
        for (int f : std::as_const(tracked))
            if (f <= head || f >= tail) pending.insert(f);
    }
    if (m_runner->runningNodeId() == node->id) {
        tracked.removeIf([this](int f){ return m_liveMasks.contains(f); });
        tracked.append(m_liveMasks.keys());
        for (auto it = m_liveMasks.cbegin(); it != m_liveMasks.cend(); ++it) pending.remove(it.key());
    }
    m_timeline->setTracking(tracked, marks, reference, pending);
}

void NodeWorkspace::undoPointEdit()
{
    if (guardRunning(tr("撤销"))) return;
    const auto id = m_selectedNodeId;
    if (!m_model.undo()) return;
    clearPointPreview();
    m_viewer->clearPointSelection();
    if (m_model.node(id)) selectNode(id);
    m_paramPanel->refresh();
    const auto *node = m_model.node(id);
    if (node && node->state != NodeState::Done) schedulePointPreview();
    emit graphEdited();
    showStatus(tr("已撤销上一步编辑。"));
}
} // namespace mattebox::nodes
