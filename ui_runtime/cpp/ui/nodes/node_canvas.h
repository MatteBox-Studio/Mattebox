#pragma once
class UiSchedule;

// 节点画布（节点化第二阶段，规格见 docs/NODE_DESIGN.md「画布规格」）。
//
// 可嵌入的独立组件：只画图、只发意图，不存业务状态——节点/连线/框/
// 设置都在 GraphModel 里，画布只存视图状态（缩放/平移/选中/拖动中）。
// 第三阶段主窗口把它放进节点面板，接下面的信号做执行器/查看器/参数面板。
//
// 信号接口（第三阶段用，全部中文语义）：
//   selectionChanged(ids)   选中节点变化（参数面板刷选中节点参数）
//   activeNodeChanged(id)   active 节点变化（黄框，Fusion 式主选中）
//   paramsRefreshRequested(id) 选中/改名/禁用后请参数面板刷新该节点
//   runNodeRequested(id)    点了节点悬浮小面板的「开始」（只跑这个节点）
//   pauseNodeRequested(id)  点了「暂停」
//   cancelNodeRequested(id) 点了「取消」
//   viewNodeRequested(id)   点了查看器小圆点/右键「查看结果」，
//                           查看器显示该节点结果（没跑过显示空槽）
//   graphEdited()           图被改动（加/删/连/改名/禁用/框/对齐），
//                           主窗口据此标未保存（标题 *）；纯拖动位置
//                           也算（工程文件存位置）
//   hidePanelRequested()    点了右上悬浮栏「隐藏节点面板」，布局归第三阶段
//   statusMessage(text)     画布提示（连错原因/桥接警告等），主窗口可
//                           显示在状态栏；画布自己也会弹 toast，不依赖它
//
// 交互实现拆在同目录：node_canvas.cpp（构造/视图/选择）、
// node_canvas_paint.cpp（绘制）、node_canvas_input.cpp（鼠标/键盘）、
// node_canvas_ops.cpp（增删复制/插入/框/对齐）、
// node_canvas_menus.cpp（右键菜单/添加菜单/设置卡/搜索/改名）。

#include "graph_model.h"
#include "node_geometry.h"
#include "../controls/tool_tip_target.h"

#include <QHash>
#include <QJsonObject>
#include <QPair>
#include <functional>
#include <QPointF>
#include <QStringList>
#include <QWidget>

class QAction;
class AppMenu;
class QElapsedTimer;
class TextInput;

namespace mattebox::nodes {

class NodeCanvas : public QWidget, public ToolTipTarget {
    Q_OBJECT
public:
    explicit NodeCanvas(QWidget *parent = nullptr);
    ~NodeCanvas() override;

    // 绑图模型（不拥有它；第三阶段主窗口持有）。换模型时清选中，
    // 视图缩放/平移/四开关从模型 settings 恢复（工程文件里存的）。
    void setModel(GraphModel *model);
    GraphModel *model() const { return m_model; }

    QStringList selectedNodes() const { return m_selection; }
    void setSelectedNodes(const QStringList &nodeIds);
    QString activeNodeId() const { return m_activeNodeId; }
    // 查看器正显示的节点（小圆点点亮）；第三阶段切换查看器时回填。
    QString viewerNodeId() const { return m_viewerNodeId; }
    void setViewerNodeId(const QString &nodeId);
    // 拖样本训练节点到推理模型路径框的落点判定（工作区注入：
    // 全局坐标落在当前推理节点模型文件路径框内返回该推理
    // 节点 id，否则空）。画布只问判定，不认识参数面板。
    void setModelFileDropTarget(
        std::function<QString(const QPoint &)> target)
    {
        m_modelFileDropTarget = std::move(target);
    }

    // AppToolTip 的虚拟控件入口（2026-12-19 悬停出名修复）：
    // 全局 tooltip 控制器在 Enter/MouseMove/ToolTip 时问这里，
    // 不接这个接口它只会按空 toolTip() 把提示收掉，画布自己
    // 的 ToolTip 事件分支根本轮不到。端口名只在悬停满
    // 1 秒后才给文本，未满/拖线中一律不给（见实现）。
    bool toolTipTarget(QPoint position, QString &text,
                       QRect &anchor) const override;

