// 大画面实现（画布 + 查看器）。见 mattebox_compare_viewer.h。

#include "mattebox_compare_viewer.h"
#include "mattebox_compare_canvas.h"
#include "../controls/surface.h"
#include "mattebox_page_switch.h"
#include "../../runtime/runtime_paths.h"

#include "mattebox_tool_bar.h"
#include "../controls/action_button.h"
#include "../controls/app_menu.h"
#include "../controls/segmented_control.h"
#include "../theme/pixel_paint.h"
#include "../theme/theme.h"
#include <QAction>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QShowEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainterPath>
#include <QPoint>
#include <QSize>
#include <QPainter>
#include <QPixmap>
#include <QPolygonF>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

namespace PageShared {

CompareViewer::CompareViewer(QWidget *parent) : QWidget(parent) {
    // 顶栏本身也接拖放（点在模式切换条和缩放组之间的空地方时）：
    // 画布那块由 Canvas 自己接，这里接顶栏这条。
    setAcceptDrops(true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *bar = new QHBoxLayout();
    bar->setSpacing(6);
    // 全屏按钮在视频面板左上角（窗口操作栏最左）：隐藏参数面板+
    // 节点面板，只留视频+时间线；F4 同一动作（主窗口接）。
    m_fullscreenAction = new QAction(tr("⛶ 全屏"), this);
    m_fullscreenAction->setToolTip(
        tr("全屏查看（F4）：隐藏参数面板和节点面板，只留视频和时间线；"
           "再点一次或按 F4 回来。"));
    auto *fullscreenButton =
        new ActionButton(m_fullscreenAction, QString(), 0, this);
    connect(fullscreenButton, &ActionButton::clicked, this,
            &CompareViewer::fullscreenClicked);
    bar->addWidget(fullscreenButton);
    // 左：模式切换（单窗口 / 双窗口 / A/B对比 / 擦除，默认 A/B对比）。
    auto *modeSeg = new SegmentedControl(
        {tr("单窗口"), tr("双窗口"), tr("A/B对比"), tr("擦除")}, this);
    m_modeSeg = modeSeg;
    modeSeg->setCurrentIndex(m_mode);
    modeSeg->setToolTip(tr("单窗口：只看结果；双窗口：左右两个 Viewer，1·A 原片、2·B 结果；"
                           "A/B对比：一个窗口，左边原片、右边结果，中间竖线；"
                           "擦除：和 A/B对比一样，图上按住拖也能推竖线。"));
    connect(modeSeg, &SegmentedControl::activated, this, [this](int index) {
        setMode(index);
        emit modeChanged(index);
    });
    bar->addWidget(modeSeg);
    // 中间：预览切换小卡片（CC 2026-12-10：第 3 轮补）：原片 / 前景 /
    // Alpha / 合成，和左边模式切换一样是个分段切换，放在顶栏中间
    // 的空地方。默认不显示——只有抠像页（主窗口）开它，别的页
    // 不动；抠像页右边的“预览”卡已经拿掉了，预览只在顶栏这一处。
    m_viewSeg = new SegmentedControl(
        {tr("原片"), tr("前景"), tr("Alpha"), tr("合成")}, this);
    m_viewSeg->setCurrentIndex(m_view);
    m_viewSeg->setToolTip(tr("B 显示什么：原片 / 前景 / Alpha / 合成。检查头发先看 Alpha。"));
    m_viewSeg->setVisible(false);
    connect(m_viewSeg, &SegmentedControl::activated, this, [this](int index) {
        setViewMode(index);
        emit viewChanged(index);
    });
    bar->addWidget(m_viewSeg);
    m_selectionViews = new SegmentedControl({tr("原片"), tr("前景"), tr("Alpha")}, this);
    m_selectionViews->hide();
    connect(m_selectionViews, &SegmentedControl::activated, this, [this](int index) {
        setViewMode(index);
        emit viewChanged(index);
    });
    bar->addWidget(m_selectionViews);
    bar->addStretch();
    m_maskTintLabel = new QLabel(tr("蒙版叠加"), this);
    m_maskTint = new Switch(this);
    m_maskTint->setObjectName("mask-tint-switch");
    m_maskTint->setAccessibleName(tr("蒙版叠加"));
    m_maskTint->setToolTip(tr("仅在粗选原片上显示蒙版颜色，颜色和透明度在参数栏底部调整。"));
    m_maskTint->setChecked(RuntimePaths::settings().value("nodeWorkspace/maskTint", true).toBool());
    connect(m_maskTint, &Switch::toggled, this, [this](bool checked) {
        RuntimePaths::settings().setValue("nodeWorkspace/maskTint", checked);
        emit maskTintChanged();
    });
    bar->addWidget(m_maskTintLabel);
    bar->addWidget(m_maskTint);
    m_maskTintLabel->hide();
    m_maskTint->hide();
    // 右：缩放组（− / 百分比 / 适应 / 1:1 / 设置）。
    // 第 4 轮：全是模板 ActionButton（QAction 驱动），不用手写 QSS 的
    // QPushButton。文字变化（百分比）走 QAction::setText。
    auto zoomButton = [&](const QString &text, const QString &tooltip,
                          QAction **actionOut = nullptr) {
        auto *action = new QAction(text, this);
        action->setToolTip(tooltip);
        if (actionOut) {
            *actionOut = action;
        }
        auto *button = new ActionButton(action, QString(), 0, this);
        bar->addWidget(button);
        return button;
    };
    auto *zoomOut = zoomButton(tr("−"), tr("缩小：1000% → … → 100% → 50% → 25%。"));
    m_zoomOutButton = zoomOut;
    connect(zoomOut, &ActionButton::clicked, this, [this] {
        const int cur = m_canvas->effectiveZoomPercent();
        int target = 25;
        for (const int level : Canvas::zoomLevels) {
            if (level < cur) {
                target = level;
            }
        }
        setZoomPercent(target);
    });
    m_zoomLabelButton = zoomButton(tr("—"), tr("当前缩放：点一下放大一档（25% → 50% → 100% → 200% → … → 1000% → 适应）。"),
                                   &m_zoomLabelAction);
    connect(m_zoomLabelButton, &ActionButton::clicked, this, [this] {
        const int cur = m_canvas->effectiveZoomPercent();
        for (const int level : Canvas::zoomLevels) {
            if (level > cur) {
                setZoomPercent(level);
                return;
            }
        }
        setZoomPercent(0);  // 已到 1000%，回到适应
    });
    // 第 3 轮：放大镜按钮拿掉了（和 1:1 / 适应重复）；缩放组只留
    // − / 百分比 / 适应 / 1:1 / 设置（齿轮）。
    m_fitButton = zoomButton(tr("适应"), tr("适应：整张图放进窗口。"));
    connect(m_fitButton, &ActionButton::clicked, this, [this] { setZoomPercent(0); });
    m_oneToOneButton = zoomButton(tr("1:1"), tr("1:1：按原图 100% 显示。"));
    connect(m_oneToOneButton, &ActionButton::clicked, this, [this] { setZoomPercent(100); });
    QAction *labelsAction = nullptr;
    m_labelsButton = zoomButton(tr("⚙"), tr("设置：显示 / 隐藏 A/B 角标。"),
                                    &labelsAction);
    m_labelsAction = labelsAction;
    labelsAction->setCheckable(true);
    labelsAction->setChecked(true);
    connect(labelsAction, &QAction::toggled, this, [this](bool checked) {
        m_canvas->showLabels = checked;
        m_canvas->update();
    });
    // 导出日志（第 3 轮：从单独的工具栏行搬到顶栏最右，缩放组后面，
    // 不再自己占一行）。默认隐藏，只有抠像页开它；别的页导出日志
    // 还在各自工具栏里。
    auto *exportLogAction = new QAction(tr("导出日志"), this);
    exportLogAction->setToolTip(tr("导出这个窗口的出错日志（只导错的，成功的日志不导）。"
                                   "一条出错日志都没有时提示，不导空文件。"));
    m_exportLogButton = new ActionButton(exportLogAction, QString(), 0, this);
    m_exportLogButton->setVisible(false);
    connect(m_exportLogButton, &ActionButton::clicked, this,
            [this] { emit exportLogClicked(); });
    bar->addWidget(m_exportLogButton);
    // 窄宽溢出入口「更多」：顶栏放不下时被藏的模式/预览/缩放/
    // 角标设置都进这个菜单，关键入口（适应/1:1/导出日志/全屏）
    // 永远留在顶栏上，不再被挤出够不着。
    auto *moreAction = new QAction(tr("更多"), this);
    moreAction->setToolTip(tr("顶栏放不下的设置：查看模式、预览、缩放、角标。"));
    m_moreButton = new ActionButton(moreAction, QString(), 0, this,
                                    ActionButton::Appearance::Outline);
    m_moreButton->setVisible(false);
    connect(m_moreButton, &ActionButton::clicked, this, [this] {
        AppMenu menu(this);
        auto *modeMenu = menu.addSubMenu(tr("查看模式"));
        const QStringList modes = {tr("单窗口"), tr("双窗口"),
                                   tr("A/B对比"), tr("擦除")};
        for (int i = 0; i < modes.size(); ++i) {
            QAction *a = modeMenu->addAction(modes.at(i));
            a->setCheckable(true);
            a->setChecked(m_mode == i);
            connect(a, &QAction::triggered, this, [this, i] {
                setMode(i);
                emit modeChanged(i);
            });
        }
        if (m_viewSegWanted) {
            auto *viewMenu = menu.addSubMenu(tr("预览"));
            QStringList views = {tr("原片"), tr("前景"), tr("Alpha")};
            if (!m_canvas->selectionEditing) views.append(tr("合成"));
            for (int i = 0; i < views.size(); ++i) {
                QAction *a = viewMenu->addAction(views.at(i));
                a->setCheckable(true);
                a->setChecked(m_view == i);
                connect(a, &QAction::triggered, this, [this, i] {
                    setViewMode(i);
                    emit viewChanged(i);
                });
            }
        }
        QAction *zoomOutAction = menu.addAction(tr("缩小"));
        connect(zoomOutAction, &QAction::triggered, this, [this] {
            const int cur = m_canvas->effectiveZoomPercent();
            int target = 25;
            for (const int level : Canvas::zoomLevels) {
                if (level < cur)
                    target = level;
            }
            setZoomPercent(target);
        });
        QAction *zoomInAction = menu.addAction(tr("放大"));
        connect(zoomInAction, &QAction::triggered, this, [this] {
            const int cur = m_canvas->effectiveZoomPercent();
            for (const int level : Canvas::zoomLevels) {
                if (level > cur) {
                    setZoomPercent(level);
                    return;
                }
            }
            setZoomPercent(0);
        });
        QAction *labels = menu.addAction(tr("显示 A/B 角标"));
        labels->setCheckable(true);
        labels->setChecked(m_canvas->showLabels);
        connect(labels, &QAction::toggled, this, [this](bool checked) {
            m_canvas->showLabels = checked;
            if (m_labelsAction)
                m_labelsAction->setChecked(checked);
            m_canvas->update();
        });
        menu.exec(m_moreButton->mapToGlobal(
            QPoint(0, m_moreButton->height())));
    });
    bar->addWidget(m_moreButton);
    auto *controls = new Surface(Surface::Kind::WorkspaceBar, this);
    controls->setObjectName("viewerControls");
    bar->setContentsMargins(8, 5, 8, 4);
    controls->setLayout(bar);
    for (auto *child : controls->findChildren<QAbstractButton *>()) {
        auto *button = dynamic_cast<ActionButton *>(child);
        if (!button) continue;
        button->setProperty("labelPixels", Theme::bodyFontPixels());
        button->setDesignHeight(button->parentWidget() == controls ? 29 : 25);
    }
    // 画布 + 悬浮竖工具栏（浮在画面左侧，不占布局宽度、无外框，
    // 查看器恢复满宽）。工具栏是画布的子控件，不进布局；位置在
    // positionToolBar 里按画布大小算。默认隐藏，各页调 setTools
    // 传自己的工具列表后才显示。
    auto *bodyRow = new QHBoxLayout();
    bodyRow->setContentsMargins(0, 0, 0, 0);
    bodyRow->setSpacing(0);
    m_canvas = new Canvas(this);
    bodyRow->addWidget(m_canvas, 1);
    m_toolBar = new MatteBoxToolBar(m_canvas);
    m_toolBar->setVisible(false);
    m_canvas->installEventFilter(this);
    connect(m_toolBar, &MatteBoxToolBar::toolActivated, this,
            [this](const QString &id) { emit toolActivated(id); });
    connect(m_toolBar, &MatteBoxToolBar::currentToolChanged, this,
            [this](const QString &id) {
                // 没有选中工具时（切到只有动作按钮的节点/当前
                // 工具被禁用）画布工具复位点选，不然工具栏上
                // 没亮画笔、画面上却还能画 trimap。
                if (id.isEmpty()) {
                    setToolMode(ToolSelect);
                }
                emit currentToolChanged(id);
            });
    layout->addLayout(bodyRow, 1);
    layout->addWidget(controls);
    updateZoomLabel();
}

void CompareViewer::setTools(const QList<MatteBoxToolItem> &tools) {
    if (m_toolBar) {
        m_toolBar->setTools(tools);
        if (m_toolBar->currentTool().isEmpty()) {
            setToolMode(ToolSelect);
        }
        positionToolBar();
    }
}

void CompareViewer::setPointForeground(bool foreground) {
    m_pointForeground = foreground;
    if (m_canvas) {
        m_canvas->pointForeground = foreground;
    }
}

void CompareViewer::positionToolBar() {
    if (!m_toolBar || !m_canvas || !m_toolBar->isVisible()) {
        return;
    }
    // 先把画布可用高度告诉工具栏：单列放不下它自己改两列/缩小
    // 按钮，全部工具可见（精修 10 个工具曾被画布底边裁掉 4 个）。
    m_toolBar->fitToHeight(qMax(0, m_canvas->height() - Theme::dp(24)));
    // 高度按布局算（按钮数各页不同），不用 adjustSize（模板门禁
    // 只允许 AppToolTip/AppDialog 用它）：直接按 sizeHint 改大小。
    const QSize hint = m_toolBar->sizeHint();
    m_toolBar->resize(hint.width(), hint.height());
    m_toolBar->raise();
    const int barWidth = m_toolBar->width();
    const int barHeight = m_toolBar->height();
    const int x = Theme::dp(5);
    // 竖向居中偏上，但上下都不出画布：底边贴住时往上收。
    const int y = qBound(
        Theme::dp(12),
        (m_canvas->height() - barHeight) / 2 - Theme::dp(32),
        qMax(Theme::dp(12), m_canvas->height() - barHeight - Theme::dp(12)));
    m_toolBar->move(x, y);
}

bool CompareViewer::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_canvas && event->type() == QEvent::Resize) {
        positionToolBar();
    }
    return QWidget::eventFilter(watched, event);
}

