#pragma once
#include <QLabel>

// Passive telemetry: changing text never renegotiates the assigned geometry.
class ElidedLabel final : public QLabel {
public:
    explicit ElidedLabel(QWidget *parent=nullptr, Qt::TextElideMode mode=Qt::ElideRight);
    void setText(const QString &text);
    QString text() const {return m_text;}
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
protected:
    void paintEvent(QPaintEvent *) override;
private:
    Qt::TextElideMode m_mode;
    QString m_text;
};
