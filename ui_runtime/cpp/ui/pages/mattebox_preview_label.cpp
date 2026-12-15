// 可点预览图实现。见 mattebox_preview_label.h.

#include "mattebox_preview_label.h"

#include "../theme/pixel_paint.h"
#include "../theme/mattebox_colors.h"
#include <QColor>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>

// ------------------------------------------------------------------ 可点预览图
PreviewLabel::PreviewLabel(QWidget *parent) : QLabel(parent) {
    setAlignment(Qt::AlignCenter);
    setMinimumSize(320, 180);
    setText(QStringLiteral("还没有视频：先在导入页拖入视频"));
}


void PreviewLabel::setImageSize(const QSize &size) { m_imageSize = size; }


void PreviewLabel::setPreviewPixmap(const QPixmap &pix) {
    m_pix = pix;
    setPixmap(pix);
}


void PreviewLabel::setPoints(const QList<QPoint> &fg, const QList<QPoint> &bg) {
    m_fg = fg;
    m_bg = bg;
    update();
}


void PreviewLabel::mousePressEvent(QMouseEvent *event) {
    // D-16：只响应左键（前景点）和右键（背景点）——以前中键也被
    // 当成“不是左键 = 背景点”打上去，滚轮中键一点就多一个背景点。
    if (event->button() != Qt::LeftButton &&
        event->button() != Qt::RightButton) {
        return;
    }
    if (m_pix.isNull() || m_imageSize.isEmpty()) {
        return;
    }
    // 显示区按比例缩放：把点击位置换算回原图坐标。
    const QSize shown = m_pix.size();
    const QPoint p = event->pos() - QPoint((width() - shown.width()) / 2,
                                           (height() - shown.height()) / 2);
    const int x = qBound(0, p.x() * m_imageSize.width() / qMax(1, shown.width()),
                         m_imageSize.width() - 1);
    const int y = qBound(0, p.y() * m_imageSize.height() / qMax(1, shown.height()),
                         m_imageSize.height() - 1);
    emit pointClicked(QPoint(x, y), event->button() == Qt::LeftButton);
}


void PreviewLabel::paintEvent(QPaintEvent *event) {
    QLabel::paintEvent(event);
    if (m_pix.isNull() || m_imageSize.isEmpty()) {
        return;
    }
    QPainter painter(this);
    const QSize shown = m_pix.size();
    const QPoint origin((width() - shown.width()) / 2,
                        (height() - shown.height()) / 2);
    auto draw = [&](const QList<QPoint> &points, const QColor &color) {
        // 绘图门禁（dev/tools/check_paint_contract.py）：UI 细线/画笔
        // 归 PixelPaint 管，页面里不准自己写 QPen 配方。打点是实心圆，
        // 用 PixelPaint::circleSurface 画，和模板其他控件同一个 owner。
        for (const QPoint &pt : points) {
            const int x = origin.x() + pt.x() * shown.width() / m_imageSize.width();
            const int y = origin.y() + pt.y() * shown.height() / m_imageSize.height();
            PixelPaint::circleSurface(painter, QRectF(x - 5, y - 5, 10, 10),
                                      color, color);
        }
    };
    draw(m_fg, Theme::foregroundPoint());
    draw(m_bg, Theme::backgroundPoint());
}
