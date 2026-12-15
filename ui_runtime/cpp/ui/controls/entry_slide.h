#pragma once
#include <QPixmap>
#include <QPoint>
#include <functional>
class QWidget;

// One bounded, transient presentation per panel. A null capture skips motion.
namespace EntrySlide {
QPixmap capture(QWidget *widget);
void start(QWidget *panel,QWidget *content,const QPixmap &previous,
           const QPoint &previousContentPosition,const QPoint &previousPanelPosition,
           bool forward,std::function<void()> finished,std::function<void(qreal)> progress={});
}
