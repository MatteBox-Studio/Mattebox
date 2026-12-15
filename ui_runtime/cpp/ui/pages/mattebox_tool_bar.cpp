// 竖工具栏实现。见 mattebox_tool_bar.h。
//
// 样式说明：胶囊条宽 60dp（CC 2026-12-11 14:05：72dp 有点大，收小一档；
// 原来 v6 是 48dp 窄条，72dp 是按参考图放大的，现在 60dp 取中间），
// 按钮 48dp 圆形、图标约 27dp、间距 10dp、上下留白 8dp。48dp 的按钮
// 手指/鼠标都点得中，图标和按钮之间留白协调。选中态 = 模板 Primary
// 外观（蓝色），未选中 = Plain；禁用置灰是 ActionButton 自带的。
// 胶囊底在 paintEvent 里走 PixelPaint::roundedSurface 画（和查看器
// 里 A/B 角标同一个画法），没有手写 QSS。

#include "mattebox_tool_bar.h"

#include "../controls/action_button.h"
#include "../theme/pixel_paint.h"
#include "../theme/theme.h"
#include <QGridLayout>
#include <QPainter>
#include <QPaintEvent>

namespace {
constexpr int kBarWidthDp = 60;
constexpr int kButtonSizeDp = 48;
constexpr int kSpacingDp = 10;
constexpr int kPaddingDp = 8;
}  // namespace

MatteBoxToolBar::MatteBoxToolBar(QWidget *parent) : QWidget(parent) {
    setFixedWidth(Theme::dp(kBarWidthDp));
    // 不设 WA_TranslucentBackground（模板门禁只允许 PopupSurface 用它）：
    // 本组件不设 autoFillBackground，paintEvent 只画胶囊本身，
    // 四个角外不画，画布就从角外透出来。
    m_layout = new QGridLayout(this);
    m_layout->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    m_group = new QActionGroup(this);
    m_group->setExclusive(true);
}

void MatteBoxToolBar::fitToHeight(int maxHeight) {
    if (m_maxHeight == maxHeight) {
        return;
    }
    m_maxHeight = maxHeight;
    relayout();
}

// 列数/按钮大小：先单列 48dp；高度不够改两列；两列还不够逐档
// 缩小按钮（最低 28dp，图标跟着缩）并收紧间距，直到全部放得下。
// 宽高定死：sizeHint 在新按钮还没 polish 时会算出塌掉的高度，
// 查看器按它 resize 就把胶囊压成一条（节点界面按选中节点频繁
// 换工具时实测）。定死后 sizeHint 就是对的。
void MatteBoxToolBar::relayout() {
    const int count = int(m_buttons.size());
    if (count == 0) {
        return;
    }
    int columns = 1;
    int buttonDp = kButtonSizeDp;
    int spacingDp = kSpacingDp;
    auto heightFor = [&](int cols, int btn, int spacing) {
        const int rows = (count + cols - 1) / cols;
        return Theme::dp(kPaddingDp * 2 + rows * btn
                         + qMax(0, rows - 1) * spacing);
    };
    if (m_maxHeight > 0
        && heightFor(1, buttonDp, spacingDp) > m_maxHeight) {
        // 先单列逐档缩小（48→28、间距收紧）：单列只占 60dp 宽，
        // 不压画面；实在放不下才折两列。以前一不够高就两列
        // 48dp，118dp 宽把小窗画面盖掉一大块。
        while (buttonDp > 28
               && heightFor(1, buttonDp, spacingDp) > m_maxHeight) {
            buttonDp -= 4;
            spacingDp = buttonDp <= 36 ? 4 : 6;
        }
        if (heightFor(1, buttonDp, spacingDp) > m_maxHeight) {
            columns = 2;
            // 两列按钮封顶 36dp、间距 4、内边距 6：总宽约 88dp，
            // 精修 10 工具两列不再过宽压画面。
            buttonDp = qMin(buttonDp, 36);
            spacingDp = 4;
            while (buttonDp > 28
                   && heightFor(columns, buttonDp, spacingDp) > m_maxHeight) {
                buttonDp -= 4;
            }
        }
        // 两列最小按钮还放不下（工具很多/画布极矮）：继续加列，
        // 保证全部工具可见，不被画布底边裁掉。
        while (columns < 4
               && heightFor(columns, buttonDp, spacingDp) > m_maxHeight) {
            ++columns;
        }
    }
    const int rows = (count + columns - 1) / columns;
    const int widthDp = columns == 1
        ? kBarWidthDp
        : columns * buttonDp + (columns - 1) * spacingDp + 12;
    setFixedSize(Theme::dp(widthDp), heightFor(columns, buttonDp, spacingDp));
    m_layout->setContentsMargins(0, Theme::dp(kPaddingDp), 0,
                                  Theme::dp(kPaddingDp));
    m_layout->setHorizontalSpacing(Theme::dp(spacingDp));
    m_layout->setVerticalSpacing(Theme::dp(spacingDp));
    for (int i = 0; i < count; ++i) {
        ActionButton *button = m_buttons.at(i);
        m_layout->removeWidget(button);
        button->setDesignHeight(buttonDp);
        button->setFixedSize(Theme::dp(buttonDp), Theme::dp(buttonDp));
        // 图标随按钮等比：48dp 时 140（约 28dp），缩小时同比例。
        button->setGlyphScale(qMax(70, 140 * buttonDp / kButtonSizeDp));
        // 两列时按列排（先填满左列再右列），顺序和单列一致，
        // 眼睛从上往下扫左列再扫右列，不用左右跳。
        const int column = columns == 1 ? 0 : i / rows;
        const int row = columns == 1 ? i : i % rows;
        m_layout->addWidget(button, row, column, Qt::AlignCenter);
    }
    update();
}

