#pragma once
#include <QObject>
#include <QRectF>
#include <QColor>
#include <QPointer>
class QWidget;
class QPainter;

// All visible consumers share one Qt animation clock; no widget captures/caches.
class ActivitySweep final : public QObject {
public:
    explicit ActivitySweep(QWidget *target);
    ~ActivitySweep() override;
    QWidget *target() const;
    void paint(QPainter &,const QRectF &,qreal radius,const QColor &carrier,qreal ratio=.48,qreal minimumWidth=32) const;
    void paintPulse(QPainter &,const QRectF &bounds,const QColor &color) const;
    void setUpdateRegion(QWidget *host,const QRect &region);
    void invalidate() const;
    static int activeConsumers();
    static bool clockRunning();
private:
    QPointer<QWidget> m_updateHost;
    QRect m_updateRegion;
};