QString CompareViewer::currentTool() const {
    return m_toolBar ? m_toolBar->currentTool() : QString();
}

void CompareViewer::setCurrentTool(const QString &id) {
    if (m_toolBar) {
        m_toolBar->setCurrentTool(id);
    }
}

void CompareViewer::setToolEnabled(const QString &id, bool enabled) {
    if (m_toolBar) {
        m_toolBar->setToolEnabled(id, enabled);
    }
}

void CompareViewer::setToolMode(int mode) {
    m_toolMode = qBound(0, mode, int(ToolPolygonModify));
    if (m_canvas) {
        m_canvas->toolMode = m_toolMode;
        if (m_toolMode == ToolPolygonDone && m_canvas->polygonPoints.size() >= 3) {
            m_canvas->polygonClosed = true;
            emit polygonShapeChanged(m_canvas->polygonPoints, true);
        }
        const bool rotoTool = m_toolMode == ToolRotoFg
            || m_toolMode == ToolRotoBg || m_toolMode == ToolRotoRefine;
        m_canvas->setMouseTracking(rotoTool);
        // 画布光标跟工具走：手形 = 张开的手，画笔/取色 = 十字，其余 = 箭头。
        if (m_toolMode == ToolHand) {
            m_canvas->setCursor(Qt::OpenHandCursor);
        } else if (m_toolMode == ToolBrush || m_toolMode == ToolTrimap ||
                   m_toolMode == ToolEraser ||
                   m_toolMode == ToolEyedropper || rotoTool ||
                   (m_toolMode >= ToolPolygonClick && m_toolMode != ToolPolygonDone)) {
            m_canvas->setCursor(Qt::CrossCursor);
        } else {
            m_canvas->setCursor(Qt::ArrowCursor);
        }
        m_canvas->update();
    }
}

