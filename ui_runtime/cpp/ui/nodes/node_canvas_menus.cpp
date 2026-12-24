// 节点画布菜单与卡片：顶部操作面板、右上视图悬浮卡、三套右键菜单、
// 添加节点菜单（扁平分组）、视图设置卡、框样式卡、搜索添加、改名。
// 控件全用模板的：AppMenu / ActionButton / CheckBox / TextInput /
// NumberInput / ScaleSlider / Surface，不手写 QSS、不放假按钮
// （预设保存/选择/管理没有真功能，本阶段不放，见汇报）。
#include "node_canvas.h"

#include "node_geometry.h"

#include "../controls/action_button.h"
#include "../controls/app_menu.h"
#include "../controls/app_tool_tip.h"
#include "../controls/check_box.h"
#include "../controls/number_input.h"
#include "../controls/popup_surface.h"
#include "../controls/scale_slider.h"
#include "../controls/surface.h"
#include "../controls/text_input.h"
#include "../theme/theme.h"
#include "../windows/mattebox_shortcuts.h"

#include <QAction>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include "../../runtime/runtime_paths.h"
#include <QVBoxLayout>

namespace mattebox::nodes {
namespace {

ActionButton *makeButton(QWidget *parent, const QString &text,
                         const QString &icon, const QString &tooltip,
                         bool iconOnly = false)
{
    auto *action = new QAction(text, parent);
    action->setToolTip(tooltip);
    auto *button = new ActionButton(action, icon, 0, parent,
                                    ActionButton::Appearance::Plain,
                                    ActionButton::Density::Compact);
    button->setIconOnly(iconOnly);
    button->setToolTip(tooltip);
    button->setProperty("canvasAction", QVariant::fromValue(action));
    return button;
}

// 菜单项快捷键后缀从登记表读，改键后菜单跟着变。
QString withKey(const QString &label, const char *id)
{
    const QKeySequence seq =
        MatteboxShortcuts::sequence(QString::fromLatin1(id));
    return seq.isEmpty()
        ? label
        : label + QLatin1Char('\t')
              + seq.toString(QKeySequence::NativeText);
}

QAction *actionOf(ActionButton *button)
{
    return button->property("canvasAction").value<QAction *>();
}

// 悬浮栏外框收紧（CC 2026-12-12：外框太大了）：Surface 默认内边距是
// 设置卡片的（横 16 纵 14），悬浮栏用横 4 纵 3，贴合内容；按钮大小
// 不动（Compact 28dp，文字图标照样看得清）。底部多留 shadowInset
// 的 4px 给阴影区，不然按钮会压到外框底边上。
void tightenFloatingBar(Surface *surface, QHBoxLayout *row)
{
    surface->setContentInset(4);
    surface->setContentVerticalInset(3);
    surface->setContentSpacing(0);
    row->setContentsMargins(0, 0, 0, 4);
    row->setSpacing(2);
}

// 菜单高度钳到锚点所在屏幕的可用高度内：菜单比屏幕还高时
// AppMenu 的锚点定位只能把顶边钳到屏幕顶，底边照样溢出被裁
// （添加节点菜单/右键菜单审计实测）。钳高后配合可滚动内容/
// 菜单自身滚动，底部项完整可见。靠右边缘时 AppMenu 的
// anchoredPosition 会自动向左翻，钳高不影响它。
void clampMenuHeight(AppMenu *menu, const QPoint &anchorGlobal)
{
    QScreen *screen = QGuiApplication::screenAt(anchorGlobal);
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (screen)
        menu->setMaximumHeight(
            qMax(200, screen->availableGeometry().height() - 16));
}

// 弹出卡片位置钳进屏幕可用区（视图设置/框样式卡固定在画布
// 左上，画布贴屏幕右/下边缘时卡片会被裁）。
void clampCardToScreen(QWidget *card, const QPoint &desiredGlobal)
{
    QScreen *screen = QGuiApplication::screenAt(desiredGlobal);
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    QPoint pos = desiredGlobal;
    if (screen) {
        const QRect avail = screen->availableGeometry();
        pos.setX(qBound(avail.left() + 8, pos.x(),
                        qMax(avail.left() + 8,
                             avail.right() - card->width() - 8)));
        pos.setY(qBound(avail.top() + 8, pos.y(),
                        qMax(avail.top() + 8,
                             avail.bottom() - card->height() - 8)));
    }
    card->move(pos);
}

} // namespace

void NodeCanvas::buildChrome()
{
    // 顶部操作面板：画框 / 视图设置 / 添加节点 / 导入素材 / 粗选 /
    // 抠像 / 精修 / 合成 / 色彩空间 / 导出（照 WiKey 顶部面板，
    // 预设三项没有真功能不放假按钮）。节点工具原先在查看器上方单独
    // 占一条，2026-12-16 挪到这里和画框、视图设置排一行，顺序不变。
    auto *topSurface = new Surface(Surface::Kind::Toolbar, this);
    topSurface->setObjectName(QStringLiteral("nodeTools"));
    m_topBar = topSurface;
    auto *topRow = new QHBoxLayout;
    tightenFloatingBar(topSurface, topRow);
    auto *frameButton = makeButton(
        m_topBar, QStringLiteral("画框"), QStringLiteral("frames"),
        QStringLiteral("把选中的节点框成一组（Underlay 框）"));
    frameButton->setObjectName(QStringLiteral("node-frame"));
    auto *settingsButton = makeButton(
        m_topBar, QStringLiteral("视图设置"), QStringLiteral("settings"),
        QStringLiteral("自动对齐 / 居中对齐 / 吸附网格（连线单段直线）"));
    settingsButton->setObjectName(QStringLiteral("node-view-settings"));
    topRow->addWidget(frameButton);
    topRow->addWidget(settingsButton);
    topRow->addSpacing(Theme::dp(6));
    auto addNodeTool = [this, topRow](const QString &id, const QString &title) {
        const QString tip = id.isEmpty()
            ? QStringLiteral("全部节点（Ctrl+Space 搜索）")
            : QStringLiteral("添加%1，选中单个节点时插入其后").arg(title);
        auto *button = makeButton(
            m_topBar, title, id.isEmpty() ? QStringLiteral("plus") : QString(),
            tip);
        button->setObjectName(QStringLiteral("node-add-") + id);
        topRow->addWidget(button);
        connect(actionOf(button), &QAction::triggered, this,
                [this, id, button] {
                    if (id.isEmpty())
                        showAddNodeMenu(button->mapToGlobal(
                            QPoint(0, button->height() + 2)));
                    else
                        addFromToolbar(id);
                });
    };
    addNodeTool({}, QStringLiteral("添加节点"));
    topRow->addSpacing(Theme::dp(6));
    addNodeTool(QStringLiteral("loader"), QStringLiteral("导入素材"));
    addNodeTool(QStringLiteral("select"), QStringLiteral("粗选"));
    addNodeTool(QStringLiteral("matte"), QStringLiteral("抠像"));
    addNodeTool(QStringLiteral("refine"), QStringLiteral("精修"));
    addNodeTool(QStringLiteral("merge"), QStringLiteral("合成"));
    addNodeTool(QStringLiteral("ocioColorSpace"), QStringLiteral("色彩空间"));
    addNodeTool(QStringLiteral("export"), QStringLiteral("导出"));
    topSurface->ensureContentLayout()->addLayout(topRow);
    connect(actionOf(frameButton), &QAction::triggered, this,
            [this] { createFrameFromSelection(); });
    connect(actionOf(settingsButton), &QAction::triggered, this,
            [this] { showViewSettingsCard(); });

    // 右上视图悬浮卡：按住拖平移 / 拖缩放+单击档位菜单 / 一键适配 /
    // 隐藏节点面板（信号给第三阶段布局）。
    auto *cardSurface = new Surface(Surface::Kind::Toolbar, this);
    m_viewCard = cardSurface;
    auto *cardRow = new QHBoxLayout;
    tightenFloatingBar(cardSurface, cardRow);
    auto *panButton = makeButton(
        m_viewCard, QString(), QStringLiteral("hand"),
        QStringLiteral("按住拖动平移画布"), true);
    panButton->setObjectName(QStringLiteral("panButton"));
    auto *zoomButton = makeButton(
        m_viewCard, QStringLiteral("100%"), QStringLiteral("zoom"),
        QStringLiteral("单击选缩放档位（35/60/100/120），按住上下拖缩放"));
    zoomButton->setObjectName(QStringLiteral("zoomButton"));
    m_zoomAction = actionOf(zoomButton);
    auto *fitButton = makeButton(m_viewCard, QString(),
                                 QStringLiteral("scan"),
                                 QStringLiteral("一键适配：全部节点放进画面"),
                                 true);
    auto *hideButton = makeButton(
        m_viewCard, QString(), QStringLiteral("eye-off"),
        QStringLiteral("隐藏节点面板（视频面板悬浮栏可再打开）"), true);
    cardRow->addWidget(panButton);
    cardRow->addWidget(zoomButton);
    cardRow->addWidget(fitButton);
    cardRow->addWidget(hideButton);
    cardSurface->ensureContentLayout()->addLayout(cardRow);
    panButton->installEventFilter(this);
    zoomButton->installEventFilter(this);
    m_cardDragButton = panButton; // eventFilter 按 objectName 区分
    // 两个按钮都要进 eventFilter：用同一过滤器，靠 objectName 判断，
    // m_cardDragButton 只作标记，实际比较 watched 的 objectName。
    connect(actionOf(zoomButton), &QAction::triggered, this,
            [this, zoomButton] {
                showZoomMenu(zoomButton->mapToGlobal(
                    QPoint(0, zoomButton->height() + 4)));
            });
    connect(actionOf(fitButton), &QAction::triggered, this,
            [this] { fitView(); });
    connect(actionOf(hideButton), &QAction::triggered, this,
            [this] { emit hidePanelRequested(); });
    syncChromeGeometry();
}

void NodeCanvas::fillAddNodeMenu(
    AppMenu *menu, const std::function<void(const QString &)> &chosen)
{
    // 扁平分组：分类标题 + 节点项，注册表分类驱动。内容放进模板
    // AppMenu 的可滚动区：15 行全展开 630 多高，锚点靠下时底部
    // 被屏幕裁掉（审计实测）；可滚动区把高度钳到屏幕可用高度内，
    // 底部项滚一下就完整可见，滑条常驻提示还能滚。
    // 注意 WiKey 右键添加菜单装配 bug（菜单没挂上）不要照搬：
    // 这里每项都 connect triggered，菜单真能用。
    auto *content = new QWidget(menu);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(2);
    for (const QString &category : nodeCategories()) {
        auto *header = new QLabel(category, content);
        header->setProperty("themeTextRole", QStringLiteral("secondary"));
        header->setContentsMargins(8, 6, 0, 2);
        layout->addWidget(header);
        for (const NodeTypeDef &def : nodeTypeRegistry()) {
            if (def.category != category)
                continue;
            auto *button = makeButton(content,
                                      QStringLiteral("    %1").arg(def.name),
                                      QString(), def.description);
            button->setLeadingAligned(true);
            button->setFlexibleWidth(true);
            layout->addWidget(button);
            const QString typeId = def.id;
            connect(actionOf(button), &QAction::triggered, this,
                    [menu, chosen, typeId] {
                        // 先关整条菜单链（子菜单时连父菜单一起关），
                        // 再执行选择（跟手放置要接管鼠标）。
                        AppMenu *root = menu;
                        while (root->parentMenu())
                            root = root->parentMenu();
                        root->close();
                        chosen(typeId);
                    });
        }
    }
    layout->addStretch();
    QScrollArea *viewport = menu->addScrollableContent(
        content, 250, AppMenu::ContentLayout::Rows);
    viewport->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    viewport->verticalScrollBar()->setProperty("scrollPersistent", true);
    viewport->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
}

void NodeCanvas::showAddNodeMenu(const QPoint &globalPos)
{
    if (guardEditingLocked())
        return;
    AppMenu menu(this);
    fillAddNodeMenu(&menu, [this](const QString &typeId) { addFromToolbar(typeId); });
    clampMenuHeight(&menu, globalPos);
    menu.exec(globalPos);
}

void NodeCanvas::addFromToolbar(const QString &typeId)
{
    if (!m_model) return;
    setFocus();
    if (isPlacing()) cancelPlacement();
    if (m_selection.size() == 1)
        insertAfterNode(typeId, m_selection.first());
    else
        beginPlacement(typeId);
}

void NodeCanvas::showZoomMenu(const QPoint &globalPos)
{
    AppMenu menu(this);
    for (int percent : {35, 60, 100, 120}) {
        QAction *action =
            menu.addAction(QStringLiteral("%1%").arg(percent));
        action->setCheckable(true);
        action->setChecked(qRound(m_zoom * 100) == percent);
        connect(action, &QAction::triggered, this,
                [this, percent] { setZoomPercent(percent); });
    }
    menu.addSeparator();
    QAction *fit = menu.addAction(QStringLiteral("一键适配"));
    connect(fit, &QAction::triggered, this, [this] { fitView(); });
    menu.exec(globalPos);
}

void NodeCanvas::showViewSettingsCard()
{
    auto *card = new Surface(Surface::Kind::Settings, this);
    card->setWindowFlags(Qt::Popup);
    PopupSurface::prepare(card);
    QVBoxLayout *layout = card->ensureContentLayout();
    auto *title = new QLabel(QStringLiteral("视图设置"), card);
    layout->addWidget(title);
    struct Toggle {
        QString label;
        QString key;
        bool GraphSettings::*member;
    };
    const Toggle toggles[] = {
        {QStringLiteral("自动对齐（拖动吸附上边/中线）"),
         QStringLiteral("nodeCanvas/autoAlign"), &GraphSettings::autoAlign},
        {QStringLiteral("居中对齐（中心吸附）"),
         QStringLiteral("nodeCanvas/centerAlign"),
         &GraphSettings::centerAlign},
        {QStringLiteral("吸附网格（24）"),
         QStringLiteral("nodeCanvas/snapToGrid"), &GraphSettings::snapToGrid},
    };
    for (const Toggle &toggle : toggles) {
        auto *check = new CheckBox(toggle.label, card);
        check->setChecked(m_model->settings().*(toggle.member));
        layout->addWidget(check);
        connect(check, &QCheckBox::toggled, this,
                [this, toggle, check](bool checked) {
                    if (m_editingLocked) {
                        // 卡片开着时任务启动：开关拨回去，不改图设置。
                        const QSignalBlocker blocker(check);
                        check->setChecked(!checked);
                        guardEditingLocked();
                        return;
                    }
                    GraphSettings settings = m_model->settings();
                    settings.*(toggle.member) = checked;
                    m_model->setSettings(settings);
                    RuntimePaths::settings().setValue(toggle.key, checked);
                    update();
                });
    }
    card->resize(card->sizeHint());
    clampCardToScreen(card, mapToGlobal(QPoint(10, 56)));
    card->show();
}

void NodeCanvas::showContextMenu(const QPoint &globalPos,
                                 const QPointF &scenePos)
{
    const Hit hit = hitTest(scenePos);
    AppMenu menu(this);
    auto add = [this, &menu](const QString &text,
                             const std::function<void()> &fn,
                             bool enabled = true) {
        QAction *action = menu.addAction(text);
        action->setEnabled(enabled);
        connect(action, &QAction::triggered, this, fn);
        return action;
    };
    if (hit.kind == Hit::Node) {
        const QString nodeId = hit.nodeId;
        const NodeInstance *node = m_model->node(nodeId);
        AppMenu *insertMenu = menu.addSubMenu(QStringLiteral("在此节点后插入"));
        fillAddNodeMenu(insertMenu, [this, nodeId](const QString &typeId) {
            insertAfterNode(typeId, nodeId);
        });
        menu.addSeparator();
        add(QStringLiteral("查看结果"), [this, nodeId] {
            m_viewerNodeId = nodeId;
            emit viewNodeRequested(nodeId);
            update();
        });
        add(QStringLiteral("开始算这个节点"), [this, nodeId] {
            emit runNodeRequested(nodeId);
        }, node && node->state != NodeState::Running && !node->passThrough);
        menu.addSeparator();
        add(withKey(QStringLiteral("复制"), "canvas_copy"), [this] { copySelection(); });
        add(withKey(QStringLiteral("剪切"), "canvas_cut"), [this] { cutSelection(); });
        add(withKey(QStringLiteral("粘贴到这里"), "canvas_paste"), [this] { pasteAtMouse(); },
            !m_clipboard.isEmpty());
        add(withKey(m_selection.size() > 1
                        ? QStringLiteral("删除选中 %1 个节点（自动桥接）")
                              .arg(m_selection.size())
                        : QStringLiteral("删除（自动桥接）"),
                    "canvas_delete"),
            [this] { deleteSelection(); });
        menu.addSeparator();
        add(withKey(QStringLiteral("重命名"), "canvas_rename"),
            [this, nodeId] { renameNodeInteractive(nodeId); });
        add(QStringLiteral("建框（选中节点）"),
            [this] { createFrameFromSelection(); });
        add(withKey(node && node->passThrough
                        ? QStringLiteral("启用（恢复计算）")
                        : QStringLiteral("直通（不算，下游用上游）"),
                    "canvas_pass_through"),
            [this] { togglePassThroughSelection(); });
        add(QStringLiteral("对齐网格"), [this] { lineUpToGrid(); });
    } else if (hit.kind == Hit::Connection) {
        const QString connectionId = hit.connectionId;
        AppMenu *insertMenu = menu.addSubMenu(QStringLiteral("在此插入节点"));
        fillAddNodeMenu(insertMenu,
                        [this, connectionId, scenePos](
                            const QString &typeId) {
                            insertOnConnectionAt(typeId, connectionId,
                                                 scenePos);
                        });
        menu.addSeparator();
        add(QStringLiteral("删除连线"), [this, connectionId] {
            if (m_model->disconnect(connectionId)) {
                m_selectedConnectionId.clear();
                notifyEdited();
            }
        });
        add(QStringLiteral("加折点（Alt+点击连线也可）"),
            [this, connectionId, scenePos] {
                const Connection *conn = m_model->connection(connectionId);
                if (conn && m_model->addWaypoint(
                                connectionId,
                                waypointInsertIndex(*conn, scenePos),
                                scenePos))
                    notifyEdited();
            });
    } else if (hit.kind == Hit::Waypoint) {
        const QString connectionId = hit.connectionId;
        const int waypointIndex = hit.waypointIndex;
        add(QStringLiteral("删除这个折点"),
            [this, connectionId, waypointIndex] {
                if (m_model->removeWaypoint(connectionId, waypointIndex)) {
                    m_selectedWaypoint = {};
                    notifyEdited();
                }
            });
        add(QStringLiteral("删除整条连线"), [this, connectionId] {
            if (m_model->disconnect(connectionId)) {
                m_selectedConnectionId.clear();
                m_selectedWaypoint = {};
                notifyEdited();
            }
        });
    } else if (hit.kind == Hit::Port || hit.kind == Hit::ViewerDot
               || hit.kind == Hit::HoverButton) {
        // 右键点在端口/查看器圆点上：给这个节点的操作，
        // 不落到空白菜单（添加节点）让人摸不着头脑。
        const QString nodeId = hit.nodeId;
        const NodeInstance *node = m_model->node(nodeId);
        add(QStringLiteral("查看结果"), [this, nodeId] {
            setSelection({nodeId}, nodeId);
            m_viewerNodeId = nodeId;
            emit viewNodeRequested(nodeId);
            update();
        });
        add(QStringLiteral("开始算这个节点"), [this, nodeId] {
            emit runNodeRequested(nodeId);
        }, node && node->state != NodeState::Running && !node->passThrough);
        add(withKey(QStringLiteral("重命名"), "canvas_rename"),
            [this, nodeId] { renameNodeInteractive(nodeId); });
    } else if (hit.kind == Hit::Frame || hit.kind == Hit::FrameTitle) {
        const QString frameId = hit.frameId;
        add(QStringLiteral("重命名框"),
            [this, frameId] { beginInlineRename(QString(), frameId); });
        add(QStringLiteral("框样式（颜色/亮度/字号）"),
            [this, frameId] { showFrameStyleCard(frameId); });
        add(QStringLiteral("删除框（不删节点）"), [this, frameId] {
            if (m_model->removeFrame(frameId)) {
                m_selectedFrameId.clear();
                notifyEdited();
            }
        });
    } else {
        AppMenu *addMenu = menu.addSubMenu(QStringLiteral("添加节点"));
        fillAddNodeMenu(addMenu, [this](const QString &typeId) {
            beginPlacement(typeId);
        });
        add(withKey(QStringLiteral("搜索添加节点"), "add_tool"),
            [this] { showSearchAddNode(); });
        menu.addSeparator();
        add(withKey(QStringLiteral("粘贴到这里"), "canvas_paste"), [this] { pasteAtMouse(); },
            !m_clipboard.isEmpty());
        add(QStringLiteral("对齐网格"), [this] { lineUpToGrid(); });
        add(QStringLiteral("画框（选中节点）"),
            [this] { createFrameFromSelection(); },
            !m_selection.isEmpty());
        menu.addSeparator();
        AppMenu *viewMenu = menu.addSubMenu(QStringLiteral("视图选项"));
        for (int percent : {35, 60, 100, 120}) {
            QAction *action =
                viewMenu->addAction(QStringLiteral("缩放 %1%").arg(percent));
            connect(action, &QAction::triggered, this,
                    [this, percent] { setZoomPercent(percent); });
        }
        QAction *fit = viewMenu->addAction(QStringLiteral("一键适配"));
        connect(fit, &QAction::triggered, this, [this] { fitView(); });
        QAction *settings =
            viewMenu->addAction(QStringLiteral("视图设置…"));
        connect(settings, &QAction::triggered, this,
                [this] { showViewSettingsCard(); });
    }
    clampMenuHeight(&menu, globalPos);
    menu.exec(globalPos);
}

void NodeCanvas::showFrameStyleCard(const QString &frameId)
{
    const FrameBox *frame = nullptr;
    for (const FrameBox &candidate : m_model->frames())
        if (candidate.id == frameId)
            frame = &candidate;
    if (!frame)
        return;
    auto *card = new Surface(Surface::Kind::Settings, this);
    card->setWindowFlags(Qt::Popup);
    PopupSurface::prepare(card);
    QVBoxLayout *layout = card->ensureContentLayout();
    layout->addWidget(new QLabel(QStringLiteral("框样式"), card));
    auto *nameInput = new TextInput(card);
    nameInput->setText(frame->name);
    nameInput->setPlaceholderText(QStringLiteral("框名称"));
    layout->addWidget(nameInput);
    connect(nameInput, &QLineEdit::editingFinished, this,
            [this, frameId, nameInput] {
                if (guardEditingLocked())
                    return;
                if (m_model->renameFrame(frameId, nameInput->text())) {
                    notifyEdited();
                } else {
                    showStatus(QStringLiteral(
                                   "框名没改成：和别的框重名了，"
                                   "或名字是空的。换一个。"),
                               true);
                    for (const FrameBox &frame : m_model->frames())
                        if (frame.id == frameId)
                            nameInput->setText(frame.name);
                }
            });
    // 颜色：预设色板（模板 ActionButton 色样）。
    auto *colorRow = new QHBoxLayout;
    const QColor colors[] = {QColor(0x3a, 0x6e, 0xa5), QColor(0x2e, 0x7d, 0x5b),
                             QColor(0x6a, 0x4c, 0x93), QColor(0xa5, 0x3a, 0x3a),
                             QColor(0xb0, 0x6a, 0x1e), QColor(0x1e, 0x7a, 0x8c),
                             QColor(0x5a, 0x5a, 0x5a)};
    for (const QColor &color : colors) {
        auto *action = new QAction(card);
        auto *swatch = new ActionButton(action, QString(), 28, card,
                                        ActionButton::Appearance::Plain,
                                        ActionButton::Density::Compact);
        swatch->setColorSwatch(color);
        swatch->setIconOnly(true);
        colorRow->addWidget(swatch);
        connect(action, &QAction::triggered, this, [this, frameId, color] {
            if (guardEditingLocked())
                return;
            for (const FrameBox &candidate : m_model->frames())
                if (candidate.id == frameId
                    && m_model->setFrameStyle(frameId, color,
                                              candidate.brightness,
                                              candidate.fontSize))
                    notifyEdited();
        });
    }
    layout->addLayout(colorRow);
    auto *brightnessLabel =
        new QLabel(QStringLiteral("底色亮度"), card);
    layout->addWidget(brightnessLabel);
    // Palette 细滑条（默认 UiScale 是界面缩放专用，带刻度数字，
    // 用在这里会画一排无关的数）；气泡在下面接真实百分比。
    auto *brightness = new ScaleSlider(card, ScaleSlider::Purpose::Palette);
    brightness->setRange(20, 250);
    brightness->setValue(qRound(frame->brightness * 100));
    brightnessLabel->setText(
        QStringLiteral("底色亮度 %1%")
            .arg(qRound(frame->brightness * 100)));
    connect(brightness, &QSlider::valueChanged, brightness,
            [brightness, brightnessLabel](int value) {
                brightnessLabel->setText(
                    QStringLiteral("底色亮度 %1%").arg(value));
                // Palette 气泡默认按 value/10 显示（调色板约定），
                // 这里 value 本身就是百分比，盖回真实值。
                brightness->setToolTip(QStringLiteral("底色亮度 %1%")
                                           .arg(value));
                if (brightness->isSliderDown())
                    AppToolTip::show(brightness,
                                     QStringLiteral("%1%").arg(value));
            });
    layout->addWidget(brightness);
    auto commitBrightness = [this, frameId, brightness] {
        if (guardEditingLocked())
            return;
        for (const FrameBox &candidate : m_model->frames())
            if (candidate.id == frameId
                && m_model->setFrameStyle(
                       frameId, candidate.color,
                       brightness->value() / 100.0,
                       candidate.fontSize))
                notifyEdited();
    };
    connect(brightness, &QSlider::sliderReleased, this,
            commitBrightness);
    // 键盘方向键调亮度没有 sliderReleased：非拖动的值变化
    // （键盘/滚轮）直接提交，不然调了不生效。
    connect(brightness, &QSlider::valueChanged, this,
            [brightness, commitBrightness](int) {
                if (!brightness->isSliderDown())
                    commitBrightness();
            });
    layout->addWidget(new QLabel(QStringLiteral("标题字号"), card));
    auto *fontSize = new NumberInput(card);
    fontSize->setRange(10, 36);
    fontSize->setValue(frame->fontSize);
    layout->addWidget(fontSize);
    connect(fontSize, &QSpinBox::editingFinished, this,
            [this, frameId, fontSize] {
                if (guardEditingLocked())
                    return;
                for (const FrameBox &candidate : m_model->frames())
                    if (candidate.id == frameId
                        && m_model->setFrameStyle(frameId, candidate.color,
                                                  candidate.brightness,
                                                  fontSize->value()))
                        notifyEdited();
            });
    card->resize(card->sizeHint());
    clampCardToScreen(card, mapToGlobal(QPoint(10, 56)));
    card->show();
}

void NodeCanvas::renameNodeInteractive(const QString &nodeId)
{
    beginInlineRename(nodeId, QString());
}

void NodeCanvas::beginInlineRename(const QString &nodeId,
                                   const QString &frameId)
{
    if (guardEditingLocked())
        return;
    if (m_renameEditor) {
        m_renameEditor->deleteLater();
        m_renameEditor = nullptr;
    }
    QRectF sceneRect;
    QString current;
    if (!nodeId.isEmpty()) {
        const NodeInstance *node = m_model->node(nodeId);
        if (!node)
            return;
        sceneRect = geometry::titleRect(*node);
        current = node->name;
    } else {
        for (const FrameBox &frame : m_model->frames())
            if (frame.id == frameId) {
                sceneRect = geometry::frameTitleRect(*m_model, frame);
                current = frame.name;
            }
        if (current.isEmpty())
            return;
    }
    m_renameNodeId = nodeId;
    m_renameFrameId = frameId;
    m_renameCancelled = false;
    m_renameEditor = new TextInput(this);
    m_renameEditor->installEventFilter(this);
    m_renameEditor->setText(current);
    QPoint topLeft = sceneToWidget(sceneRect.topLeft()).toPoint();
    const QSize size(qMax(160, qRound(sceneRect.width() * m_zoom)),
                     qMax(28, qRound(sceneRect.height() * m_zoom)));
    // 节点贴画布边缘时编辑框钳回画布内，不然一半在外面打不了字。
    topLeft.setX(qBound(0, topLeft.x(), qMax(0, width() - size.width())));
    topLeft.setY(qBound(0, topLeft.y(), qMax(0, height() - size.height())));
    m_renameEditor->setGeometry(QRect(topLeft, size));
    m_renameEditor->show();
    m_renameEditor->setFocus();
    m_renameEditor->selectAll();
    auto finish = [this](bool commit) {
        if (!m_renameEditor || m_renameCancelled)
            return;
        if (commit && m_editingLocked) {
            // 改名框开着时任务启动：不提交，提示先等任务结束。
            commit = false;
            guardEditingLocked();
        }
        const QString text = m_renameEditor->text().trimmed();
        const QString nodeId = m_renameNodeId;
        const QString frameId = m_renameFrameId;
        m_renameEditor->deleteLater();
        m_renameEditor = nullptr;
        m_renameNodeId.clear();
        m_renameFrameId.clear();
        if (!commit || text.isEmpty())
            return;
        if (!nodeId.isEmpty()) {
            if (m_model->renameNode(nodeId, text)) {
                emit paramsRefreshRequested(nodeId);
                notifyEdited();
            } else {
                showStatus(QStringLiteral(
                               "名字没改成：已经有节点叫「%1」了，"
                               "换一个名字。")
                               .arg(text),
                           true);
            }
        } else if (m_model->renameFrame(frameId, text)) {
            notifyEdited();
        } else {
            showStatus(QStringLiteral(
                           "框名没改成：已经有框叫「%1」了，"
                           "换一个名字。")
                           .arg(text),
                       true);
        }
        setFocus();
    };
    connect(m_renameEditor, &QLineEdit::returnPressed, this,
            [finish] { finish(true); });
    connect(m_renameEditor, &QLineEdit::editingFinished, this,
            [finish] { finish(true); });
}

void NodeCanvas::showSearchAddNode()
{
    if (guardEditingLocked())
        return;
    auto *card = new Surface(Surface::Kind::Settings, this);
    card->setWindowFlags(Qt::Popup);
    PopupSurface::prepare(card);
    QVBoxLayout *layout = card->ensureContentLayout();
    auto *input = new TextInput(card);
    input->setPlaceholderText(QStringLiteral("搜节点名，回车添加第一个"));
    layout->addWidget(input);
    // 列表进滚动区并钳高：10 个节点全列出来 460 多高，画布靠
    // 屏幕下半时卡片底部被屏幕裁掉（审计实测）。滚动区最高
    // 420dp 或屏幕可用高度的六成，取小者；滑条常驻提示能滚。
    auto *scroll = new QScrollArea(card);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    scroll->verticalScrollBar()->setProperty("scrollPersistent", true);
    scroll->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    auto *listWidget = new QWidget(scroll);
    listWidget->setAutoFillBackground(false);
    auto *listLayout = new QVBoxLayout(listWidget);
    listLayout->setContentsMargins(0, 0, 0, 0);
    listLayout->setSpacing(2);
    scroll->setWidget(listWidget);
    layout->addWidget(scroll);
    auto fitCard = [this, card, scroll, listLayout] {
        QScreen *screen = QGuiApplication::screenAt(
            mapToGlobal(QPoint(width() / 2, 64)));
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        const int availH = screen ? screen->availableGeometry().height()
                                  : 800;
        const int listH = qMin(listLayout->sizeHint().height(),
                               qMin(Theme::dp(420), availH * 3 / 5));
        scroll->setFixedHeight(qMax(Theme::dp(80), listH));
        scroll->setFixedWidth(
            qMax(Theme::dp(260), listLayout->sizeHint().width()));
        card->resize(card->sizeHint());
        // 位置钳进屏幕可用区：左右/上下都不出界。
        QPoint pos = mapToGlobal(
            QPoint(width() / 2 - card->width() / 2, 64));
        if (screen) {
            const QRect avail = screen->availableGeometry();
            pos.setX(qBound(avail.left() + 8, pos.x(),
                            qMax(avail.left() + 8,
                                 avail.right() - card->width() - 8)));
            pos.setY(qBound(avail.top() + 8, pos.y(),
                            qMax(avail.top() + 8,
                                 avail.bottom() - card->height() - 8)));
        }
        card->move(pos);
    };
    auto rebuild = [this, card, listLayout, listWidget,
                    fitCard](const QString &filter) {
        while (QLayoutItem *item = listLayout->takeAt(0)) {
            if (item->widget())
                item->widget()->deleteLater();
            delete item;
        }
        int matched = 0;
        for (const NodeTypeDef &def : nodeTypeRegistry()) {
            if (!filter.isEmpty()
                && !def.name.contains(filter, Qt::CaseInsensitive)
                && !def.id.contains(filter, Qt::CaseInsensitive)
                && !def.description.contains(filter,
                                             Qt::CaseInsensitive)
                && !def.category.contains(filter))
                continue;
            ++matched;
            auto *button = makeButton(
                listWidget,
                QStringLiteral("%1（%2）").arg(def.name, def.category),
                QStringLiteral("plus"), def.description);
            button->setLeadingAligned(true);
            button->setFlexibleWidth(true);
            listLayout->addWidget(button);
            const QString typeId = def.id;
            connect(actionOf(button), &QAction::triggered, this,
                    [this, card, typeId] {
                        card->close();
                        if (m_selection.size() == 1)
                            insertAfterNode(typeId, m_selection.first());
                        else
                            beginPlacement(typeId);
                    });
        }
        if (matched == 0) {
            auto *hint = new QLabel(
                QStringLiteral("没有匹配的节点，换个关键词试试"
                               "（如：导入、抠像、导出、调色）。"),
                listWidget);
            hint->setWordWrap(true);
            hint->setProperty("themeTextRole",
                              QStringLiteral("secondary"));
            listLayout->addWidget(hint);
        }
        fitCard();
    };
    rebuild(QString());
    connect(input, &QLineEdit::textChanged, card, rebuild);
    connect(input, &QLineEdit::returnPressed, card, [this, card, input] {
        const QString filter = input->text();
        for (const NodeTypeDef &def : nodeTypeRegistry()) {
            if (filter.isEmpty()
                || def.name.contains(filter, Qt::CaseInsensitive)
                || def.id.contains(filter, Qt::CaseInsensitive)
                || def.description.contains(filter, Qt::CaseInsensitive)
                || def.category.contains(filter)) {
                card->close();
                if (m_selection.size() == 1)
                    insertAfterNode(def.id, m_selection.first());
                else
                    beginPlacement(def.id);
                return;
            }
        }
        showStatus(QStringLiteral(
                       "没有匹配「%1」的节点，换个关键词试试。")
                       .arg(filter),
                   true);
    });
    fitCard();
    card->show();
    input->setFocus();
}

} // namespace mattebox::nodes
