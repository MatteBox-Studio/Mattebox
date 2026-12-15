#pragma once
#include <QPointer>
#include <QPoint>
#include <QObject>
#include <functional>
class QWidget;
class QEvent;
class QWheelEvent;
class QAbstractScrollArea;

namespace PointerInput {
void install();
void bindCancellation(QWidget *owner,std::function<void()> cancel);
bool isForwarded(const QEvent *event);
bool forwardEvent(QObject *receiver,QEvent *event);
qreal wheelSteps(const QWheelEvent &event);
qreal verticalWheelSteps(const QWheelEvent &event);
void bindWheelZoom(QAbstractScrollArea *owner,std::function<bool(qreal)> zoom);
// Qt's Windows OLE drag loop consumes wheel messages before QWidget dispatch.
// Keep one GUI-thread route owned by the active drop surface and deliver the
// original wheel intent through that surface's normal wheelEvent pipeline.
void setExternalDragWheelRoute(QWidget *owner,QWidget *receiver,bool active);
// Custom surfaces adapt hit testing only. Qt item views retain their native
// gesture backend; no consumer should own another custom drag threshold/session.
struct DragGesture {
    void press(QObject *target,QPoint position);
    void clear();
    bool thresholdReached(QPoint position)const;
    bool begin();
    QObject *target()const{return m_target;}
    QPoint origin()const{return m_origin;}
    bool active()const{return m_active;}
    quint64 generation()const{return m_generation;}
private:
    QPointer<QObject> m_target;
    QPoint m_origin;
    bool m_active=false;
    quint64 m_generation=0;
};
}
