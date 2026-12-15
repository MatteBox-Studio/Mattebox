// 节点工作区工具栏/查看器交互/快捷键。工具列表按选中节点类型换，
// 功能从老五页抽过来只留一份（打点/框选/画笔 trimap/导入动作/
// 导出打开文件夹），业务仍走桥（NodeRunner），这里只改节点参数。

#include "node_workspace.h"
#include "../../runtime/mattebox_bridge_client.h"

#include "node_canvas.h"
#include "node_param_panel.h"
#include "node_prompts.h"
#include "../pages/mattebox_compare_viewer.h"
#include "../pages/mattebox_page_utils.h"
#include "../pages/mattebox_timeline_bar.h"
#include "../windows/mattebox_shortcuts.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include "../controls/app_dialog.h"
#include <QFileInfo>
#include <QJsonArray>
#include <QLineEdit>
#include <QShortcut>
#include <QUrl>

namespace mattebox::nodes {
namespace {

MatteBoxToolItem tool(const char *id, const char *icon, const QString &label,
                      const QString &tip, const QString &shortcut = QString(),
                      bool enabled = true, bool checkable = true)
{
    return {QString::fromLatin1(id), QString::fromLatin1(icon), label, tip,
            shortcut, enabled, checkable};
}

bool typingInInput()
{
    QWidget *focus = QApplication::focusWidget();
    return qobject_cast<QLineEdit *>(focus)
           || qobject_cast<QAbstractSpinBox *>(focus);
}

} // namespace

void NodeWorkspace::setupToolsForNode(const NodeInstance *node)
{
    if (!node) {
        m_viewer->setTools({});
        return;
    }
    const QString type = node->typeId;
    QList<MatteBoxToolItem> tools;
    if (type == QStringLiteral("loader")) {
        tools = {
            tool("import-video", "import", QStringLiteral("选择视频或图片"),
                 QStringLiteral("选择视频、单张图片或同一序列中的任意一帧。"),
                 QString(), true, false),
            tool("import-sequence", "frames",
                 QStringLiteral("导入图片序列"),
                 QStringLiteral("选一个图片序列文件夹（PNG / JPG / EXR 帧，"
                                "按文件名排序）。也可以直接把文件夹拖进来。"),
                 QString(), true, false),
            tool("detect-sequence", "file", QStringLiteral("序列识别"),
                 QStringLiteral("检查已选文件夹里的序列帧：共几帧、"
                                "首尾帧号、有没有缺帧。"),
                 QString(), true, false),
            tool("open-folder", "folder",
                 QStringLiteral("打开素材文件夹"),
                 QStringLiteral("在文件管理器里打开当前素材所在的文件夹。"),
                 QString(), true, false),
            tool("clear-material", "trash",
                 QStringLiteral("清除已导入素材"),
                 QStringLiteral("清掉这个节点的素材参数；磁盘上的文件不动，"
                                "已跑出的结果保留但标脏。"),
                 QString(), true, false),
        };
    } else if (type == QStringLiteral("select")) {
        tools = {
            tool("point-fg", "circle-plus", QStringLiteral("前景点"),
                 QStringLiteral("前景点：点一下在画面上打前景点（绿点）。"
                                "左键按这个打，右键打背景点。")),
            tool("point-bg", "circle-minus", QStringLiteral("背景点"),
                 QStringLiteral("背景点：点一下在画面上打背景点（红点）。"
                                "左键按这个打，右键打前景点。")),
            tool("marquee", "marquee", QStringLiteral("框选"),
                 QStringLiteral("在图上拖一个框，框住要抠的人。")),
            tool("lasso", "lasso", QStringLiteral("套索"),
                 QStringLiteral("套索拖出选区，按外接框存为框选"
                                "（跟踪只接点/框）。")),
            tool("hand", "hand", QStringLiteral("手形"),
                 QStringLiteral("拖动平移画面（只在固定缩放时有效）。")),
            tool("zoom", "zoom", QStringLiteral("放大镜"),
                 QStringLiteral("左键放大一档，右键缩小一档。")),
            tool("delete-point", "trash", QStringLiteral("删除点"),
                 QStringLiteral("删除选中的点（Delete），未选中时删除本帧最后一个点。"), QString(),
                 true, false),
            tool("clear-points", "x", QStringLiteral("清空点"),
                 QStringLiteral("清空所有目标的点、框和跟踪结果，可撤销。"), QString(),
                 true, false),
        };
    } else if (type == QStringLiteral("matte")) {
        tools = {
            tool("brush", "paintbrush", QStringLiteral("画笔"),
                 QStringLiteral("在边缘上画确定前景（白）：精修节点跑时"
                                "叠到 trimap 上。")),
            tool("trimap", "trimap", QStringLiteral("trimap"),
                 QStringLiteral("在边缘上画未知带（灰）。")),
            tool("eraser", "eraser", QStringLiteral("橡皮"),
                 QStringLiteral("擦掉画过的笔迹（恢复成未画过）。")),
            tool("hand", "hand", QStringLiteral("手形"),
                 QStringLiteral("拖动平移画面（只在固定缩放时有效）。")),
            tool("zoom", "zoom", QStringLiteral("放大镜"),
                 QStringLiteral("左键放大一档，右键缩小一档。")),
        };
    } else if (type == QStringLiteral("refine")) {
        tools = {
            tool("brush", "paintbrush", QStringLiteral("边缘画笔"),
                 QStringLiteral("在边缘上画：画过的地方算一定前景，"
                                "精修时优先按画的算。"),
                 QStringLiteral("B")),
            tool("trimap", "trimap", QStringLiteral("trimap"),
                 QStringLiteral("在边缘上画未知带（灰）：只让 ViTMatte "
                                "重算画过的那条带。")),
            tool("eraser", "eraser", QStringLiteral("橡皮"),
                 QStringLiteral("擦掉画过的笔画，恢复成没画过。"),
                 QStringLiteral("E")),
            tool("eyedropper", "eyedropper", QStringLiteral("取色笔"),
                 QStringLiteral("点画面读那一点的颜色（状态栏显示 RGB），"
                                "给去溢色参考。")),
            tool("hand", "hand", QStringLiteral("手形"),
                 QStringLiteral("拖动平移画面（只在固定缩放时有效）。")),
            tool("zoom", "zoom", QStringLiteral("放大镜"),
                 QStringLiteral("左键放大一档，右键缩小一档。")),
            tool("heal", "heal", QStringLiteral("细节修复"),
                 QStringLiteral("细节修复（破洞/缺块补画）是 Phase 2，"
                                "本版未接通。"),
                 QStringLiteral("J"), false),
            tool("undo", "undo-2", QStringLiteral("撤销"),
                 QStringLiteral("把这帧的 alpha 还原成精修之前。"),
                 QString(), true, false),
            tool("reset", "rotate-ccw", QStringLiteral("重置这帧"),
                 QStringLiteral("恢复默认参数，删除这帧的精修结果。"),
                 QString(), true, false),
            tool("apply", "upload", QStringLiteral("应用到导出"),
                 QStringLiteral("把精修应用到全序列并合并：精修过的帧"
                                "用精修版，没修过的仍用原版。"),
                 QString(), true, false),
        };
    } else if (type == QStringLiteral("export")) {
        tools = {
            tool("hand", "hand", QStringLiteral("手形"),
                 QStringLiteral("拖动平移画面（只在固定缩放时有效）。")),
            tool("zoom", "zoom", QStringLiteral("放大镜"),
                 QStringLiteral("左键放大一档，右键缩小一档。")),
            tool("open-folder", "folder",
                 QStringLiteral("打开导出文件夹"),
                 QStringLiteral("在文件管理器里打开导出目录。"),
                 QString(), true, false),
        };
    } else {
        // 色彩/合成节点：查看工具 + 运行。
        tools = {
            tool("eyedropper", "eyedropper", QStringLiteral("取色笔"),
                 QStringLiteral("点画面读那一点的颜色（状态栏显示 RGB）。")),
            tool("hand", "hand", QStringLiteral("手形"),
                 QStringLiteral("拖动平移画面（只在固定缩放时有效）。")),
            tool("zoom", "zoom", QStringLiteral("放大镜"),
                 QStringLiteral("左键放大一档，右键缩小一档。")),
        };
    }
    m_viewer->setTools(tools);
    onToolChanged(m_viewer->currentTool());
}

void NodeWorkspace::onToolChanged(const QString &id)
{
    using Viewer = PageShared::CompareViewer;
    if (id == QStringLiteral("point-fg")) {
        m_viewer->setToolMode(Viewer::ToolSelect);
        m_viewer->setPointForeground(true);
    } else if (id == QStringLiteral("point-bg")) {
        m_viewer->setToolMode(Viewer::ToolSelect);
        m_viewer->setPointForeground(false);
    } else if (id == QStringLiteral("marquee")) {
        m_viewer->setToolMode(Viewer::ToolMarquee);
    } else if (id == QStringLiteral("lasso")) {
        m_viewer->setToolMode(Viewer::ToolLasso);
    } else if (id == QStringLiteral("brush")) {
        m_viewer->setToolMode(Viewer::ToolBrush);
    } else if (id == QStringLiteral("trimap")) {
        m_viewer->setToolMode(Viewer::ToolTrimap);
    } else if (id == QStringLiteral("eraser")) {
        m_viewer->setToolMode(Viewer::ToolEraser);
    } else if (id == QStringLiteral("eyedropper")) {
        m_viewer->setToolMode(Viewer::ToolEyedropper);
    } else if (id == QStringLiteral("hand")) {
        m_viewer->setToolMode(Viewer::ToolHand);
    } else if (id == QStringLiteral("zoom")) {
        m_viewer->setToolMode(Viewer::ToolZoom);
    }
}

bool NodeWorkspace::guardRunning(const QString &action)
{
    if (!m_runner->isRunning())
        return false;
    const NodeInstance *running = m_model.node(m_runner->runningNodeId());
    showStatus(QStringLiteral("任务运行中：「%1」正在跑，现在%2会让"
                              "结果和参数对不上。等它跑完，或先点节点上"
                              "的取消，再%2。")
                   .arg(running ? running->name
                                : m_runner->runningNodeId(),
                        action),
               true);
    return true;
}

void NodeWorkspace::chooseMaterial(bool sequenceFolder)
{
    if (guardRunning(QStringLiteral("选素材")))
        return;
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("loader")) {
        showStatus(QStringLiteral("先选中一个导入节点，再选素材。"), true);
        return;
    }
    const QString current =
        node->params.value(QStringLiteral("path")).toString();
    AppDialog::selectPaths(this, sequenceFolder ? AppDialog::FileSelection::Directory
                                               : AppDialog::FileSelection::OpenFile,
        sequenceFolder ? QStringLiteral("选择图片序列文件夹") : QStringLiteral("选择视频或图片"),
        current, sequenceFolder ? QString() : QStringLiteral("素材 (*.mp4 *.mov *.avi *.mkv *.png *.jpg *.jpeg *.exr *.tif *.tiff);;视频 (*.mp4 *.mov *.avi *.mkv);;"
                                  "图片 (*.png *.jpg *.jpeg *.exr *.tif *.tiff);;"
                                 "所有文件 (*)"), [this, id=node->id](QStringList paths) {
    const auto chosen = paths.value(0);
    if (chosen.isEmpty() || id != m_selectedNodeId || !m_model.node(id)
        || guardRunning(QStringLiteral("选择素材")))
        return;
    m_model.setParam(m_selectedNodeId, QStringLiteral("path"), chosen);
    m_paramPanel->showNode(QString());
    m_paramPanel->showNode(m_selectedNodeId);
    emit graphEdited();
    openMaterial(id, true);
    });
}