void CompareViewer::setRotoActive(bool active) {
    if (!m_canvas)
        return;
    m_canvas->rotoActive = active;
    if (!active) {
        m_canvas->rotoPainting = false;
        m_canvas->rotoAdjusting = false;
        m_canvas->rotoLivePoints.clear();
        m_canvas->rotoCursorValid = false;
    }
    m_canvas->update();
}

void CompareViewer::setRotoState(const QJsonArray &strokes, int frame,
                                 const QString &selectedId) {
    if (!m_canvas)
        return;
    m_canvas->rotoStrokes = strokes;
    m_canvas->rotoFrame = frame;
    m_canvas->rotoSelectedId = selectedId;
    m_canvas->update();
}

void CompareViewer::setRotoDisplay(bool strokesVisible, bool previewReady) {
    if (!m_canvas)
        return;
    m_canvas->rotoStrokesVisible = strokesVisible;
    m_canvas->rotoPreviewReady = previewReady;
    m_canvas->update();
}

void CompareViewer::setRotoSelectedStroke(const QString &id) {
    if (m_canvas) {
        m_canvas->rotoSelectedId = id;
        m_canvas->update();
    }
}

void CompareViewer::setBrushRadius(int px) {
    m_brushRadius = qBound(1, px, 200);
    if (m_canvas) {
        m_canvas->brushRadius = m_brushRadius;
        m_canvas->update();
    }
}

