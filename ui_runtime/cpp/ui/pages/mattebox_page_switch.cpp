// 开关（44x24 药丸，开蓝关灰，置灰点不动）。

#include "mattebox_page_switch.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"

namespace PageShared {

Switch::Switch(QWidget *parent) : QWidget(parent) {
    setFixedSize(44, 24);
    setFocusPolicy(Qt::StrongFocus);
}

void Switch::setChecked(bool checked) {
    if (m_checked == checked) {
        return;
    }
    m_checked = checked;
    update();
    emit toggled(checked);
}

void Switch::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // 轨道色走主题：以前写死深灰，浅色主题下禁用/关闭都是一坨深灰，
    // 看不出禁用。
    const QColor track = !isEnabled()   ? Theme::pressed
                         : m_checked     ? Theme::accent
                                         : Theme::secondaryTextColor();
    painter.setPen(Qt::NoPen);
    painter.setBrush(track);
    painter.drawRoundedRect(rect(), 12, 12);
    const int knob = 20;
    const int x = m_checked ? width() - knob - 2 : 2;
    PixelPaint::circleSurface(painter, QRect(x, 2, knob, knob),
        !isEnabled() ? Theme::disabledTextColor() : Theme::surface, Qt::transparent);
}

void Switch::keyPressEvent(QKeyEvent *event) {
    if (isEnabled() && (event->key() == Qt::Key_Space ||
                        event->key() == Qt::Key_Return ||
                        event->key() == Qt::Key_Enter)) {
        setChecked(!m_checked);
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void Switch::mousePressEvent(QMouseEvent *event) {
    if (!isEnabled() || event->button() != Qt::LeftButton) {
        return;
    }
    event->accept();
    setFocus(Qt::MouseFocusReason);
    setChecked(!m_checked);
}

}  // namespace PageShared