void NodeWorkspace::onToolActivated(const QString &id)
{
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node)
        return;
    // 会改参数/删结果的工具运行中拦下；序列识别/打开文件夹只读，放行。
    static const QStringList kMutatingTools = {
        QStringLiteral("import-video"), QStringLiteral("import-sequence"),
        QStringLiteral("clear-material"), QStringLiteral("delete-point"),
        QStringLiteral("clear-points"), QStringLiteral("undo"),
        QStringLiteral("reset"), QStringLiteral("apply"),
    };
    if (kMutatingTools.contains(id)
        && guardRunning(QStringLiteral("改这个节点")))
        return;
    // 运行控制只在节点悬浮小面板（开始/暂停/取消）和 Ctrl+R，
    // 工具栏不再重复放运行按钮（CC 不许重复入口）。
    if (id == QStringLiteral("import-video")) {
        chooseMaterial(false);
    } else if (id == QStringLiteral("import-sequence")) {
        chooseMaterial(true);
    } else if (id == QStringLiteral("detect-sequence")) {
        m_inspectRequest = m_bridge->sendQueryRequest("inspectSequence", node->params, 30000);
        if (m_inspectRequest < 0) showStatus(tr("无法扫描序列，请检查后台连接。"), true);
    } else if (id == QStringLiteral("open-folder")) {
        QString dir;
        if (node->typeId == QStringLiteral("export")) {
            dir = node->params.value(QStringLiteral("out_dir")).toString();
            if (dir.isEmpty())
                dir = m_runner->nodeOutDir(node->id);
        } else {
            const QString path =
                node->params.value(QStringLiteral("path")).toString();
            dir = QFileInfo(path).isDir()
                      ? path
                      : QFileInfo(path).absolutePath();
        }
        if (dir.isEmpty() || !QDir(dir).exists()) {
            showStatus(QStringLiteral("文件夹还不存在：%1，先选素材/"
                                      "跑一次导出。")
                           .arg(dir),
                       true);
            return;
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    } else if (id == QStringLiteral("clear-material")) {
        m_model.setParam(m_selectedNodeId, QStringLiteral("path"),
                         QString());
        m_paramPanel->showNode(QString());
        m_paramPanel->showNode(m_selectedNodeId);
        emit graphEdited();
        openMaterial(m_selectedNodeId, true);
        showStatus(QStringLiteral("已清除素材参数，可以重新选。"));
    } else if (id == QStringLiteral("delete-point")
               || id == QStringLiteral("clear-points")) {
        const int frame = m_timeline->localFrame();
        QVector<PromptFrame> prompts = promptsOf(node->params);
        if (id == QStringLiteral("clear-points")) {
            const int frames = prompts.size();
            prompts.clear();
            m_model.beginUndoGroup();
            m_model.setParam(m_selectedNodeId, QStringLiteral("prompts"),
                             QJsonArray());
            m_model.setParam(m_selectedNodeId, QStringLiteral("points"),
                             QJsonValue());
            m_model.setParam(m_selectedNodeId, QStringLiteral("labels"),
                             QJsonValue());
            m_model.setParam(m_selectedNodeId, QStringLiteral("box"),
                             QJsonValue());
            m_model.setNodeOutputs(m_selectedNodeId, {});
            m_viewer->clearPointSelection();
            m_model.endUndoGroup();
            clearPointPreview();
            m_paramPanel->refresh();
            emit graphEdited();
            refreshViewer();
            showStatus(frames > 0
                           ? QStringLiteral("已清除所有目标的 %1 组提示。")
                                 .arg(frames)
                           : QStringLiteral("本来就没有提示，不用清。"));
            return;
        }
        const int index = promptIndex(prompts, frame, node->params);
        if (index < 0 || prompts.at(index).points.isEmpty()) {
            showStatus(QStringLiteral("第 %1 帧没有点可删。")
                           .arg(m_timeline->frame()),
                       true);
            return;
        }
        const QPoint selected = m_viewer->selectedPoint();
        const QJsonArray match{selected.x(), selected.y()};
        int target = prompts[index].points.size() - 1;
        if (selected.x() >= 0)
            while (target >= 0 && prompts[index].points.at(target).toArray() != match) --target;
        if (target < 0) return;
        prompts[index].points.removeAt(target);
        prompts[index].labels.removeAt(target);
        m_viewer->clearPointSelection();
        const bool stillHasPrompt = !prompts.at(index).isEmpty();
        if (prompts.at(index).isEmpty())
            prompts.removeAt(index);
        m_model.beginUndoGroup();
        m_model.setParam(m_selectedNodeId, QStringLiteral("prompts"),
                         promptsToJson(prompts));
        if (prompts.isEmpty()) m_model.setNodeOutputs(m_selectedNodeId, {});
        else m_model.setParam(m_selectedNodeId, "frame_idx", frame);
        m_model.setParam(m_selectedNodeId, QStringLiteral("points"),
                         QJsonValue());
        m_model.setParam(m_selectedNodeId, QStringLiteral("labels"),
                         QJsonValue());
        m_model.setParam(m_selectedNodeId, QStringLiteral("box"),
                         QJsonValue());
        m_model.endUndoGroup();
        m_paramPanel->refresh();
        emit graphEdited();
        clearPointPreview();
        refreshViewer();
        if (stillHasPrompt) schedulePointPreview();
        showStatus(QStringLiteral("已删除第 %1 帧的点。").arg(m_timeline->frame()));
    } else if (id == QStringLiteral("undo")
               && node->typeId == QStringLiteral("refine")) {
        const int frame =
            node->params.value(QStringLiteral("frame")).toInt(0);
        const QString out =
            QDir(m_runner->nodeOutDir(node->id))
                .filePath(QStringLiteral("refined/%1").arg(
                    PageShared::frameFileName(
                        QStringLiteral("alpha_%04d.png"), frame)));
        const QString backup = out + QStringLiteral(".bak");
        if (!QFileInfo::exists(backup)) {
            showStatus(QStringLiteral("这帧没有精修前的备份，"
                                      "没法撤销（先精修一次才有）。"),
                       true);
            return;
        }
        const QString tmp = out + QStringLiteral(".undo_tmp");
        QFile::remove(tmp);
        if (!QFile::copy(backup, tmp)
            || (QFileInfo::exists(out) && !QFile::remove(out))
            || !QFile::rename(tmp, out)) {
            QFile::remove(tmp);
            showStatus(QStringLiteral("撤销失败：备份文件拷不回来，"
                                      "可能是磁盘满了。"),
                       true);
            return;
        }
        // 这帧结果变了：精修和下游（导出）标脏，别还显已算完。
        m_model.markDirtyFrom(m_selectedNodeId);
        emit graphEdited();
        showStatus(QStringLiteral("已撤销这帧的精修。"));
        refreshViewer();
    } else if (id == QStringLiteral("reset")
               && node->typeId == QStringLiteral("refine")) {
        const int frame =
            node->params.value(QStringLiteral("frame")).toInt(0);
        const QString out =
            QDir(m_runner->nodeOutDir(node->id))
                .filePath(QStringLiteral("refined/%1").arg(
                    PageShared::frameFileName(
                        QStringLiteral("alpha_%04d.png"), frame)));
        const bool deleted =
            QFileInfo::exists(out) && QFile::remove(out);
        const bool deletedBak =
            QFile::remove(out + QStringLiteral(".bak"));
        const NodeTypeDef *type = node->type();
        bool paramsChanged = false;
        m_model.beginUndoGroup();
        for (const ParamDef &def : type->params)
            if (def.key != QStringLiteral("model")
                && def.key != QStringLiteral("frame"))
                paramsChanged = m_model.setParam(
                                    m_selectedNodeId, def.key,
                                    def.defaultValue)
                    || paramsChanged;
        m_model.endUndoGroup();
        if (!deleted && !deletedBak && !paramsChanged) {
            // 本来就是默认值、这帧也没精修过：不标脏、不报
            // 假重置（以前无条件标脏+未保存）。
            showStatus(QStringLiteral(
                "这帧本来就是默认参数，也没有精修结果，"
                "不用重置。"));
            return;
        }
        if (deleted || deletedBak)
            m_model.markDirtyFrom(m_selectedNodeId);
        m_paramPanel->refresh();
        emit graphEdited();
        showStatus(deleted ? QStringLiteral("已重置为默认值，并删除了"
                                            "这帧的精修结果。")
                           : QStringLiteral("已重置为默认值"
                                            "（这帧本来就没精修过）。"));
    } else if (id == QStringLiteral("apply")
               && node->typeId == QStringLiteral("refine")) {
        m_model.setParam(m_selectedNodeId,
                         QStringLiteral("apply_to_sequence"), true);
        m_paramPanel->showNode(QString());
        m_paramPanel->showNode(m_selectedNodeId);
        m_runner->runNode(m_selectedNodeId);
    }
}

