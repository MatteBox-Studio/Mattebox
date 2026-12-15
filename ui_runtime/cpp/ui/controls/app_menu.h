#pragma once
#include <QMenu>
#include <QPointer>
#include <QHash>
#include <memory>
#include <functional>
#include <optional>
#include "pointer_input.h"
class QWidgetAction;
class MenuContentMetrics;
class QVBoxLayout;
class QDrag;
class QMimeData;
class MenuList;
class QScrollArea;

class AppMenu final : public QMenu {
public:
  explicit AppMenu(QWidget *parent = nullptr);
  ~AppMenu() override;
  AppMenu *addSubMenu(const QString &title);
  void setToggleAnchor(QWidget *anchor,QRect localRect={});
  QAction *exec(const QPoint &position,QAction *at=nullptr);
  void popup(const QPoint &position,QAction *at=nullptr);
  void setScreenAnchor(std::function<QPoint()> anchor);
  void setDropDownAnchor(QWidget *anchor,bool matchWidth=false);
  void setInputAnchor(QWidget *editor);
  static void retireInputPopup(QWidget *editor);
  // Only a contextual list opts in to consuming its own dismissal click.
  void setDismissalGuard(QWidget *source){m_dismissalGuard=source;}
  void setContentAnchor(QWidget *content,std::function<QRect()> row);
  // A contextual child of an editable popup may commit without dismissing it.
  void setRetainParentOnCommand(bool retain){m_retainParentOnCommand=retain;}
  AppMenu *parentMenu()const{return cascadeParent();}
  static QPoint anchoredPosition(QPoint anchor,QSize size,QRect available,int inset);
  void addContentWidget(QWidget *content,QWidgetAction *entry=nullptr);
  void addActionPair(QAction *first,QAction *second);
  QAction *presentCommand(QAction *action);
  void updateCommandArtwork(const QString &id,const QIcon &icon);
  void setActiveCommand(QAction *action);
  void refreshContentLayout();
  void setContentBusy(bool busy);
  void setMinimumContentWidth(int designWidth);
  void setRowOrder(const QStringList &order,std::function<void(QStringList)> changed);
  QStringList rowOrder()const;
  bool moveRow(const QString &id,const QString &before);
  QDrag *createRowDrag();
  QRect rowDropIndicatorRect()const;
  bool contentBusy() const{return m_contentBusy;}
  QRect bodyRect() const;
  static int shadowInset();
  static int contentInset();
  static int formContentInset();
  enum class ContentLayout { Rows, Form };
  QScrollArea *addScrollableContent(QWidget *content,int designWidth=0,ContentLayout kind=ContentLayout::Form);
  void refreshScrollableContent(QScrollArea *viewport);
  void beginScrollableTransition(QScrollArea *viewport);
  void setScrollableTransitionProgress(QScrollArea *viewport,qreal progress);
  static QVBoxLayout *contentLayout(QWidget *content,ContentLayout kind=ContentLayout::Rows);
  static QObject *deferredRequest(QWidget *host);

protected:
  bool event(QEvent *) override;
  bool eventFilter(QObject *,QEvent *) override;
  void actionEvent(QActionEvent *) override;
  void paintEvent(QPaintEvent *event) override;
  void showEvent(QShowEvent *) override;
  void hideEvent(QHideEvent *) override;
  void mousePressEvent(QMouseEvent *) override;
  void mouseReleaseEvent(QMouseEvent *) override;
  void mouseDoubleClickEvent(QMouseEvent *) override;
  void mouseMoveEvent(QMouseEvent *) override;
  void leaveEvent(QEvent *) override;
  void dragEnterEvent(QDragEnterEvent *)override;
  void dragMoveEvent(QDragMoveEvent *)override;
  void dragLeaveEvent(QDragLeaveEvent *)override;
  void dropEvent(QDropEvent *)override;
private:
  void beginContentMutation();
  void endContentMutation();
  int m_contentMutationDepth=0;
  void syncInputCursor(const QPoint &global);
  AppMenu *cascadeParent() const;
  void closeChainWithoutReplay();
  bool forwardOutsidePress(QMouseEvent *,QWidget *target);
  void completeCommand(QAction *action);
  QPointer<QAction> m_commandResult;
  void setAnchorActive(bool active);
  void refreshMetrics();
  void releaseContentWidthLimits();
  void reposition();
  QPoint positionForSize(QSize size)const;
  void reconcilePointer(const QPoint &globalPosition);
  bool containsPointerRoute(const QPoint &globalPosition) const;
  bool m_pointerSelection=false;
  bool m_retainParentOnCommand=false;
  bool m_commandDragArmed=false;
  Qt::MouseButton m_commandDragButton=Qt::NoButton;
  QPointer<QAction> m_commandDragOrigin;
  bool m_reconcilingPointer=false;
  std::function<void(QStringList)> m_orderChanged;
  PointerInput::DragGesture m_rowGesture;
  bool m_nativeRowDragExecuting=false,m_consumeRowDragRelease=false;
  QByteArray m_rowDragPayload;
  QPointer<QDrag> m_nativeRowDrag;
  QPointer<QWidget> m_rowDropIndicator;
  bool acceptsRowDrag(const QMimeData *)const;
  bool rowInsertion(QPoint,QString &,QRect &)const;
  void clearRowDrag(bool cancelNative=false);
  QPointer<QWidget> m_toggleAnchor;
  QPointer<QWidget> m_dropDownAnchor;
  bool m_matchAnchorWidth=false;
  QPointer<QWidget> m_inputAnchor;
  QPointer<QWidget> m_dismissalGuard;
  QPointer<MenuList> m_inputList;
  bool m_inputNavigating=false;
  bool m_inputPointerPressed=false;
    bool m_inputCursorOwned=false;
  QRect m_anchorRect;
  bool m_anchorActive=false;
  QHash<QWidget *,QPointer<QWidgetAction>> m_contentActions;
  QHash<QWidget *,QPointer<QScrollArea>> m_scrollContents;
  bool m_scrollLayoutQueued=false;
  QPointer<QScrollArea> m_transitionViewport;
  QRect m_transitionMenuOrigin;
  QSize m_transitionViewportOrigin,m_transitionViewportTarget;
  qreal m_transitionProgress=0;
  void queueScrollableLayout();
  QHash<QWidget *,QPair<int,int>> m_contentWidthLimits;
  bool m_refreshingContent=false;
  bool m_contentBusy=false;
  bool m_formContent=false;
  int m_minimumContentWidth=0;
  std::unique_ptr<MenuContentMetrics> m_metrics;
  QPointF m_anchorOffset;
  bool m_hasAnchorOffset=false;
  std::function<QPoint()> m_screenAnchor;
  QPoint m_screenPoint;
  std::optional<QPoint> m_popupBodyAnchor;
  QPointer<QWidget> m_contentAnchor;
  std::function<QRect()> m_contentRow;
  QRect cascadeRow()const;
  QRect cascadeLane()const;
};
