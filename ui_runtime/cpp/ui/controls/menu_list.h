#pragma once
#include <QListView>
#include <QPersistentModelIndex>
#include <QPointer>
#include <functional>
#include "item_rename_gesture.h"
class QAction;
// Weak icon commands on a standard command-model row; no per-row widget pool.
struct MenuRowActions { QList<QPointer<QAction>> commands; };
Q_DECLARE_METATYPE(MenuRowActions)

// Virtual popup rows share one visible editor; models retain plain metadata only.
class MenuList final : public QListView {
    Q_OBJECT
public:
    enum { SubmenuRole=Qt::UserRole+41, DecorationScaleRole=Qt::UserRole+42, SeparatorRole=Qt::UserRole+43, TrailingActionsRole=Qt::UserRole+44 };
    enum class SelectionPaintPolicy { Retained, TransientPointer };
    Q_ENUM(SelectionPaintPolicy)
    explicit MenuList(QWidget *parent=nullptr);
    void setModel(QAbstractItemModel *model)override;
    void setCommandModel(QAbstractItemModel *model,bool uniformRows=true);
    void withPreservedScroll(const std::function<void()> &mutation);
    void setSelectionPaintPolicy(SelectionPaintPolicy);
    SelectionPaintPolicy selectionPaintPolicy()const{return m_selectionPaintPolicy;}
    bool selectionPainted(const QModelIndex &)const;
    void setContextTarget(const QModelIndex &,QWidget *popup);
    void scrollTo(const QModelIndex &,ScrollHint hint=EnsureVisible)override;
    void releaseEditor();
    void activate(const QModelIndex &index);
    void holdEditor(const QModelIndex &index);
    void finishInlineEditor(const QModelIndex &index);
    void setInlineSubmission(QWidget *field,std::function<void()> submit);
    void setRenameHandler(std::function<bool(const QModelIndex &)> admits,std::function<void(const QModelIndex &)> rename);
    using QListView::edit;
    void setVisibleRowLimit(int rows){m_rowLimit=qBound(1,rows,20);updateGeometry();}
    void reconcilePointer(const QPoint &globalPosition);
    bool pointerOver(const QModelIndex &index) const {return m_hover==index;}
    void retainKeyboardSelection();
    void clearKeyboardSelection(){m_keyboardSelection=false;viewport()->update();}
    void setKeyboardAnchor(QWidget *editor){m_keyboardAnchor=editor;viewport()->update();}
    void reconcileKeyboardSelection(const QKeyEvent &);
    void setPending(bool pending);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override {return sizeHint();}
signals:
    void pointerEntered(const QModelIndex &index);
    void pointerRowChanged(const QModelIndex &index);
    void middleClicked(const QModelIndex &index);
protected:
    bool eventFilter(QObject *,QEvent *) override;
    bool edit(const QModelIndex &,EditTrigger,QEvent *)override;
    void mousePressEvent(QMouseEvent *)override;
    void mouseReleaseEvent(QMouseEvent *)override;
    void mouseMoveEvent(QMouseEvent *)override;
    void mouseDoubleClickEvent(QMouseEvent *)override;
    void keyPressEvent(QKeyEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void startDrag(Qt::DropActions)override;
private:
    QPointer<QWidget> m_keyboardAnchor;
    void updateScrollEdges();
    bool overScrollArrow(QPoint)const;
    void cancelPendingRename();
    void clearContextTarget();
    QWidget *m_topEdge=nullptr,*m_bottomEdge=nullptr;
    QPersistentModelIndex m_editor;
    QPersistentModelIndex m_hover;
    bool m_pending=false;
    bool m_reconcilingPointer=false;
    SelectionPaintPolicy m_selectionPaintPolicy=SelectionPaintPolicy::Retained;
    bool m_keyboardSelection=false;
    QPersistentModelIndex m_contextTarget;
    QPointer<QWidget> m_contextPopup;
    quint64 m_contextGeneration=0;
    bool m_heldEditor=false;
    bool m_retiringEditor=false;
    int m_rowLimit=18;
    QPointer<QWidget> m_inlineField;
    std::function<void()> m_inlineSubmit;
    bool m_inlineConsumedPress=false;
    Qt::MouseButton m_pressedButton=Qt::NoButton;
    QPersistentModelIndex m_middlePress;
    bool m_scrollConsumedPress=false,m_renameReady=false;
    ItemRenameGesture m_renameGesture;
    QPersistentModelIndex m_renamePress,m_nativeRename;
    QPoint m_renamePoint;
    std::function<bool(const QModelIndex &)> m_admitsRename;
    std::function<void(const QModelIndex &)> m_rename;
};
