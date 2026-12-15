#pragma once
#include <QStringList>
#include <functional>
#include <memory>
#include <QList>
#include <QUrl>
#include <Qt>
class QObject;
class QMimeData;
class QDrag;
class QPixmap;
class QPoint;
class QWidget;
class QAbstractItemView;

// Shared read-only export contract; native targets consume ordinary file URLs.
class FileDragSource {
public:
  using Complete=std::function<void(QMimeData *)>;
  using Prepare=std::function<void(Complete)>;
  virtual ~FileDragSource()=default;
  virtual void prepareDragData(const QStringList &,Complete)=0;
  static QMimeData *promise(QObject *lifetime,QStringList formats,Prepare prepare);
  static QMimeData *files(const QList<QUrl> &,std::shared_ptr<void> lease);
  static std::shared_ptr<void> lease(const QMimeData *);
  static QDrag *createNativeDrag(QObject *,QMimeData *,const QPixmap &,const QPoint &);
  static QWidget *createPointerPreview(QWidget *,const QPixmap &,const QPoint &globalPosition);
  static Qt::DropAction executeNativeDrag(QDrag *,Qt::DropActions,Qt::DropAction preferred);
  // Qt item views retain their native model/MIME drag implementation while
  // sharing the same lifetime-safe pointer handoff as explicit native drags.
  static void runNativeDrag(QObject *source,const std::function<void()> &execute);
  static bool isNativeDragSource(const QWidget *view);
  static bool retireViewAfterDrag(QWidget *view);
  static void watchInactiveDrag(QAbstractItemView *view);
};
