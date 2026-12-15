// 参数卡片 + 滑条行实现。见 mattebox_param_card.h.

#include "mattebox_param_card.h"

#include "mattebox_number_drag.h"
#include "mattebox_page_switch.h"
#include "../controls/action_button.h"
#include "../controls/app_tool_tip.h"
#include "../controls/scale_slider.h"
#include "../controls/surface.h"
#include "../theme/theme.h"
#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QSlider>

namespace PageShared {

namespace {

// 折叠动画要保住的滚动视口：卡在哪个滚动区里，就用那个滚动区
// 的内容 widget（控制台页传自己同款）。找不到滚动区就传卡自己，
// 和控制台页的用法一致。
QWidget *scrollContentFor(QWidget *card) {
    for (QWidget *w = card->parentWidget(); w; w = w->parentWidget()) {
        if (auto *area = qobject_cast<QScrollArea *>(w)) {
            return area->widget() ? area->widget() : card;
        }
    }
    return card;
}

// 滑条置灰时数值标签同步置灰+tooltip 去拖拽说明。
class EnabledSyncFilter final : public QObject {
public:
    EnabledSyncFilter(QWidget *slider, QLabel *label, QString tooltip,
                      QObject *parent)
        : QObject(parent), m_slider(slider), m_label(label),
          m_tooltip(std::move(tooltip)) {}
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_slider
            && event->type() == QEvent::EnabledChange) {
            const bool enabled = m_slider->isEnabled();
            m_label->setEnabled(enabled);
            m_label->setToolTip(enabled ? m_tooltip + numberDragHint()
                                        : m_tooltip);
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QWidget *m_slider;
    QLabel *m_label;
    QString m_tooltip;
};

}  // namespace




// ------------------------------------------------------------------ 界面重设计
// （CC 2026-12-10 晚上批准）：画面最大、参数进卡片、A/B 擦除是默认查看方式。
// 实现放在第二个 namespace PageShared 块里，和上面第一个块是同一个命名空间。

Surface *makeParamCard(const QString &title, QWidget *parent,
                       QVBoxLayout **contentOut) {
    // 一张卡 = 一个模板 Surface（Kind::Settings，组件库里的 Default card，
    // 圆角 + 描边 + 模板内边距，控制台页就是拿它当卡片用的）。
    // 模板里没有带标题/折叠的现成参数卡片控件：UpdateCard 是更新专用
    // （绑 UpdateController），ProxySettingsCard 是代理设置专用，
    // 都不能直接当参数卡使；Surface 是模板的卡片底子，标题和折叠
    // 按控制台页的做法自己拼——标题行是模板 ActionButton，折叠走
    // 模板 Surface::setSectionExpanded。以前的 QGroupBox 版已经换掉。
    // 标题行是一整个 ActionButton（小箭头 + 标题字），点哪都收起/展开
    // 卡身：展开是向下箭头（chevron），收起是向右箭头（chevron-right），
    // 和文件收藏夹的折叠箭头是同一套模板图标。
    // 以前标题前那个 ✓ 是 QGroupBox 的 checkable，看着像启用/禁用开关，
    // 容易误会成“关掉这张卡的功能”，已经拿掉了。
    // 折叠只是隐藏卡身，不改参数值，不禁用功能。
    auto *card = new Surface(Surface::Kind::Settings, parent);
    // 模板卡片默认内边距 16/14，太松：收紧到 12/12、行距 4，
    // 和原来 QGroupBox 版的密度一致。
    card->setContentInset(12);
    card->setContentSpacing(4);
    auto *body = new QWidget(card);
    auto *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(8);
    auto *toggleAction = new QAction(title, card);
    toggleAction->setToolTip(
        QStringLiteral("点一下收起这张卡，再点展开。只藏参数，不改值。"));
    auto *toggle = new ActionButton(toggleAction, QStringLiteral("chevron"), 0,
                                    card, ActionButton::Appearance::Plain,
                                    ActionButton::Density::Compact);
    toggle->setLeadingAligned(true);
    // 卡片标题用标题档 + DemiBold：层级交给字重，不再靠比正文更大的字号。
    toggle->setLabelFont(Theme::headingFontPixels(), QFont::DemiBold);
    auto *headerRow = new QHBoxLayout();
    headerRow->setContentsMargins(0, 0, 0, 0);
    headerRow->addWidget(toggle);
    headerRow->addStretch();
    card->contentLayout()->addLayout(headerRow);
    card->contentLayout()->addWidget(body);
    QObject::connect(toggle, &ActionButton::clicked, card, [card, toggle, body, toggleAction] {
        const bool expanded = body->isVisible();
        // 模板的折叠动画（180ms，控制台页同款）：收起只剩标题行。
        card->setSectionExpanded(body, scrollContentFor(card), !expanded);
        toggle->setGlyph(expanded ? QStringLiteral("chevron-right")
                                  : QStringLiteral("chevron"));
        toggleAction->setToolTip(
            expanded ? QStringLiteral("点一下展开这张卡。只藏参数，不改值。")
                     : QStringLiteral("点一下收起这张卡，再点展开。只藏参数，不改值。"));
    });
    if (contentOut) {
        *contentOut = bodyLayout;
    }
    return card;
}

void styleHintLabel(QLabel *label) {
    if (!label) {
        return;
    }
    label->setWordWrap(true);
    label->setFont(Theme::font(Theme::auxiliaryFontPixels()));
    label->setProperty("themeTextRole", QStringLiteral("secondary"));
}

// 参数名、数值、开关标签：统一正文档。
// 以前这几个 QLabel 没设字号，吃的是应用的默认字号（18px），
// 结果同一张卡里参数名 20px、卡片标题 14px，子项比标题还大。
void styleBodyLabel(QLabel *label) {
    if (!label) {
        return;
    }
    label->setFont(Theme::font(Theme::bodyFontPixels()));
}

QLabel *makeHintLabel(const QString &text, QWidget *parent) {
    auto *label = new QLabel(parent);
    styleHintLabel(label);
    // 行距拉到 160%：富文本段落样式（不是 QSS），悬浮提示不受影响。
    label->setTextFormat(Qt::RichText);
    label->setText(QStringLiteral("<p style=\"line-height: 160%; margin: 0;\">") +
                   text.toHtmlEscaped().replace(QLatin1Char('\n'),
                                                QStringLiteral("<br>")) +
                   QStringLiteral("</p>"));
    return label;
}


// 滑杆参数行（第 3 轮重排，参考图样式）：一行两段式——
// 上行：中文标签左、当前值右对齐；中间：细滑条通栏。
// 第 5 轮：去掉下行的最小/最大值小字（CC 2026-12-10 22:08），
// 面板更紧凑；范围仍在 tooltip 里说明，滑条本身可拖到两端。
// 返回 QLayout*（不再是 QHBoxLayout*）：外层是 QVBoxLayout，
// 调用方只管 addLayout，不用管里面是横是竖。
QLayout *makeSliderRow(const QString &label, int min, int max, int step,
                       int value, const QString &unit, const QString &tooltip,
                       ScaleSlider **out, QLabel **valueOut,
                       const std::function<QString(int)> &format,
                       int dragBaseStep,
                       const std::function<bool(const QString &, int *)>
                           &parseValue,
                       const std::function<void(const QString &)>
                           &invalidInput) {
    // 第 4 轮：滑条是模板 ScaleSlider（Purpose::Palette：细滑条，
    // 不画 UiScale 那种 24 格刻度 + 底部数字，高度也只有 32dp），
    // 不是原生 QSlider + 手写 QSS。Palette 有个小毛病：它按调色板
    // 约定把原始值/10 当百分比弹气泡（原始值 156337 时气泡写
    // “15633.7%”，审计实测），这里在 valueChanged 后面再接连接
    // 把参数 tooltip 盖回去、拖动气泡盖成格式化后的真实值
    // （模板自己的连接先注册，先触发，后盖的赢）。
    auto *column = new QVBoxLayout();
    column->setContentsMargins(0, 4, 0, 4);
    column->setSpacing(2);
    auto *topRow = new QHBoxLayout();
    topRow->setContentsMargins(0, 0, 0, 0);
    auto *text = new QLabel(label);
    text->setToolTip(tooltip);
    text->setWordWrap(true); // 窄面板长标签换行，不撑宽卡片
    text->setMinimumWidth(0);
    styleBodyLabel(text);
    topRow->addWidget(text, 1);
    topRow->addStretch();
    auto *valueLabel = new QLabel();
    valueLabel->setToolTip(tooltip);
    valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    styleBodyLabel(valueLabel);
    auto refresh = [valueLabel, unit, format](int v) {
        valueLabel->setText(format ? format(v)
                                   : QStringLiteral("%1%2").arg(v).arg(unit));
    };
    refresh(value);
    topRow->addWidget(valueLabel);
    column->addLayout(topRow);
    auto *slider = new ScaleSlider(nullptr, ScaleSlider::Purpose::Palette);
    slider->setRange(min, max);
    slider->setSingleStep(step);
    slider->setValue(value);
    slider->setToolTip(tooltip);
    QObject::connect(slider, &QSlider::valueChanged, valueLabel, refresh);
    QObject::connect(slider, &QSlider::valueChanged, slider,
                     [slider, tooltip, unit, format](int v) {
                         // 滑条本身不能拖数字，tooltip 不带拖拽说明
                         // （拖的是上面数值标签，它的提示里有）。
                         slider->setToolTip(tooltip);
                         if (slider->isSliderDown()) {
                             AppToolTip::show(
                                 slider,
                                 format ? format(v)
                                        : QStringLiteral("%1%2")
                                              .arg(v)
                                              .arg(unit));
                         }
                     });
    column->addWidget(slider);
    // 数值标签 Blender 式拖拽（CC 2026-12-12）：按住数字左右
    // 拖调整，Shift 精细、Ctrl 吸附、Esc 取消，单击打字。
    // 走滑条 setValue，valueChanged 照常发，参数标脏/下游脏
    // 和拖滑条完全一致；滑条置灰（没接通的参数）时不许拖。
    NumberDragSpec drag;
    drag.value = [slider] { return slider->value(); };
    drag.setValue = [slider](int v) { slider->setValue(v); };
    drag.minimum = min;
    drag.maximum = max;
    drag.baseStep = dragBaseStep > 0 ? dragBaseStep : qMax(1, step);
    drag.enabled = [slider] { return slider->isEnabled(); };
    drag.clickToEdit = true;
    drag.editText = [format](int v) {
        return format ? format(v) : QString::number(v);
    };
    drag.parseText = parseValue;
    drag.invalidInput = invalidInput;
    installNumberDrag(valueLabel, drag);
    slider->setToolTip(tooltip);
    // 置灰同步：滑条置灰（没接通/运行锁定）时数值标签一起
    // 置灰，tooltip 去掉拖拽说明，免得看着能拖其实不能。
    valueLabel->setEnabled(slider->isEnabled());
    if (!slider->isEnabled())
        valueLabel->setToolTip(tooltip);
    slider->installEventFilter(
        new EnabledSyncFilter(slider, valueLabel, tooltip, slider));
    if (out) {
        *out = slider;
    }
    if (valueOut) {
        *valueOut = valueLabel;
    }
    return column;
}
void makeFullWidthRow(QVBoxLayout *card, const QString &label,
                      QWidget *control, const QString &tooltip) {
    auto *text = new QLabel(label);
    text->setToolTip(tooltip);
    text->setWordWrap(true); // 窄面板长标签换行，不撑宽卡片
    text->setMinimumWidth(0);
    styleBodyLabel(text);
    control->setToolTip(tooltip);
    // 下拉/输入框最小宽按最长条目算会撑宽窄面板（240dp 实测
    // 内容 336px 右侧被裁）：横向 Ignored，窄了截自己的字。
    control->setSizePolicy(QSizePolicy::Ignored,
                           control->sizePolicy().verticalPolicy());
    control->setMinimumWidth(0);
    card->addWidget(text);
    card->addWidget(control);
}

QHBoxLayout *switchRow(const QString &label, Switch *sw,
                       const QString &tooltip) {
    auto *row = new QHBoxLayout();
    row->setContentsMargins(0, 6, 0, 6);  // 开关行上下留空，别贴着
    row->setSpacing(8);
    auto *text = new QLabel(label);
    text->setToolTip(tooltip);
    // “后乘 (Post-Multiply)”这类长标签在窄面板换行，
    // 开关不被挤出面板右缘（240dp 实测被裁）。
    text->setWordWrap(true);
    text->setMinimumWidth(0);
    styleBodyLabel(text);
    sw->setToolTip(tooltip);
    row->addWidget(text, 1);
    row->addWidget(sw);
    return row;
}

}  // namespace PageShared
