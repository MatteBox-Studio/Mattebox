// 时间轴实现（刻度尺 + 时间轴条）。见 mattebox_timeline_bar.h。

#include "mattebox_timeline_bar.h"

#include "../controls/action_button.h"
#include "../controls/number_input.h"
#include "mattebox_number_drag.h"
#include "../theme/pixel_paint.h"
#include "../theme/icons.h"
#include "../theme/mattebox_colors.h"
#include "../theme/theme.h"
#include "../windows/mattebox_shortcuts.h"
#include <QAbstractSpinBox>
#include <QApplication>
#include <QEvent>
#include <QFontMetrics>
#include <QLineEdit>
#include <QShortcut>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QSignalBlocker>
#include "../controls/task_schedule.h"
#include <QVBoxLayout>

namespace PageShared {

// ---- TimelineBar：Fusion 风格时间轴（第 3 轮重做）。
// 上行：刻度尺（帧号 + 播放头 + 入/出范围，点一下定位，拖入/出点改范围）；
// 下行左：入点 / 出点数字框 + 帧号 / 帧率 / 时间码；
// 下行右：运输按钮（只有一套：跳到范围开头 / 上一帧 / 播放 / 下一帧 /
// 跳到范围结尾 / 循环），再往右是绿色主按钮（开始抠像 / 暂停 / 继续 /
// 取消）。缩略图条已删（CC：缩略图没用，这是抠像不是剪辑）。
// 刻度尺是 .cpp 里的局部类，不走 moc：不用信号，用回调，
// TimelineBar 在构造时把回调接上。
class TimelineRuler final : public QWidget {
public:
    explicit TimelineRuler(QWidget *parent = nullptr) : QWidget(parent) {
        // 标尺高度按帧号字体行高算：数字行 + 下方刻度/色带，
        // 不写死 30 把 12px 字体的行高裁掉底（2026-12-19）。
        const QFontMetrics metrics(Theme::font(Theme::auxiliaryFontPixels()));
        setMinimumHeight(metrics.height() + 18);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMouseTracking(true);
    }
    void setValues(int total, int frame, int inFrame, int outFrame) {
        m_total = qMax(0, total);
        m_frame = frame;
        m_in = inFrame;
        m_out = outFrame;
        update();
    }
    std::function<void(int)> onSeek;
    QList<int> tracked, marks, lost;
    QList<QPair<int, int>> segments;  // 传播段 lo..hi（本地帧）
    int reference = -1;
    int origin = 0;
    QSet<int> pending;
    std::function<void(int, int)> onRange;
    bool locked = false; // 运行中标尺锁定（播放按钮不在标尺上）

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        // 标尺底色跟主题走：深色保持现在的 (26,26,30)，浅色用模板 surface 色。
        painter.fillRect(rect(), Theme::surface);
        const int w = width();
        const int h = height();
        auto frameToX = [this, w](int frame) {
            return qRound(frame * (w - 1.0) / (span() - 1));
        };
        // 标尺长度独立于实际可播放帧数和入出点。
        if (m_total > 0)
            painter.fillRect(QRect(frameToX(origin), 0, frameToX(m_total - 1) - frameToX(origin) + 1, h),
                             Theme::timelineRange());
        // 刻度：帧号每隔一段标一个，间距按宽度自适应（约 70 像素一个号）。
        int step = 1;
        for (const int cand : {1, 5, 10, 25, 50, 100, 250, 500, 1000,
                               2500, 5000, 10000, 25000, 50000, 100000, 250000, 500000,
                               1000000, 2500000, 5000000, 10000000, 25000000}) {
            if (span() / cand * 70LL <= w || cand == 25000000) {
                step = cand;
                break;
            }
        }
        // 浅色主题刻度/帧号用正文色不用次要色：次要灰在白底+
        // 浅蓝范围上近乎不可见（审计实测），对比度要跟主题走。
        const QColor tickColor = Theme::dark ? Theme::secondaryTextColor()
                                             : Theme::text;
        painter.setPen(tickColor);
        painter.setFont(Theme::font(Theme::auxiliaryFontPixels()));
        for (int f = 0; f < span(); f += step) {
            const int x = frameToX(f);
            // 标尺刻度、入/出点线、播放头都走 PixelPaint::line：
            // 页面不准自己写 QPen/drawLine。
            PixelPaint::line(painter, QPointF(x, h - 8), QPointF(x, h),
                             tickColor, 1);
            painter.drawText(QRect(x + 3, 1, 60,
                                   painter.fontMetrics().height()),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             QString::number(f));
        }
        if (m_total > 0) {
            for (int bound : {m_in, m_out}) {
                const int x = frameToX(bound);
                PixelPaint::line(painter, QPointF(x, h - 9), QPointF(x, h),
                                 Theme::timelineBound(), 3);
            }
        }
        // 传播段色带：相邻段深浅交替，段界一眼可分；锚点旗标
        // 压在色带左端（基准绿/修正黄），跟丢帧整格标红同层。
        for (int i = 0; i < segments.size(); ++i) {
            const int lo = segments.at(i).first;
            const int hi = segments.at(i).second;
            const int x0 = frameToX(lo + origin);
            const int x1 = frameToX(hi + origin + 1);
            QColor band = Theme::playhead();
            band.setAlpha(i % 2 == 0 ? 150 : 80);
            painter.fillRect(QRect(x0, h - 13, qMax(2, x1 - x0), 7), band);
            PixelPaint::line(painter, QPointF(x0, h - 13),
                             QPointF(x0, h - 6), Theme::timelineBound(), 1);
        }
        for (int f : tracked) {
            const int x = frameToX(f + origin);
            painter.fillRect(QRect(x, h - 5, qMax(1, frameToX(f+origin+1)-x), 3),
                pending.contains(f) ? Theme::trackingPending() : Theme::playhead());
        }
        for (int f : lost) {
            const int x = frameToX(f + origin);
            painter.fillRect(QRect(x, h - 13,
                                   qMax(4, frameToX(f + origin + 1) - x), 7),
                             Theme::backgroundPoint());
        }
        for (int f : marks) {
            const int x = frameToX(f + origin);
            const QColor flag = f == reference
                ? Theme::foregroundPoint() : Theme::trackingCorrection();
            // 旗杆 + 旗面：和段色带同层，锚点位置不靠猜。
            PixelPaint::line(painter, QPointF(x, h - 22),
                             QPointF(x, h - 6), flag, 2);
            painter.fillRect(QRect(x, h - 22, 8, 6), flag);
        }
        // 播放头：蓝色竖线 + 顶部帧号。
        const int px = frameToX(m_frame);
        PixelPaint::line(painter, QPointF(px, 0), QPointF(px, h),
                             Theme::playhead(), 2);
        // 播放头帧号：深色底白字，浅色底深色字（白字在浅底上看不见）。
        const QString number = QString::number(m_frame);
        const int labelWidth = painter.fontMetrics().horizontalAdvance(number) + 8;
        const QRect label(qBound(0, px - labelWidth / 2, qMax(0, w - labelWidth)), 1, labelWidth,
                          painter.fontMetrics().height() + 2);
        painter.fillRect(label, Theme::timelineBound());
        painter.setPen(Qt::white);
        painter.drawText(label, Qt::AlignCenter, number);
        // 底边分隔线：浅色下把标尺和下面一行分开，不然白底连成一片。
        PixelPaint::line(painter, QPointF(0, h - 1), QPointF(w, h - 1),
                         Theme::divider, 1);
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton) {
            return;
        }
        const int w = width();
        auto xToFrame = [this, w](int x) {
            return qBound(0, qRound(x * (span() - 1.0) / qMax(1, w - 1)),
                          span() - 1);
        };
        auto frameToX = [this, w](int frame) {
            return qRound(frame * (w - 1.0) / (span() - 1));
        };
        const int x = event->pos().x();
        // 补点标记可能与出入点重合。单击精确跳到标记，拖动仍调范围。
        m_pressedMark = -1;
        if (event->pos().y() >= height() - 10 && event->pos().y() < height() - 2) {
            int nearest = 4;
            for (const int mark : marks) {
                const int distance = qAbs(frameToX(origin + mark) - x);
                if (distance < nearest) {
                    nearest = distance;
                    m_pressedMark = origin + mark;
                }
            }
        }
        const bool handle = !locked && m_total > 1 && event->pos().y() >= height() - 9;
        if (handle && m_in == m_out && qAbs(x - frameToX(m_in)) <= 6) {
            m_drag = 4;  // 入=出重叠：往哪边拖就动哪边的手柄
        } else if (handle && qAbs(x - frameToX(m_in)) <= 6) {
            m_drag = 1;  // 拖入点
        } else if (handle && qAbs(x - frameToX(m_out)) <= 6) {
            m_drag = 2;  // 拖出点
        } else {
            m_drag = 3;  // 点播：定位播放头，按住拖继续定位
            if (onSeek && m_pressedMark < 0) {
                onSeek(xToFrame(x));
            }
        }
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (locked && m_drag != 3) m_drag = 0;
        if (m_drag == 0) {
            return;
        }
        m_pressedMark = -1;
        const int w = width();
        const int frame = qBound(
            m_drag == 3 ? 0 : origin, qRound(event->pos().x() * (span() - 1.0) / qMax(1, w - 1)),
            (m_drag == 3 ? span() : m_total) - 1);
        if (m_drag == 4) {
            // 单帧范围展开：拖右动出点、拖左动入点，不然入点
            // 被出点钳住、范围永远扩不开。
            if (frame > m_out) {
                m_drag = 2;
                m_out = frame;
            } else if (frame < m_in) {
                m_drag = 1;
                m_in = frame;
            } else {
                return;
            }
            if (onRange) {
                onRange(m_in, m_out);
            }
        } else if (m_drag == 1) {
            m_in = qMin(frame, m_out);
            if (onRange) {
                onRange(m_in, m_out);
            }
        } else if (m_drag == 2) {
            m_out = qMax(frame, m_in);
            if (onRange) {
                onRange(m_in, m_out);
            }
        } else if (m_drag == 3) {
            if (onSeek) {
                onSeek(frame);
            }
        }
        update();
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            m_drag = 0;
            if (m_pressedMark >= 0 && onSeek) onSeek(m_pressedMark);
            m_pressedMark = -1;
        }
    }