int CompareViewer::brushRadius() const {
    return m_canvas ? m_canvas->brushRadius : m_brushRadius;
}

void CompareViewer::setTrimapOverlay(const QImage &img) {
    if (m_canvas) {
        m_canvas->trimapOverlay = img;
        m_canvas->update();
    }
}

QImage CompareViewer::trimapOverlay() const {
    return m_canvas ? m_canvas->trimapOverlay : QImage();
}

void CompareViewer::setZoomPercent(int percent) {
    // 只认档位值：传进任意大百分比会让显示矩形尺寸溢出。
    int clamped = 0;
    for (const int level : Canvas::zoomLevels) {
        if (percent >= level) {
            clamped = level;
        }
    }
    if (percent > 0 && clamped == 0) {
        clamped = 25;
    }
    if (m_canvas) {
        m_canvas->panOffset = QPoint();  // 换缩放档位时平移清零
    }
    m_canvas->zoomPercent = clamped;
    m_canvas->update();
    updateZoomLabel();
}

int CompareViewer::zoomPercent() const {
    return m_canvas ? m_canvas->zoomPercent : 0;
}

int CompareViewer::effectiveZoomPercent() const {
    return m_canvas ? m_canvas->effectiveZoomPercent() : 0;
}

void CompareViewer::updateZoomLabel() {
    if (!m_zoomLabelButton || !m_canvas) {
        return;
    }
    // 没图时显示“—”：以前显示“适应”，和旁边的“适应”按钮撞字。
    // 有图时适应档显示实际百分比（如 91%），和“适应”按钮不撞。
    if (!m_zoomLabelAction) {
        return;
    }
    if (m_canvas->source.isNull()) {
        m_zoomLabelAction->setText(QStringLiteral("—"));
        return;
    }
    const int percent = m_canvas->effectiveZoomPercent();
    // 缩放标签只显示百分比/—，不写「适应」和适应按钮撞字。
    m_zoomLabelAction->setText(percent <= 0 ? QStringLiteral("—")
                                            : QStringLiteral("%1%").arg(percent));
}

