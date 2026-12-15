#pragma once
#include <QObject>
#include <QPointer>
#include <QPoint>
#include <QVariantAnimation>
#include <functional>

class QAbstractScrollArea;
class QScrollBar;
class AppMenu;
class QWheelEvent;
class QWidget;
class QSpacerItem;

class SmoothScroll final : public QObject {
    Q_OBJECT
public:
    static qreal horizontalWheelDelta(const QWheelEvent &,qreal step);
    static void install(QAbstractScrollArea *area);
    static void install(QAbstractScrollArea *area,Qt::Orientation primaryAxis);
    static void setDragActive(QAbstractScrollArea *area,bool active);
    static void setDragPosition(QAbstractScrollArea *area,QPoint position);
    static bool dragActive(QAbstractScrollArea *area);
    static void installMenu(AppMenu *menu);
    static void scrollTo(QAbstractScrollArea *,Qt::Orientation,int,QObject *,std::function<void(bool)>);
    static void cancelProgrammaticScroll(QAbstractScrollArea *);
    static void preserveMotionDuring(QAbstractScrollArea *,const std::function<void()> &);
    static void preserveViewportDuringLayout(QWidget *content,const std::function<void()> &);
    static QMetaObject::Connection observeUserIntent(QAbstractScrollArea *,QObject *,std::function<void()>);
signals:
    void userScrollRequested();
protected:
    bool eventFilter(QObject *watched,QEvent *event) override;
private:
    explicit SmoothScroll(QAbstractScrollArea *area);
    struct Axis {
        QPointer<QScrollBar> bar;
        QVariantAnimation animation;
        QMetaObject::Connection completion,interruption;
        qreal target=0;
        qreal direction=0;
        bool writing=false;
        qreal dragVelocity=0;
    };
    QAbstractScrollArea *m_area;
    Axis m_axes[2];
    bool m_dragActive=false;
    bool m_nativeAutoScroll=false;
    bool m_rebasing=false;
    QPointer<QWidget> m_layoutContent;
    QSpacerItem *m_layoutTail=nullptr;
    int m_tailHeight=0,m_tailScroll=0;
    bool m_tailWriting=false;
    int m_tailConstraint=-1;
    QPoint m_dragPosition;
    void updateDragMotion();
    void stop();
};