void NodeWorkspace::onPointMoved(const QPoint &from, const QPoint &to)
{
    const auto *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != "select" || guardRunning(tr("移动点"))) return;
    auto prompts = promptsOf(node->params);
    const int frame = m_timeline->localFrame();
    const int index = promptIndex(prompts, frame, node->params);
    if (index < 0 || from == to) return;
    for (auto point : prompts[index].points) {
        if (point.toArray() != QJsonArray{from.x(), from.y()}) continue;
        point = QJsonArray{to.x(), to.y()};
        m_model.beginUndoGroup();
        m_model.setParam(node->id, "prompts", promptsToJson(prompts));
        m_model.setParam(node->id, "frame_idx", frame);
        m_model.endUndoGroup();
        m_paramPanel->refresh();
        emit graphEdited();
        refreshViewer();
        schedulePointPreview();
        break;
    }
}

void NodeWorkspace::onPointClicked(const QPoint &pos, bool foreground)
{
    if (guardRunning(QStringLiteral("打点")))
        return;
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("select"))
        return;
    const int frame = m_timeline->localFrame();
    if (frame < 0 || frame >= m_timeline->totalFrames()) return;
    QVector<PromptFrame> prompts = promptsOf(node->params);
    const int index = promptIndex(prompts, frame, node->params, true);
    prompts[index].points.append(QJsonArray{pos.x(), pos.y()});
    prompts[index].labels.append(foreground ? 1 : 0);
    const int framePoints = prompts.at(index).points.size();
    m_model.beginUndoGroup();
    if (prompts.size() == 1) m_model.setParam(m_selectedNodeId, "reference_frame", frame);
    if (m_viewer->viewMode() == 0) m_viewer->setViewMode(3);
    m_model.setParam(m_selectedNodeId, QStringLiteral("prompts"),
                     promptsToJson(prompts));
    m_model.setParam(m_selectedNodeId, QStringLiteral("frame_idx"), frame);
    // 老工程的顶层提示并进 prompts 后删掉，免得两份并存互相打架。
    m_model.setParam(m_selectedNodeId, QStringLiteral("points"),
                     QJsonValue());
    m_model.setParam(m_selectedNodeId, QStringLiteral("labels"),
                     QJsonValue());
    m_model.setParam(m_selectedNodeId, QStringLiteral("box"), QJsonValue());
    m_model.endUndoGroup();
    m_paramPanel->refresh();
    emit graphEdited();
    refreshViewer();
    schedulePointPreview(); // 点选完就出当前帧遮罩，不用先跑整段
    showStatus(QStringLiteral("已打%1点 (%2, %3)：第 %4 帧共 %5 个点%6。")
                   .arg(foreground ? QStringLiteral("前景")
                                   : QStringLiteral("背景"))
                   .arg(pos.x())
                   .arg(pos.y())
                   .arg(m_timeline->frame())
                   .arg(framePoints)
                   .arg(prompts.size() > 1
                            ? QStringLiteral("，另有 %1 组提示")
                                  .arg(prompts.size() - 1)
                            : QString()));
}