void CompareViewer::adjustTopBar() {
    // 顶栏窄宽逐级藏次要项（预览切换→模式切换→缩放百分比/缩小→
    // 角标齿轮），被藏的进「更多」溢出菜单；关键入口适应/1:1/
    // 导出日志/全屏永远可达。以前反过来藏关键按钮，小窗+参数
    // 面板最宽时适应/1:1/导出日志全够不着。
    const int w = width();
    const bool selecting = m_canvas && m_canvas->selectionEditing;
    const bool showView = m_viewSegWanted && w >= (selecting ? 1060 : 980);
    const bool showMode = w >= (selecting ? 860 : 760);
    const bool showZoom = w >= 640;
    const bool showLabels = w >= 560;
    if (m_viewSeg)
        m_viewSeg->setVisible(showView && !selecting);
    m_selectionViews->setVisible(showView && selecting);
    m_maskTint->setVisible(selecting);
    m_maskTintLabel->setVisible(selecting && w >= 640);
    if (m_modeSeg)
        m_modeSeg->setVisible(showMode);
    if (m_zoomOutButton)
        m_zoomOutButton->setVisible(showZoom);
    if (m_zoomLabelButton)
        m_zoomLabelButton->setVisible(showZoom);
    if (m_labelsButton)
        m_labelsButton->setVisible(showLabels);
    if (m_fitButton)
        m_fitButton->setVisible(true);
    if (m_oneToOneButton)
        m_oneToOneButton->setVisible(true);
    if (m_exportLogButton)
        m_exportLogButton->setVisible(m_exportLogWanted);
    if (m_moreButton)
        m_moreButton->setVisible(!showMode || !showZoom || !showLabels
                                 || (m_viewSegWanted && !showView));
}

