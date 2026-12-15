#pragma once
#include <QWidget>
#include <QStringList>
class WrapLayout;

class IconGallery final : public QWidget {
    Q_OBJECT
public:
    explicit IconGallery(QWidget *parent=nullptr);
    int count() const{return m_names.size();}
    QRect itemRect(int index) const;
protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
private:
    int hit(QPoint point) const;
    void copyName(int index);
    QStringList m_names;
    WrapLayout *m_flow;
    int m_current=0,m_pressed=-1,m_hover=-1;
};
