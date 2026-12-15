#include "segmented_control.h"
#include "action_button.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QPainter>
#include <QKeyEvent>
#include <QActionGroup>
#include <QHBoxLayout>

SegmentedControl::SegmentedControl(const QStringList &labels, QWidget *parent)
    : QWidget(parent), m_group(new QActionGroup(this)) {
  setObjectName("segmentedControl"); setProperty("scaleManaged", true);
  auto *layout = new QHBoxLayout(this); layout->setSizeConstraint(QLayout::SetFixedSize);
  const auto metrics = [this,layout] {
    const int inset = Theme::dp(3);
    layout->setContentsMargins(inset,inset,inset,inset);
    layout->setSpacing(Theme::dp(4));
    update();
  };
  connect(Theme::notifier(), &Theme::Notifier::scaleChanged, this, metrics);
  metrics();
  for (int index = 0; index < labels.size(); ++index) {
    auto *action = new QAction(labels[index], this); action->setCheckable(true); m_group->addAction(action);
    auto *button = new ActionButton(action, {}, 0, this, ActionButton::Appearance::Plain, ActionButton::Density::Segment);
    m_buttons.append(button);
    connect(action,&QAction::changed,button,[action,button] { button->setAppearance(action->isChecked() ? ActionButton::Appearance::Primary : ActionButton::Appearance::Plain); });
    button->installEventFilter(this);
    button->setObjectName("segment-" + QString::number(index)); layout->addWidget(button);
    connect(action, &QAction::triggered, this, [this, index] { setCurrentIndex(index);emit activated(index); });
  }
  setCurrentIndex(0);
}
void SegmentedControl::setLabel(int index, const QString &label) {
  if (auto *action = m_group->actions().value(index)) action->setText(label);
}
void SegmentedControl::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  PixelPaint::roundedSurface(painter,QRectF(rect()),Theme::actionRadius(),Theme::surface,Theme::buttonOutlineColor());
  const int selected=currentIndex();
  for(int index=1;index<m_buttons.size();++index){
    if(index==selected||index-1==selected)continue;
    const QRect first=m_buttons[index-1]->geometry(),second=m_buttons[index]->geometry();
    const bool forward=first.left()<second.left();
    const QRect &left=forward?first:second, &right=forward?second:first;
    const qreal x=(left.right()+1+right.left())/2.;
    const qreal center=QRectF(first).center().y();
    const int half=Theme::dp(6);
    PixelPaint::separator(painter,{x,center-half},{x,center+half},Theme::captionTabSeparatorColor());
  }
  if(m_selectionSlide.active())
    PixelPaint::roundedSurface(painter,m_selectionSlide.frame(),Theme::actionRadius(),Theme::primaryButtonFill(true,false,false));
}
void SegmentedControl::stopSelectionMotion(){
  m_selectionSlide.stop(this);
  for(auto *button:m_buttons)button->setBackgroundPaintedByParent(false);
}
void SegmentedControl::hideEvent(QHideEvent *event){
  stopSelectionMotion();
  QWidget::hideEvent(event);
}
bool SegmentedControl::eventFilter(QObject *watched,QEvent *event) {
  if(event->type()==QEvent::KeyPress) {
    auto *key=static_cast<QKeyEvent *>(event);
    int next=currentIndex();
    if(key->key()==Qt::Key_Right) ++next;
    else if(key->key()==Qt::Key_Left) --next;
    else if(key->key()==Qt::Key_Home) next=0;
    else if(key->key()==Qt::Key_End) next=m_group->actions().size()-1;
    else return QWidget::eventFilter(watched,event);
    const int count=m_group->actions().size();
    if(count) {
      next=(next+count)%count;
      m_group->actions()[next]->trigger();
      if(auto *button=findChild<QAbstractButton *>("segment-"+QString::number(next))) button->setFocus();
    }
    return true;
  }
  return QWidget::eventFilter(watched,event);
}
int SegmentedControl::currentIndex() const { return m_group->actions().indexOf(m_group->checkedAction()); }
void SegmentedControl::setCurrentIndex(int index) {
  if(index<0||index>=m_buttons.size())return;
  m_group->actions()[index]->setChecked(true);
  if(index==m_presentedIndex)return;
  const int previous=m_presentedIndex;
  m_presentedIndex=index;
  update();
  if(previous<0||!isVisible()||window()->isMinimized()){
    stopSelectionMotion();
    return;
  }
  for(auto *button:m_buttons)button->setBackgroundPaintedByParent(true);
  m_selectionSlide.start(this,"segmentSelectionMotion",m_buttons[previous]->geometry(),
      [this]{return QRectF(m_buttons[m_presentedIndex]->geometry());},[this]{stopSelectionMotion();});
}