void MatteBoxToolBar::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // 胶囊底：主题 surface 色加透明度 + 主题 surface 描边，圆角取
    // 条宽一半（上下都是半圆）。和参考图一致：浮在画面上、有底色
    // 圆角，不占布局宽度。颜色走 Theme 角色，不写死数值。
    QColor fill = Theme::surface;
    fill.setAlpha(215);
    PixelPaint::roundedSurface(
        painter, QRectF(rect()),
        qMin(width() / 2.0, double(Theme::dp(kBarWidthDp / 2))), fill,
        Theme::surfaceOutlineColor());
}

void MatteBoxToolBar::setTools(const QList<MatteBoxToolItem> &tools) {
    // 先清掉旧按钮（QActionGroup 里的旧 QAction 一起清）。
    // 必须先 hide 再 deleteLater：deleteLater 要等事件循环处理
    // DeferredDelete 才真删，同一回合内连续换工具又立刻绘制时
    // （截图 harness 的 processEvents+repaint+grab、批量选中），
    // 没隐藏的旧按钮还停在旧槽位，未选中新按钮是透明底，旧图标
    // 透出来和新图标叠成一团（CC 2026-12-12 红圈“乱套了”）。
    for (auto *button : m_buttons) {
        m_layout->removeWidget(button);
        button->hide();
        button->deleteLater();
    }
    m_buttons.clear();
    for (auto *action : m_actions) {
        m_group->removeAction(action);
        action->deleteLater();
    }
    m_actions.clear();
    // 记住上次选中的工具：切节点重建工具栏时，同一工具还在
    // 就保持选中（画笔切到另一个精修节点还是画笔），不要
    // 每次都跳回第一项。
    const QString previousId = m_currentId;
    m_currentId.clear();

    setVisible(!tools.isEmpty());
    if (tools.isEmpty()) {
        return;
    }
    // 宽高在 relayout 里按按钮数/可用高度定死（见 relayout 注释）。
    QStringList seenIds;
    for (const auto &item : tools) {
        if (seenIds.contains(item.id)) {
            continue; // 重复 id 只留第一个，选中态不会两个一起亮
        }
        seenIds.append(item.id);
        auto *action = new QAction(this);
        action->setCheckable(item.checkable);
        action->setEnabled(item.enabled);
        action->setData(item.id);
        QString tip = item.label;
        if (!item.tooltip.isEmpty()) {
            tip += QStringLiteral("\n") + item.tooltip;
        }
        if (!item.shortcutText.isEmpty()) {
            tip += QStringLiteral("（") + item.shortcutText +
                   QStringLiteral("）");
        }
        action->setToolTip(tip);
        // 模板 ActionButton：图标模式、图标名直接取模板 Icons。
        auto *button = new ActionButton(action, item.iconName,
                                        Theme::dp(kButtonSizeDp), this,
                                        ActionButton::Appearance::Plain,
                                        ActionButton::Density::Compact);
        button->setObjectName("viewer-tool-" + item.id);
        button->setIconOnly(true);
        // 圆形按钮（CC 2026-12-11：方形按钮的四个角会伸出胶囊的圆角边、
        // 看着像被切掉一块；圆形贴着胶囊圆角就不会被切）。
        // 几何上能放下：胶囊宽 60dp、顶端是半径 30dp 的半圆，48dp 圆
        // 按钮圆心离半圆圆心只有 2dp（8dp 上留白 + 24dp 半径 - 30dp），
        // 2 + 24 < 30，整圆都在胶囊里面；底部同理。
        // 注意：模板 ActionButton 的圆形模式只认颜色样本当底色
        // （不设样本就是透明），选中态的蓝色圆底靠 syncSelection 里
        // 的 setColorSwatch 给；只调 setCircular 不给样本，选中态
        // 的蓝底会丢（已实测踩过一次）。
        button->setCircular(true);
        // 图标模式的按钮 sizeHint 是 (高, 高)，宽参数不起作用：
        // 必须再定高 48dp，按钮才是 48dp 见方的（参考图里那种方块），
        // 不然按钮只有 28dp 高、图标会溢出。
        button->setDesignHeight(kButtonSizeDp);
        button->setGlyphScale(140);  // 图标约 28dp：48dp 按钮里的字形放大
        button->setToolTip(tip);
        m_buttons.append(button);
        m_actions.append(action);
        if (item.checkable) {
            m_group->addAction(action);
        }
        connect(button, &ActionButton::clicked, this, [this, item] {
            if (item.checkable && m_currentId != item.id) {
                m_currentId = item.id;
                syncSelection();
                emit currentToolChanged(item.id);
            }
            emit toolActivated(item.id);
        });
    }
    relayout();
    // 上次的工具还在且可用就恢复它；不在才默认选中第一项
    // 可切换工具（参考图：画笔默认蓝色高亮）。
    bool restored = false;
    if (!previousId.isEmpty()) {
        for (const auto &item : tools) {
            if (item.id == previousId && item.checkable && item.enabled) {
                setCurrentTool(item.id);
                restored = true;
                break;
            }
        }
    }
    if (!restored) {
        for (const auto &item : tools) {
            if (item.checkable && item.enabled) {
                setCurrentTool(item.id);
                break;
            }
        }
    }
}