bool NodeWorkspace::onMarqueeSelected(const QRect &rectIn)
{
    if (guardRunning(QStringLiteral("框选")))
        return false;
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("select"))
        return false;
    const QRect rect = rectIn.normalized();
    if (rect.width() <= 1 || rect.height() <= 1) {
        // 单击（零面积）不是框选：不写入参数，免得把好框冲掉。
        showStatus(QStringLiteral("框太小没存：按住拖出一个框，"
                                  "框住要抠的人再松手。"),
                   true);
        return false;
    }
    const int frame = m_timeline->localFrame();
    if (frame < 0 || frame >= m_timeline->totalFrames()) return false;
    QVector<PromptFrame> prompts = promptsOf(node->params);
    const int index = promptIndex(prompts, frame, node->params, true);
    prompts[index].box =
        QJsonArray{rect.left(), rect.top(), rect.right(), rect.bottom()};
    m_model.beginUndoGroup();
    if (prompts.size() == 1) m_model.setParam(m_selectedNodeId, "reference_frame", frame);
    if (m_viewer->viewMode() == 0) m_viewer->setViewMode(3);
    m_model.setParam(m_selectedNodeId, QStringLiteral("prompts"),
                     promptsToJson(prompts));
    m_model.setParam(m_selectedNodeId, QStringLiteral("frame_idx"), frame);
    m_model.setParam(m_selectedNodeId, QStringLiteral("points"),
                     QJsonValue());
    m_model.setParam(m_selectedNodeId, QStringLiteral("labels"),
                     QJsonValue());
    m_model.setParam(m_selectedNodeId, QStringLiteral("box"), QJsonValue());
    m_model.endUndoGroup();
    m_paramPanel->refresh();
    emit graphEdited();
    refreshViewer();
    schedulePointPreview(); // 框选松手就出当前帧遮罩
    showStatus(QStringLiteral("第 %1 帧框选已存：(%2, %3) 到 (%4, %5)。"
                              "点节点上的开始跑整段。")
                   .arg(m_timeline->frame())
                   .arg(rect.left())
                   .arg(rect.top())
                   .arg(rect.right())
                   .arg(rect.bottom()));
    return true;
}

