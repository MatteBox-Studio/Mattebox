#pragma once
#include <QCheckBox>

class CheckBox final : public QCheckBox {
public:
    enum class Shape { Square, Circle };
    explicit CheckBox(const QString &,QWidget *parent=nullptr);
    void setShape(Shape shape){if(m_shape!=shape){m_shape=shape;updateGeometry();update();}}
    Shape shape() const{return m_shape;}
    void setIndicatorSize(int size){size=qMax(0,size);if(m_indicatorSize!=size){m_indicatorSize=size;updateGeometry();update();}}
    int indicatorSize() const{return m_indicatorSize?m_indicatorSize:m_shape==Shape::Circle?20:16;}
    QSize sizeHint() const override;
protected:
    void paintEvent(QPaintEvent *) override;
    bool hitButton(const QPoint &point) const override{
        return QRect(0,0,qMin(width(),sizeHint().width()),height()).contains(point);
    }
private:
    Shape m_shape=Shape::Square;
    int m_indicatorSize=0;
};