void CompareViewer::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    adjustTopBar();
    updateZoomLabel();
    positionToolBar();
}

void CompareViewer::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    positionToolBar();
}

void CompareViewer::setSourceImage(const QPixmap &pix) {
    // 逐帧播放/切帧每帧都调这里：同尺寸换帧不能清平移，
    // 不然固定缩放下拖好的位置一播放就跳回中心。换了尺寸
    // （换素材/换节点）才清。
    if (pix.size() != m_sourceOrig.size()) {
        m_canvas->panOffset = QPoint();
    }
    m_sourceOrig = pix;
    m_canvas->source = applyChannel(pix);
    if (!pix.isNull() && m_canvas->imageSize.isEmpty()) {
        m_canvas->imageSize = pix.size();
    }
    m_canvas->update();
    updateZoomLabel();  // 有图后“适应”按实际比例显示百分比（如 91%）
}
void CompareViewer::setResultImage(const QPixmap &pix, const QString &label) {
    m_resultOrig = pix;
    m_resultLabel = label.isEmpty() ? QStringLiteral("合成") : label;
    m_canvas->result = applyChannel(pix);
    m_canvas->resultLabel = m_resultLabel;
    m_canvas->update();
}
void CompareViewer::setPreviewPixmap(const QPixmap &pix) { setSourceImage(pix); }
void CompareViewer::setImageSize(const QSize &size) {
    m_canvas->imageSize = size;
    updateZoomLabel();  // 打点用的原图尺寸变了，适应百分比也要重算
}
void CompareViewer::setMaskOverlay(const QPixmap &pix) {
    if (!m_canvas) {
        return;
    }
    m_canvas->maskOverlay = pix;
    m_canvas->update();
}
void CompareViewer::setPoints(const QList<PromptPoint> &points) {
    const int index = m_canvas->selected;
    if (index >= 0 && (index >= points.size() || points.size() != m_canvas->points.size()
        || points[index].pos != m_canvas->points[index].pos
        || points[index].foreground != m_canvas->points[index].foreground))
        clearPointSelection();
    m_canvas->points = points;
    m_canvas->update();
}
void CompareViewer::setClickable(bool clickable) { m_canvas->clickable = clickable; }
bool CompareViewer::maskTintEnabled() const { return m_maskTint->isChecked(); }
void CompareViewer::setSelectionEditing(bool enabled) {
    if (m_canvas->selectionEditing == enabled) return;
    m_canvas->selectionEditing = enabled;
    m_canvas->setFocusPolicy(enabled ? Qt::ClickFocus : Qt::NoFocus);
    clearPointSelection();
    setViewMode(m_view);
    adjustTopBar();
}

