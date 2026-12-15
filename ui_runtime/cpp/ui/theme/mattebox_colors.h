#pragma once
#include "theme.h"
#include <QBrush>

namespace Theme {
inline QBrush connectionBrush(const QPointF &start, const QPointF &end,
                              const QColor &from, const QColor &to) {
    QLinearGradient gradient(start, end);
    gradient.setColorAt(0, from);
    gradient.setColorAt(1, to);
    return QBrush(gradient);
}
inline QColor viewerBackground() { return dark ? QColor(20,20,24) : background; }
inline QColor resultBackground() { return dark ? QColor(16,16,18) : hover; }
inline QColor overlayShade(int alpha) { return QColor(0,0,0,alpha); }
inline QColor overlayInk(int alpha) { return QColor(255,255,255,alpha); }
inline QColor wipeLine() { return QColor(150,200,255); }
inline QColor foregroundPoint() { return QColor(0,200,80); }
inline QColor backgroundPoint() { return QColor(220,60,60); }
inline QColor timelineRange() { return QColor(47,125,225,dark ? 60 : 95); }
inline QColor timelineBound() { return QColor(47,125,225); }
inline QColor trackingCorrection() { return dark ? QColor(255,216,88) : QColor(178,129,0); }
inline QColor trackingPending() { return dark ? QColor(255,143,49) : QColor(201,83,0); }
inline QColor playhead() { return QColor(80,160,255); }
}
