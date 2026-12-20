// MatteBox 快捷键：Fusion 9.0.2 默认表 + 设置窗口。见 .h 的说明。

#include "mattebox_shortcuts.h"

#include <QCoreApplication>
#include <QObject>

#include "../pages/mattebox_page_utils.h"

#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QPointer>
#include <QShortcut>
#include <QLabel>
#include <QSignalBlocker>
#include <QAction>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QLineEdit>
#include "../controls/action_button.h"
#include "../theme/theme.h"
#include <QScrollBar>
#include <QTableWidget>
#include <QVBoxLayout>

namespace MatteboxShortcuts {

QList<Action> actions() {
    // implemented=false 的行：快捷键栏不给改，状态写清没有这个功能。
    return {
        {QStringLiteral("play_pause"), QCoreApplication::translate("MatteboxShortcuts", "播放 / 暂停"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("Space"), QString(), true, QString()},
        {QStringLiteral("reverse"), QCoreApplication::translate("MatteboxShortcuts", "倒放"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("J"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "未在 Fusion 9 手册中证实，待 CC 在 Fusion 9.0.2 上核实")},
        {QStringLiteral("stop_play"), QCoreApplication::translate("MatteboxShortcuts", "停止播放"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("K"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "未在 Fusion 9 手册中证实，待 CC 在 Fusion 9.0.2 上核实")},
        {QStringLiteral("forward"), QCoreApplication::translate("MatteboxShortcuts", "正放"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("L"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "未在 Fusion 9 手册中证实，待 CC 在 Fusion 9.0.2 上核实")},
        {QStringLiteral("prev_frame"), QCoreApplication::translate("MatteboxShortcuts", "上一帧"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("["), QStringLiteral("Left"), true, QString()},
        {QStringLiteral("next_frame"), QCoreApplication::translate("MatteboxShortcuts", "下一帧"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("]"), QStringLiteral("Right"), true, QString()},
        {QStringLiteral("jump10_back"), QCoreApplication::translate("MatteboxShortcuts", "后退 10 帧"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("Shift+Left"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "MatteBox 自定义默认（非 Fusion 9 默认），可改键")},
        {QStringLiteral("jump10_fwd"), QCoreApplication::translate("MatteboxShortcuts", "前进 10 帧"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("Shift+Right"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "MatteBox 自定义默认（非 Fusion 9 默认），可改键")},
        {QStringLiteral("range_start"), QCoreApplication::translate("MatteboxShortcuts", "到渲染范围开头"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("Ctrl+["), QString(), true, QString()},
        {QStringLiteral("range_end"), QCoreApplication::translate("MatteboxShortcuts", "到渲染范围结尾"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("Ctrl+]"), QString(), true, QString()},
        {QStringLiteral("prev_keyframe"), QCoreApplication::translate("MatteboxShortcuts", "上一个关键帧"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("Alt+["), QString(), false,
         QCoreApplication::translate("MatteboxShortcuts", "MatteBox 没有关键帧轨道")},
        {QStringLiteral("next_keyframe"), QCoreApplication::translate("MatteboxShortcuts", "下一个关键帧"), QCoreApplication::translate("MatteboxShortcuts", "播放"),
         QStringLiteral("Alt+]"), QString(), false,
         QCoreApplication::translate("MatteboxShortcuts", "MatteBox 没有关键帧轨道")},
        {QStringLiteral("viewer_left"), QCoreApplication::translate("MatteboxShortcuts", "左查看器（A 原片）"), QCoreApplication::translate("MatteboxShortcuts", "查看器"),
         QStringLiteral("1"), QString(), true, QString()},
        {QStringLiteral("viewer_right"), QCoreApplication::translate("MatteboxShortcuts", "右查看器（B 结果）"), QCoreApplication::translate("MatteboxShortcuts", "查看器"),
         QStringLiteral("2"), QString(), true, QString()},
        {QStringLiteral("buffer_a"), QCoreApplication::translate("MatteboxShortcuts", "A 缓冲"), QCoreApplication::translate("MatteboxShortcuts", "查看器"),
         QStringLiteral(","), QString(), true, QString()},
        {QStringLiteral("buffer_b"), QCoreApplication::translate("MatteboxShortcuts", "B 缓冲"), QCoreApplication::translate("MatteboxShortcuts", "查看器"),
         QStringLiteral("."), QString(), true, QString()},
        {QStringLiteral("toggle_wipe"), QCoreApplication::translate("MatteboxShortcuts", "切换擦除（A/B 对比开关）"), QCoreApplication::translate("MatteboxShortcuts", "查看器"),
         QStringLiteral("/"), QString(), true, QString()},
        {QStringLiteral("channel_r"), QCoreApplication::translate("MatteboxShortcuts", "看红色通道"), QCoreApplication::translate("MatteboxShortcuts", "通道"),
         QStringLiteral("R"), QString(), true, QString()},
        {QStringLiteral("channel_g"), QCoreApplication::translate("MatteboxShortcuts", "看绿色通道"), QCoreApplication::translate("MatteboxShortcuts", "通道"),
         QStringLiteral("G"), QString(), true, QString()},
        {QStringLiteral("channel_b"), QCoreApplication::translate("MatteboxShortcuts", "看蓝色通道"), QCoreApplication::translate("MatteboxShortcuts", "通道"),
         QStringLiteral("B"), QString(), true, QString()},
        {QStringLiteral("channel_a"), QCoreApplication::translate("MatteboxShortcuts", "看 Alpha 通道"), QCoreApplication::translate("MatteboxShortcuts", "通道"),
         QStringLiteral("A"), QString(), true, QString()},
        {QStringLiteral("channel_c"), QCoreApplication::translate("MatteboxShortcuts", "看全彩"), QCoreApplication::translate("MatteboxShortcuts", "通道"),
         QStringLiteral("C"), QString(), true, QString()},
        {QStringLiteral("channel_m"), QCoreApplication::translate("MatteboxShortcuts", "看遮罩"), QCoreApplication::translate("MatteboxShortcuts", "通道"),
         QStringLiteral("M"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "遮罩即 Alpha，显示 Alpha 灰度")},
        {QStringLiteral("channel_z"), QCoreApplication::translate("MatteboxShortcuts", "看深度"), QCoreApplication::translate("MatteboxShortcuts", "通道"),
         QStringLiteral("Z"), QString(), false,
         QCoreApplication::translate("MatteboxShortcuts", "MatteBox 不出深度通道")},
        {QStringLiteral("fit_viewer"), QCoreApplication::translate("MatteboxShortcuts", "适应窗口"), QCoreApplication::translate("MatteboxShortcuts", "查看器"),
         QStringLiteral("Ctrl+F"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "查看器里是适应；流程面板里 Ctrl+F 是查找（MatteBox 没有流程面板）")},
        {QStringLiteral("zoom_100"), QCoreApplication::translate("MatteboxShortcuts", "100% 显示"), QCoreApplication::translate("MatteboxShortcuts", "查看器"),
         QStringLiteral("Ctrl+1"), QString(), true, QString()},
        {QStringLiteral("zoom_in"), QCoreApplication::translate("MatteboxShortcuts", "放大"), QCoreApplication::translate("MatteboxShortcuts", "查看器"),
         QStringLiteral("="), QStringLiteral("Num++"), true, QString()},
        {QStringLiteral("zoom_out"), QCoreApplication::translate("MatteboxShortcuts", "缩小"), QCoreApplication::translate("MatteboxShortcuts", "查看器"),
         QStringLiteral("-"), QStringLiteral("Num+-"), true, QString()},
        {QStringLiteral("toggle_views"), QCoreApplication::translate("MatteboxShortcuts", "隐藏 / 显示面板"), QCoreApplication::translate("MatteboxShortcuts", "视图"),
         QStringLiteral("F4"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "全屏查看：隐藏参数面板和节点面板，只留视频和时间线")},
        {QStringLiteral("flow_view"), QCoreApplication::translate("MatteboxShortcuts", "节点面板（显示/隐藏）"), QCoreApplication::translate("MatteboxShortcuts", "视图"),
         QStringLiteral("F5"), QString(), true, QString()},
        {QStringLiteral("timeline_view"), QCoreApplication::translate("MatteboxShortcuts", "时间轴（定位到时间线）"), QCoreApplication::translate("MatteboxShortcuts", "视图"),
         QStringLiteral("F7"), QString(), true, QString()},
        {QStringLiteral("spline_view"), QCoreApplication::translate("MatteboxShortcuts", "样条视图（Spline）"), QCoreApplication::translate("MatteboxShortcuts", "视图"),
         QStringLiteral("F8"), QString(), false,
         QCoreApplication::translate("MatteboxShortcuts", "MatteBox 没有样条视图")},
        {QStringLiteral("tool_controls"), QCoreApplication::translate("MatteboxShortcuts", "参数面板（显示/隐藏）"), QCoreApplication::translate("MatteboxShortcuts", "视图"),
         QStringLiteral("F10"), QString(), true, QString()},
        {QStringLiteral("render"), QCoreApplication::translate("MatteboxShortcuts", "运行选中的节点"), QCoreApplication::translate("MatteboxShortcuts", "视图"),
         QStringLiteral("F12"), QString(), true, QString()},
        {QStringLiteral("track"), QCoreApplication::translate("MatteboxShortcuts", "运行选中的节点"), QCoreApplication::translate("MatteboxShortcuts", "视图"),
         QStringLiteral("Ctrl+R"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "只跑选中的那个节点，不连带上下游")},
        {QStringLiteral("add_tool"), QCoreApplication::translate("MatteboxShortcuts", "加工具（MatteBox 自定义）"), QCoreApplication::translate("MatteboxShortcuts", "视图"),
         QStringLiteral("Ctrl+Space"), QStringLiteral("Shift+Space"), true,
         QCoreApplication::translate("MatteboxShortcuts", "MatteBox 自定义默认，非 Fusion 9 原生；在节点面板里搜索添加节点")},
        {QStringLiteral("save"), QCoreApplication::translate("MatteboxShortcuts", "保存工程"), QCoreApplication::translate("MatteboxShortcuts", "文件"),
         QStringLiteral("Ctrl+S"), QString(), true, QString()},
        {QStringLiteral("open"), QCoreApplication::translate("MatteboxShortcuts", "打开工程"), QCoreApplication::translate("MatteboxShortcuts", "文件"),
         QStringLiteral("Ctrl+O"), QString(), true, QString()},
        {QStringLiteral("undo"), QCoreApplication::translate("MatteboxShortcuts", "撤销（节点图）"), QCoreApplication::translate("MatteboxShortcuts", "文件"),
         QStringLiteral("Ctrl+Z"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "节点面板聚焦时撤销上一步改图")},
        {QStringLiteral("brush"), QCoreApplication::translate("MatteboxShortcuts", "画笔（精修/抠像节点）"), QCoreApplication::translate("MatteboxShortcuts", "工具"),
         QStringLiteral("B"), QString(), true,
         QCoreApplication::translate("MatteboxShortcuts", "选中精修/抠像节点时是画笔；别的节点 B 是看蓝色通道")},
        {QStringLiteral("eraser"), QCoreApplication::translate("MatteboxShortcuts", "橡皮（精修/抠像节点）"), QCoreApplication::translate("MatteboxShortcuts", "工具"),
         QStringLiteral("E"), QString(), true, QString()},
        {QStringLiteral("redo"), QCoreApplication::translate("MatteboxShortcuts", "重做（节点图）"), QCoreApplication::translate("MatteboxShortcuts", "文件"),
         QStringLiteral("Ctrl+Y"), QStringLiteral("Ctrl+Shift+Z"), true,
         QCoreApplication::translate("MatteboxShortcuts", "节点面板聚焦时重做")},
        {QStringLiteral("new_project"), QCoreApplication::translate("MatteboxShortcuts", "新建工程"), QCoreApplication::translate("MatteboxShortcuts", "文件"),
         QStringLiteral("Ctrl+N"), QString(), true, QString()},
        // 节点画布键（以前写死在画布里、改了表也不生效，
        // 现在和画布共用这张登记表，改键立刻生效）。
        {QStringLiteral("canvas_copy"), QCoreApplication::translate("MatteboxShortcuts", "复制节点（画布）"), QCoreApplication::translate("MatteboxShortcuts", "画布"),
         QStringLiteral("Ctrl+C"), QString(), true, QString()},
        {QStringLiteral("canvas_cut"), QCoreApplication::translate("MatteboxShortcuts", "剪切节点（画布）"), QCoreApplication::translate("MatteboxShortcuts", "画布"),
         QStringLiteral("Ctrl+X"), QString(), true, QString()},
        {QStringLiteral("canvas_paste"), QCoreApplication::translate("MatteboxShortcuts", "粘贴节点（画布）"), QCoreApplication::translate("MatteboxShortcuts", "画布"),
         QStringLiteral("Ctrl+V"), QString(), true, QString()},
        {QStringLiteral("canvas_select_all"), QCoreApplication::translate("MatteboxShortcuts", "全选节点（画布）"), QCoreApplication::translate("MatteboxShortcuts", "画布"),
         QStringLiteral("Ctrl+A"), QString(), true, QString()},
        {QStringLiteral("canvas_pass_through"), QCoreApplication::translate("MatteboxShortcuts", "直通/启用节点（画布）"), QCoreApplication::translate("MatteboxShortcuts", "画布"),
         QStringLiteral("Ctrl+P"), QString(), true, QString()},
        {QStringLiteral("canvas_delete"), QCoreApplication::translate("MatteboxShortcuts", "删除选中（画布）"), QCoreApplication::translate("MatteboxShortcuts", "画布"),
         QStringLiteral("Delete"), QStringLiteral("Backspace"), true, QString()},
        {QStringLiteral("canvas_rename"), QCoreApplication::translate("MatteboxShortcuts", "重命名节点（画布）"), QCoreApplication::translate("MatteboxShortcuts", "画布"),
         QStringLiteral("F2"), QString(), true, QString()},
    };
}

const Action *findAction(const QString &id) {
    // 返回指向静态表的指针：actions() 每次建新表，指针不能跨调用留。
    // 这里用函数内静态表，调用方只读、不存。
    static const QList<Action> kActions = actions();
    for (const Action &a : kActions) {
        if (a.id == id) {
            return &a;
        }
    }
    return nullptr;
}

static QString settingsKey(const QString &id, bool alt) {
    return QStringLiteral("mattebox/shortcuts/%1%2")
        .arg(id, alt ? QStringLiteral("_alt") : QString());
}

QKeySequence sequence(const QString &id, bool alt) {
    const Action *action = findAction(id);
    if (!action) {
        return QKeySequence();
    }
    const QString saved =
        PageShared::settingsValue(settingsKey(id, alt), QString()).toString();
    if (saved.isEmpty() && PageShared::settingsValue(settingsKey(id, alt),
                                                      QVariant()).isValid()) {
        // 存了空字符串 = 用户主动清空了这个键，不回落到默认。
        return QKeySequence();
    }
    if (!saved.isEmpty()) {
        return QKeySequence(saved);
    }
    return QKeySequence(alt ? action->defaultAlt : action->defaultSeq);
}

namespace {
// 已注册快捷键表：makeShortcut 登记，setSequence 时统一
// 更新键位，改键立刻生效不用重启。QPointer 自动清失效的。
struct RegisteredShortcut {
    QPointer<QShortcut> shortcut;
    QString id;
    bool alt = false;
};
QVector<RegisteredShortcut> &registeredShortcuts()
{
    static QVector<RegisteredShortcut> registry;
    return registry;
}
void refreshRegisteredShortcuts()
{
    auto &registry = registeredShortcuts();
    for (int i = registry.size() - 1; i >= 0; --i) {
        if (!registry.at(i).shortcut) {
            registry.removeAt(i);
            continue;
        }
        registry.at(i).shortcut->setKey(
            sequence(registry.at(i).id, registry.at(i).alt));
    }
}
// 焦点控件键盘守卫（第1轮界面深挖实测）：全局快捷键（Space 播放、
// ←/→ 逐帧、R/G/B 通道等）会抢走焦点控件自己的键——开关按空格
// 不切换、滑条按方向键不调值反逐帧、下拉按字母切通道。QShortcut
// 一旦触发就把键吃掉，handler 里再判断也还不回去；正路是在
// ShortcutOverride 阶段声明「这个键归焦点控件」，Qt 就不触发快捷键、
// 把 KeyPress 正常发给控件。只护自己吃键的控件（滑条/下拉/数字框/
// 文本框/开关），且只护无 Ctrl/Alt/Meta 的键（Ctrl+S 保存等照常）；
// 按钮不护：点完工具按钮按空格仍是播放/暂停（Fusion 习惯）。
class FocusKeyGuard final : public QObject {
public:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() != QEvent::ShortcutOverride)
            return false;
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->modifiers()
            & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
            return false;
        QWidget *focus = QApplication::focusWidget();
        if (!focus)
            return false;
        // 按控件实际吃的键护，不多护：滑条只护方向/翻页键，
        // 它聚焦时空格仍是播放；开关只护空格/回车。
        const int code = key->key();
        const bool arrowKey = code == Qt::Key_Left || code == Qt::Key_Right
            || code == Qt::Key_Up || code == Qt::Key_Down
            || code == Qt::Key_Home || code == Qt::Key_End
            || code == Qt::Key_PageUp || code == Qt::Key_PageDown;
        // Esc：全屏时归主窗口退全屏快捷键；没全屏时归焦点控件
        // （画布清选中、改名/数字编辑取消），别被退全屏键吃掉。
        if (code == Qt::Key_Escape) {
            if (qApp->property("matteboxFullscreen").toBool())
                return false; // 归退全屏快捷键，焦点控件也不护
            event->accept();
            return true;
        }
        bool eatsKeys = false;
        if (qobject_cast<QAbstractSpinBox *>(focus)
            || qobject_cast<QLineEdit *>(focus))
            // 打字/移光标归它，但 F4/F5/F10/F12 等功能键不护，
            // 不然入点框聚焦时全屏/面板键全失效（第1轮实测）。
            eatsKeys = !(code >= Qt::Key_F1 && code <= Qt::Key_F35);
        else if (qobject_cast<QAbstractSlider *>(focus))
            eatsKeys = arrowKey;
        else if (qobject_cast<QComboBox *>(focus))
            eatsKeys = arrowKey || code == Qt::Key_Space
                || code == Qt::Key_Return || code == Qt::Key_Enter
                || (code >= Qt::Key_A && code <= Qt::Key_Z)
                || (code >= Qt::Key_0 && code <= Qt::Key_9);
        else if (focus->metaObject()->className()
                 == QLatin1String("PageShared::Switch"))
            eatsKeys = code == Qt::Key_Space || code == Qt::Key_Return
                || code == Qt::Key_Enter;
        if (!eatsKeys)
            return false;
        event->accept(); // 声明归焦点控件，快捷键不触发
        return true;
    }
};
void installFocusKeyGuard()
{
    static FocusKeyGuard *guard = nullptr;
    if (!guard && qApp) {
        guard = new FocusKeyGuard;
        qApp->installEventFilter(guard);
    }
}
} // namespace

QShortcut *makeShortcut(QWidget *parent, const QString &id, bool alt)
{
    installFocusKeyGuard();
    auto *shortcut = new QShortcut(sequence(id, alt), parent);
    registeredShortcuts().append({shortcut, id, alt});
    return shortcut;
}

void setSequence(const QString &id, const QKeySequence &seq, bool alt) {
    PageShared::setSettingsValue(settingsKey(id, alt),
                                 seq.toString(QKeySequence::NativeText));
    refreshRegisteredShortcuts();
}

void restoreDefaults() {
    for (const Action &a : actions()) {
        PageShared::setSettingsValue(settingsKey(a.id, false), a.defaultSeq);
        PageShared::setSettingsValue(settingsKey(a.id, true), a.defaultAlt);
    }
    refreshRegisteredShortcuts();
}

namespace {
// 新键和别的动作撞了就返回那个动作名：两个 QShortcut 同键
// 会 ambiguous、两个都不触发，保存前必须拦下说清。
QString conflictingActionLabel(const QString &selfId,
                               const QKeySequence &seq)
{
    if (seq.isEmpty())
        return QString();
    for (const Action &other : actions()) {
        if (other.id == selfId || !other.implemented)
            continue;
        // B 是画笔/蓝通道的共用键（按选中节点分工，只注册一个
        // QShortcut），这一对不算撞键。
        if ((selfId == QStringLiteral("brush")
             && other.id == QStringLiteral("channel_b"))
            || (selfId == QStringLiteral("channel_b")
                && other.id == QStringLiteral("brush")))
            continue;
        if (sequence(other.id) == seq
            || sequence(other.id, true) == seq)
            return other.label;
    }
    return QString();
}
} // namespace

QWidget *buildSettingsBody(QWidget *parent) {
    auto *body = new QWidget(parent);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);
    auto *hint = new QLabel(
        QCoreApplication::translate("MatteboxShortcuts", "Fusion 9（2017）手册核实的默认键位；9.0.2 的小差别以 CC 机器上的为准。点一下快捷键那格，直接按新键就改好了，"
           "改完立刻保存、立刻生效，不用重启。标“未接通”的动作 MatteBox "
           "里没有对应功能，改不了。"), body);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *table = new QTableWidget(body);
    // 快捷键表：模板里没有现成的表格控件（FileTable 是文件专用），
    // 所以留着 QTableWidget，但按模板 FileTable 的做法跟主题走：
    // 去边框、去网格线、调色板用 Theme::palette，滑条本来就走
    // 全局模板 ScrollStyle。不手写 QSS。
    // 里面的 QKeySequenceEdit 也没有模板对应物：它画出来用的
    // 就是应用样式 + Theme 调色板（ScrollStyle 会给所有控件
    // 统一刷 Theme 的选中色），不单独包一层。
    table->setFrameShape(QFrame::NoFrame);
    table->setShowGrid(false);
    table->setPalette(Theme::palette(table));
    table->viewport()->setPalette(Theme::palette(table->viewport()));
    const QList<Action> list = actions();
    table->setRowCount(list.size());
    table->setColumnCount(4);
    table->setHorizontalHeaderLabels(
        {QCoreApplication::translate("MatteboxShortcuts", "分组"), QCoreApplication::translate("MatteboxShortcuts", "动作"), QCoreApplication::translate("MatteboxShortcuts", "快捷键"), QCoreApplication::translate("MatteboxShortcuts", "状态")});
    table->horizontalHeader()->setStretchLastSection(true);
    table->verticalHeader()->setVisible(false);
    table->setSelectionMode(QTableWidget::NoSelection);
    table->setEditTriggers(QTableWidget::NoEditTriggers);
    // 第 3 轮：状态栏有长备注（JKL 未证实、MatteBox 自定义等），允许换行、
    // 行高按内容来，别截成“已接通：未在…”。表格至少 430 高，不然窗口
    // 按 sizeHint 只开 640x545，恢复按钮会盖住第 8 行。
    table->setWordWrap(true);
    table->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->setMinimumHeight(400);
    // 底行半截时要看得出能滚：纵向滚动条常驻（模板 ScrollStyle
    // 认 scrollPersistent），不藏起来。
    table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    table->verticalScrollBar()->setProperty("scrollPersistent", true);
    auto *status = new QLabel(QCoreApplication::translate("MatteboxShortcuts", "就绪"), body);
    for (int row = 0; row < list.size(); ++row) {
        const Action &a = list[row];
        auto *groupItem = new QTableWidgetItem(a.group);
        auto *labelItem = new QTableWidgetItem(a.label);
        for (auto *item : {groupItem, labelItem}) {
            item->setFlags(Qt::ItemIsEnabled);
        }
        table->setItem(row, 0, groupItem);
        table->setItem(row, 1, labelItem);
        if (a.implemented) {
            auto *edit = new QKeySequenceEdit(table);
            edit->setKeySequence(sequence(a.id));
            edit->setToolTip(QCoreApplication::translate("MatteboxShortcuts", "点一下，直接按新键；按 Backspace 清空（不绑定）。"));
            // keySequenceChanged 在按下修饰键时先发一个空序列
            // （Ctrl 还没配主键），直接拿它写状态就会出现
            // “改成 ，”的空键名（审计实测），还会把空键存下去。
            // 空序列只提示“正在改键”不保存；非空才保存并显示
            // 新键名。主动清空（Backspace）走 editingFinished，
            // 那时读编辑框的真实序列，空 = 已清空。
            QObject::connect(edit, &QKeySequenceEdit::keySequenceChanged,
                             [a, status](const QKeySequence &seq) {
                                 if (seq.isEmpty()) {
                                     status->setText(
                                         QCoreApplication::translate("MatteboxShortcuts", "正在改键：%1，按新键组合（Backspace 清空）。")
                                             .arg(a.label));
                                     return;
                                 }
                                 const QString conflict =
                                     conflictingActionLabel(a.id, seq);
                                 if (!conflict.isEmpty()) {
                                     status->setText(
                                         QCoreApplication::translate("MatteboxShortcuts", "%1 和「%2」撞键了，没保存。换一个键，或先把「%2」改走。")
                                             .arg(seq.toString(QKeySequence::NativeText), conflict));
                                     return;
                                 }
                                 setSequence(a.id, seq);
                                 status->setText(
                                     QCoreApplication::translate("MatteboxShortcuts", "已保存：%1 改成 %2，立刻生效。")
                                         .arg(a.label)
                                         .arg(seq.toString(QKeySequence::NativeText)));
                             });
            QObject::connect(edit, &QKeySequenceEdit::editingFinished,
                             [a, status, edit] {
                                 const QKeySequence seq = edit->keySequence();
                                 const QString conflict =
                                     conflictingActionLabel(a.id, seq);
                                 if (!conflict.isEmpty()) {
                                     // 撞键不保存，编辑框退回原键。
                                     const QSignalBlocker blocker(edit);
                                     edit->setKeySequence(sequence(a.id));
                                     status->setText(
                                         QCoreApplication::translate("MatteboxShortcuts", "%1 和「%2」撞键了，没保存，已退回原键。")
                                             .arg(seq.toString(QKeySequence::NativeText), conflict));
                                     return;
                                 }
                                 setSequence(a.id, seq);
                                 status->setText(
                                     seq.isEmpty()
                                         ? QCoreApplication::translate("MatteboxShortcuts", "已保存：%1 已清空（不绑定），立刻生效。")
                                               .arg(a.label)
                                         : QCoreApplication::translate("MatteboxShortcuts", "已保存：%1 改成 %2，立刻生效。")
                                               .arg(a.label)
                                               .arg(seq.toString(QKeySequence::NativeText)));
                             });
            table->setCellWidget(row, 2, edit);
            if (!a.defaultAlt.isEmpty()) {
                edit->setToolTip(
                    QCoreApplication::translate("MatteboxShortcuts", "主快捷键（备用键 %1 也能按，在表里改不了，恢复默认可还原）。")
                        .arg(a.defaultAlt));
            }
            auto *stateItem = new QTableWidgetItem(
                a.note.isEmpty()
                    ? QCoreApplication::translate("MatteboxShortcuts", "已接通")
                    : QCoreApplication::translate("MatteboxShortcuts", "已接通：") + a.note);
            stateItem->setFlags(Qt::ItemIsEnabled);
            table->setItem(row, 3, stateItem);
        } else {
            auto *emptyItem = new QTableWidgetItem(QCoreApplication::translate("MatteboxShortcuts", "—"));
            emptyItem->setFlags(Qt::ItemIsEnabled);
            table->setItem(row, 2, emptyItem);
            auto *stateItem = new QTableWidgetItem(QCoreApplication::translate("MatteboxShortcuts", "未接通：%1").arg(a.note));
            stateItem->setFlags(Qt::ItemIsEnabled);
            table->setItem(row, 3, stateItem);
        }
    }
    // 前三列按内容宽，状态列占剩下的宽（备注长了就换行，不挤掉前三列）。
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    layout->addWidget(table, 1);
    auto *bottomRow = new QHBoxLayout();
    // 第 4 轮：恢复按钮是模板 ActionButton（QAction 驱动），不是原生 QPushButton。
    auto *restoreAction = new QAction(QCoreApplication::translate("MatteboxShortcuts", "恢复 Fusion 9.0.2 默认"), body);
    restoreAction->setToolTip(QCoreApplication::translate("MatteboxShortcuts", "全部快捷键回到 Fusion 9.0.2 独立版默认，"
                                 "立刻生效。"));
    auto *restoreButton = new ActionButton(restoreAction, QString(), 0, body,
                                           ActionButton::Appearance::Outline);
    QObject::connect(restoreButton, &ActionButton::clicked, [table, status] {
        restoreDefaults();
        // 表里的编辑框也要跟着回默认，不然显示的还是旧键。
        for (int row = 0; row < table->rowCount(); ++row) {
            if (auto *edit = qobject_cast<QKeySequenceEdit *>(
                    table->cellWidget(row, 2))) {
                edit->blockSignals(true);
                const QString id = actions().at(row).id;
                edit->setKeySequence(sequence(id));
                edit->blockSignals(false);
            }
        }
        status->setText(QCoreApplication::translate("MatteboxShortcuts", "已恢复 Fusion 9.0.2 默认，立刻生效。"));
    });
    bottomRow->addWidget(restoreButton);
    bottomRow->addStretch();
    layout->addLayout(bottomRow);
    layout->addWidget(status);
    return body;
}

}  // namespace MatteboxShortcuts
