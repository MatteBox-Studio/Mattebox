#pragma once
#include <QRect>
#include <QString>

// Geometry-only bridge for virtual controls; AppToolTip owns presentation/lifetime.
class ToolTipTarget {
public:
    virtual ~ToolTipTarget()=default;
    virtual bool toolTipTarget(QPoint position,QString &text,QRect &anchor)const=0;
};