    qreal zoom() const { return m_zoom; }
    // anchorWidget 不传 = 以画布中心为锚；传 (0,0) 是真锚左上角。
    void setZoomPercent(int percent,
                        const QPointF &anchorWidget = QPointF(-1, -1));
    void fitView();
    QPointF widgetToScene(const QPointF &widgetPos) const;
    QPointF sceneToWidget(const QPointF &scenePos) const;

    // 顶部面板/右上悬浮卡显隐（第三阶段全屏时可关；隐藏按钮信号另走）。
    void setChromeVisible(bool visible);
    // 任务运行中锁定改图（第三阶段执行器用）：还能选中节点、点
    // 暂停/取消、平移缩放；拖节点/连线/删/改名/添加一律拦下并
    // 中文提示，免得跑着的节点参数和结果对不上。
    void setEditingLocked(bool locked);
    bool editingLocked() const { return m_editingLocked; }

    // 以下为菜单/快捷键/第三阶段可直接调用的操作（都走图模型校验，
    // 失败弹中文 toast + statusMessage，不静默）。
    void beginPlacement(const QString &typeId); // 跟手放置，左键落位
    void cancelPlacement();
    bool isPlacing() const { return !m_placementType.isEmpty(); }
    void deleteSelection();
    bool hasSelectedConnection() const
    {
        return !m_selectedConnectionId.isEmpty();
    }
    void copySelection();
    void cutSelection();
    void pasteAtMouse();
    void lineUpToGrid();
    void createFrameFromSelection();
    void renameNodeInteractive(const QString &nodeId);
    void togglePassThroughSelection();
    void showAddNodeMenu(const QPoint &globalPos);
    void addFromToolbar(const QString &typeId);
    void showSearchAddNode(); // Ctrl+Space 搜索添加

signals:
    void selectionChanged(const QStringList &nodeIds);
    void activeNodeChanged(const QString &nodeId);
    void paramsRefreshRequested(const QString &nodeId);
    void runNodeRequested(const QString &nodeId);
    void pauseNodeRequested(const QString &nodeId);
    void cancelNodeRequested(const QString &nodeId);
    void viewNodeRequested(const QString &nodeId);
    void graphEdited();
    // 拖样本训练节点松手落在样本推理节点/其模型路径框上：
    // 请工作区把该训练节点训好的 latest 模型填进推理节点。
    // 训练节点位置已还原（这次拖动不当移动）；普通拖动
    // 松手不在推理节点上不发这个信号。
    void copycatTrainDropped(const QString &trainId,
                             const QString &inferenceId);
    void hidePanelRequested();
    void statusMessage(const QString &text);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    // .mbcat 拖到样本推理节点上填模型路径（2026-12-19）。
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void leaveEvent(QEvent *event) override;
    bool event(QEvent *event) override; // tooltip
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // ---- 命中测试（node_canvas_input.cpp）----
    struct PortHit {
        QString nodeId;
        QString portId;
        bool input = false;
        bool valid() const { return !nodeId.isEmpty(); }
    };
    struct Hit {
        enum Kind { Blank, Node, Port, Connection, Waypoint, Frame,
                    FrameTitle, HoverButton, ViewerDot,
                    StatusDot } kind = Blank;
        QString nodeId;
        QString connectionId;
        QString frameId;
        int waypointIndex = -1;
        int hoverButton = -1; // 0 开始 1 暂停 2 取消
        PortHit port;
    };
    Hit hitTest(const QPointF &scenePos) const;
    // 拖样本训练节点时的落点：鼠标在样本推理节点上、或在
    // 其模型路径框上（工作区回调）时返回推理节点 id。
    // 只认单选拖一个训练节点；多选/Shift 抽出不算落点。
    QString copycatDropTargetAt(const QPointF &scenePos,
                                const QPointF &widgetPos,
                                const QPoint &globalPos) const;
    PortHit portAt(const QPointF &scenePos, qreal toleranceScene,
                   bool wantInput, bool wantOutput,
                   const QString &excludeNode = QString()) const;
    QString connectionAt(const QPointF &scenePos, QPointF *nearest = nullptr,
                         qreal *percent = nullptr) const;
    // 端口四方向排布（v4）：按连线方向选边，上一边记在
    // m_portSides 里做滞回；绘制/命中/拖线共用，保证画的
    // 和点的对得上。const 方法里更新滞回记录（mutable）。
    QVector<geometry::PortPlacement> portLayoutOf(
        const NodeInstance &node) const;
    geometry::PortPlacement portPlacementOf(const NodeInstance &node,
                                            const QString &portId,
                                            bool input) const;
    QPointF portScenePos(const NodeInstance &node, const QString &portId,
                         bool input) const;
    // 拖线时这个端口能不能接（兼容高亮+浮名用）。
    bool wireCompatible(const QString &nodeId, const QString &portId,
                        bool input) const;
    QString portTipText(const PortHit &hit) const;
    // 端口 tooltip 的锚矩形（控件坐标，端口命中区大小）：
    // 定时器直弹与 toolTipTarget 共用同一矩形，鼠标在端口
    // 内小移时全局控制器认作同一目标刷新、不收起。
    QRect portTipAnchor(const PortHit &hit) const;
    void refreshHover();
    QRectF hoverPanelRect(const NodeInstance &node) const;