void NodeWorkspace::onTrimapChanged()
{
    // 运行中画的笔不存盘（存了会和正在算的那帧对不上）；任务结束
    // 刷新查看器时会按盘上旧遮罩重读，运行中画的这几笔不生效。
    if (guardRunning(QStringLiteral("画 trimap")))
        return;
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || (node->typeId != QStringLiteral("refine")
                  && node->typeId != QStringLiteral("matte")))
        return;
    // 抠像节点画的笔存下游精修目录（执行器只读那里）；以前存
    // 抠像自己目录，精修永远读不到，笔画静默不生效（审计实测）。
    const QString trimapNode = trimapNodeIdFor(*node);
    if (trimapNode.isEmpty()) {
        showStatus(QStringLiteral(
                       "这个抠像节点还没连精修节点，画笔没地方生效："
                       "先把 Alpha 连到精修的蒙版口再画。"),
                   true);
        return;
    }
    const QString dir =
        QDir(m_runner->nodeOutDir(trimapNode))
            .filePath(QStringLiteral("trimap"));
    QDir().mkpath(dir);
    const QString path = QDir(dir).filePath(PageShared::frameFileName(
        QStringLiteral("trimap_overlay_%04d.png"), m_timeline->localFrame()));
    if (!PageShared::saveTrimapOverlay(m_viewer->trimapOverlay(), path)) {
        showStatus(QStringLiteral("画笔遮罩存不下来：%1").arg(path), true);
        return;
    }
    // 画笔帧就是精修关键帧（切帧本身不写参，画的时候写）。
    if (trimapNode == m_selectedNodeId
        || m_model.node(trimapNode)->typeId
               == QStringLiteral("refine"))
        m_model.setParam(trimapNode, QStringLiteral("frame"),
                         m_timeline->localFrame());
    // 笔画变了：精修和下游结果过期，标脏别还显已算完。
    m_model.markDirtyFrom(trimapNode);
    emit graphEdited();
    showStatus(QStringLiteral("画笔遮罩已存，精修这帧时叠到 "
                              "trimap 上。"));
}