void MatteBoxToolBar::setCurrentTool(const QString &id) {
    if (m_currentId == id) {
        return;
    }
    // 空串 = 全部不选；不存在的 id 不动。
    if (!id.isEmpty()) {
        bool found = false;
        for (auto *action : m_actions) {
            if (action->data().toString() == id && action->isCheckable() &&
                action->isEnabled()) {
                found = true;
                break;
            }
        }
        if (!found) {
            return;
        }
    }
    m_currentId = id;
    syncSelection();
    emit currentToolChanged(id);
}

void MatteBoxToolBar::setToolEnabled(const QString &id, bool enabled) {
    for (auto *action : m_actions) {
        if (action->data().toString() == id) {
            action->setEnabled(enabled);
            if (!enabled && m_currentId == id) {
                setCurrentTool(QString());
            }
            return;
        }
    }
}

void MatteBoxToolBar::syncSelection() {
    for (int i = 0; i < m_actions.size(); ++i) {
        auto *action = m_actions[i];
        action->setChecked(action->data().toString() == m_currentId);
        // 选中态 = 模板 Primary（蓝色高亮），未选中 = Plain。
        // 圆形模式的底色只认颜色样本：选中给模板 accent 蓝圆底，
        // 未选中清掉样本（透明底，只剩图标）；悬停时模板自己描边。
        m_buttons[i]->setAppearance(
            action->isChecked() ? ActionButton::Appearance::Primary
                                : ActionButton::Appearance::Plain);
        m_buttons[i]->setColorSwatch(action->isChecked() ? Theme::accent
                                                         : QColor());
    }
}
