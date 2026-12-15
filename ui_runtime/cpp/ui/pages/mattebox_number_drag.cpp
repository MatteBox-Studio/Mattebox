// 数字拖拽调整实现。见 mattebox_number_drag.h。

#include "mattebox_number_drag.h"

#include "../controls/text_input.h"
#include "../theme/theme.h"

#include <QApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QSpinBox>
#include <cmath>

namespace PageShared {
namespace {

// 普通拖动速度：每拖 2 像素走一步显示位数。Shift 精细是
// 细一位数同速度（等于慢 10 倍）；Ctrl 速度不变、结果吸附
// 到粗一位数。整数参数细一位还是 1（没有更细），只慢 10 倍。
constexpr double kPixelsPerStep = 2.0;
// 按下后横向移动超过这个距离才算拖动，没超过算单击
// （单击打字/选中照旧，不被拖拽吃掉）。
constexpr int kDragThresholdPx = 4;

class NumberDragFilter final : public QObject {
public:
    NumberDragFilter(QWidget *target, NumberDragSpec spec)
        : QObject(target), m_target(target), m_spec(std::move(spec))
    {
        if (m_spec.baseStep < 1)
            m_spec.baseStep = 1;
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        // 拖动中拦 Esc 取消：真实按键发给焦点控件，不发给
        // qApp，所以不看 watched 是谁，拖动中见到 Esc 就取消
        // （以前只认 watched==qApp，真按键根本不工作）。
        if (m_dragging && event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Escape) {
                cancelDrag();
                return true;
            }
        }
        if (m_editor && watched == m_editor) {
            if (event->type() == QEvent::KeyPress) {
                auto *key = static_cast<QKeyEvent *>(event);
                if (key->key() == Qt::Key_Escape) {
                    closeEditor(false);
                    return true;
                }
                if (key->key() == Qt::Key_Return
                    || key->key() == Qt::Key_Enter) {
                    // 回车提交：填错保留编辑框让人改（失焦则关）。
                    closeEditor(true, false);
                    return true;
                }
            } else if (event->type() == QEvent::FocusOut) {
                // 失焦就关（没改字也关）：以前只靠
                // editingFinished，没改字时它不发，框赖着不走。
                closeEditor(true, true);
            }
        }
        // 编辑中面板宽变化：编辑框跟随数值标签的位置/宽度，
        // 不然标签挪走了框还停在旧处、和别的参数重叠。
        if (m_editor && watched == m_target
            && (event->type() == QEvent::Resize
                || event->type() == QEvent::Move)) {
            positionEditor();
        }
        auto *widget = qobject_cast<QWidget *>(watched);
        if (!widget || (widget != m_target && widget != m_editorTarget()))
            return QObject::eventFilter(watched, event);

        switch (event->type()) {
        case QEvent::MouseButtonPress: {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (m_dragging && mouse->button() == Qt::RightButton) {
                cancelDrag();
                return true;
            }
            if (mouse->button() != Qt::LeftButton || !dragEnabled())
                break;
            m_pressed = true;
            m_dragging = false;
            m_pressX = mouse->globalPosition().x();
            m_lastX = m_pressX;
            m_startValue = m_spec.value();
            m_rawValue = m_startValue;
            // 输入框单击要打字：按下不拦，拖起来才接管。
            // 数值标签没别的单击动作，按下就拦，免得选中文字。
            return m_spec.clickToEdit;
        }
        case QEvent::MouseMove: {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (!m_pressed) {
                // 置灰时指针恢复普通箭头，别误导能拖。
                widget->setCursor(dragEnabled()
                                      ? Qt::SizeHorCursor
                                      : Qt::ArrowCursor);
                break;
            }
            const double x = mouse->globalPosition().x();
            if (!m_dragging) {
                if (std::abs(x - m_pressX) < kDragThresholdPx)
                    break;
                m_dragging = true;
                widget->grabMouse();
                widget->grabKeyboard();
                qApp->installEventFilter(this);
                // Esc 真实按键发给焦点控件：过滤器也装到它
                // 身上（app 级过滤器对直发事件不保证触发）。
                m_keyFilterWidget = QApplication::focusWidget();
                if (m_keyFilterWidget)
                    m_keyFilterWidget->installEventFilter(this);
                if (auto *edit = spinLineEdit())
                    edit->deselect();
                widget->setCursor(Qt::SizeHorCursor);
                // 从按下点算起，第一段距离不被阈值吃掉。
                m_lastX = m_pressX;
                applyDrag(x - m_lastX, mouse->modifiers());
                m_lastX = x;
                return true;
            }
            applyDrag(x - m_lastX, mouse->modifiers());
            m_lastX = x;
            return true;
        }
        case QEvent::MouseButtonRelease: {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() != Qt::LeftButton || !m_pressed)
                break;
            const bool wasDragging = m_dragging;
            endDrag();
            if (wasDragging)
                return true;
            // 松手位置在标签外（竖直拖出去再松）不算单击，
            // 不开编辑框。
            const QPoint releasePos =
                widget->mapFromGlobal(mouse->globalPosition().toPoint());
            if (m_spec.clickToEdit && dragEnabled()
                && widget->rect().contains(releasePos)) {
                openEditor();
                return true;
            }
            break;
        }
        default:
            break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QWidget *m_editorTarget() const
    {
        return spinLineEdit();
    }
    QLineEdit *spinLineEdit() const
    {
        // QAbstractSpinBox::lineEdit() 是 protected，
        // 从子控件里找内部文本框。
        return qobject_cast<QSpinBox *>(m_target)
                   ? m_target->findChild<QLineEdit *>()
                   : nullptr;
    }
    bool dragEnabled() const
    {
        if (m_spec.enabled)
            return m_spec.enabled();
        return m_target->isEnabled();
    }
    QPair<int, int> bounds() const
    {
        if (m_spec.bounds)
            return m_spec.bounds();
        return {m_spec.minimum, m_spec.maximum};
    }
    int fineStep() const { return qMax(1, m_spec.baseStep / 10); }
    int snapStep() const { return m_spec.baseStep * 10; }

