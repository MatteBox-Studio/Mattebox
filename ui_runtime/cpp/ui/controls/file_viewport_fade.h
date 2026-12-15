#pragma once
#include <QAbstractItemView>
class QHeaderView;
class QPainter;
class QRect;
class QWidget;
class QBoxLayout;
class QScrollArea;
namespace FileViewportFade {
void installPageEdges(QScrollArea *);
inline QRect bodyViewportRect(const QAbstractItemView *view){
  if(!view)return {};
  QRect body=view->viewport()->rect();const auto slot=view->property("fileBodySlot").toRect();
  if(slot.isValid())body.setBottom(view->viewport()->mapFrom(view,QPoint(0,slot.height())).y()-1);
  return body.intersected(view->viewport()->rect());
}
void insertView(QBoxLayout *,int,QAbstractItemView *,QWidget *footer);
void watchHeader(QHeaderView *);
void invalidateHeader(QAbstractItemView *);
void paintHeader(QPainter &,const QRect &,QHeaderView *);
void bindFooter(QWidget *,QAbstractItemView *);
}
