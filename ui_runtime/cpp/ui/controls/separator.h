#pragma once
#include <QWidget>

class Separator : public QWidget {
public:
  explicit Separator(Qt::Orientation orientation,QWidget *parent=nullptr);
  QSize sizeHint() const override;
  void setStrength(qreal strength){m_strength=qBound<qreal>(0,strength,1);update();}
protected:
  void paintEvent(QPaintEvent *) override;
private:
  Qt::Orientation m_orientation;
  qreal m_strength=1;
};