    void applyDrag(double dxPx, Qt::KeyboardModifiers modifiers)
    {
        // 拖动中任务启动把参数锁上：立刻取消并恢复原值，
        // 不再往锁住的参数里写。
        if (!dragEnabled()) {
            cancelDrag();
            return;
        }
        const bool fine = modifiers.testFlag(Qt::ShiftModifier);
        const bool snap = modifiers.testFlag(Qt::ControlModifier);
        const int quantum = snap ? (fine ? m_spec.baseStep : snapStep())
                                 : (fine ? fineStep() : m_spec.baseStep);
        // Shift 速度恒为普通 1/10（整数参数细一位还是 1，
        // 靠速度慢下来精细；小数参数同时细一位）。
        const double perPx = (fine ? m_spec.baseStep / 10.0
                                   : double(m_spec.baseStep))
                             / kPixelsPerStep;
        m_rawValue += dxPx * perPx;
        const auto [lo, hi] = bounds();
        // 原始值也钳在范围内：拖过头再往回拖立刻有反应，
        // 不用先把多拖的距离拖回来。
        m_rawValue = qBound(double(lo), m_rawValue, double(hi));
        int next;
        if (snap) {
            // Ctrl 吸附到粗一位数的整数倍（0.55 吸到 0.6/0.5，
            // 整数吸到 10 的倍数），按绝对网格算。
            next = int(std::round(m_rawValue / quantum)) * quantum;
        } else {
            // 普通/精细按相对起点取整：帧率 23.976 这种不在
            // 显示网格上的值，拖动第一下不先跳到 23.98。
            next = m_startValue
                   + int(std::round((m_rawValue - m_startValue)
                                    / quantum))
                         * quantum;
        }
        next = qBound(lo, next, hi);
        if (next != m_spec.value())
            m_spec.setValue(next);
    }

    void endDrag()
    {
        if (m_dragging) {
            qApp->removeEventFilter(this);
            if (m_keyFilterWidget) {
                m_keyFilterWidget->removeEventFilter(this);
                m_keyFilterWidget = nullptr;
            }
            if (QWidget::keyboardGrabber())
                QWidget::keyboardGrabber()->releaseKeyboard();
            if (QWidget::mouseGrabber())
                QWidget::mouseGrabber()->releaseMouse();
        }
        m_pressed = false;
        m_dragging = false;
    }
    void cancelDrag()
    {
        endDrag();
        if (m_spec.value() != m_startValue)
            m_spec.setValue(m_startValue);
    }