private:
    // 标尺按素材帧数自适应：51 帧就标到 50，不再拉到 950
    // 把锚点/段范围挤在最左一小截。没素材时才用 1000 占位。
    int span() const { return m_total > 0 ? qMax(2, m_total) : 1000; }
    int m_total = 0;
    int m_frame = 0;
    int m_in = 0;
    int m_out = 0;
    int m_drag = 0;  // 0 没拖，1 入点，2 出点，3 点播，4 入=出待定
    int m_pressedMark = -1;
};

TimelineBar::TimelineBar(QWidget *parent) : QWidget(parent) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    // 上行：刻度尺。
    auto *ruler = new TimelineRuler(this);
    ruler->setObjectName(QStringLiteral("timelineRuler"));
    m_ruler = ruler;
    ruler->onSeek = [this](int frame) { onRulerSeek(frame); };
    ruler->onRange = [this](int inFrame, int outFrame) {
        onRulerRangeChanged(inFrame, outFrame);
    };
    layout->addWidget(ruler);
    // 下行：左只有入点 / 出点（第 4 轮：帧号 / 帧率 / 时间码 / 蓝色帧号
    // pill 全删了，CC 说“都不要了”），右 = 运输 + 主按钮。
    // 入/出点是模板 NumberInput（没有上下小箭头，键盘上下键 / 打字改值）。
    auto *row = new QHBoxLayout();
    row->setSpacing(Theme::dp(5));
    m_inLabel = new QLabel(tr("入点"), this);
    m_inLabel->setFont(Theme::font(Theme::bodyFontPixels()));
    row->addWidget(m_inLabel, 0, Qt::AlignVCenter);
    m_inSpin = new NumberInput(this);
    // 打字时别实时提交：入点=10 时出点打 20，中间值 2 会被钳回 10 并
    // 重写文本，后面的数字全被吃掉。关掉 keyboardTracking 后打字在
    // 回车/失焦才提交，上下箭头步进仍然即时。
    m_inSpin->setKeyboardTracking(false);
    m_inSpin->setRange(0, 0);
    // 第 4 轮：给入点/出点定个最小宽。NumberInput 里的 TextInput
    // 文字有左右内边距，框太窄时 3 位帧号（比如 299）会被截成
    // “2…”，0 帧时甚至只剩半个“0”。72dp 放 4 位数也够。
    // 用 Theme::dp 而不是写死像素：Windows 上 125%/150% 缩放时
    // 跟着模板的界面缩放走，框不会被系统缩放压扁。
    m_inSpin->setMinimumWidth(Theme::dp(72));
    m_inSpin->setToolTip(tr("渲染范围起点（入点）：播放、粗选跟踪、抠像、"
                            "调色/合成、导出都只算入点到出点这一段。"
                            "点一下全选，直接打数字，回车/点别处才生效。"));
    m_inSpin->installEventFilter(this);
    if (m_inSpin->focusProxy())
        m_inSpin->focusProxy()->installEventFilter(this);
    // 入/出点 Blender 式拖拽：按住数字左右拖改帧号，
    // Shift 慢调、Ctrl 吸附到 10 帧、Esc 取消；单击照常
    // 打字。范围随总帧数变，拖动时现取 spin 的范围。
    {
        NumberDragSpec drag;
        drag.value = [this] { return m_inSpin->value(); };
        drag.setValue = [this](int v) { m_inSpin->setValue(v); };
        // 入点拖拽上限是出点（互相钳制，不顶走出点）。
        drag.bounds = [this] {
            return qMakePair(0, effectiveOutFrame());
        };
        drag.baseStep = 1;
        installNumberDrag(m_inSpin, drag);
    }
    connect(m_inSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int value) {
                if (value != effectiveInFrame()) {
                    const int before = m_frame;
                    setInFrame(value);
                    // 打字超过出点被钳住：框里立刻显示钳后的值，
                    // 不留一个和实际范围对不上的数字。
                    { const QSignalBlocker block(m_inSpin);
                      m_inSpin->setValue(effectiveInFrame()); }
                    if (m_frame != before) {
                        emit frameChanged(m_frame);
                    }
                    emit rangeChanged(m_in, m_out);
                }
            });
    row->addWidget(m_inSpin, 0, Qt::AlignVCenter);
    m_outLabel = new QLabel(tr("出点"), this);
    m_outLabel->setFont(Theme::font(Theme::bodyFontPixels()));
    row->addWidget(m_outLabel, 0, Qt::AlignVCenter);
    m_outSpin = new NumberInput(this);
    m_outSpin->setKeyboardTracking(false);  // 同入点：打字别被钳制吃数字
    m_outSpin->setRange(0, 0);
    m_outSpin->setMinimumWidth(Theme::dp(72));  // 同入点：第 4 轮防 299 被截断。
    m_outSpin->setToolTip(tr("渲染范围终点（出点）：播放、粗选跟踪、抠像、"
                             "调色/合成、导出都到这里停。"
                             "点一下全选，直接打数字，回车/点别处才生效。"));
    m_outSpin->installEventFilter(this);
    if (m_outSpin->focusProxy())
        m_outSpin->focusProxy()->installEventFilter(this);
    {
        NumberDragSpec drag;
        drag.value = [this] { return m_outSpin->value(); };
        drag.setValue = [this](int v) { m_outSpin->setValue(v); };
        // 出点拖拽下限是入点（互相钳制，不顶走入点）。
        drag.bounds = [this] {
            return qMakePair(effectiveInFrame(),
                             qMax(effectiveInFrame(), m_total - 1));
        };
        drag.baseStep = 1;
        installNumberDrag(m_outSpin, drag);
    }
    connect(m_outSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int value) {
                if (value != effectiveOutFrame()) {
                    const int before = m_frame;
                    setOutFrame(value);
                    { const QSignalBlocker block(m_outSpin);
                      m_outSpin->setValue(effectiveOutFrame()); }
                    if (m_frame != before) {
                        emit frameChanged(m_frame);
                    }
                    emit rangeChanged(m_in, m_out);
                }
            });
    row->addWidget(m_outSpin, 0, Qt::AlignVCenter);
    // 当前帧数字读数：标尺顶上播放头帧号太小/会被刻度号盖，
    // 下行空间够，放一个“第 X / 共 Y 帧”一眼看清停在哪帧。
    m_frameLabel = new QLabel(this);
    m_frameLabel->setFont(Theme::font(Theme::bodyFontPixels()));
    m_frameLabel->setToolTip(tr("当前帧 / 总帧数"));
    row->addWidget(m_frameLabel, 0, Qt::AlignVCenter);
    row->addStretch();
    // 运输按钮（Fusion 面板样式）：跳到范围开头（|◀◀）/ 上一帧（◀◀）/
    // 倒放（◀）/ 正放（▶）/ 下一帧（▶▶）/ 跳到范围结尾（▶▶|）/ 循环。
    // 全是模板 ActionButton（QAction 驱动），图标由 Icons 统一画；
    // 播放中对应的三角变成停止方块，停止后变回三角。
    auto makeAction = [this](const QString &iconName, const QString &tooltip,
                             QAction **actionOut = nullptr) {
        auto *action = new QAction(this);
        action->setIcon(Icons::glyph(iconName));
        action->setToolTip(tooltip);
        if (actionOut) {
            *actionOut = action;
        }
        return action;
    };
    auto *transport = new QHBoxLayout();
    transport->setContentsMargins(0, 0, 0, 0);
    // 间距显式摆：普通按钮之间 2px（原来的两倍），正放/倒放之间 3px（原来的三倍），
    // 按钮背景各自固定大小，不会互相重叠。
    transport->setSpacing(0);
    const int transportGap = Theme::dp(2);
    const int playGap = Theme::dp(3);
    row->addLayout(transport);
    row->setAlignment(transport, Qt::AlignVCenter);
    m_jumpStartButton = makeTransportButton(
        makeAction(QStringLiteral("transport-jump-start"), tr("跳到范围开头（Ctrl+[ 也是）")));
    connect(m_jumpStartButton, &ActionButton::clicked, this, &TimelineBar::onJumpToStart);
    transport->addWidget(m_jumpStartButton);
    transport->addSpacing(transportGap);
    m_prevButton = makeTransportButton(
        makeAction(QStringLiteral("transport-prev"), tr("上一帧（[ 或 ←）")));
    connect(m_prevButton, &ActionButton::clicked, this, [this] { onStepFrame(-1); });
    transport->addWidget(m_prevButton);
    transport->addSpacing(transportGap);
    m_reverseButton = makeTransportButton(
        makeAction(QStringLiteral("transport-reverse"), tr("倒放（J）"), &m_reverseAction));
    connect(m_reverseButton, &ActionButton::clicked, this, [this] { playReverse(); });
    transport->addWidget(m_reverseButton);
    transport->addSpacing(playGap);
    m_forwardButton = makeTransportButton(
        makeAction(QStringLiteral("transport-forward"), tr("正放（空格 / L）"), &m_forwardAction));
    connect(m_forwardButton, &ActionButton::clicked, this, [this] { playForward(); });
    transport->addWidget(m_forwardButton);
    transport->addSpacing(transportGap);
    m_nextButton = makeTransportButton(
        makeAction(QStringLiteral("transport-next"), tr("下一帧（] 或 →）")));
    connect(m_nextButton, &ActionButton::clicked, this, [this] { onStepFrame(1); });
    transport->addWidget(m_nextButton);
    transport->addSpacing(transportGap);
    m_jumpEndButton = makeTransportButton(
        makeAction(QStringLiteral("transport-jump-end"), tr("跳到范围结尾（Ctrl+] 也是）")));
    connect(m_jumpEndButton, &ActionButton::clicked, this, &TimelineBar::onJumpToEnd);
    transport->addWidget(m_jumpEndButton);
    transport->addSpacing(transportGap);
    m_loopButton = makeTransportButton(
        makeAction(QStringLiteral("transport-loop"), tr("循环：在入/出点之间循环播放"), &m_loopAction));
    m_loopAction->setCheckable(true);
    connect(m_loopAction, &QAction::toggled, this, &TimelineBar::onLoopToggled);
    transport->addWidget(m_loopButton);
    // 最右：主按钮（第 3 轮：从查看器顶栏搬到这里，时间轴行最右）。
    // 没开始是绿色“▶ 开始抠像”；跑起来变成“❚❚ 暂停”+“✕ 取消”；
    // 暂停后“▶ 继续”+“✕ 取消”。默认全藏着——只有抠像页开它。
    // 第 4 轮：全是模板 ActionButton，颜色走模板 Appearance：
    // 开始 / 继续是 Success（绿，CC 定好的主按钮色），暂停是
    // Primary（蓝，第 3 轮的琥珀黄模板里没有），取消是 Danger（红）。
    auto primaryButton = [this, &row](const QString &text, const QString &tooltip,
                                      ActionButton::Appearance appearance,
                                      QAction **actionOut = nullptr) {
        auto *action = new QAction(text, this);
        action->setToolTip(tooltip);
        if (actionOut) {
            *actionOut = action;
        }
        auto *button = new ActionButton(action, QString(), 0, this, appearance);
        button->setVisible(false);
        row->addWidget(button, 0, Qt::AlignVCenter);
        return button;
    };
    m_primaryStart = primaryButton(tr("▶ 开始抠像"),
        tr("开始抠像：用第一帧 mask 跑 MatAnyone 2，全片出软 alpha。"),
        ActionButton::Appearance::Success, &m_primaryStartAction);
    connect(m_primaryStart, &ActionButton::clicked, this,
            [this] { emit primaryStartClicked(); });
    m_primaryPause = primaryButton(tr("❚❚ 暂停"),
        tr("暂停抠像：runner 先停住不动，点“继续”接着跑，不用重头来。"),
        ActionButton::Appearance::Primary, &m_primaryPauseAction);
    connect(m_primaryPause, &ActionButton::clicked, this,
            [this] { emit primaryPauseClicked(); });
    m_primaryResume = primaryButton(tr("▶ 继续"),
        tr("继续抠像：从暂停的地方接着跑。"),
        ActionButton::Appearance::Success, &m_primaryResumeAction);
    connect(m_primaryResume, &ActionButton::clicked, this,
            [this] { emit primaryResumeClicked(); });
    m_primaryCancel = primaryButton(tr("✕ 取消"),
        tr("取消抠像：停掉当前任务，导航解开，能切页。之前写出的文件不完整，别当正式结果用。"),
        ActionButton::Appearance::Danger, &m_primaryCancelAction);
    connect(m_primaryCancel, &ActionButton::clicked, this,
            [this] { emit primaryCancelClicked(); });
    layout->addLayout(row);

    // 播放/逐帧快捷键在这里统一注册：每页都有时间轴，以前只有抠像页
    // 注册，别的页按空格/[ ] 没反应，tooltip 和快捷键表却写着已接通。
    {
        auto addShortcut = [this](const QString &id, bool alt, auto slot) {
            // 登记过的快捷键：设置里改键立刻生效。
            auto *sc = MatteboxShortcuts::makeShortcut(this, id, alt);
            connect(sc, &QShortcut::activated, this, [slot] {
                // 正在参数框里打字时，空格/字母是输入不是播放快捷键。
                QWidget *focus = QApplication::focusWidget();
                if (qobject_cast<QLineEdit *>(focus)
                    || qobject_cast<QAbstractSpinBox *>(focus))
                    return;
                slot();
            });
            return sc;
        };
        addShortcut(QStringLiteral("play_pause"), false, [this] { playPause(); });
        addShortcut(QStringLiteral("reverse"), false, [this] { playReverse(); });
        addShortcut(QStringLiteral("stop_play"), false, [this] { stopPlayback(); });
        addShortcut(QStringLiteral("forward"), false, [this] { playForward(); });
        // [] 本体存起来：Roto 工具激活时禁用（恒调笔刷），
        // 左右方向键（alt 变体）逐帧始终可用。
        if (auto *sc = addShortcut(QStringLiteral("prev_frame"), false,
                                   [this] { stepFrame(-1); }))
            m_bracketShortcuts.append(sc);
        addShortcut(QStringLiteral("prev_frame"), true, [this] { stepFrame(-1); });
        if (auto *sc = addShortcut(QStringLiteral("next_frame"), false,
                                   [this] { stepFrame(1); }))
            m_bracketShortcuts.append(sc);
        addShortcut(QStringLiteral("next_frame"), true, [this] { stepFrame(1); });
        addShortcut(QStringLiteral("jump10_back"), false, [this] { jumpFrames(-10); });
        addShortcut(QStringLiteral("jump10_fwd"), false, [this] { jumpFrames(10); });
        addShortcut(QStringLiteral("range_start"), false, [this] { jumpToRangeStart(); });
        addShortcut(QStringLiteral("range_end"), false, [this] { jumpToRangeEnd(); });
    }
    m_timer = new UiSchedule(this, [this] { onTick(); }, true);
    updateLabels();
    updatePlayButtons();
    updatePrimaryButtons();
    applyRowMetrics();
    connect(Theme::notifier(), &Theme::Notifier::scaleChanged, this,
            [this] { applyRowMetrics(); });
}