    // ---- 绘制（node_canvas_paint.cpp）----
    void paintGrid(QPainter &painter) const;
    void paintFrames(QPainter &painter) const;
    void paintConnections(QPainter &painter) const;
    void paintNodes(QPainter &painter) const;
    void paintNode(QPainter &painter, const NodeInstance &node) const;
    void paintOverlays(QPainter &painter) const;

    // ---- 操作（node_canvas_ops.cpp）----
    void notifyEdited();
    void showStatus(const QString &text, bool error = false);
    void setSelection(const QStringList &ids, const QString &active = {});
    QString placeNodeAt(const QString &typeId, const QPointF &scenePos);
    QString insertAfterNode(const QString &typeId, const QString &afterId);
    QString insertOnConnectionAt(const QString &typeId,
                                 const QString &connectionId,
                                 const QPointF &scenePos);
    bool tryConnect(const PortHit &from, const PortHit &to);
    bool rewireConnection(const QString &connectionId, bool moveFromEnd,
                          const PortHit &target);
    // 折点该插在第几段：按点击点离哪段（端点/折点连成的折线）
    // 最近算，不按整线百分比猜（Alt+点击/右键加折点共用）。
    int waypointInsertIndex(const Connection &conn,
                            const QPointF &scenePos) const;
    // 运行锁守卫：公开的改图操作入口统一查，锁着就中文提示并
    // 返回 true（调用方直接 return）。菜单/快捷键之外的调用方
    // （主窗口、演示程序）也拦得住，不靠每个入口自觉。
    bool guardEditingLocked();
    void bridgeAndDisconnectNode(const QString &nodeId);
    void finishNodeDragInsert(const QString &nodeId);
    void updateFrameMembershipOnDrop(const QStringList &nodeIds);
    QPointF alignedDragPosition(const QString &nodeId,
                                const QPointF &proposed,
                                QVector<qreal> *guideX,
                                QVector<qreal> *guideY) const;
    void shakeCheck(const QPointF &scenePos);
    void applySettingsToModel();
    void syncChromeGeometry();

    // ---- 菜单/卡片（node_canvas_menus.cpp）----
    void buildChrome();
    void showContextMenu(const QPoint &globalPos, const QPointF &scenePos);
    void fillAddNodeMenu(::AppMenu *menu,
                         const std::function<void(const QString &)> &chosen);
    void showViewSettingsCard();
    void showZoomMenu(const QPoint &globalPos);
    void showFrameStyleCard(const QString &frameId);
    void beginInlineRename(const QString &nodeId, const QString &frameId);

    enum class DragMode {
        None, Pan, DragNodes, RubberBand, DragWire, Rewire, DragWaypoint,
        DragFrame
    };

    GraphModel *m_model = nullptr;
    GraphModel *m_ownedModel = nullptr; // 没绑外部模型时的自有模型
    qreal m_zoom = 1.0;
    QPointF m_pan; // 屏幕 = 场景*zoom + pan
    QStringList m_selection;
    QString m_activeNodeId;
    QString m_viewerNodeId;
    QString m_selectedConnectionId;
    QString m_selectedFrameId;
    QPair<QString, int> m_selectedWaypoint; // 连线 id + 折点下标