void NodeWorkspace::onFilesDropped(const QStringList &paths)
{
    if (guardRunning(QStringLiteral("拖入素材")))
        return;
    QStringList local;
    for (const QString &path : paths)
        if (!path.startsWith(QStringLiteral("http://"))
            && !path.startsWith(QStringLiteral("https://")))
            local.append(path);
    if (local.isEmpty()) {
        showStatus(QStringLiteral("浏览器里的在线视频要先下载到本地"
                                  "再拖进来，直接拖网址导不了。"),
                   true);
        return;
    }
    // 拖到查看器上：填进选中的导入节点；没选中导入节点就找第一个。
    QString loaderId;
    const NodeInstance *selected = m_model.node(m_selectedNodeId);
    if (selected && selected->typeId == QStringLiteral("loader"))
        loaderId = selected->id;
    if (loaderId.isEmpty())
        for (const NodeInstance &node : m_model.nodes())
            if (node.typeId == QStringLiteral("loader")) {
                loaderId = node.id;
                break;
            }
    if (loaderId.isEmpty()) {
        showStatus(QStringLiteral("图里没有导入节点：先在节点面板"
                                  "添加一个导入素材节点，再拖文件。"),
                   true);
        return;
    }
    const QString path = local.first();
    m_model.setParam(loaderId, QStringLiteral("path"), path);
    selectNode(loaderId);
    emit graphEdited();
    openMaterial(loaderId, true);
}