void CompareViewer::setPolygonShape(const QPolygon &points, bool closed) {
    if (!m_canvas) return;
    // 拖点/拖画/形状框进行中：工程里的点还是上一次提交的，这时候
    // 用旧点覆盖画布会把进行中的手势打断（拖到一半突然弹回去）。
    if (m_canvas->polygonGestureActive()) return;
    if (m_canvas->polygonPoints != points || m_canvas->polygonClosed != closed) {
        m_canvas->selectedPolygonPoint = -1;
        m_canvas->polygonAllSelected = false;
        m_canvas->polygonSelection.clear();
    }
    m_canvas->polygonPoints = points;
    m_canvas->polygonClosed = closed;
    m_canvas->update();
}

void CompareViewer::deleteSelectedPolygonPoint() {
    if (m_canvas) m_canvas->deleteSelectedPolygonPoint();
}

int CompareViewer::closePolygonShape() {
    return m_canvas ? m_canvas->closePolygonShape() : 0;
}

void CompareViewer::deleteAllPolygonPoints() {
    if (m_canvas) m_canvas->deleteAllPolygonPoints();
}

int CompareViewer::selectAllPolygonPoints() {
    return m_canvas ? m_canvas->selectAllPolygonPoints() : 0;
}

int CompareViewer::reducePolygonPoints() {
    if (!m_canvas || m_canvas->polygonPoints.size() < 4) return 0;
    // 按“点到相邻保留点连线”的垂距减点：以前只删严格共线的点，
    // 手绘或拖画出来的一百多个点几乎一个都删不掉，按钮像没反应。
    constexpr double kTolerancePx = 2.0;
    QPolygon reduced;
    const QPolygon &points = m_canvas->polygonPoints;
    reduced << points.first();
    for (int i = 1; i < points.size() - 1; ++i) {
        const QPointF line = points[i + 1] - reduced.last();
        const double length = std::hypot(line.x(), line.y());
        const double distance = length > 0
            ? qAbs(line.x() * (points[i].y() - reduced.last().y())
                   - line.y() * (points[i].x() - reduced.last().x())) / length
            : 0.0;
        if (distance > kTolerancePx)
            reduced << points[i];
    }
    reduced << points.last();
    if (reduced.size() < (m_canvas->polygonClosed ? 3 : 2)
        || reduced.size() == points.size())
        return 0;
    m_canvas->polygonPoints = reduced;
    // 点少了以后旧下标全对不上，选中态必须清掉，不然下一次拖动会挪错点。
    m_canvas->polygonSelection.clear();
    m_canvas->polygonAllSelected = false;
    m_canvas->selectedPolygonPoint = -1;
    emit polygonShapeChanged(reduced, m_canvas->polygonClosed);
    m_canvas->update();
    return reduced.size();
}

bool CompareViewer::togglePolygonControls() {
    return m_canvas && m_canvas->togglePolygonControls();
}

