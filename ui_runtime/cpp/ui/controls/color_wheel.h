#pragma once
#include <QWidget>
#include <QImage>
#include <memory>

class ColorWheel final : public QWidget {
    Q_OBJECT
public:
    explicit ColorWheel(QWidget *parent=nullptr);
    void setColor(const QColor &);
    QSize sizeHint() const override;
signals:
    void picked(qreal hue,qreal saturation);
    void gestureFinished();
protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void leaveEvent(QEvent *) override;
private:
    QRectF discRect() const;
    bool containsDisc(QPointF) const;
    void pick(QPointF);
    std::shared_ptr<const QImage> m_source,m_scaled;
    qreal m_hue=0,m_saturation=0;
    bool m_dragging=false;
};