void NodeWorkspace::setView(int index)
{
    m_viewer->setViewMode(index);
    refreshViewer();
}

void NodeWorkspace::setChannel(int channel)
{
    m_viewer->setChannel(channel);
    if (channel == 4) {
        // Alpha 通道看的是当前图的透明度：节点没有 Alpha/蒙版/前景
        // 输出时（比如导入节点）多半全白，别误以为还没跑。
        const NodeInstance *node = m_model.node(m_viewerNodeId);
        const bool hasAlpha = node
            && (node->outputs.contains(QStringLiteral("alpha"))
                || node->outputs.contains(QStringLiteral("mask"))
                || node->outputs.contains(QStringLiteral("fg")));
        showStatus(hasAlpha
                       ? QStringLiteral("Alpha 通道")
                       : QStringLiteral("Alpha 通道：当前节点没有 "
                                        "Alpha 输出，看的是原图自带"
                                        "透明度（多半全白）。切回全彩"
                                        "看原片。"));
        return;
    }
    showStatus(channel == 0 ? QStringLiteral("全彩")
               : channel == 1 ? QStringLiteral("红色通道")
               : channel == 2 ? QStringLiteral("绿色通道")
                              : QStringLiteral("蓝色通道"));
}

void NodeWorkspace::installShortcuts()
{
    // Fusion 查看器快捷键（键位走登记表，设置里改了这里跟着变）。
    // 节点画布自己的键（Ctrl+C/X/V/Z/Y、Delete、Shift+Space 等）
    // 在画布聚焦时由画布处理，这里不重复注册，免得 ambiguous。
    auto add = [this](const char *id, bool alt, auto slot) {
        auto *shortcut = MatteboxShortcuts::makeShortcut(
            this, QString::fromLatin1(id), alt);
        connect(shortcut, &QShortcut::activated, this, [slot] {
            if (!typingInInput())
                slot();
        });
    };
    add("viewer_left", false, [this] { setView(0); });
    add("viewer_right", false, [this] { setView(3); });
    add("buffer_a", false, [this] { setView(0); });
    add("buffer_b", false, [this] { setView(3); });
    add("toggle_wipe", false, [this] {
        m_viewer->setMode(
            m_viewer->mode() == PageShared::CompareViewer::WipeCompare
                ? PageShared::CompareViewer::Single
                : PageShared::CompareViewer::WipeCompare);
    });
    add("channel_r", false, [this] { setChannel(1); });
    add("channel_g", false, [this] { setChannel(2); });
    add("channel_a", false, [this] { setChannel(4); });
    add("channel_c", false, [this] { setChannel(0); });
    add("channel_m", false, [this] { setChannel(4); });
    // B：精修/抠像节点是画笔，别的节点是看蓝色通道（老五页分工）。
    add("brush", false, [this] {
        const NodeInstance *node = m_model.node(m_selectedNodeId);
        if (node && (node->typeId == QStringLiteral("refine")
                     || node->typeId == QStringLiteral("matte")))
            m_viewer->setCurrentTool(QStringLiteral("brush"));
        else
            setChannel(3);
    });
    add("eraser", false, [this] {
        const NodeInstance *node = m_model.node(m_selectedNodeId);
        if (node && (node->typeId == QStringLiteral("refine")
                     || node->typeId == QStringLiteral("matte")))
            m_viewer->setCurrentTool(QStringLiteral("eraser"));
    });
    add("fit_viewer", false, [this] { m_viewer->setZoomPercent(0); });
    add("zoom_100", false, [this] { m_viewer->setZoomPercent(100); });
    auto zoomStep = [this](int direction) {
        const int current = m_viewer->effectiveZoomPercent();
        if (direction > 0) {
            for (const int level : {25, 50, 100, 200, 400, 600, 800, 1000})
                if (level > current) {
                    m_viewer->setZoomPercent(level);
                    return;
                }
        } else {
            int target = 0;
            for (const int level : {25, 50, 100, 200, 400, 600, 800, 1000})
                if (level < current)
                    target = level;
            m_viewer->setZoomPercent(target);
        }
    };
    add("zoom_in", false, [zoomStep] { zoomStep(1); });
    add("zoom_in", true, [zoomStep] { zoomStep(1); });
    add("zoom_out", false, [zoomStep] { zoomStep(-1); });
    add("zoom_out", true, [zoomStep] { zoomStep(-1); });
}

} // namespace mattebox::nodes
