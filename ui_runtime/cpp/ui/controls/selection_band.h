#pragma once
#include <QObject>
#include <QPointer>
#include <QPoint>
#include <QItemSelection>
#include <QBasicTimer>
#include <QHash>
#include <QPersistentModelIndex>
#include <QEvent>
#include <QElapsedTimer>
#include <QAbstractItemView>
#include <functional>
#include "item_rename_gesture.h"
class QWidget;
class QMouseEvent;
class QAbstractButton;
class QWindow;

// One presentation/gesture owner; the native selection model retains identities.
class SelectionBand final : public QObject {
    Q_OBJECT
public:
    using NativeEdit = std::function<bool(const QModelIndex &,QAbstractItemView::EditTrigger)>;
    using NativeClick = std::function<void(QMouseEvent *)>;
    explicit SelectionBand(QAbstractItemView *view,NativeEdit nativeEdit,NativeClick nativeClick={},bool fileGestures=true);
    static void setFileManagerInteraction(QAbstractItemView *view,bool enabled);
    ~SelectionBand()override;
    bool dragging() const { return !m_band.isNull(); }
    bool pointerPressed()const{return m_pressed;}
    QModelIndex hoveredIndex()const{return m_view->property("filePointerIndex").value<QPersistentModelIndex>();}
    static void showDropTarget(QAbstractItemView *view, const QRect &area);
    static void clearDropTarget(QAbstractItemView *view);
    static QRect dropTargetRect(QAbstractItemView *view);
    static bool clickProjected(QAbstractItemView *view,const QModelIndex &index,QPoint point,Qt::KeyboardModifiers modifiers);
    static void trackPointer(QAbstractItemView *view,QPoint viewportPosition);
    static void commandPressed(QAbstractItemView *view,QAbstractButton *button,QMouseEvent *event);
    static void retireForNativeDrag(QAbstractItemView *view);
signals:
    void gestureFinished();
    void pointerHoverChanged(const QModelIndex &index);
protected:
    bool eventFilter(QObject *, QEvent *) override;
    void timerEvent(QTimerEvent *) override;
private:
    void clear();
    void clearRename();
    void redraw();
    void updatePointerHover(QPoint point);
    bool movePointer(QPoint point,Qt::MouseButtons buttons);
    Qt::CursorShape pointerShape(const QModelIndex &index,QPoint point) const;
    bool m_forwardingClick=false;
    QEvent::Type m_pressType=QEvent::MouseButtonPress;
    QAbstractItemView *m_view;
    QPointer<QWidget> m_viewport;
    QPointer<QWindow> m_pointerWindow;
    bool m_nativePointer=false;
    NativeEdit m_nativeEdit;
    NativeClick m_nativeClick;
    bool m_pendingRename=false;
    QPointer<QWidget> m_band;
    QPoint m_anchor, m_current, m_scrollOrigin;
    QPoint m_pointerPosition{-1,-1};
    bool m_pressed = false;
    QPointer<QAbstractButton> m_commandButton;
    bool m_commandGrab=false;
    bool m_commandSession=false,m_releasingGrab=false,m_transferringGrab=false;
    quint64 m_pressGeneration=0;
    bool m_fromEmpty = false;
    Qt::KeyboardModifiers m_modifiers;
    QItemSelection m_initial;
    QHash<QPersistentModelIndex,QRect> m_swept;
    QBasicTimer m_scrollTimer;
    QPersistentModelIndex m_toggle;
    QPersistentModelIndex m_disclosure;
    QPersistentModelIndex m_pressIndex;
    ItemRenameGesture m_renameGesture;
    bool m_renameReady=false;
    bool m_fileGestures=false;
};