    // 悬停
    QString m_hoverNodeId;
    QString m_hoverConnectionId;
    QString m_hoverFrameId;
    PortHit m_hoverPort;
    // 端口悬停满 1 秒才出 tooltip（v4）：记下进入时刻，
    // 到点由 m_portTipTimer 弹出；未满 1 秒不出。
    qint64 m_hoverPortSinceMs = -1;
    // 悬停满 1 秒已到点（定时器置位）：画布浮名与 tooltip
    // 只认这个标志出端口名；换端口/离开/按下拖动即清。
    bool m_hoverPortNameVisible = false;
    UiSchedule *m_portTipTimer = nullptr;
    mutable QHash<QString, QVector<geometry::PortSide>> m_portSides;
    QPointF m_mouseScene;
    QPointF m_mouseWidget;
    bool m_mouseInside = false;

    // 拖动状态
    DragMode m_drag = DragMode::None;
    QPointF m_dragStartWidget;
    QPointF m_dragStartScene;
    QPointF m_panStart;
    QHash<QString, QPointF> m_dragNodeStarts;
    bool m_dragMoved = false;
    bool m_dragUndoPushed = false;
    bool m_shiftExtracted = false;
    QString m_insertCandidateConnection; // 拖节点碰线高亮
    QString m_dropFrameCandidate;        // 拖节点入框高亮
    // 拖样本训练节点悬在样本推理节点上：松手填模型的高亮目标。
    QString m_copycatDropTarget;
    std::function<QString(const QPoint &)> m_modelFileDropTarget;
    // 按下样本训练节点时参数栏正显示样本推理节点：选中
    // 信号暂缓到松手再发，拖动期间推理模型路径框不被
    // 训练参数顶掉，拖到路径框松手才有落点；普通点击/
    // 挪位置松手照常切面板，只是晚一个松手。
    bool m_deferSelectionEmit = false;
    void flushDeferredSelection();
    QVector<qreal> m_guideX;
    QVector<qreal> m_guideY;
    QRectF m_rubberBandScene;
    QStringList m_rubberBaseSelection;
    // 拖线/改接
    PortHit m_wireFrom;          // 新线起点端口（输入输出都可起拖）
    QString m_rewireConnectionId;
    bool m_rewireFromEnd = false;
    bool m_rewireByMidpoint = false;
    QPointF m_rewireOriginalPoint; // 原端点/中点（断线距离判定）
    PortHit m_wireSnap;            // 当前吸附端口
    // 折点拖动
    QString m_waypointConnectionId;
    int m_waypointIndex = -1;
    // 框拖动
    QString m_dragFrameId;
    // 甩动检测（700ms 内三段换向、累计 150，照 WiKey）
    QVector<QPair<qint64, QPointF>> m_shakeTrail;
    bool m_shakeFired = false;
    QElapsedTimer *m_clock = nullptr;

    // 跟手放置
    QString m_placementType;
    QString m_placementConnectionId; // 落线插入候选

    // 内部剪贴板（节点+内部连线 JSON，粘到鼠标处）
    QJsonObject m_clipboard;
    QPointF m_clipboardOrigin;

    // 顶部面板 + 右上悬浮卡（子控件，模板 ActionButton）
    QWidget *m_topBar = nullptr;
    QWidget *m_viewCard = nullptr;
    QAction *m_zoomAction = nullptr;
    bool m_chromeVisible = true;
    bool m_editingLocked = false;
    // 悬浮卡拖动（平移/缩放按钮按住拖）
    QWidget *m_cardDragButton = nullptr;
    QPoint m_cardDragStart;
    bool m_cardDragMoved = false;
    qreal m_cardDragZoomStart = 1.0;

    TextInput *m_renameEditor = nullptr;
    QString m_renameNodeId;
    QString m_renameFrameId;
    bool m_renameCancelled = false; // Esc 取消后 editingFinished 不提交
    // 缩放变小自动适配的防抖状态：记下排队时的缩放/平移，
    // 250ms 内用户自己动过视角就不抢。
    qreal m_resizeFitZoom = 1.0;
    QPointF m_resizeFitPan;
    bool m_resizeFitPending = false;
    UiSchedule *m_resizeFitTimer = nullptr;
    // 缩小自动适配后记下适配结果：窗口再放大时若视角没被用户
    // 动过，自动再适配一次，不然节点缩在角落里（第1轮实测
    // 小窗 14% 放大回 1920 还是 14%）。用户手动缩放/平移后
    // zoom/pan 对不上记录，自动失效不抢视角。
    qreal m_autoFittedZoom = 0.0;
    QPointF m_autoFittedPan;
    bool m_autoFitted = false;
};

} // namespace mattebox::nodes
