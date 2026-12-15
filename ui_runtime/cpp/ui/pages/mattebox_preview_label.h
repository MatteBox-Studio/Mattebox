#pragma once

// 可点预览图：粗选页打点用的旧预览图（现在页面主要用 CompareViewer，
// 这个类只剩 dev/tests/mattebox_preview_label_test.cpp 在用它做资源
// 预算证据）。从 mattebox_page_shared.h 里拆出来单独成文件。

#include <QLabel>
#include <QList>
#include <QPixmap>
#include <QPoint>
#include <QSize>

class QMouseEvent;
class QPaintEvent;

// 可点预览图：左键前景点，右键背景点。只负责打点和画点，
// 不自己跑模型；点存在 SelectPage 的列表里。

class PreviewLabel final : public QLabel {
    Q_OBJECT
public:
    explicit PreviewLabel(QWidget *parent = nullptr);
    // points 是原图坐标；label 内部按显示缩放换算。
    void setPoints(const QList<QPoint> &fg, const QList<QPoint> &bg);
    void setImageSize(const QSize &size);
    // 存一份 pixmap 备用：Qt 6 的 QLabel::pixmap() 返回值形式因版本而异，
    // 打点换算直接用这里存的 pixmap，不依赖它。
    void setPreviewPixmap(const QPixmap &pix);
signals:
    // pos 是原图坐标，foreground=true 是左键前景点，false 是右键背景点。
    void pointClicked(const QPoint &pos, bool foreground);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QList<QPoint> m_fg;
    QList<QPoint> m_bg;
    QSize m_imageSize;
    QPixmap m_pix;
};
