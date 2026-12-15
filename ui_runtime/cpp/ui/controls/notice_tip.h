#pragma once
#include <QObject>
#include <QPointer>
#include <QString>
#include "app_tool_tip.h"
class QWidget;
class QTimer;

// Persistent, clickable callout using the shared tooltip geometry/shadow owner.
class NoticeTip final : public QObject {
    Q_OBJECT
public:
    explicit NoticeTip(QWidget *anchor);
    ~NoticeTip() override;
    void setRequested(bool visible,const QString &key,const QString &text);
    void setBoundaryAnchor(QWidget *boundary);
    void setPlacementBounds(QWidget *bounds){m_placementBounds=bounds;refresh();}
    void setAnchorRect(QRect anchor){m_anchorRect=anchor;refresh();}
    QRect anchorRect()const{return m_anchorRect;}
    void setPlacement(AppToolTip::Placement placement){m_placement=placement;refresh();}
    void setDismissible(bool enabled){m_dismissible=enabled;refresh();}
    void setInformational(bool enabled){m_informational=enabled;refresh();}
    void dismissFor(int milliseconds);
    QWidget *bubble() const;
signals:
    void activated();
protected:
    bool eventFilter(QObject *,QEvent *) override;
private:
    void refresh();
    QPointer<QWidget> m_anchor,m_bubble,m_boundary;
    QPointer<QWidget> m_placementBounds;
    QString m_key,m_dismissedKey,m_text;
    QRect m_anchorRect;
    QTimer *m_expiry;
    bool m_requested=false;
    bool m_dismissible=true,m_informational=false;
    AppToolTip::Placement m_placement=AppToolTip::Placement::Right;
};