    // 数值标签单击打字：在标签位置盖一个模板 TextInput，
    // 回车/失焦提交，Esc 取消。填错不改值（不假成功）。
    void openEditor()
    {
        if (m_editor || !m_target->parentWidget())
            return;
        auto *editor = new TextInput(m_target->parentWidget());
        m_editor = editor;
        positionEditor();
        editor->setAlignment(Qt::AlignRight);
        editor->setText(m_spec.editText
                            ? m_spec.editText(m_spec.value())
                            : QString::number(m_spec.value()));
        editor->installEventFilter(this);
        connect(editor, &QLineEdit::editingFinished, this,
                [this] { closeEditor(true, true); });
        m_target->hide();
        editor->show();
        editor->setFocus();
        editor->selectAll();
    }
    void positionEditor()
    {
        if (!m_editor)
            return;
        QRect rect = m_target->geometry();
        rect.setWidth(qMax(rect.width(), Theme::dp(72)));
        rect.moveRight(m_target->geometry().right());
        m_editor->setGeometry(rect);
    }
    // commit=false 是 Esc 取消；fromFocusOut=true 时填错也关框
    // （焦点已经走了，留框只会和别的控件打架），但要提示；
    // 回车提交填错保留编辑框，改对了再回车。
    void closeEditor(bool commit, bool fromFocusOut = false)
    {
        if (!m_editor)
            return;
        TextInput *editor = m_editor;
        if (commit) {
            int parsed = 0;
            bool ok = false;
            if (m_spec.parseText) {
                ok = m_spec.parseText(editor->text(), &parsed);
            } else {
                ok = parseNumberText(editor->text(), bounds(), &parsed);
            }
            if (!ok) {
                if (m_spec.invalidInput)
                    m_spec.invalidInput(QStringLiteral(
                        "数字填错了：「%1」不是有效数字，没保存。"
                        "填纯数字（可用科学计数法如 1e3），"
                        "或按 Esc 取消。")
                                            .arg(editor->text().trimmed()));
                if (!fromFocusOut) {
                    editor->selectAll();
                    editor->setFocus();
                    return; // 留框改对
                }
            } else {
                const auto [lo, hi] = bounds();
                m_spec.setValue(qBound(lo, parsed, hi));
            }
        }
        m_editor = nullptr;
        editor->hide();
        editor->deleteLater();
        m_target->show();
    }
    // 默认解析：整串必须是数字（可带单位后缀如 10px、可科学
    // 计数 1e3）；nan/inf 不是数字；先按 double 钳到范围
    // 再转 int，大数不溢出成最小值。
    static bool parseNumberText(const QString &textIn,
                                QPair<int, int> range, int *out)
    {
        QString text = textIn.trimmed();
        // 去掉尾部单位字母（px/帧/% 等），中间有字母的靠
        // toDouble 判错（科学计数 e 除外，它能解析）。
        while (!text.isEmpty()
               && (text.back().isLetter()
                   || text.back() == QLatin1Char('%'))
               && text.back() != QLatin1Char('e')
               && text.back() != QLatin1Char('E'))
            text.chop(1);
        bool numberOk = false;
        const double number = text.trimmed().toDouble(&numberOk);
        if (!numberOk || !std::isfinite(number))
            return false;
        const double clamped =
            qBound(double(range.first), number, double(range.second));
        *out = int(std::round(clamped));
        return true;
    }

    QWidget *m_target;
    NumberDragSpec m_spec;
    bool m_pressed = false;
    bool m_dragging = false;
    double m_pressX = 0;
    double m_lastX = 0;
    int m_startValue = 0;
    double m_rawValue = 0;
    TextInput *m_editor = nullptr;
    QWidget *m_keyFilterWidget = nullptr;
};

void appendHint(QWidget *widget)
{
    const QString hint = numberDragHint();
    if (!widget->toolTip().contains(hint))
        widget->setToolTip(widget->toolTip() + hint);
}

}  // namespace

QString numberDragHint()
{
    return QStringLiteral(
        "\n按住数字左右拖动调整（左减右加）；Shift 精细慢调，"
        "Ctrl 按大步长吸附，拖动中按 Esc 取消。单击数字可打字输入。");
}

void installNumberDrag(QWidget *target, NumberDragSpec spec)
{
    if (!target)
        return;
    auto *filter = new NumberDragFilter(target, std::move(spec));
    target->installEventFilter(filter);
    target->setCursor(Qt::SizeHorCursor);
    appendHint(target);
    // NumberInput 的鼠标事件落在内部文本框上，那里也要装，
    // 指针和提示也一样。
    if (auto *spin = qobject_cast<QSpinBox *>(target)) {
        if (QLineEdit *edit = target->findChild<QLineEdit *>()) {
            edit->installEventFilter(filter);
            edit->setCursor(Qt::SizeHorCursor);
            if (edit->toolTip().isEmpty())
                edit->setToolTip(target->toolTip());
            else
                appendHint(edit);
        }
    }
}

}  // namespace PageShared
