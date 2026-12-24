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
#include "../controls/check_box.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QLabel>
#include <QVBoxLayout>
#include "../controls/app_dialog.h"
#include <QFileInfo>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLineEdit>
#include <QShortcut>
#include <QUrl>
#include <algorithm>
#include <cmath>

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
                 QStringLiteral("左键点选绿点或红点，再点这里或按 Delete 删除。重叠时重复点击切换。未选中时删除本帧最后一个点。"), QString(),
                 true, false),
            tool("clear-points", "x", QStringLiteral("清空点"),
                 QStringLiteral("清空所有目标的点、框和跟踪结果，可撤销。"), QString(),
                 true, false),
        };
    } else if (type == QStringLiteral("polygon")) {
        tools = {
            tool("polygon-click", "lasso", QStringLiteral("Click：绘制顶点"),
                 QStringLiteral("逐次单击添加顶点；点回第一个顶点闭合。")),
            tool("polygon-draw", "paintbrush", QStringLiteral("Draw Append：拖画"),
                 QStringLiteral("按住左键沿轮廓拖动，松开完成自由绘制。")),
            tool("polygon-edit", "circle-plus", QStringLiteral("插入并修改"),
                 QStringLiteral("拖动顶点调整；单击闭合边线插入顶点。")),
            tool("polygon-modify", "hand", QStringLiteral("Modify Only：只修改"),
                 QStringLiteral("只拖动已有顶点，不会插入新点；多点选中时拖一个点整组移动。")),
            tool("polygon-select", "point", QStringLiteral("选择顶点"),
                 QStringLiteral("单击选中顶点；Ctrl 加选/减选，空白处拖框选多个点；选中后按 Delete 删除。")),
            tool("polygon-done", "lock", QStringLiteral("Done：锁定形状"),
                 QStringLiteral("结束绘制并锁定，防止误改。")),
            tool("polygon-close", "check", QStringLiteral("闭合形状"),
                 QStringLiteral("连接末点与首点；至少需要 3 个顶点。"), QString(), true, false),
            tool("polygon-select-all", "frames", QStringLiteral("全选顶点"),
                 QStringLiteral("选择全部顶点，之后可整体移动。"), QString(), true, false),
            tool("polygon-box", "marquee", QStringLiteral("形状框"),
                 QStringLiteral("显示选中点的外接框（没选点时框住全部点）；"
                                "在“Modify Only”里拖角点缩放、拖框内整体移动。"), QString(), true, false),
            tool("polygon-controls", "eye", QStringLiteral("显示/隐藏控制点"),
                 QStringLiteral("切换轮廓线和顶点控制点显示；隐藏后仍可点选和拖动。"), QString(), true, false),
            tool("polygon-reduce", "circle-minus", QStringLiteral("减少控制点"),
                 QStringLiteral("按 2 像素垂距容差去掉近似直线上的多余顶点。"), QString(), true, false),
            tool("polygon-delete", "trash", QStringLiteral("删除选中顶点"),
                 QStringLiteral("选中顶点后删除。"), QString(), true, false),
            tool("polygon-delete-all", "x", QStringLiteral("删除全部顶点"),
                 QStringLiteral("清空当前 Polygon 形状。"), QString(), true, false),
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
    } else if (type == QStringLiteral("rotoBrush")) {
        tools = {
            tool("roto-fg", "paintbrush", QStringLiteral("前景笔"),
                 QStringLiteral("在主体内部按住左键画绿色前景笔，松手立即出当前帧分割轮廓；"
                                "按住 Alt 临时切背景笔。Ctrl+上下拖动或按 [ ] 调笔刷大小。"),
                 QStringLiteral("B")),
            tool("roto-bg", "eraser", QStringLiteral("背景笔"),
                 QStringLiteral("按住左键画红色背景笔，剔除误选区域（也可在任何笔刷下按 Alt+左键）。"),
                 QStringLiteral("E")),
            tool("roto-refine", "heal", QStringLiteral("精修笔"),
                 QStringLiteral("沿头发等半透明边缘画一笔标记精修区域：随所属传播段带到每一帧，"
                                "按每帧轮廓边缘生成 trimap 灰带交 ViTMatte 出软 alpha。"
                                "Alt+左键擦精修区域，不必删整笔。"),
                 QStringLiteral("J")),
            tool("roto-strokes", "eye", QStringLiteral("笔触显隐"),
                 QStringLiteral("显示/隐藏笔触（H）：检查轮廓时不遮画面；"
                                "预览出图后笔触自动变淡，选中笔高亮。"),
                 QStringLiteral("H"), true, false),
            tool("roto-contour", "lasso", QStringLiteral("轮廓视图"),
                 QStringLiteral("alpha=0.5 等值线红线叠原图，边缘贴合一眼可判；再点关闭。"),
                 QString(), true, false),
            tool("roto-dim", "trimap", QStringLiteral("背景压暗"),
                 QStringLiteral("前景保持原样、背景压暗，检查漏选/误选；再点关闭。"),
                 QString(), true, false),
            tool("roto-freeze", "pin", QStringLiteral("冻结整段"),
                 QStringLiteral("只锁基础 alpha（传播+精修）到磁盘；Feather/对比/边缘偏移/"
                                "减抖/去溢色冻结后可直接调、实时生效不重传播。"
                                "改笔触或分割参数才失效。"),
                 QString(), true, false),
            tool("roto-unfreeze", "rotate-ccw", QStringLiteral("解冻"),
                 QStringLiteral("清掉磁盘冻结缓存，播放/导出改读节点自己的输出帧。"),
                 QString(), true, false),
            tool("roto-clear", "trash", QStringLiteral("清除笔触"),
                 QStringLiteral("清空这个节点的全部笔触（可撤销 Ctrl+Z）。"),
                 QString(), true, false),
            tool("hand", "hand", QStringLiteral("手形"),
                 QStringLiteral("拖动平移画面（只在固定缩放时有效）。")),
            tool("zoom", "zoom", QStringLiteral("放大镜"),
                 QStringLiteral("左键放大一档，右键缩小一档。")),
        };
    } else if (type == QStringLiteral("cleanplate")
               || type == QStringLiteral("deltaKeyer")) {
        // Fusion 吸色：吸管点绿幕、或框选拖住一块干净绿幕，
        // 颜色自动进背景色参数，当前帧立刻重算看效果。
        tools = {
            tool("eyedropper", "eyedropper", QStringLiteral("吸管吸色"),
                 QStringLiteral("在查看器点一下绿幕（避开人、反光和"
                                "边缘），幕布颜色自动填进背景色，"
                                "当前帧立刻出效果。")),
            tool("marquee", "marquee", QStringLiteral("框选吸色"),
                 QStringLiteral("拖框住一块干净绿幕松手，框内平均"
                                "颜色填进背景色。幕布不均匀时框选"
                                "比点选稳。")),
            tool("hand", "hand", QStringLiteral("手形"),
                 QStringLiteral("拖动平移画面（只在固定缩放时有效）。")),
            tool("zoom", "zoom", QStringLiteral("放大镜"),
                 QStringLiteral("左键放大一档，右键缩小一档。")),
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
    } else if (id == QStringLiteral("polygon-click")) {
        m_viewer->setToolMode(Viewer::ToolPolygonClick);
    } else if (id == QStringLiteral("polygon-draw")) {
        m_viewer->setToolMode(Viewer::ToolPolygonDraw);
    } else if (id == QStringLiteral("polygon-edit")) {
        m_viewer->setToolMode(Viewer::ToolPolygonEdit);
    } else if (id == QStringLiteral("polygon-modify")) {
        m_viewer->setToolMode(Viewer::ToolPolygonModify);
    } else if (id == QStringLiteral("polygon-select")) {
        m_viewer->setToolMode(Viewer::ToolPolygonSelect);
    } else if (id == QStringLiteral("polygon-done")) {
        m_viewer->setToolMode(Viewer::ToolPolygonDone);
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
    } else if (id == QStringLiteral("roto-fg")) {
        m_viewer->setToolMode(Viewer::ToolRotoFg);
    } else if (id == QStringLiteral("roto-bg")) {
        m_viewer->setToolMode(Viewer::ToolRotoBg);
    } else if (id == QStringLiteral("roto-refine")) {
        m_viewer->setToolMode(Viewer::ToolRotoRefine);
    }
    updateRotoToolShortcuts();
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (node && node->typeId == QStringLiteral("rotoBrush")
        && (id == QStringLiteral("roto-fg")
            || id == QStringLiteral("roto-bg")
            || id == QStringLiteral("roto-refine"))) {
        showStatus(QStringLiteral(
            "Roto 画笔：左键前景、Alt 背景（精修工具 Alt 擦精修）；"
            "[ ] 恒调笔刷大小，左右方向键逐帧，H 笔触显隐。"));
    }
}

void NodeWorkspace::updateRotoToolShortcuts()
{
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    const int mode = m_viewer->toolMode();
    const bool rotoTool = node
        && node->typeId == QStringLiteral("rotoBrush")
        && (mode == PageShared::CompareViewer::ToolRotoFg
            || mode == PageShared::CompareViewer::ToolRotoBg
            || mode == PageShared::CompareViewer::ToolRotoRefine);
    // [] 双义消解：Roto 工具激活时标尺 [] 逐帧禁用、工作区
    // [] 调笔刷启用，焦点在哪都一样；逐帧走左右方向键。
    m_timeline->setBracketFrameStepEnabled(!rotoTool);
    // [] / H 本体走 QApplication 事件过滤（见 eventFilter 按
    // key/text 双判），不用 QShortcut：合成/特殊键盘布局下
    // QShortcut 匹配会串键，事件过滤所见即所得。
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
    if (id.startsWith(QStringLiteral("roto-"))) {
        handleRotoToolAction(id);
        return;
    }
    // Polygon 的动作按钮（不可勾选，只发 toolActivated，不走 onToolChanged）：
    // 以前挂错在 onToolChanged 上，点完一点反应都没有。
    if (id.startsWith(QStringLiteral("polygon-"))) {
        if (guardRunning(QStringLiteral("编辑多边形蒙版")))
            return;
        if (id == QStringLiteral("polygon-close")) {
            const int closed = m_viewer->closePolygonShape();
            if (closed == 1)
                showStatus(QStringLiteral("多边形已闭合。"));
            else if (closed == 2)
                showStatus(QStringLiteral("多边形已经是闭合的。"));
            else
                showStatus(QStringLiteral("闭合需要至少 3 个顶点。"), true);
        } else if (id == QStringLiteral("polygon-select-all")) {
            const int count = m_viewer->selectAllPolygonPoints();
            showStatus(count > 0
                           ? QStringLiteral("已全选 %1 个顶点。").arg(count)
                           : QStringLiteral("还没有顶点可选。"),
                       count == 0);
        } else if (id == QStringLiteral("polygon-box")) {
            const bool shown = m_viewer->togglePolygonShapeBox();
            showStatus(shown
                           ? QStringLiteral("形状框已显示：切到“Modify Only”拖角点缩放、拖框内移动。")
                           : QStringLiteral("形状框已隐藏。"));
        } else if (id == QStringLiteral("polygon-controls")) {
            const bool shown = m_viewer->togglePolygonControls();
            showStatus(shown ? QStringLiteral("已显示轮廓和控制点。")
                             : QStringLiteral("已隐藏轮廓控制点（仍可点选和拖动顶点）。"));
        } else if (id == QStringLiteral("polygon-reduce")) {
            const int count = m_viewer->reducePolygonPoints();
            showStatus(count > 0
                           ? QStringLiteral("已减少到 %1 个顶点。").arg(count)
                           : QStringLiteral("没有可减少的顶点（至少 4 个点，且多余点都在 2 像素容差内才会删）。"));
        } else if (id == QStringLiteral("polygon-delete")) {
            // Delete 键和工具按钮共用画布选中的顶点，结果提示由形状变化回写。
            m_viewer->deleteSelectedPolygonPoint();
        } else if (id == QStringLiteral("polygon-delete-all")) {
            m_viewer->deleteAllPolygonPoints();
        }
        return;
    }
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
        const int selected = m_viewer->selectedPointIndex();
        const int target = selected < 0 ? int(prompts[index].points.size()) - 1 : selected;
        if (target >= prompts[index].points.size()) return;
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
        showStatus(QStringLiteral("已删除第 %1 帧的第 %2 个点。Ctrl+Z 可撤销。")
                       .arg(m_timeline->frame()).arg(target + 1));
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

void NodeWorkspace::onPointMoved(int pointIndex, const QPoint &to)
{
    const auto *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != "select" || guardRunning(tr("移动点"))) return;
    auto prompts = promptsOf(node->params);
    const int frame = m_timeline->localFrame();
    const int index = promptIndex(prompts, frame, node->params);
    if (index < 0 || pointIndex < 0 || pointIndex >= prompts[index].points.size()) return;
    prompts[index].points[pointIndex] = QJsonArray{to.x(), to.y()};
    m_model.beginUndoGroup();
    m_model.setParam(node->id, "prompts", promptsToJson(prompts));
    m_model.setParam(node->id, "frame_idx", frame);
    m_model.endUndoGroup();
    m_paramPanel->refresh();
    emit graphEdited();
    refreshViewer();
    schedulePointPreview();
}

void NodeWorkspace::restoreSelectMaskOverlay()
{
    const NodeInstance *node = m_model.node(m_viewerNodeId);
    if (!node || node->typeId != QStringLiteral("select")
        || m_selectedNodeId != node->id)
        return;
    if (m_timeline->isPlaying())
        return; // 播放中不逐帧算 SAM；停下后 planNodePreview 再触发
    // 原片视图只在蒙版叠加开着时需要遮罩；前景/Alpha 本来就要。
    if (m_viewer->viewMode() == 0 && !m_viewer->maskTintEnabled())
        return;
    const int frame = m_timeline->localFrame();
    if (frame < 0 || frame >= m_timeline->totalFrames())
        return;
    if (m_previewFrame == frame && !m_previewMask.isNull())
        return; // 当前帧预览遮罩还在，refreshViewer 已在画
    // 已有正式结果蒙版能画就不无谓重算（与 refreshViewer 同口径）。
    QString formal;
    if (m_runner->runningNodeId() == node->id)
        formal = m_liveMasks.value(frame);
    const auto track = currentTrack(*node);
    if (formal.isEmpty()
        && track.value(QStringLiteral("frames")).toArray().contains(frame))
        formal = QDir(track.value(QStringLiteral("dir")).toString())
                     .filePath(PageShared::frameFileName(
                         QStringLiteral("mask_%04d.png"), frame));
    if (formal.isEmpty() && !node->outputs.contains("tracking")) {
        const QStringList files = routeFiles(*node, QStringLiteral("mask"));
        if (!files.isEmpty())
            formal = files.at(qBound(0, frame, int(files.size()) - 1));
    }
    QVector<PromptFrame> prompts = activePrompts(node->params);
    const bool hasPrompt = promptIndex(prompts, frame, node->params) >= 0;
    if (!formal.isEmpty() && QFileInfo::exists(formal)
        && (node->state == NodeState::Done || !hasPrompt))
        return; // 正式结果直接画；改过提示才走下面的预览重算
    if (!hasPrompt)
        return; // 这帧没提示点又没结果：不贴旧遮罩，也不空算
    if (!node->params.value(QStringLiteral("preview_on_click")).toBool(true))
        return;
    schedulePointPreview();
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

bool NodeWorkspace::applySampleColor(const QColor &color,
                                     const QString &how,
                                     const QVector<double> &rangeLo,
                                     const QVector<double> &rangeHi)
{
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node
        || (node->typeId != QStringLiteral("cleanplate")
            && node->typeId != QStringLiteral("deltaKeyer")))
        return false;
    if (!color.isValid()) {
        showStatus(QStringLiteral("没吸到颜色：先连上素材、等画面"
                                  "出来，再点绿幕吸色。"),
                   true);
        return true;
    }
    if (node->params.value(QStringLiteral("lock_picking")).toBool()) {
        showStatus(QStringLiteral(
                       "取样已锁定（Lock Color Picking 开着），背景色"
                       "没改。想重新吸色先关掉参数里的锁定。"),
                   true);
        return true;
    }
    m_model.beginUndoGroup();
    m_model.setParam(m_selectedNodeId, QStringLiteral("bg_r"),
                     color.red());
    m_model.setParam(m_selectedNodeId, QStringLiteral("bg_g"),
                     color.green());
    m_model.setParam(m_selectedNodeId, QStringLiteral("bg_b"),
                     color.blue());
    if (rangeLo.size() == 3 && rangeHi.size() == 3) {
        // 框选色度范围累积（M7）：和已有范围取并集，多次框
        // 不同明暗的幕布把范围撑大；Reset 按钮清空。
        const bool had = node->params.value(
            QStringLiteral("range_sampled")).toBool();
        const char *loKeys[3] = {"range_min_r", "range_min_g",
                                 "range_min_b"};
        const char *hiKeys[3] = {"range_max_r", "range_max_g",
                                 "range_max_b"};
        for (int c = 0; c < 3; ++c) {
            double lo = rangeLo.at(c), hi = rangeHi.at(c);
            if (had) {
                lo = qMin(lo, node->params.value(
                                  QString::fromLatin1(loKeys[c]))
                                  .toDouble(lo));
                hi = qMax(hi, node->params.value(
                                  QString::fromLatin1(hiKeys[c]))
                                  .toDouble(hi));
            }
            m_model.setParam(m_selectedNodeId,
                             QString::fromLatin1(loKeys[c]), lo);
            m_model.setParam(m_selectedNodeId,
                             QString::fromLatin1(hiKeys[c]), hi);
        }
        m_model.setParam(m_selectedNodeId,
                         QStringLiteral("range_sampled"), true);
    }
    m_model.endUndoGroup();
    m_model.markDirtyFrom(m_selectedNodeId);
    m_paramPanel->refresh();
    emit graphEdited();
    scheduleNodePreview();
    QString message = QStringLiteral(
        "%1吸到幕布色 RGB %2/%3/%4，已填进背景色，当前帧正在重算。")
        .arg(how).arg(color.red()).arg(color.green()).arg(color.blue());
    // 太灰当场提示（S4）：不用等跑 DK 才报错。
    const int channels[3] = {color.red(), color.green(), color.blue()};
    const int screen = channels[1] >= channels[0]
            && channels[1] >= channels[2] ? 1
        : channels[0] >= channels[2] ? 0 : 2;
    const int dominance = channels[screen]
        - (channels[(screen + 1) % 3] + channels[(screen + 2) % 3]) / 2;
    if (dominance < 8)
        message += QStringLiteral(
            " 注意：这个颜色太灰（主导通道只高 %1/255），多半"
            "吸到了主体/灰边，换一块干净幕布重吸。").arg(dominance);
    // 两节点 bg 不一致提示（S4）：清洁板与 DK 各吸各的，
    // 差太多主通道/标尺会打架。
    for (const NodeInstance &other : m_model.nodes()) {
        if (other.id == m_selectedNodeId
            || (other.typeId != QStringLiteral("cleanplate")
                && other.typeId != QStringLiteral("deltaKeyer")))
            continue;
        const int dr = other.params.value(QStringLiteral("bg_r"))
                           .toInt() - color.red();
        const int dg = other.params.value(QStringLiteral("bg_g"))
                           .toInt() - color.green();
        const int db = other.params.value(QStringLiteral("bg_b"))
                           .toInt() - color.blue();
        if (dr * dr + dg * dg + db * db > 60 * 60)
            message += QStringLiteral(
                " 注意：「%1」的背景色和刚吸的差很多，两边要在"
                "同一块幕布上吸色，不然标尺打架。").arg(other.name);
        break;
    }
    showStatus(message, dominance < 8);
    return true;
}

void NodeWorkspace::onEyedropperPicked(const QColor &color,
                                       const QPoint &pos)
{
    if (guardRunning(QStringLiteral("吸色")))
        return;
    if (applySampleColor(color, QStringLiteral("吸管")))
        return;
    showStatus(QStringLiteral("取色 (%1, %2)：RGB %3/%4/%5")
                   .arg(pos.x())
                   .arg(pos.y())
                   .arg(color.red())
                   .arg(color.green())
                   .arg(color.blue()));
}

bool NodeWorkspace::onMarqueeSelected(const QRect &rectIn)
{
    if (guardRunning(QStringLiteral("框选")))
        return false;
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (node
        && (node->typeId == QStringLiteral("cleanplate")
            || node->typeId == QStringLiteral("deltaKeyer"))) {
        // 框选吸色：框内像素平均色（Fusion 拖选采样）。用当前帧
        // 原片算，不拿结果图冒充。
        const QRect rect = rectIn.normalized().intersected(
            m_viewerSourceImage.rect());
        if (rect.width() <= 1 || rect.height() <= 1
            || m_viewerSourceImage.isNull()) {
            showStatus(QStringLiteral("框太小或画面还没出来：按住"
                                      "拖框住一块干净绿幕再松手。"),
                       true);
            return false;
        }
        const QImage img = m_viewerSourceImage.convertToFormat(
            QImage::Format_RGB32);
        // 中位数取样（S4）：框里混进主体像素时均值被拉偏，
        // 中位数不怕；同时统计色散和色度范围（5–95 百分位），
        // 范围累积进节点供 Ranges/Pre-Matte 用（M7）。
        QVector<int> reds, greens, blues;
        QVector<double> chromaR, chromaG, chromaB;
        const int stepX = qMax(1, rect.width() / 128);
        const int stepY = qMax(1, rect.height() / 128);
        for (int y = rect.top(); y <= rect.bottom(); y += stepY) {
            const QRgb *line =
                reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = rect.left(); x <= rect.right(); x += stepX) {
                const int r = qRed(line[x]), g = qGreen(line[x]),
                          b = qBlue(line[x]);
                reds.append(r); greens.append(g); blues.append(b);
                const double sum = qMax(1, r + g + b);
                chromaR.append(r / sum);
                chromaG.append(g / sum);
                chromaB.append(b / sum);
            }
        }
        if (reds.isEmpty())
            return false;
        auto median = [](QVector<int> values) {
            std::sort(values.begin(), values.end());
            return values.at(values.size() / 2);
        };
        auto percentile = [](QVector<double> values, double q) {
            std::sort(values.begin(), values.end());
            const int index = qBound(
                0, int(q * (values.size() - 1) + 0.5),
                int(values.size()) - 1);
            return values.at(index);
        };
        const int medR = median(reds), medG = median(greens),
                  medB = median(blues);
        double varSum = 0;
        for (int i = 0; i < reds.size(); ++i) {
            const double dr = reds.at(i) - medR;
            const double dg = greens.at(i) - medG;
            const double db = blues.at(i) - medB;
            varSum += dr * dr + dg * dg + db * db;
        }
        const int dispersion = int(std::sqrt(varSum / reds.size()));
        const QVector<double> rangeLo = {
            percentile(chromaR, 0.05), percentile(chromaG, 0.05),
            percentile(chromaB, 0.05)};
        const QVector<double> rangeHi = {
            percentile(chromaR, 0.95), percentile(chromaG, 0.95),
            percentile(chromaB, 0.95)};
        return applySampleColor(
            QColor(medR, medG, medB),
            QStringLiteral("框选（色散 ±%1%2）")
                .arg(dispersion)
                .arg(dispersion > 45
                         ? QStringLiteral("，框里可能混了主体/"
                                          "阴影，框干净幕布更准")
                         : QString()),
            rangeLo, rangeHi);
    }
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
    // 节点画布自己的键（Ctrl+C/X/V/Z/Y、Delete、Ctrl+Space 等）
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
    // B：精修/抠像节点是画笔，Roto 是前景笔，别的节点是看蓝色通道。
    add("brush", false, [this] {
        const NodeInstance *node = m_model.node(m_selectedNodeId);
        if (node && node->typeId == QStringLiteral("rotoBrush"))
            m_viewer->setCurrentTool(QStringLiteral("roto-fg"));
        else if (node && (node->typeId == QStringLiteral("refine")
                     || node->typeId == QStringLiteral("matte")))
            m_viewer->setCurrentTool(QStringLiteral("brush"));
        else
            setChannel(3);
    });
    add("eraser", false, [this] {
        const NodeInstance *node = m_model.node(m_selectedNodeId);
        if (node && node->typeId == QStringLiteral("rotoBrush"))
            m_viewer->setCurrentTool(QStringLiteral("roto-bg"));
        else if (node && (node->typeId == QStringLiteral("refine")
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
    // Roto 专用键（[] 调笔刷、H 笔触显隐）：装到 qApp 的
    // 事件过滤里按 key/text 双判，焦点在参数栏也一样；
    // 输入框打字时不触发（eventFilter 内护）。
    qApp->installEventFilter(this);
    updateRotoToolShortcuts();
}

bool NodeWorkspace::handleRotoKeyEvent(QKeyEvent *key)
{
    // Roto 专用键：[] 恒调笔刷、H 笔触显隐，焦点在哪都一样
    // （参数栏聚焦不再跳帧，逐帧走左右方向键）。按 key 与
    // text 双判，合成输入/特殊布局也认；输入框打字不触发。
    if (!key || (key->modifiers()
            & (Qt::ControlModifier | Qt::AltModifier
               | Qt::MetaModifier)) || typingInInput())
        return false;
    const NodeInstance *node = m_model.node(m_selectedNodeId);
    if (!node || node->typeId != QStringLiteral("rotoBrush")
        || !m_viewer)
        return false;
    const int mode = m_viewer->toolMode();
    const bool rotoTool =
        mode == PageShared::CompareViewer::ToolRotoFg
        || mode == PageShared::CompareViewer::ToolRotoBg
        || mode == PageShared::CompareViewer::ToolRotoRefine;
    const QString text = key->text();
    if (rotoTool
        && (key->key() == Qt::Key_BracketLeft
            || key->key() == Qt::Key_BracketRight
            || text == QStringLiteral("[")
            || text == QStringLiteral("]"))) {
        const int delta = (key->key() == Qt::Key_BracketLeft
                           || text == QStringLiteral("["))
            ? -1 : 1;
        const int radius = qBound(
            1, m_viewer->brushRadius() + delta, 200);
        m_viewer->setBrushRadius(radius);
        onRotoBrushRadiusChanged(radius);
        return true;
    }
    if (key->key() == Qt::Key_H
        || text == QStringLiteral("h")
        || text == QStringLiteral("H")) {
        toggleRotoStrokesVisible();
        return true;
    }
    return false;
}


namespace {
qint64 dirSizeBytes(const QString &dir)
{
    qint64 total = 0;
    QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}
QString sizeText(qint64 bytes)
{
    const double mb = bytes / 1048576.0;
    if (mb >= 1024)
        return QStringLiteral("%1 GB").arg(mb / 1024, 0, 'f', 2);
    return QStringLiteral("%1 MB").arg(mb, 0, 'f', mb >= 100 ? 0 : 1);
}
} // namespace

void NodeWorkspace::refreshResultInfo(const QString &nodeId)
{
    if (nodeId.isEmpty() || !m_paramPanel)
        return;
    const QString dir = m_runner->nodeOutDir(nodeId);
    m_paramPanel->setResultInfo(nodeId, dir, dirSizeBytes(dir));
}

void NodeWorkspace::openNodeResultDir(const QString &nodeId)
{
    const NodeInstance *node = m_model.node(nodeId);
    const QString dir = m_runner->nodeOutDir(nodeId);
    QDir().mkpath(dir);
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(dir)))
        showStatus(QStringLiteral("打开结果路径失败：%1").arg(dir), true);
    else
        showStatus(QStringLiteral("已打开「%1」的结果路径：%2")
                       .arg(node ? node->name : nodeId, dir));
    refreshResultInfo(nodeId);
}

void NodeWorkspace::cleanIntermediateResults()
{
    if (m_runner->isRunning()) {
        showStatus(QStringLiteral("有任务正在跑，等它结束再清理中间结果。"),
                   true);
        return;
    }
    struct Item { QString nodeId; QString label; QString dir; qint64 bytes; };
    QVector<Item> items;
    qint64 total = 0;
    for (const NodeInstance &node : m_model.nodes()) {
        if (node.typeId == QStringLiteral("export"))
            continue; // 最终导出不进清理列表
        const QString dir = m_runner->nodeOutDir(node.id);
        const QString preview = m_runner->previewOutDir(node.id);
        const qint64 bytes = dirSizeBytes(dir) + dirSizeBytes(preview);
        if (bytes <= 0)
            continue;
        items.append({node.id, node.name, dir, bytes});
        total += bytes;
    }
    if (items.isEmpty()) {
        showStatus(QStringLiteral("没有可清理的中间结果。"));
        return;
    }
    auto *body = new QWidget(this);
    auto *layout = new QVBoxLayout(body);
    layout->addWidget(new QLabel(
        QStringLiteral("勾选要清理的节点中间结果（合计 %1）。"
                       "删除进回收站；工程文件和最终导出不动；"
                       "清掉的节点会标为需要重跑。")
            .arg(sizeText(total)), body));
    QVector<CheckBox *> checks;
    for (const Item &item : items) {
        auto *check = new CheckBox(
            QStringLiteral("%1 · %2 · %3")
                .arg(item.label, sizeText(item.bytes), item.dir), body);
        check->setChecked(true);
        layout->addWidget(check);
        checks.append(check);
    }
    AppDialog::form(this, QStringLiteral("清理中间结果"), body,
                    QStringLiteral("清理勾选的"),
                    [this, items, checks] {
        QStringList cleaned;
        qint64 freed = 0;
        for (int i = 0; i < items.size(); ++i) {
            if (!checks.at(i)->isChecked())
                continue;
            const Item &item = items.at(i);
            bool ok = true;
            for (const QString &dir :
                 {item.dir, m_runner->previewOutDir(item.nodeId)}) {
                if (!QDir(dir).exists())
                    continue;
                QFile file(dir);
                if (!file.moveToTrash())
                    ok = false;
            }
            if (ok) {
                cleaned.append(item.label);
                freed += item.bytes;
                m_model.setNodeOutputs(item.nodeId, {});
                m_model.setNodeState(
                    item.nodeId, NodeState::Dirty,
                    QStringLiteral("中间结果已清理，需要重跑。"));
            }
        }
        emit graphEdited();
        refreshResultInfo(m_selectedNodeId);
        refreshViewer();
        showStatus(cleaned.isEmpty()
            ? QStringLiteral("没有清理任何中间结果。")
            : QStringLiteral("已清理 %1 个节点的中间结果（%2，进回收站），"
                             "这些节点需要重跑。")
                  .arg(cleaned.size()).arg(sizeText(freed)));
        return true;
    });
}

} // namespace mattebox::nodes
