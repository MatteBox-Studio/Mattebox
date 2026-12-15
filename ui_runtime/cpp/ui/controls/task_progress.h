#pragma once
#include <QWidget>
class QPainter;
class TaskProgress final : public QWidget {
public:
    enum class Track { Standard, Thin };
    explicit TaskProgress(QWidget *parent = nullptr);
    void setTrack(Track track){if(m_track!=track){m_track=track;update();}}
    void setProgress(qint64 completed, qint64 total);
    void setWarning(bool warning){if(m_warning!=warning){m_warning=warning;update();}}
    void setPendingText(const QString &text){if(m_pendingText!=text){m_pendingText=text;setAccessibleName(progressText());updateGeometry();update();}}
    QSize sizeHint() const override;
    QString progressText() const;
    static void paint(QPainter &,const QRectF &,qint64 completed,qint64 total,bool warning=false,bool selected=false,Track track=Track::Standard);
protected:
    void paintEvent(QPaintEvent *) override;
private:
    qint64 m_completed = 0, m_total = 0;
    bool m_warning=false;
    Track m_track=Track::Standard;
    QString m_pendingText;
};