void TimelineBar::applyRowMetrics() {
    const QFont rowFont = Theme::font(Theme::bodyFontPixels());
    const int rowHeight = QFontMetrics(rowFont).height();
    // 图形（三角/方块/竖杠）上下边缘对齐“入点/出点”字形：字形占行高减去
    // 输入框文字上下各 2px 后的高度，按钮背景仍是整行高度。
    const int glyphHeight = qMax(1, rowHeight - 2 * Theme::dp(2));
    for (QLabel *label : {m_inLabel, m_outLabel, m_frameLabel}) {
        if (!label) {
            continue;
        }
        label->setFont(rowFont);
        label->setFixedHeight(rowHeight);
    }
    for (NumberInput *spin : {m_inSpin, m_outSpin}) {
        if (!spin) {
            continue;
        }
        spin->setCompactMetrics(rowHeight, Theme::dp(2));
    }
    // 运输按钮：图形按自身宽高比画（三角是等边三角形，不被横向压缩），
    // 按钮背景在图形四周各留 5px；左右两侧宽度跟着图标走，固定尺寸交给
    // 布局排开，按钮背景之间靠布局间距隔开，不会互相重叠。
    const int backgroundPadding = Theme::dp(5);
    const auto layoutTransport = [&](ActionButton *button, const QString &icon) {
        if (!button) {
            return;
        }
        const int glyphWidth = qMax(
            1, qRound(glyphHeight * Icons::transportGlyphAspect(icon)));
        button->setGlyphExtentPixels(glyphHeight);
        button->setGlyphWidthPixels(glyphWidth);
        button->setFixedWidthPixels(glyphWidth + 2 * backgroundPadding);
        button->setFixedHeightPixels(glyphHeight + 2 * backgroundPadding);
    };
    layoutTransport(m_jumpStartButton, QStringLiteral("transport-jump-start"));
    layoutTransport(m_prevButton, QStringLiteral("transport-prev"));
    // 正放/倒放播放中变成停止方块，宽度取三角和方块里较宽的那一档，
    // 避免按钮宽度跳动；三角横向仍按等边比例居中。
    layoutTransport(m_reverseButton, QStringLiteral("transport-stop"));
    layoutTransport(m_forwardButton, QStringLiteral("transport-stop"));
    layoutTransport(m_nextButton, QStringLiteral("transport-next"));
    layoutTransport(m_jumpEndButton, QStringLiteral("transport-jump-end"));
    layoutTransport(m_loopButton, QStringLiteral("transport-loop"));
    for (ActionButton *button :
         {m_primaryStart, m_primaryPause, m_primaryResume, m_primaryCancel}) {
        if (button) {
            button->setFixedHeightPixels(rowHeight);
        }
    }
}

