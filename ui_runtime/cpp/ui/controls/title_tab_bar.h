#pragma once
#include <QWidget>
#include <QStringList>
#include <QPointer>
#include "file_drag_dwell.h"
#include <functional>
#include <utility>
#include "app_tool_tip.h"
#include "tool_tip_target.h"
class ActionButton;
class QVariantAnimation;
class QMimeData;
class FileDrop;

class TitleTabBar final:public QWidget,public ToolTipTarget {
    Q_OBJECT
public:
    explicit TitleTabBar(QWidget *parent=nullptr);
    ~TitleTabBar()override;
    void setTabs(const QStringList &,int current,const QStringList &toolTips={});
    void setLocked(bool);
    void setCloseByMiddle(bool);
    void setFileDropHandler(std::function<bool(int,const QMimeData *,Qt::DropAction,bool)> handler){m_fileDropHandler=std::move(handler);}
    bool closeByMiddle()const{return m_closeByMiddle;}
    bool isLocked()const{return m_locked;}
    bool pointerActivationActive()const{return m_pointerActivation;}
    int currentIndex()const{return m_current;}
    int count()const{return m_labels.size();}
    qint64 geometryBytes()const{return qint64(m_offsets.capacity()+m_fromOffsets.capacity()+m_toOffsets.capacity())*sizeof(qreal);}
    QRect tabRect(int index)const;
    QPainterPath surfacePath(int index,bool active)const;
    bool toolTipTarget(QPoint,QString &,QRect &)const override;
    void reconcilePointer(QPoint globalPosition,bool insideWindow=true);
    void setNativeInteractionActive(bool active);
    void setConnectionTarget(QWidget *target);
    void synchronizeConnection();
    QRect connectionGeometry()const;
    void paintConnection(QPainter &)const;
    QSize sizeHint()const override;
    QSize minimumSizeHint()const override;
signals:
    void layoutChanged();
    void currentChanged(int);
    void closeRequested(int);
    void tabMoved(int from,int to);
    void detachRequested(int index);
    void lockChanged(bool);
    void windowMoveRequested(QPoint pressGlobal);
    void windowMaximizeRequested();
    void windowSystemMenuRequested(QPoint globalPosition);
protected:
    void paintEvent(QPaintEvent *)override;
    void resizeEvent(QResizeEvent *)override;
    void mousePressEvent(QMouseEvent *)override;
    void mouseMoveEvent(QMouseEvent *)override;
    void mouseReleaseEvent(QMouseEvent *)override;
    void mouseDoubleClickEvent(QMouseEvent *)override;
    void contextMenuEvent(QContextMenuEvent *)override;
    void wheelEvent(QWheelEvent *)override;
    void keyPressEvent(QKeyEvent *)override;
    bool event(QEvent *)override;
    void leaveEvent(QEvent *)override;
    void dragEnterEvent(QDragEnterEvent *)override;
    void dragMoveEvent(QDragMoveEvent *)override;
    void dragLeaveEvent(QDragLeaveEvent *)override;
    void dropEvent(QDropEvent *)override;
    bool eventFilter(QObject *,QEvent *)override;
private:
    void arrange(bool reveal=false);
    int alignedAreaLeft()const;
    QRect visibleArea()const;
    void updateHover(QPoint);
    QRect tabContentRect(int index)const;
    QRect labelContentRect(int index)const;
    QRect closeRect(int index)const;
    QRectF tabBodyRect(int index)const;
    QRect layoutTabRect(int index)const;
    void clearGeometry(bool notify=true);
    void animateGeometry(const QVector<qreal> &offsets);
    void updateReorder(QPoint globalPosition);
    void placeClose();
    void allocateWidths();
    void revealCurrent();
    void paintContents(QPainter &)const;
    void paintOverflow(QPainter &,const std::function<void(QPainter &)> &)const;
    void paintActiveSurface(QPainter &,const QPainterPath &,const QPainterPath &)const;
    int tabAt(QPoint)const;
    void clearFileDragHover();
    FileDragDwell m_fileDragDwell;
    std::function<bool(int,const QMimeData *,Qt::DropAction,bool)> m_fileDropHandler;
    FileDrop *m_fileDropPreview=nullptr;
    QPoint m_fileDragPosition;
    int m_fileDragTab=-1;
    QStringList m_labels;
    QStringList m_toolTips;
    QVector<int> m_widths,m_preferredWidths;
    int m_minimumWidth=0;
    QVector<qreal> m_offsets,m_fromOffsets,m_toOffsets;
    QVariantAnimation *m_geometryAnimation=nullptr;
    QPointer<QWidget> m_connectionTarget,m_connection,m_dragPreview;
    QList<QPointer<QWidget>> m_connectionAncestors;
    int m_dragTarget=-1,m_dragOffset=0;
    QRect m_area;
    int m_current=-1,m_hover=-1,m_pressed=-1,m_offset=0,m_total=0;
    bool m_locked=true,m_dragging=false,m_pointerHeld=false,m_closeByMiddle=false,m_pointerInside=false;
    int m_middlePressed=-1;
    bool m_nativeInteractionActive=false;
    bool m_pointerActivation=false;
    bool m_pointerNeedsMotion=false;
    QPointF m_pressGlobal;
    QPointer<ActionButton> m_pressedButton;
    ActionButton *m_close=nullptr;
};
