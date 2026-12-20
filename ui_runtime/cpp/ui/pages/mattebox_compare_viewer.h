#pragma once

// 中间的大画面：默认 A/B 擦除（Nuke 那种：单窗口，左边 A 原片、
// 右边 B 结果，中间一条竖线，拖竖线左右擦着对比）。
// 从 mattebox_page_shared.h/.cpp 里拆出来单独成文件。
// 竖工具栏也挂在这里：CompareViewer 左边浮一条 MatteBoxToolBar，
// 各页只传自己的工具列表进来（见 mattebox_tool_bar.h）。

#include "mattebox_tool_bar.h"
#include <QJsonArray>
#include <QPixmap>
#include <QString>
#include <QWidget>

class QAction;
class ActionButton;
class QDragEnterEvent;
class QDropEvent;
class QResizeEvent;
class SegmentedControl;

namespace PageShared {

class Switch;

class CompareViewer final : public QWidget {
    Q_OBJECT
public:
    // 0 单窗口：只看 B（没结果时看 A）；1 双窗口：左右两个 Viewer；
    // 2 A/B对比：单窗口擦除，竖线在中间；3 擦除：单窗口擦除，
    // 鼠标在图上按住拖动也能推竖线（A/B对比只拖竖线手柄）。
    enum Mode { Single = 0, Dual = 1, WipeCompare = 2, WipeErase = 3 };
    // 通道显示（Fusion R/G/B/A/C）：0 全彩，1 只看红，2 只看绿，
    // 3 只看蓝，4 只看 Alpha（灰度）。只改显示，不改数据。
    enum Channel { ChannelFull = 0, ChannelRed, ChannelGreen, ChannelBlue,
                   ChannelAlpha };
    // 画布工具模式（竖工具栏切出来的）：点选 = 原来的打点；画笔 /
    // trimap / 橡皮画进 trimap 遮罩；套索 / 框选框出区域；取色笔取
    // 原片颜色；手形拖动平移（只在固定缩放时有效）；放大镜点一下放大一档。
    enum ToolMode { ToolSelect = 0, ToolBrush, ToolTrimap, ToolEraser,
                    ToolLasso, ToolMarquee, ToolEyedropper, ToolHand,
                    ToolZoom, ToolRotoFg, ToolRotoBg, ToolRotoRefine,
                    ToolPolygonClick, ToolPolygonEdit,
                    ToolPolygonDone, ToolPolygonDraw, ToolPolygonSelect,
                    ToolPolygonModify };
    explicit CompareViewer(QWidget *parent = nullptr);
    void setSourceImage(const QPixmap &pix);  // A：原片
    void setResultImage(const QPixmap &pix, const QString &label);  // B：结果
    void setPreviewPixmap(const QPixmap &pix);  // 同 setSourceImage（粗选/导入页旧用法）
    void setImageSize(const QSize &size);       // 打点换算用的原图尺寸
    struct PromptPoint {
        QPoint pos;
        bool foreground;
    };
    void setPoints(const QList<PromptPoint> &points);
    // 当前帧预览遮罩（已着色、带透明度的图）：叠在原片 A 上，不参与
    // 打点坐标换算。传空图清掉。粗选节点点选即时预览用它。
    void setMaskOverlay(const QPixmap &pix);
    bool maskTintEnabled() const;
    void setSelectionEditing(bool enabled);
    void clearPointSelection();
    int selectedPointIndex() const;
    void setClickable(bool clickable);
    void setMode(int mode);
    int mode() const { return m_mode; }
    void setViewMode(int index);  // 0 原片 / 1 前景 / 2 Alpha / 3 合成
    int viewMode() const { return m_view; }
    // 预览切换条（顶栏中间，原片/前景/Alpha/合成）：默认隐藏，
    // 只有抠像页开它；右边的“预览”卡已经拿掉了，预览只在这一处。
    void setPreviewSwitchVisible(bool visible);
    void setChannel(int channel);  // 见 Channel；改完重画，不改原图
    int channel() const { return m_channel; }
    // 导出日志按钮（顶栏最右，缩放组后面）：默认隐藏，只有抠像页开它；
    // 别的页导出日志还在各自工具栏里。点它发 exportLogClicked。
    void setExportLogVisible(bool visible);
    // 全屏按钮（顶栏最左，节点化第三阶段）：点它发 fullscreenClicked，
    // 主窗口据此隐藏/显示参数面板+节点面板（F4 同一动作）。
    void setFullscreenState(bool fullscreen);
    // 空槽文案：没图时画布中央那行字（节点界面按选中节点改）。
    void setEmptyText(const QString &text);
    void setFrameText(const QString &text);
    // 缩放：0 = 适应；否则 25 / 50 / 100 / 200。
    void setZoomPercent(int percent);
    int zoomPercent() const;  // 当前档位（0 = 适应）
    int effectiveZoomPercent() const;  // 适应时按实际比例算出的百分比
    // 竖工具栏：悬浮在画布画面左侧、无外框（2026-12-11 改成悬浮：
    // 以前是画布右边布局里的一列，占宽度、把查看器挤窄；现在是
    // 画布的子控件，叠在画面上、不参与布局、不占宽度）。各页只传
    // 自己的工具列表；空列表 = 这页不要工具栏。点工具只发信号，
    // 业务由各页接。位置由 resizeEvent / 画布大小变化时重算。
    void setTools(const QList<MatteBoxToolItem> &tools);
    QString currentTool() const;
    void setCurrentTool(const QString &id);
    // 禁用/启用竖工具栏里的某一项（任务进行中禁用动作类工具）。
    void setToolEnabled(const QString &id, bool enabled);
    // 画布工具模式 + 画笔：页里收到 currentToolChanged 后按工具 id
    // 调 setToolMode；trimap 遮罩是页里按帧存取的（见 page_utils 的
    // trimapOverlayPath / saveTrimapOverlay / loadTrimapOverlay）。
    void setToolMode(int mode);
    int toolMode() const { return m_toolMode; }
    // 打点极性（只对 ToolSelect 打点有效）：true = 左键打前景点、
    // 右键打背景点；false = 反过来。粗选页工具栏里前景点/背景点
    // 两个按钮切的就是这个，左键永远按当前选的极性落点。
    void setPointForeground(bool foreground);
    bool pointForeground() const { return m_pointForeground; }
    void setBrushRadius(int px);
    int brushRadius() const;
    void setTrimapOverlay(const QImage &img);
    QImage trimapOverlay() const;
    // Roto 画笔：是否进入画布画笔状态、当前帧笔触列表与选中笔触。
    void setRotoActive(bool active);
    void setRotoState(const QJsonArray &strokes, int frame,
                      const QString &selectedId);
    void setRotoSelectedStroke(const QString &id);
    // 笔触显隐 + 预览出图后自动变淡（选中笔保持高亮）。
    void setRotoDisplay(bool strokesVisible, bool previewReady);
    void setPolygonShape(const QPolygon &points, bool closed);
    void deleteSelectedPolygonPoint();
    int closePolygonShape();  // 0 点不够 / 1 已闭合 / 2 本来就闭合
    void deleteAllPolygonPoints();
    int selectAllPolygonPoints();
    int reducePolygonPoints();
    bool togglePolygonControls();
    bool togglePolygonShapeBox();
signals:
    void viewChanged(int index);
    void maskTintChanged();
    void modeChanged(int mode);
    void pointClicked(const QPoint &pos, bool foreground);
    void pointSelected(int index, bool foreground);
    void pointMoved(int index, const QPoint &to);
    void deletePointRequested();
    void undoPointRequested();
    void exportLogClicked();
    void fullscreenClicked();
    // 视频/图片序列拖到大画面上：文件路径列表（本地文件）。
    // 主窗口接住：不在导入页就先切到导入页，再由导入页导入。
    void fileDropped(const QStringList &paths);
    // 竖工具栏的点选 / 切换（各页按 id 接自己的动作）。
    void toolActivated(const QString &id);
    void currentToolChanged(const QString &id);
    // 画笔/橡皮/trimap 画完一笔（松开鼠标）后发：页里把遮罩存盘。
    void trimapChanged();
    // 套索闭合 / 框选松开后发：多边形和矩形都是原图坐标。
    void lassoSelected(const QPolygon &polygon);
    void marqueeSelected(const QRect &rect);
    // 取色笔点到的原片颜色 + 原图坐标。
    void eyedropperPicked(const QColor &color, const QPoint &pos);
    void polygonShapeChanged(const QPolygon &points, bool closed);
    void polygonPointDeleteRequested(int index);
    // Roto 画笔松开一笔（frame 是素材本地帧号，points 是原图像素坐标）。
    void rotoStrokeFinished(int frame, const QString &kind, int radius,
                            const QJsonArray &points);
    void rotoBrushRadiusChanged(int radius);

protected:
    void resizeEvent(QResizeEvent *event) override;
    // 显示时也重算一次悬浮条位置：页是后建的（切页时新建），
    // 建的时候画布还没排好大小，只靠 resize 补不一定赶得上，
    // 显示出来时画布大小已定，这里算的一定是对的。
    void showEvent(QShowEvent *event) override;
    // 画布大小变了就重算悬浮条位置（布局排完画布才有最终大小，
    // 只看自己的 resizeEvent 会慢一拍）。
    bool eventFilter(QObject *watched, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void updateZoomLabel();
    // 悬浮条位置：贴在画布左边缘内侧（留 5dp），竖向居中偏上
    // （中点往上提 32dp）；条比画布高时顶到 12dp 处，不出界。
    void positionToolBar();
    // 通道过滤：只改显示用的那份图，原图存在 m_sourceOrig / m_resultOrig。
    QPixmap applyChannel(const QPixmap &pix) const;
    class Canvas;
    Canvas *m_canvas = nullptr;
    MatteBoxToolBar *m_toolBar = nullptr;  // 竖工具栏：悬浮在画布画面左侧，默认隐藏
    SegmentedControl *m_modeSeg = nullptr;  // 模式切换条：页里代码切模式
                                            // （如粗选页设单窗口）时也要同步它
    SegmentedControl *m_viewSeg = nullptr;  // 预览切换条（顶栏中间）
    SegmentedControl *m_selectionViews = nullptr;
    Switch *m_maskTint = nullptr;
    QWidget *m_maskTintLabel = nullptr;
    // 第 4 轮：缩放组 / 导出日志是模板 ActionButton（QAction 驱动），
    // 不再是手写 QSS 的 QPushButton。文字变化走 QAction::setText。
    ActionButton *m_zoomLabelButton = nullptr;
    QAction *m_zoomLabelAction = nullptr;
    ActionButton *m_exportLogButton = nullptr;  // 顶栏“导出日志”
    // 顶栏窄宽时逐级藏的次要按钮（小窗口/参数面板拖宽时顶栏
    // 挤重叠，审计实测）；宽回来自动恢复。
    ActionButton *m_fitButton = nullptr;
    ActionButton *m_oneToOneButton = nullptr;
    ActionButton *m_labelsButton = nullptr;
    ActionButton *m_zoomOutButton = nullptr;
    ActionButton *m_moreButton = nullptr;  // 窄宽溢出菜单入口
    QAction *m_labelsAction = nullptr;
    bool m_viewSegWanted = false;
    bool m_exportLogWanted = false;
    void adjustTopBar();
    QAction *m_fullscreenAction = nullptr;      // 顶栏最左“全屏”
    QPixmap m_sourceOrig;
    QPixmap m_resultOrig;
    QString m_resultLabel;
    int m_channel = ChannelFull;
    int m_mode = WipeCompare;  // 默认就是 A/B 擦除（CC 2026-12-10 确认）
    int m_view = 0;
    int m_toolMode = ToolSelect;
    // 打点极性：true = 左键前景点 / 右键背景点（默认），false 反过来。
    bool m_pointForeground = true;
    int m_brushRadius = 24;  // 画笔半径，原图像素
};
}  // namespace PageShared