ActionButton *TimelineBar::makeTransportButton(
    QAction *action, ActionButton::Appearance appearance) {
    // 运输按钮是模板 ActionButton（Plain：平时透明底，悬停才有底色），
    // 动作带图标、文字为空，ActionButton 按图标按钮处理成方形，高度跟行高走。
    return new ActionButton(action, QString(), 0, this, appearance);
}

bool TimelineBar::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::FocusIn) {
        // 获焦全选（延迟一拍，等点击定位光标的默认处理跑完再选，
        // 不然鼠标点下去又把选区冲掉）。
        for (NumberInput *spin : {m_inSpin, m_outSpin}) {
            if (spin && (watched == spin || watched == spin->focusProxy())) {
            QMetaObject::invokeMethod(spin, [spin] { spin->selectAll(); }, Qt::QueuedConnection);
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void TimelineBar::updateLabels() {
    if (auto *ruler = static_cast<TimelineRuler *>(m_ruler)) {
        ruler->origin = m_origin;
        ruler->setValues(m_total, m_frame, effectiveInFrame(),
                         effectiveOutFrame());
    }
    if (m_frameLabel) {
        m_frameLabel->setText(
            m_total > 0
                ? tr("第 %1 帧 · 素材 %2 帧").arg(m_frame).arg(totalFrames())
                : tr("还没有帧"));
    }
    if (m_inSpin) {
        const QSignalBlocker blockIn(m_inSpin);
        const QSignalBlocker blockOut(m_outSpin);
        m_inSpin->setRange(m_origin, qMax(0, m_total - 1));
        m_outSpin->setRange(m_origin, qMax(0, m_total - 1));
        // 正在打字的框不回写：播放/切帧每帧都走 updateLabels，
        // setValue 会把打了一半的多位数冲掉、光标跳走，看着像
        // “逐字提交被钳”（审计实测；keyboardTracking 已关，
        // 提交本身是回车/失焦才发生的，冲字的是这里）。
        // 失焦/回车提交后 valueChanged 会再走 setRange 同步。
        if (!m_inSpin->hasFocus()
            && !(m_inSpin->focusProxy() && m_inSpin->focusProxy()->hasFocus()))
            m_inSpin->setValue(effectiveInFrame());
        if (!m_outSpin->hasFocus()
            && !(m_outSpin->focusProxy()
                 && m_outSpin->focusProxy()->hasFocus()))
            m_outSpin->setValue(effectiveOutFrame());
    }
}

void TimelineBar::updatePlayButtons() {
    const bool forwardPlaying = m_playing && m_direction > 0;
    const bool reversePlaying = m_playing && m_direction < 0;
    if (m_forwardAction) {
        m_forwardAction->setIcon(Icons::glyph(
            forwardPlaying ? QStringLiteral("transport-stop")
                           : QStringLiteral("transport-forward")));
        m_forwardAction->setToolTip(
            forwardPlaying ? tr("停止播放（空格 / K）") : tr("正放（空格 / L）"));
    }
    if (m_reverseAction) {
        m_reverseAction->setIcon(Icons::glyph(
            reversePlaying ? QStringLiteral("transport-stop")
                           : QStringLiteral("transport-reverse")));
        m_reverseAction->setToolTip(
            reversePlaying ? tr("停止播放（J / K）") : tr("倒放（J）"));
    }
}

void TimelineBar::updatePrimaryButtons() {
    const bool show = m_primaryState != PrimaryHidden;
    if (m_primaryStart) {
        m_primaryStart->setVisible(show && m_primaryState == PrimaryIdle);
    }
    if (m_primaryPause) {
        m_primaryPause->setVisible(show && m_primaryPauseEnabled && m_primaryState == PrimaryRunning);
    }
    if (m_primaryResume) {
        m_primaryResume->setVisible(show && m_primaryPauseEnabled && m_primaryState == PrimaryPaused);
    }
    if (m_primaryCancel) {
        m_primaryCancel->setVisible(show && (m_primaryState == PrimaryRunning ||
                                             m_primaryState == PrimaryPaused));
    }
}

void TimelineBar::setPrimaryState(PrimaryState state) {
    m_primaryState = state;
    updatePrimaryButtons();
}

void TimelineBar::setPrimaryLabels(const QString &start, const QString &startTooltip,
                                   const QString &pause, const QString &pauseTooltip,
                                   const QString &resume, const QString &resumeTooltip,
                                   const QString &cancel, const QString &cancelTooltip) {
    // 文案走 QAction::setText / setToolTip（ActionButton 是 QAction 驱动的）。
    // 空串 = 不改这一项。
    auto apply = [](QAction *action, const QString &text, const QString &tip) {
        if (!action) {
            return;
        }
        if (!text.isEmpty()) {
            action->setText(text);
        }
        if (!tip.isEmpty()) {
            action->setToolTip(tip);
        }
    };
    // 暂停标签传空串 = 这页没有暂停（导入页只有取消），按钮藏起来，
    // 别显示默认的“暂停抠像”文案骗人。
    m_primaryPauseEnabled = !pause.isEmpty();
    apply(m_primaryStartAction, start, startTooltip);
    apply(m_primaryPauseAction, pause, pauseTooltip);
    apply(m_primaryResumeAction, resume, resumeTooltip);
    apply(m_primaryCancelAction, cancel, cancelTooltip);
    updatePrimaryButtons();
}

void TimelineBar::setPrimaryEnabled(bool enabled) {
    // 开始按钮的启用/禁用改 QAction（ActionButton 是 QAction 驱动的）。
    // 没装模型时禁用，按钮是模板的禁用灰；装了模型就亮绿（Success）。
    if (m_primaryStartAction) {
        m_primaryStartAction->setEnabled(enabled);
    }
}

void TimelineBar::setPrimaryStartToolTip(const QString &tip) {
    if (m_primaryStartAction) {
        m_primaryStartAction->setToolTip(tip);
    }
    if (m_primaryStart) {
        m_primaryStart->setToolTip(tip);
    }
}

bool TimelineBar::loop() const {
    return m_loopAction && m_loopAction->isChecked();
}

void TimelineBar::setLoop(bool on) {
    if (m_loopAction) {
        m_loopAction->setChecked(on);
    }
}

int TimelineBar::effectiveInFrame() const {
    if (m_total <= 0)
        return m_in;
    return qBound(m_origin, m_in, m_total - 1);
}

int TimelineBar::effectiveOutFrame() const {
    if (m_total <= 0)
        return m_out;
    return qBound(effectiveInFrame(), m_out, m_total - 1);
}

void TimelineBar::setBracketFrameStepEnabled(bool enabled) {
    for (QShortcut *sc : m_bracketShortcuts)
        if (sc)
            sc->setEnabled(enabled);
}

void TimelineBar::setTracking(const QList<int> &frames, const QList<int> &marks,
                              int reference, const QSet<int> &pending,
                              const QList<int> &lost,
                              const QList<QPair<int, int>> &segments) {
    auto *ruler = static_cast<TimelineRuler *>(m_ruler);
    ruler->tracked = frames;
    ruler->marks = marks;
    ruler->lost = lost;
    ruler->segments = segments;
    ruler->reference = reference;
    ruler->pending = pending;
    ruler->setToolTip(marks.isEmpty() && lost.isEmpty() ? QString()
        : tr("点击绿色或黄色标记跳到参考帧/锚点帧。蓝色已传播，橙色待更新，红色=疑似跟丢帧。"));
    ruler->update();
}

void TimelineBar::setRangeLocked(bool locked) {
    m_rangeLocked = locked;
    if (m_inSpin)
        m_inSpin->setEnabled(!locked);
    if (m_outSpin)
        m_outSpin->setEnabled(!locked);
    if (auto *ruler = static_cast<TimelineRuler *>(m_ruler))
        ruler->locked = locked;
}

void TimelineBar::setRange(int inFrame, int outFrame) {
    m_hasRange = true;
    // 原始入/出原样记住（只保证 0 <= 入 <= 出）：总帧数比
    // 范围小时显示/播放钳到有效范围，切回帧数多的节点
    // 原始范围还在，不被破坏性钳写。
    m_in = qMax(0, inFrame);
    m_out = qMax(m_in, outFrame);
    // 播放头在有效范围外就拉回有效入点。frameChanged 由用户
    // 操作入口补发，这里不发（打开工程也调 setRange）。
    if (m_total > 0
        && (m_frame < effectiveInFrame()
            || m_frame > effectiveOutFrame())) {
        m_frame = effectiveInFrame();
    }
    updateLabels();
}

void TimelineBar::setInFrame(int inFrame) {
    // 入点钳到出点为止，不顶走出点。
    setRange(qBound(0, inFrame, m_out), m_out);
}

void TimelineBar::setOutFrame(int outFrame) {
    // 出点钳到入点为止，不顶走入点。
    setRange(m_in, qMax(m_in, outFrame));
}

void TimelineBar::resetRange() {
    m_hasRange = false;
    m_in = m_origin;
    m_out = qMax(0, m_total - 1);
    updateLabels();
}

void TimelineBar::setFrames(int totalFrames, const QString &frameDir, double fps, int origin) {
    Q_UNUSED(frameDir)  // 第 3 轮：缩略图条删了，帧文件夹不再用来取缩略图
    m_origin = totalFrames > 0 ? qBound(0, origin, 100000000) : 0;
    m_total = m_origin + qMax(0, totalFrames);
    m_fps = qBound(0.1, fps > 0 ? fps : 25.0, 240.0);
    // 范围是工程的渲染范围，不随切节点/刷新重置：没定过
    // 默认整段；定过就保留原始入/出（切到帧数少的节点只
    // 钳显示/播放，不钳写原始值，切回来范围还在）。
    if (!m_hasRange) {
        m_in = m_origin;
        m_out = qMax(0, m_total - 1);
    }
    if (this->totalFrames() <= 1 && m_playing) {
        setPlaying(false, m_direction);
    }
    setFrame(m_frame);
    updateLabels();
}

void TimelineBar::setFrame(int frame) {
    int next = qBound(0, frame, qMax(1000, m_total) - 1);
    // 定过入/出点就只在范围内播放/逐帧：标尺点选、快捷键步帧、
    // 查看器跟随都走这里，统一下钳，播放头不会跑到范围外看错帧
    //（模型和导出也只算这一段，播放头和结果必须同口径）。
    if (m_hasRange && m_total > 0)
        next = qBound(effectiveInFrame(), next, effectiveOutFrame());
    m_frame = next;
    updateLabels();
}

void TimelineBar::setPlaying(bool playing, int direction) {
    if (playing && totalFrames() <= 1) {
        return;  // 没帧可播，别假装在播（停播永远允许）
    }
    m_playing = playing;
    m_direction = direction >= 0 ? 1 : -1;
    updatePlayButtons();
    if (m_playing) {
        // 播放头在范围外（逐帧步出去的）先拉回范围端再播。
        if (m_direction > 0 && (m_frame >= effectiveOutFrame()
                                || m_frame < effectiveInFrame())) {
            setFrame(effectiveInFrame());
            emit frameChanged(m_frame);
        } else if (m_direction < 0
                   && (m_frame <= effectiveInFrame()
                       || m_frame > effectiveOutFrame())) {
            setFrame(effectiveOutFrame());
            emit frameChanged(m_frame);
        }
        m_timer->start(qMax(16, static_cast<int>(1000.0 / m_fps)));
    } else {
        m_timer->stop();
    }
}

void TimelineBar::onPlayToggled() {
    if (m_playing) {
        setPlaying(false, m_direction);
    } else {
        setPlaying(true, 1);
    }
}

void TimelineBar::playPause() { onPlayToggled(); }
void TimelineBar::playForward() {
    if (m_playing && m_direction > 0) {
        setPlaying(false, 1);  // 已经在正放，再按 L 停播（Fusion 习惯）
    } else {
        setPlaying(true, 1);
    }
}
void TimelineBar::playReverse() {
    if (m_playing && m_direction < 0) {
        setPlaying(false, -1);
    } else {
        setPlaying(true, -1);
    }
}
void TimelineBar::stopPlayback() { setPlaying(false, m_direction); }

void TimelineBar::onStepFrame(int delta) {
    stepFrame(delta);
}

void TimelineBar::stepFrame(int delta) {
    if (m_total <= 0) {
        return;
    }
    const int before = m_frame;
    setFrame(m_frame + delta);
    if (m_frame != before) {
        emit frameChanged(m_frame);
    }
}

void TimelineBar::jumpFrames(int delta) { stepFrame(delta); }

void TimelineBar::onJumpToStart() { jumpToRangeStart(); }
void TimelineBar::onJumpToEnd() { jumpToRangeEnd(); }

void TimelineBar::jumpToRangeStart() {
    if (m_total <= 0) {
        return;
    }
    const int before = m_frame;
    setFrame(effectiveInFrame());
    if (m_frame != before) {
        emit frameChanged(m_frame);
    }
}

void TimelineBar::jumpToRangeEnd() {
    if (m_total <= 0) {
        return;
    }
    const int before = m_frame;
    setFrame(effectiveOutFrame());
    if (m_frame != before) {
        emit frameChanged(m_frame);
    }
}

void TimelineBar::onLoopToggled(bool on) {
    Q_UNUSED(on)
    // 循环只改开关状态，播放到出点时 onTick 里按它决定是回入点还是停。
}

void TimelineBar::onRulerSeek(int frame) {
    if (m_playing)
        stopPlayback();
    const int before = m_frame;
    setFrame(frame);
    if (m_frame != before) {
        emit frameChanged(m_frame);
    }
}

void TimelineBar::onRulerRangeChanged(int inFrame, int outFrame) {
    const int before = m_frame;
    setRange(inFrame, outFrame);
    if (m_frame != before) {
        emit frameChanged(m_frame);
    }
    emit rangeChanged(m_in, m_out);
}

void TimelineBar::onTick() {
    if (effectiveInFrame() >= effectiveOutFrame()) {
        setPlaying(false, m_direction);  // 单帧范围没得播
        return;
    }
    const int next = m_frame + m_direction;
    if (m_direction > 0 && next > effectiveOutFrame()) {
        if (loop()) {
            setFrame(effectiveInFrame());
            emit frameChanged(m_frame);
            return;
        }
        setFrame(effectiveOutFrame());
        emit frameChanged(m_frame);
        setPlaying(false, 1);
        return;
    }
    if (m_direction < 0 && next < effectiveInFrame()) {
        if (loop()) {
            setFrame(effectiveOutFrame());
            emit frameChanged(m_frame);
            return;
        }
        setFrame(effectiveInFrame());
        emit frameChanged(m_frame);
        setPlaying(false, -1);
        return;
    }
    setFrame(next);
    emit frameChanged(m_frame);
}

}  // namespace PageShared
