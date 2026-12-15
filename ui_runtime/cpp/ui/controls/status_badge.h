#pragma once
#include <QWidget>
#include <QColor>
class QPainter;

// Passive semantic status: no input, timer, cache or retained raster.
class StatusBadge final : public QWidget {
public:
    enum class State { Online, Offline };
    explicit StatusBadge(const QString &text,State state,QWidget *parent=nullptr);
    void setState(State state);
    void setText(const QString &text){if(m_text!=text){m_text=text;setAccessibleName(text);updateGeometry();update();}}
    void setCompact(bool compact){m_compact=compact;updateGeometry();update();}
    QSize sizeHint() const override;
    static QSize measure(const QString &,bool compact=false);
    static void paint(QPainter &,const QRectF &,const QString &,State,bool compact=false);
protected:
    void paintEvent(QPaintEvent *) override;
private:
    QString m_text;
    State m_state;
    bool m_compact=false;
};
