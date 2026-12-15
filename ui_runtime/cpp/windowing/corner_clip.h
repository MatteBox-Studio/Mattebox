#pragma once
#include <QColor>
#include <QWidget>

// Final, input-transparent corner/outline pass on the existing backing store.
class CornerClip final : public QWidget {
public:
    explicit CornerClip(QWidget *parent,bool insideSystemBorder=false,bool nativeCorners=false);
    void synchronize(const QRect &body,int radius,int inlineShadowInset=0);
    int radius() const { return m_radius; }
protected:
    void paintEvent(QPaintEvent *) override;
private:
    bool m_nativeCorners=false;
    const bool m_insideSystemBorder;
    QRect m_body;
    int m_radius=-1;
    int m_inlineShadowInset=0;
    QColor m_transitionOutline;
    qreal m_transitionProgress=1;
};