bool CompareViewer::togglePolygonShapeBox() {
    return m_canvas && m_canvas->togglePolygonShapeBox();
}
void CompareViewer::clearPointSelection() {
    m_canvas->selected = -1;
    m_canvas->movingPoint = false;
    m_canvas->update();
}
int CompareViewer::selectedPointIndex() const { return m_canvas->selected; }
void CompareViewer::setMode(int mode) {
    m_mode = qBound(0, mode, 3);
    m_canvas->mode = m_mode;
    // 页里代码切模式（如粗选页设单窗口）时，切换条也要跟着亮，
    // 不然条上还亮着“A/B对比”，画面却是单窗口。
    if (m_modeSeg) {
        m_modeSeg->setCurrentIndex(m_mode);
    }
    m_canvas->update();
}
void CompareViewer::setViewMode(int index) {
    m_view = m_canvas->selectionEditing && index == 3 ? 0 : qBound(0, index, 3);
    m_selectionViews->setCurrentIndex(qMin(m_view, 2));
    m_maskTint->setEnabled(m_view == 0);
    m_maskTintLabel->setEnabled(m_view == 0);
    // 页里代码切视图时（如抠像页初始化），顶栏的预览切换条也要跟着亮。
    if (m_viewSeg) {
        m_viewSeg->setCurrentIndex(m_view);
    }
    // 第 4 轮：B 角标跟视图走——上一个视图的旧角标不能留着。
    // 标准视图（原片/前景/Alpha/合成）按新视图重算角标；自定义角标
    // （如粗选页传进来的“mask”）不是这四个词，不动它。
    // 注意：setResultImage（页里按视图换 B 图时调）也会重设角标，
    // 这里是兜底：只调 setViewMode、没换 B 图的调用方也不会留旧角标。
    static const QString kViewLabels[] = {QStringLiteral("原片"),
                                          QStringLiteral("前景"),
                                          QStringLiteral("Alpha"),
                                          QStringLiteral("合成")};
    for (const QString &label : kViewLabels) {
        if (m_resultLabel == label) {
            m_resultLabel = kViewLabels[m_view];
            break;
        }
    }
    if (m_canvas) {
        m_canvas->resultLabel = m_resultLabel;
        m_canvas->update();
    }
}

// 预览切换条只在抠像页显示：别的页（导入/粗选/精修/导出）不动。
void CompareViewer::setPreviewSwitchVisible(bool visible) {
    m_viewSegWanted = visible;
    adjustTopBar();
}

void CompareViewer::setExportLogVisible(bool visible) {
    m_exportLogWanted = visible;
    adjustTopBar();
}

// 通道显示（Fusion R/G/B/A/C）：只重算显示用的图，原图不动；
// 切回全彩直接用原图，不损失精度。Alpha 通道画成灰度
// （白 = 不透明，黑 = 全透明），和参考图的 B: Alpha 蒙版一致。
void CompareViewer::setChannel(int channel) {
    m_channel = qBound(0, channel, 4);
    m_canvas->source = applyChannel(m_sourceOrig);
    m_canvas->result = applyChannel(m_resultOrig);
    m_canvas->update();
}

QPixmap CompareViewer::applyChannel(const QPixmap &pix) const {
    if (pix.isNull() || m_channel == ChannelFull) {
        return pix;
    }
    QImage img = pix.toImage().convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int h = img.height();
    for (int y = 0; y < h; ++y) {
        auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p = line[x];
            int v = 0;
            if (m_channel == ChannelRed) {
                v = qRed(p);
                line[x] = qRgba(v, 0, 0, qAlpha(p));
            } else if (m_channel == ChannelGreen) {
                v = qGreen(p);
                line[x] = qRgba(0, v, 0, qAlpha(p));
            } else if (m_channel == ChannelBlue) {
                v = qBlue(p);
                line[x] = qRgba(0, 0, v, qAlpha(p));
            } else {  // ChannelAlpha：灰度 = alpha 值
                v = qAlpha(p);
                line[x] = qRgba(v, v, v, 255);
            }
        }
    }
    return QPixmap::fromImage(img);
}

void CompareViewer::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void CompareViewer::dropEvent(QDropEvent *event) {
    QStringList paths;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            paths.append(url.toLocalFile());
        } else if (!url.isEmpty()) {
            paths.append(url.toString());
        }
    }
    if (!paths.isEmpty()) {
        emit fileDropped(paths);
    }
}

void CompareViewer::setFrameText(const QString &) {}


void CompareViewer::setFullscreenState(bool fullscreen) {
    if (m_fullscreenAction) {
        m_fullscreenAction->setText(fullscreen ? tr("⛶ 退出全屏")
                                               : tr("⛶ 全屏"));
    }
}

void CompareViewer::setEmptyText(const QString &text) {
    m_canvas->emptyText = text;
    m_canvas->update();
}
}  // namespace PageShared
