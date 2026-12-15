#include "app_menu.h"
#include "file_drag_source.h"
#include "menu_list.h"
#include "smooth_scroll.h"
#include "scroll_style.h"
#include <QEnterEvent>
#include "popup_surface.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include "../theme/localized_text.h"
#include <QActionEvent>
#include <QApplication>
#include <QWindow>
#include "../theme/pixel_paint.h"
#include "../../windowing/window_shadow_paint.h"
#include "../../windowing/frameless_window.h"
#include <QPainter>
#include <QPainterPath>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QWidgetAction>
#include <QDrag>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QUuid>
#include <QLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QScreen>
#include <QKeySequence>
#include <QVector>
#include <algorithm>
#include <iterator>
#include "action_button.h"

namespace {
constexpr auto rowDragFormat="application/x-crf-menu-row";
class MenuDropIndicator final:public QWidget {
public:
  explicit MenuDropIndicator(QWidget *parent):QWidget(parent){
    setObjectName("menuDropIndicator");setAttribute(Qt::WA_TransparentForMouseEvents);setAttribute(Qt::WA_NoSystemBackground);
  }
protected:
  void paintEvent(QPaintEvent *)override{QPainter painter(this);ScrollStyle::paintMenuDropIndicator(painter,rect());}
};
class PendingMenuRequest final:public QObject {
  QPointer<QWidget> m_host;
public:
  explicit PendingMenuRequest(QWidget *host):QObject(host),m_host(host){qApp->installEventFilter(this);}
protected:
  bool eventFilter(QObject *object,QEvent *event)override{
    auto *widget=qobject_cast<QWidget *>(object);
    const bool hostHidden=widget&&m_host&&(widget==m_host||widget->isAncestorOf(m_host))&&event->type()==QEvent::Hide;
    if(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick||event->type()==QEvent::KeyPress||event->type()==QEvent::Wheel||hostHidden||
       (m_host&&object==m_host->window()&&event->type()==QEvent::WindowDeactivate)){
      setProperty("cancelled",true);qApp->removeEventFilter(this);deleteLater();
    }
    return false;
  }
};
}
QObject *AppMenu::deferredRequest(QWidget *host){return host?new PendingMenuRequest(host):nullptr;}

class MenuContentMetrics {
  struct Entry {
    QPointer<QObject> object;
    QSize minimum,maximum;
    QMargins margins;
    int spacing=-1;
    QSizeF baseMinimum,baseMaximum;
    QMarginsF baseMargins;
    qreal baseSpacing=-1;
  };
  QVector<Entry> m_entries;
  qreal m_factor=Theme::scaleFactor();
  void capture(QObject *object){
    auto found=std::find_if(m_entries.begin(),m_entries.end(),[object](const auto &entry){return entry.object==object;});
    if(found==m_entries.end()){m_entries.append(Entry{});found=std::prev(m_entries.end());found->object=object;}
    auto &entry=*found;
    if(auto *widget=qobject_cast<QWidget *>(object)){
      if(entry.minimum!=widget->minimumSize()||entry.baseMinimum.isEmpty()){
        entry.minimum=widget->minimumSize();entry.baseMinimum=QSizeF((QSizeF(entry.minimum)/m_factor).toSize());
      }
      if(entry.maximum!=widget->maximumSize()||entry.baseMaximum.isEmpty()){
        entry.maximum=widget->maximumSize();entry.baseMaximum=QSizeF((QSizeF(entry.maximum)/m_factor).toSize());
      }
    }
    auto *layout=qobject_cast<QLayout *>(object);
    const auto margins=layout?layout->contentsMargins():qobject_cast<QWidget *>(object)->contentsMargins();
    if(entry.margins!=margins||entry.baseMargins.isNull()){
      entry.margins=margins;entry.baseMargins=QMarginsF(qRound(margins.left()/m_factor),qRound(margins.top()/m_factor),qRound(margins.right()/m_factor),qRound(margins.bottom()/m_factor));
    }
    if(layout&&(entry.spacing!=layout->spacing()||entry.baseSpacing<0)){
      entry.spacing=layout->spacing();entry.baseSpacing=qRound(entry.spacing/m_factor);
    }
  }
public:
  void scale(const QList<QWidget *> &roots){
    m_entries.removeIf([](const auto &entry){return entry.object.isNull();});
    const auto collect=[&](auto &&self,QObject *object)->void{
      if(auto *widget=qobject_cast<QWidget *>(object))if(widget->property("scaleManaged").toBool())return;
      if(qobject_cast<QWidget *>(object)||qobject_cast<QLayout *>(object))capture(object);
      for(auto *child:object->children())self(self,child);
    };
    for(auto *root:roots)collect(collect,root);
    const auto factor=Theme::scaleFactor();
    const auto margins=[factor](QMarginsF value){return QMargins(qRound(value.left()*factor),qRound(value.top()*factor),qRound(value.right()*factor),qRound(value.bottom()*factor));};
    for(auto &entry:m_entries)if(entry.object){
      if(auto *widget=qobject_cast<QWidget *>(entry.object.data())){
          const qreal fontBase=widget->property("baseFontPixels").isValid()?widget->property("baseFontPixels").toReal():widget->font().pixelSize()/factor;
        if(fontBase>0){
          const int role=qMax(1,qRound(fontBase));widget->setProperty("baseFontPixels",role);
          widget->setFont(Theme::font(role,widget->font().weight()));
        }
        const auto maximum=entry.maximum;
        entry.minimum=(entry.baseMinimum*factor).toSize();
        entry.maximum=QSize(maximum.width()==QWIDGETSIZE_MAX?QWIDGETSIZE_MAX:qRound(entry.baseMaximum.width()*factor),
                             maximum.height()==QWIDGETSIZE_MAX?QWIDGETSIZE_MAX:qRound(entry.baseMaximum.height()*factor));
        if(roots.contains(widget)&&qobject_cast<QScrollArea *>(widget)){
          const auto available=widget->screen()->availableGeometry().size()-QSize(
              2*(AppMenu::shadowInset()+AppMenu::contentInset()),2*(AppMenu::shadowInset()+Theme::dp(7)));
          for(int axis=0;axis<2;++axis){
            int &minimum=axis?entry.minimum.rheight():entry.minimum.rwidth();
            int &limit=axis?entry.maximum.rheight():entry.maximum.rwidth();
            const int bound=qMax(1,axis?available.height():available.width());
            if(minimum==limit)minimum=limit=qMin(minimum,bound);
          }
        }
        widget->setMinimumSize(entry.minimum);widget->setMaximumSize(entry.maximum);
        entry.margins=margins(entry.baseMargins);widget->setContentsMargins(entry.margins);widget->updateGeometry();
      }else if(auto *layout=qobject_cast<QLayout *>(entry.object.data())){
        entry.margins=margins(entry.baseMargins);layout->setContentsMargins(entry.margins);
        if(entry.baseSpacing>=0){entry.spacing=qRound(entry.baseSpacing*factor);layout->setSpacing(entry.spacing);}
        layout->invalidate();
      }
    }
    m_factor=factor;
  }
};

class MenuCommandRow final:public QWidget {
public:
  MenuCommandRow(AppMenu *menu,QAction *first,QAction *second,QAction *source=nullptr):QWidget(menu),m_menu(menu),m_source(source?source:first){
    auto *layout=new QHBoxLayout(this);layout->setContentsMargins(0,Theme::menuRowInset(),0,Theme::menuRowInset());layout->setSpacing(Theme::dp(Theme::controlSpacing));
    QAction *actions[]{first,second};
    for(int i=0;i<2;++i){
      if(!actions[i])continue;
      m_commands[i]=actions[i];
      m_buttons[i]=new ActionButton(actions[i],actions[i]->property("glyph").toString(),0,this,
          actions[i]->property("destructiveCommand").toBool()?ActionButton::Appearance::Danger:ActionButton::Appearance::Plain);m_buttons[i]->setFlexibleWidth(true);
      m_buttons[i]->setMenuGlyphFitting();
      m_buttons[i]->setLeadingAligned(true);m_buttons[i]->setToolTipsEnabled(false);
      m_buttons[i]->installEventFilter(this);layout->addWidget(m_buttons[i],1);
    }
    setAttribute(Qt::WA_OpaquePaintEvent);setFocusPolicy(Qt::StrongFocus);
    const auto focus=[this,first=QPointer<QAction>(first),second=QPointer<QAction>(second)]{
      const bool one=first&&first->isEnabled(),two=second&&second->isEnabled();
      setEnabled(one||two);setFocusProxy(one?m_buttons[0]:m_buttons[1]);
    };
    connect(first,&QAction::changed,this,focus);if(second)connect(second,&QAction::changed,this,focus);focus();
  }
  void setBeforeTrigger(const std::function<void(QAction *)> &callback){for(int i=0;i<2;++i)if(m_buttons[i])m_buttons[i]->setBeforeTrigger([callback,command=m_commands[i]]{if(command)callback(command);});}
  QAction *keyboardCommand()const{for(int i=0;i<2;++i)if(m_buttons[i]&&m_buttons[i]->hasFocus()&&m_commands[i]&&m_commands[i]->isEnabled())return m_commands[i];for(const auto &command:m_commands)if(command&&command->isEnabled())return command;return nullptr;}
  void updateArtwork(const QIcon &icon){if(m_commands[0]&&!m_commands[1])m_commands[0]->setIcon(icon);}
  ActionButton *button(int slot=0)const{return m_buttons[slot];}
  QPixmap dragPreview(){
    QPixmap preview((QSizeF(size())*devicePixelRatioF()).toSize());preview.setDevicePixelRatio(devicePixelRatioF());preview.fill(Qt::transparent);
    QPainter painter(&preview);PixelPaint::menuRow(painter,Theme::menuRowBounds(rect()),true,false,PixelPaint::RowSpacing::Menu);
    for(auto *button:m_buttons)if(button)painter.drawPixmap(button->pos(),button->dragPreview());return preview;
  }
  bool needsIconColumn()const{
    for(const auto &command:m_commands)
      if(command&&(!command->icon().isNull()||!command->property("glyph").toString().isEmpty()||command->property("reserveMenuIconSlot").toBool()))return true;
    return false;
  }
  bool containsCommand(QAction *action)const{return m_source==action||m_commands[0]==action||m_commands[1]==action;}
  void setIconColumn(bool enabled){if(m_iconColumn==enabled)return;m_iconColumn=enabled;for(auto *button:m_buttons)if(button)button->setGlyphSlotEnabled(enabled&&!m_commands[1]);}
  void setSubmenu(AppMenu *menu,int slot=0){m_submenu=menu;m_submenuSlot=slot;}
  void setMenuEntry(QAction *action){m_entry=action;}
protected:
  void paintEvent(QPaintEvent *)override{QPainter painter(this);painter.fillRect(rect(),Theme::surface);}
  bool eventFilter(QObject *object,QEvent *event)override{
    const bool canOpen=m_submenu&&m_buttons[m_submenuSlot]->isEnabled()&&m_submenu->menuAction()->isEnabled();
    auto *button=qobject_cast<QAbstractButton *>(object);
    const bool submenuButton=m_submenu&&button==m_buttons[m_submenuSlot];
    if(submenuButton&&(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick)){
      if(static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton){
        if(canOpen&&m_menu)m_menu->setActiveCommand(m_entry);
        event->accept();return true;
      }
    }
    if(m_menu&&m_entry&&button&&event->type()==QEvent::Enter&&button->isEnabled())m_menu->setActiveCommand(m_submenu&&!submenuButton?nullptr:m_entry.data());
    if(event->type()==QEvent::KeyPress){
      auto *key=static_cast<QKeyEvent *>(event);
      if(submenuButton&&(key->key()==Qt::Key_Right||key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter||key->key()==Qt::Key_Space)){
        if(canOpen&&m_menu)m_menu->setActiveCommand(m_entry);return true;
      }
      if(key->key()==Qt::Key_Left||key->key()==Qt::Key_Right){
        const int target=(key->key()==Qt::Key_Right)!=isRightToLeft()?1:0;
        if(m_buttons[target]&&m_buttons[target]->isEnabled())m_buttons[target]->setFocus(Qt::OtherFocusReason);
        return true;
      }
      if((key->key()==Qt::Key_Up||key->key()==Qt::Key_Down)&&m_menu){
        m_menu->setFocus(Qt::OtherFocusReason);
        QKeyEvent forwarded(QEvent::KeyPress,key->key(),key->modifiers(),key->text(),key->isAutoRepeat(),key->count());
        QApplication::sendEvent(m_menu,&forwarded);return true;
      }
    }
    return QWidget::eventFilter(object,event);
  }
private:QPointer<AppMenu> m_menu,m_submenu;QPointer<QAction> m_entry,m_commands[2],m_source;ActionButton *m_buttons[2]{};bool m_iconColumn=false;int m_submenuSlot=0;
};

AppMenu::AppMenu(QWidget *parent) : QMenu(parent) {
  SmoothScroll::installMenu(this);
  setObjectName("appMenu");
  setProperty("sharedMenuSurface",true);
  setProperty("themeMenuText",true);
  setPalette(Theme::palette(this));
  PopupSurface::prepare(this);
  PopupSurface::trackHover(this);
  QApplication::setEffectEnabled(Qt::UI_AnimateMenu,false);
  QApplication::setEffectEnabled(Qt::UI_FadeMenu,false);
  connect(this,&QMenu::aboutToHide,this,[this]{
    if(m_transitionViewport){
      auto *viewport=m_transitionViewport.data();m_transitionViewport.clear();
      viewport->setFixedSize(m_transitionViewportTarget);
    }
    setAnchorActive(false);
  });
  connect(this,&QMenu::aboutToShow,this,[this]{if(m_screenAnchor)m_screenPoint=m_screenAnchor();});
  m_metrics=std::make_unique<MenuContentMetrics>();
  if(dynamic_cast<AppMenu *>(parent))parent->installEventFilter(this);
  refreshMetrics();
  connect(ThemeAppearance::instance(),&ThemeAppearance::changed,this,[this]{
    setPalette(Theme::palette(this));
    refreshMetrics();
  });
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{
    releaseContentWidthLimits();m_metrics->scale(m_contentActions.keys());refreshMetrics();refreshContentLayout();reposition();
  });
}
void AppMenu::setMinimumContentWidth(int designWidth){m_minimumContentWidth=qMax(0,designWidth);refreshMetrics();refreshContentLayout();}
void AppMenu::refreshMetrics(){
  setFont(Theme::font(Theme::bodyFontPixels()));
  if(m_dropDownAnchor&&m_matchAnchorWidth)setFixedWidth(m_dropDownAnchor->width()+2*shadowInset());
  else {setMaximumWidth(QWIDGETSIZE_MAX);setMinimumWidth(qMax(Theme::dp(200),Theme::dp(m_minimumContentWidth)+2*shadowInset()));}
  // Embedded TextInput owns its rounded fill; do not let the inherited
  // stylesheet paint a cached rectangular native panel over it.
  setStyleSheet(QStringLiteral(
      "QLineEdit[sharedRoundedInput=\"true\"] { background: transparent; border: none; }"
      "QMenu[sharedMenuSurface=\"true\"] { background: transparent; border: none; padding: %2px %3px; color: palette(window-text); }"
      "QMenu[sharedMenuSurface=\"true\"]::item { padding: %6px %7px; margin: %8px 0; border-radius: %9px; background: transparent; color: %11; }"
      "QMenu[sharedMenuSurface=\"true\"]::item:checkable { padding-left: %5px; }"
      "QMenu[sharedMenuSurface=\"true\"]::indicator { width: %4px; height: %4px; }"
      "QMenu[sharedMenuSurface=\"true\"]::item:selected { background: palette(highlight); color: %11; }"
      "QMenu[sharedMenuSurface=\"true\"]::item:disabled { color: %1; }"
      "QMenu[sharedMenuSurface=\"true\"]::right-arrow { width: %10px; height: %10px; }"
      "QMenu[sharedMenuSurface=\"true\"]::separator { height: 1px; background: transparent; margin: 6px 12px; }")
      .arg(Theme::disabledTextColor().name()).arg(shadowInset()+(m_formContent?contentInset():Theme::dp(7))).arg(shadowInset()+contentInset())
      .arg(Theme::menuCheckSlot()).arg(Theme::menuCheckTextPadding())
      .arg(Theme::menuItemVerticalPadding()).arg(Theme::dp(18)).arg(Theme::dp(1)).arg(Theme::actionRadius()).arg(Theme::dp(16))
      .arg(Theme::menuEnabledTextColor().name()));
}
void AppMenu::actionEvent(QActionEvent *event){
  QMenu::actionEvent(event);
  if(event->type()==QEvent::ActionAdded){
    auto *action=event->action();action->setText(UiText::text(action->text()));
    action->setToolTip(UiText::text(action->toolTip()));
  }
  if(isVisible()&&!m_refreshingContent)refreshContentLayout();
}
void AppMenu::beginContentMutation(){
  ++m_contentMutationDepth;
}
void AppMenu::endContentMutation(){
  if(--m_contentMutationDepth==0)refreshContentLayout();
}
void AppMenu::addContentWidget(QWidget *content,QWidgetAction *entry){
  beginContentMutation();const auto commit=qScopeGuard([this]{endContentMutation();});
  if(content->property("sharedMenuForm").toBool()&&!m_formContent){m_formContent=true;refreshMetrics();}
  content->setFont(Theme::font(Theme::settingsFontPixels()));
  auto *action=entry?entry:new QWidgetAction(this);action->setDefaultWidget(content);
  m_contentActions.insert(content,action);content->installEventFilter(this);
  connect(content,&QObject::destroyed,this,[this,content]{m_contentActions.remove(content);m_contentWidthLimits.remove(content);});
  for(auto *widget:content->findChildren<QWidget *>())
    if(!widget->testAttribute(Qt::WA_SetFont))widget->setFont(content->font());
  m_metrics->scale(m_contentActions.keys());
  addAction(action);
  refreshContentLayout();
}
QScrollArea *AppMenu::addScrollableContent(QWidget *content,int designWidth,ContentLayout kind){
  auto *viewport=new QScrollArea(this);viewport->setFrameShape(QFrame::NoFrame);viewport->setWidgetResizable(true);
  if(kind==ContentLayout::Form){
    viewport->setAlignment(Qt::AlignHCenter|Qt::AlignTop);
    // During a shrink the resizable scroll widget can still be taller than
    // its replacement form. Keep that surplus below the form's layout.
    if(auto *layout=content->layout())layout->setAlignment(Qt::AlignTop);
  }
  viewport->setWidget(content);
  // QScrollArea::setWidget turns this on even when the content constructor
  // disabled it. Embedded forms inherit the menu field, never an opaque panel.
  content->setAutoFillBackground(false);viewport->viewport()->setAutoFillBackground(false);
  viewport->setProperty("menuScrollDesignWidth",designWidth);
  viewport->setProperty("sharedMenuForm",kind==ContentLayout::Form);
  if(kind==ContentLayout::Form)content->setProperty("entryPositionManagedByHost",true);
  m_scrollContents.insert(content,viewport);content->installEventFilter(this);
  connect(content,&QObject::destroyed,this,[this,content]{m_scrollContents.remove(content);});
  refreshScrollableContent(viewport);addContentWidget(viewport);return viewport;
}
void AppMenu::queueScrollableLayout(){
  if(m_scrollLayoutQueued)return;
  m_scrollLayoutQueued=true;
  QMetaObject::invokeMethod(this,[this]{
    m_scrollLayoutQueued=false;
    for(const auto &viewport:m_scrollContents)if(viewport)refreshScrollableContent(viewport);
  },Qt::QueuedConnection);
}
void AppMenu::refreshScrollableContent(QScrollArea *viewport){
  if(!viewport||viewport->parentWidget()!=this||!viewport->widget())return;
  auto *content=viewport->widget();if(content->layout())content->layout()->activate();
  const auto available=viewport->screen()->availableGeometry();
  const int width=viewport->property("menuScrollDesignWidth").toInt();
  const auto requested=width>0?Theme::dp(width):qMax(content->minimumSizeHint().width(),content->sizeHint().width());
  const auto preferred=qMin(content->maximumWidth(),requested);
  const QSize target(qMax(1,qMin(preferred,available.width()-Theme::dp(24))),qMax(1,qMin(content->sizeHint().height(),available.height()-Theme::dp(32))));
  if(m_transitionViewport==viewport){
    m_transitionViewportTarget=target;
    if(viewport->property("sharedMenuForm").toBool()){
      viewport->horizontalScrollBar()->setValue(0);
      viewport->verticalScrollBar()->setValue(0);
    }
  }
  else viewport->setFixedSize(target);
  refreshContentLayout();
}
void AppMenu::beginScrollableTransition(QScrollArea *viewport){
  if(!isVisible()||!viewport||viewport->parentWidget()!=this)return;
  m_transitionViewport=viewport;m_transitionMenuOrigin=geometry();
  m_transitionViewportOrigin=viewport->size();m_transitionViewportTarget=viewport->size();m_transitionProgress=0;
}
void AppMenu::setScrollableTransitionProgress(QScrollArea *viewport,qreal progress){
  if(!viewport||m_transitionViewport!=viewport)return;
  m_transitionProgress=qBound(qreal(0),progress,qreal(1));
  const auto blend=[this](int from,int to){return qRound(from+(to-from)*m_transitionProgress);};
  viewport->setFixedSize(blend(m_transitionViewportOrigin.width(),m_transitionViewportTarget.width()),
                         blend(m_transitionViewportOrigin.height(),m_transitionViewportTarget.height()));
  if(viewport->property("sharedMenuForm").toBool()){
    viewport->horizontalScrollBar()->setValue(0);
    viewport->verticalScrollBar()->setValue(0);
  }
  if(m_transitionProgress>=1)m_transitionViewport.clear();
  refreshContentLayout();
}
void AppMenu::addActionPair(QAction *first,QAction *second){
  if(!first||!second)return;
  beginContentMutation();const auto commit=qScopeGuard([this]{endContentMutation();});
  removeAction(first);removeAction(second);
  auto *entry=new QWidgetAction(this);auto *row=new MenuCommandRow(this,first,second);
  for(auto *command:{first,second})if(command->parent()==this)command->setParent(entry);
  entry->setProperty("sharedCommandRow",true);
  entry->setProperty("menuRowId",first->objectName()+"+"+second->objectName());
  row->setMenuEntry(entry);
  QAction *commands[]{first,second};
  for(int slot=0;slot<2;++slot)if(auto *child=dynamic_cast<AppMenu *>(commands[slot]->menu())){
    row->setSubmenu(child,slot);row->button(slot)->setTrailingGlyph("chevron-right");
    connect(commands[slot],&QAction::changed,child,[child,command=commands[slot]]{if(!command->isEnabled())child->close();});
  }
  const auto enabled=[row,entry]{entry->setEnabled(row->isEnabled());};
  connect(first,&QAction::changed,entry,enabled);connect(second,&QAction::changed,entry,enabled);enabled();
  row->setBeforeTrigger([guard=QPointer<AppMenu>(this)](QAction *command){if(guard&&!command->menu())guard->completeCommand(command);});
  connect(entry,&QAction::triggered,this,[this,row,entry]{if(QPointer<QAction> command=row->keyboardCommand()){if(command->menu()){setActiveCommand(entry);return;}completeCommand(command);if(command)command->trigger();}});
  addContentWidget(row,entry);
  for(int slot=0;slot<2;++slot)if(auto *child=dynamic_cast<AppMenu *>(commands[slot]->menu()))
    child->setContentAnchor(row,[row,slot]{return row->button(slot)->geometry();});
}
QAction *AppMenu::presentCommand(QAction *action){
  if(!action)return action;
  for(auto *content:m_contentActions.keys())if(auto *row=dynamic_cast<MenuCommandRow *>(content);row&&row->containsCommand(action))return action;
  const QPointer<QAction> source=action;
  beginContentMutation();const auto commit=qScopeGuard([this]{endContentMutation();});
  action->setProperty("sharedCommandRow",true);removeAction(action);
  auto *child=dynamic_cast<AppMenu *>(action->menu());QWidgetAction *entry=nullptr;
  if(child){
    entry=new QWidgetAction(this);entry->setText(action->text());entry->setObjectName(action->objectName());
    entry->setIcon(action->icon());entry->setData(action->data());entry->setToolTip(action->toolTip());entry->setEnabled(action->isEnabled());
    for(const auto &name:action->dynamicPropertyNames())entry->setProperty(name.constData(),action->property(name.constData()));
    entry->setMenu(child);action=entry;
  }
  if(!entry)entry=new QWidgetAction(this);
  if(source&&source!=entry&&source->parent()==this)source->setParent(entry);
  else if(source&&source!=entry)connect(entry,&QObject::destroyed,source,[source]{
    if(source)source->setProperty("sharedCommandRow",false);
  });
  auto *row=new MenuCommandRow(this,action,nullptr,source);
  entry->setProperty("sharedCommandRow",true);
  entry->setProperty("menuRowId",action->objectName().isEmpty()?action->data().toString():action->objectName());
  row->setMenuEntry(entry);
  const auto enabled=[this,row,entry,action]{
    if(entry&&entry!=action){entry->setEnabled(action->isEnabled());entry->setVisible(action->isVisible());}
    row->setVisible(actions().contains(entry)&&entry->isVisible());
  };
  connect(action,&QAction::changed,entry,enabled);
  if(child){
    row->setSubmenu(child);
    row->button()->setTrailingGlyph("chevron-right");
    connect(action,&QAction::triggered,this,[this,action]{setActiveCommand(action);});
    connect(action,&QAction::changed,child,[child,action]{if(!action->isEnabled())child->close();});
  }else{
    row->setBeforeTrigger([guard=QPointer<AppMenu>(this)](QAction *command){if(guard)guard->completeCommand(command);});
    connect(entry,&QAction::triggered,this,[this,command=QPointer<QAction>(action)]{if(command&&command->isEnabled()){completeCommand(command);if(command)command->trigger();}});
  }
  addContentWidget(row,entry);
  if(child)child->setContentAnchor(row,[row]{return row->rect();});
  enabled();
  return action;
}
void AppMenu::updateCommandArtwork(const QString &id,const QIcon &icon){
  if(id.isEmpty()||icon.isNull())return;
  for(auto it=m_contentActions.cbegin();it!=m_contentActions.cend();++it){
    if(!it.value()||it.value()->property("menuRowId").toString()!=id)continue;
    if(auto *row=dynamic_cast<MenuCommandRow *>(it.key()))row->updateArtwork(icon);
    return;
  }
}
QStringList AppMenu::rowOrder()const{
  const auto entries=actions();int separator=0;
  QStringList result;for(int i=0;i<entries.size();++i){auto *action=entries[i];
    if(action->isSeparator()&&action->property("menuRowId").toString().isEmpty()){
      QString anchor="end";for(int next=i+1;next<entries.size();++next)if(!entries[next]->isSeparator()&&!entries[next]->property("menuRowId").toString().isEmpty()){anchor=entries[next]->property("menuRowId").toString();break;}
      action->setProperty("menuRowId",QString("@separator:%1:%2").arg(anchor).arg(separator++));
    }
    const auto id=action->property("menuRowId").toString();if(!id.isEmpty())result.append(id);
  }return result;
}
void AppMenu::setRowOrder(const QStringList &order,std::function<void(QStringList)> changed){
  beginContentMutation();const QPointer<AppMenu> mutationOwner=this;
  const auto commit=qScopeGuard([mutationOwner]{if(mutationOwner)mutationOwner->endContentMutation();});
  m_orderChanged={};
  installEventFilter(this);
  for(auto *widget:findChildren<QWidget *>())if(widget->window()==this)widget->installEventFilter(this);
  rowOrder();auto sorted=actions();auto resolved=order;
  // Legacy saved orders omit divider identities. Admit each missing divider at
  // its natural boundary once; subsequent drops persist the exact boundary.
  for(int i=0;i<sorted.size();++i)if(sorted[i]->isSeparator()){
    const auto id=sorted[i]->property("menuRowId").toString();if(resolved.contains(id))continue;
    int position=resolved.size();for(int next=i+1;next<sorted.size();++next){const int found=resolved.indexOf(sorted[next]->property("menuRowId").toString());if(found>=0){position=found;break;}}
    resolved.insert(position,id);
  }
  std::stable_sort(sorted.begin(),sorted.end(),[&resolved](const auto *a,const auto *b){
    const int one=resolved.indexOf(a->property("menuRowId").toString()),two=resolved.indexOf(b->property("menuRowId").toString());
    return (one<0?resolved.size():one)<(two<0?resolved.size():two);
  });
  const QPointer<AppMenu> lifetime=this;const auto minimum=minimumSize(),maximum=maximumSize();
  {
    // QMenu resizes on EACH native ActionRemoved/ActionAdded event. The action
    // graph must commit as one layout transaction, including its native shadow.
    const auto restore=qScopeGuard([lifetime,minimum,maximum]{if(lifetime){lifetime->setMinimumSize(minimum);lifetime->setMaximumSize(maximum);}});
    if(isVisible())setFixedSize(size());
    QAction *before=nullptr;for(auto it=sorted.crbegin();it!=sorted.crend();++it){insertAction(before,*it);if(!lifetime)return;before=*it;}
  }
  m_orderChanged=std::move(changed);setAcceptDrops(bool(m_orderChanged));refreshContentLayout();
}
bool AppMenu::moveRow(const QString &id,const QString &before){
  QAction *source=nullptr,*target=nullptr;
  for(auto *action:actions()){
    const auto key=action->property("menuRowId").toString();if(key==id)source=action;if(!before.isEmpty()&&key==before)target=action;
  }
  if(!source||source->isSeparator()||source==target||(!before.isEmpty()&&!target))return false;
  auto order=rowOrder();order.removeOne(id);
  order.insert(before.isEmpty()?order.size():order.indexOf(before),id);
  // Dividers are independent persistent boundaries, never attached to a row.
  setRowOrder(order,m_orderChanged);
  if(m_orderChanged)m_orderChanged(rowOrder());return true;
}
QDrag *AppMenu::createRowDrag(){
  if(m_nativeRowDrag)return m_nativeRowDrag;
  auto *action=qobject_cast<QAction *>(m_rowGesture.target());
  if(!m_orderChanged||!action||!actions().contains(action))return nullptr;
  auto *entry=qobject_cast<QWidgetAction *>(action);auto *row=entry?dynamic_cast<MenuCommandRow *>(entry->defaultWidget()):nullptr;
  if(!row||row->size().isEmpty()||row->width()*qreal(row->height())*devicePixelRatioF()*devicePixelRatioF()>512*1024)return nullptr;
  for(auto *button:findChildren<QAbstractButton *>())if(auto *command=dynamic_cast<ActionButton *>(button))command->cancelActivation();
  for(auto *action:actions())if(auto *child=dynamic_cast<AppMenu *>(action->menu()))child->close();
  m_rowDragPayload=QUuid::createUuid().toRfc4122();m_rowGesture.begin();
  auto *data=new QMimeData;data->setData(rowDragFormat,m_rowDragPayload);
  const auto hotSpot=m_rowGesture.origin()-row->pos();
  auto *drag=FileDragSource::createNativeDrag(row,data,row->dragPreview(),QPoint(qBound(0,hotSpot.x(),row->width()-1),qBound(0,hotSpot.y(),row->height()-1)));
  const auto generation=m_rowGesture.generation();
  m_nativeRowDrag=drag;connect(drag,&QObject::destroyed,this,[this,generation]{if(m_rowGesture.generation()==generation)clearRowDrag();});return drag;
}
bool AppMenu::acceptsRowDrag(const QMimeData *data)const{
  return m_orderChanged&&m_rowGesture.active()&&actions().contains(qobject_cast<QAction *>(m_rowGesture.target()))&&data&&
      !m_rowDragPayload.isEmpty()&&data->data(rowDragFormat)==m_rowDragPayload;
}
bool AppMenu::rowInsertion(QPoint point,QString &before,QRect &indicator)const{
  if(!bodyRect().contains(point))return false;
  QAction *last=nullptr;
  for(auto *action:actions()){
    if(!action->isVisible()||action->property("menuRowId").toString().isEmpty())continue;
    const auto rect=actionGeometry(action);if(rect.isEmpty()||!bodyRect().intersects(rect))continue;last=action;
    if(point.y()<=rect.center().y()){
      before=action->property("menuRowId").toString();indicator=QRect(rect.left(),rect.top(),rect.width(),1);return true;
    }
  }
  if(!last)return false;const auto rect=actionGeometry(last);before.clear();indicator=QRect(rect.left(),rect.bottom()+1,rect.width(),1);return true;
}
QRect AppMenu::rowDropIndicatorRect()const{return m_rowDropIndicator&&m_rowDropIndicator->isVisible()?m_rowDropIndicator->geometry():QRect();}
void AppMenu::clearRowDrag(bool cancelNative){
  if(cancelNative&&m_nativeRowDragExecuting&&m_nativeRowDrag)QDrag::cancel();
  if(m_rowDropIndicator){delete m_rowDropIndicator.data();m_rowDropIndicator=nullptr;}
  m_rowDragPayload.clear();m_rowGesture.clear();m_nativeRowDrag=nullptr;
}
void AppMenu::dragEnterEvent(QDragEnterEvent *event){if(acceptsRowDrag(event->mimeData())){event->setDropAction(Qt::MoveAction);event->accept();}else event->ignore();}
void AppMenu::dragMoveEvent(QDragMoveEvent *event){
  QString before;QRect indicator;
  if(!acceptsRowDrag(event->mimeData())||!rowInsertion(event->position().toPoint(),before,indicator)){
    if(m_rowDropIndicator)m_rowDropIndicator->hide();event->ignore();return;
  }
  if(!m_rowDropIndicator)m_rowDropIndicator=new MenuDropIndicator(this);
  m_rowDropIndicator->setGeometry(indicator);m_rowDropIndicator->show();m_rowDropIndicator->raise();
  event->setDropAction(Qt::MoveAction);event->accept();
}
void AppMenu::dragLeaveEvent(QDragLeaveEvent *event){if(m_rowDropIndicator)m_rowDropIndicator->hide();event->accept();}
void AppMenu::dropEvent(QDropEvent *event){
  if(!acceptsRowDrag(event->mimeData())){event->ignore();return;}
  QString before;QRect indicator;
  const bool valid=acceptsRowDrag(event->mimeData())&&rowInsertion(event->position().toPoint(),before,indicator);
  const auto source=m_rowGesture.target()?m_rowGesture.target()->property("menuRowId").toString():QString();
  clearRowDrag();m_consumeRowDragRelease=true;
  if(valid){const auto global=mapToGlobal(event->position().toPoint());moveRow(source,before);PopupSurface::reconcileContentHover(this,global);reconcilePointer(global);event->setDropAction(Qt::MoveAction);event->accept();}else event->ignore();
}
void AppMenu::setActiveCommand(QAction *action){
  if(action&&(!actions().contains(action)||!action->isEnabled()))action=nullptr;
  const auto target=action?action->menu():nullptr;
  for(auto *entry:actions())if(auto *child=dynamic_cast<AppMenu *>(entry->menu());child&&child!=target&&child->isVisible())child->close();
  QMenu::setActiveAction(action);
}
void AppMenu::refreshContentLayout(){
  if(m_refreshingContent||m_contentMutationDepth)return;
  QScopedValueRollback<bool> refreshing(m_refreshingContent,true);
  bool iconColumn=false;
  for(auto *action:actions())if(action->isVisible()&&!action->icon().isNull())iconColumn=true;
  for(auto *content:m_contentActions.keys())if(auto *row=dynamic_cast<MenuCommandRow *>(content);row&&row->isVisibleTo(this)&&row->needsIconColumn())iconColumn=true;
  for(auto *content:m_contentActions.keys())if(auto *row=dynamic_cast<MenuCommandRow *>(content))row->setIconColumn(iconColumn);
  const bool constrained=m_dropDownAnchor&&m_matchAnchorWidth;
  if(!constrained)releaseContentWidthLimits();
  for(auto it=m_contentActions.cbegin();it!=m_contentActions.cend();++it){
    if(!it.value())continue;
    auto *content=it.key();
    if(constrained){
      // QMenu measures QWidgetAction hints independently of its fixed outer
      // width. Bound the native content before it computes first-frame rects.
      if(!m_contentWidthLimits.contains(content))m_contentWidthLimits.insert(content,{content->minimumWidth(),content->maximumWidth()});
      const auto original=m_contentWidthLimits.value(content);
      const int available=qMax(0,m_dropDownAnchor->width()-2*contentInset());
      content->setMinimumWidth(qMin(original.first,available));content->setMaximumWidth(qMin(original.second,available));
      content->resize(qMin(content->width(),available),content->height());
      if(content->layout())content->layout()->setGeometry(content->rect());
    }
    for(auto *view:content->findChildren<QAbstractItemView *>())view->doItemsLayout();
    if(content->layout())content->layout()->activate();
    const auto hint=content->sizeHint().expandedTo(content->minimumSizeHint()).boundedTo(content->maximumSize());
    if(it.value()->property("contentSizeHint").toSize()==hint)continue;
    it.value()->setProperty("contentSizeHint",hint);
    // QMenu caches QWidgetAction geometry. Notify its normal action-layout
    // owner when embedded content changes, before requesting the new size.
    QActionEvent changed(QEvent::ActionChanged,it.value());actionEvent(&changed);
  }
  // QMenu's action layout owns popup size. QWidget::adjustSize applies a
  // two-thirds-screen cap without resizing embedded scrollable content.
  if(!m_transitionViewport)resize(sizeHint());
  // A late action can move a QWidgetAction without changing the popup size.
  // Keep its widget on the same rectangle that QMenu uses for hit testing.
  for(auto it=m_contentActions.cbegin();it!=m_contentActions.cend();++it){
    if(!it.value()||!it.value()->isVisible())continue;
    const auto bounds=actionGeometry(it.value());
    if(bounds.isValid())it.key()->setGeometry(bounds);
  }
  update();
  reposition();
}
void AppMenu::releaseContentWidthLimits(){
  const auto limits=std::exchange(m_contentWidthLimits,{});
  for(auto it=limits.cbegin();it!=limits.cend();++it)if(m_contentActions.contains(it.key())){
    it.key()->setMinimumWidth(it.value().first);it.key()->setMaximumWidth(it.value().second);
  }
}
void AppMenu::setContentBusy(bool busy){
  if(m_contentBusy==busy)return;m_contentBusy=busy;setProperty("sharedContentBusy",busy);
  if(busy)for(auto *button:findChildren<QAbstractButton *>())if(button->window()==window()&&button->isDown()){
    if(auto *command=dynamic_cast<ActionButton *>(button))command->cancelActivation();else button->setDown(false);
  }
}
void AppMenu::syncInputCursor(const QPoint &global){
  if(!m_inputAnchor)return;
  const bool overInput=m_inputAnchor->rect().contains(m_inputAnchor->mapFromGlobal(global));
  const bool overToggle=m_toggleAnchor&&m_toggleAnchor->rect().contains(m_toggleAnchor->mapFromGlobal(global));
  if(overInput||overToggle||m_inputPointerPressed){
    const auto desired=overToggle&&!m_inputPointerPressed?m_toggleAnchor->cursor():m_inputAnchor->cursor();
    if(!m_inputCursorOwned||cursor()!=desired)setCursor(desired);m_inputCursorOwned=true;
  }else if(m_inputCursorOwned){unsetCursor();m_inputCursorOwned=false;}
}
bool AppMenu::eventFilter(QObject *object,QEvent *event){
  if(isVisible()){
    const auto *pointerRecipient=qobject_cast<QWidget *>(object);
    const bool popupPointerRoute=object==windowHandle()||(pointerRecipient&&pointerRecipient->window()==this);
    if(auto *mouse=dynamic_cast<QMouseEvent *>(event);mouse&&!PointerInput::isForwarded(event)&&
       (object==this||object==windowHandle())&&
       !(m_inputAnchor&&m_inputAnchor->rect().contains(m_inputAnchor->mapFromGlobal(mouse->globalPosition().toPoint())))&&
       !(m_toggleAnchor&&m_toggleAnchor->rect().contains(m_toggleAnchor->mapFromGlobal(mouse->globalPosition().toPoint())))&&
       !m_inputPointerPressed){
      const auto point=mapFromGlobal(mouse->globalPosition().toPoint());
      auto *target=bodyRect().contains(point)?actionAt(point):nullptr;
      if(event->type()==QEvent::MouseButtonPress&&(mouse->button()==Qt::LeftButton||mouse->button()==Qt::RightButton)){
        m_commandDragArmed=bodyRect().contains(point)&&!qobject_cast<QWidgetAction *>(target);
        m_commandDragButton=m_commandDragArmed?mouse->button():Qt::NoButton;m_commandDragOrigin=m_commandDragArmed?target:nullptr;
        if(m_commandDragArmed){mouse->accept();return true;}
      }else if(event->type()==QEvent::MouseMove&&m_commandDragButton!=Qt::NoButton&&mouse->buttons().testFlag(m_commandDragButton)){
        if(target&&target->isEnabled()&&!target->isSeparator())setActiveAction(target);
      }else if(event->type()==QEvent::MouseButtonRelease&&mouse->button()==m_commandDragButton){
        const bool armed=m_commandDragArmed;
        m_commandDragArmed=false;m_commandDragButton=Qt::NoButton;m_commandDragOrigin.clear();
        if(armed&&target&&target->isEnabled()&&!target->isSeparator()){
          if(target->menu()){setActiveAction(target);target->menu()->popup(mapToGlobal(actionGeometry(target).topRight()));}
          else {const QPointer<QAction> command=target;completeCommand(target);if(command)command->trigger();}
          mouse->accept();return true;
        }
        if(armed||qobject_cast<QWidgetAction *>(target)){mouse->accept();return true;}
      }
    }
    if(event->type()==QEvent::ContextMenu&&!PointerInput::isForwarded(event)&&m_inputAnchor&&
       popupPointerRoute&&QApplication::activePopupWidget()==this){
      auto *context=static_cast<QContextMenuEvent *>(event);
      if(m_inputAnchor->rect().contains(m_inputAnchor->mapFromGlobal(context->globalPos()))){
        const QPointer<QWidget> editor=m_inputAnchor;
        QContextMenuEvent forwarded(context->reason(),editor->mapFromGlobal(context->globalPos()),context->globalPos(),context->modifiers());
        PointerInput::forwardEvent(editor,&forwarded);event->accept();return true;
      }
    }
    if(auto *mouse=dynamic_cast<QMouseEvent *>(event);mouse&&!PointerInput::isForwarded(event)&&
       (m_inputAnchor||m_toggleAnchor)&&popupPointerRoute&&QApplication::activePopupWidget()==this){
      const auto global=mouse->globalPosition();
      const bool overInput=m_inputAnchor&&m_inputAnchor->rect().contains(m_inputAnchor->mapFromGlobal(global.toPoint()));
      const bool overToggle=m_toggleAnchor&&m_toggleAnchor->rect().contains(m_toggleAnchor->mapFromGlobal(global.toPoint()));
      syncInputCursor(global.toPoint());
      if(overInput&&!overToggle&&event->type()==QEvent::MouseButtonPress&&mouse->button()==Qt::RightButton)
        return forwardOutsidePress(mouse,m_inputAnchor);
      if(m_inputAnchor&&(m_inputPointerPressed||(overInput&&!overToggle))){
        if(event->type()==QEvent::MouseButtonPress&&mouse->button()==Qt::LeftButton)m_inputPointerPressed=true;
        if(event->type()==QEvent::MouseButtonRelease)m_inputPointerPressed=false;
        syncInputCursor(global.toPoint());
        const QPointer<QWidget> editor=m_inputAnchor;
        QMouseEvent forwarded(mouse->type(),global-QPointF(editor->mapToGlobal(QPoint())),global,
            mouse->button(),mouse->buttons(),mouse->modifiers(),mouse->pointingDevice());
        forwarded.setTimestamp(mouse->timestamp());
        PointerInput::forwardEvent(editor,&forwarded);event->accept();return true;
      }
    }
    const bool editorInput=event->type()==QEvent::KeyPress||event->type()==QEvent::KeyRelease||
        event->type()==QEvent::ShortcutOverride||event->type()==QEvent::InputMethod||event->type()==QEvent::InputMethodQuery;
    auto *recipient=qobject_cast<QWidget *>(object);
    if(editorInput&&!PointerInput::isForwarded(event)&&m_inputAnchor&&recipient&&(recipient==m_inputAnchor||recipient->window()==this)&&
       (recipient==m_inputAnchor||(!qobject_cast<QLineEdit *>(recipient)&&!qobject_cast<QAbstractButton *>(recipient)&&!qobject_cast<QAbstractSpinBox *>(recipient)))){
      const bool fromEditor=recipient==m_inputAnchor;
      MenuList *list=m_inputList&&m_inputList->isVisible()?m_inputList.data():nullptr;
      if(event->type()==QEvent::KeyPress){
        const QPointer<AppMenu> lifetime=this;auto *key=static_cast<QKeyEvent *>(event);const int code=key->key();const QPointer<QWidget> editor=m_inputAnchor;
        const bool composing=editor->property("sharedInputComposing").toBool();
        const bool listRecipient=list&&(recipient==list||list->isAncestorOf(recipient));
        if(!composing&&(code==Qt::Key_Up||code==Qt::Key_Down)&&!listRecipient){
          m_inputNavigating=false;if(list)list->clearKeyboardSelection();
          if(!fromEditor&&editor){PointerInput::forwardEvent(editor,event);return true;}
          return false;
        }
        if(!composing&&list&&list->model()->rowCount()>0&&
           (code==Qt::Key_Up||code==Qt::Key_Down||((code==Qt::Key_Return||code==Qt::Key_Enter)&&m_inputNavigating))){
          m_inputNavigating=true;list->retainKeyboardSelection();PointerInput::forwardEvent(list,event);event->accept();return true;
        }
        if(!composing&&(code==Qt::Key_Escape||code==Qt::Key_Return||code==Qt::Key_Enter))close();
        if(!lifetime){if(!fromEditor&&editor)PointerInput::forwardEvent(editor,event);return !fromEditor||!editor;}
        if(!key->text().isEmpty()||code==Qt::Key_Backspace||code==Qt::Key_Delete||code==Qt::Key_Left||code==Qt::Key_Right||code==Qt::Key_Home||code==Qt::Key_End||
           key->matches(QKeySequence::Paste)||key->matches(QKeySequence::Cut)||key->matches(QKeySequence::Undo)||key->matches(QKeySequence::Redo)||key->matches(QKeySequence::SelectAll)){
          m_inputNavigating=false;if(list)list->clearKeyboardSelection();
        }
        if(!fromEditor&&editor){PointerInput::forwardEvent(editor,event);return true;}
      }else if(!fromEditor&&(event->type()==QEvent::KeyRelease||event->type()==QEvent::ShortcutOverride||event->type()==QEvent::InputMethod||event->type()==QEvent::InputMethodQuery)){
        const QPointer<QWidget> editor=m_inputAnchor;
        if(event->type()==QEvent::InputMethod){m_inputNavigating=false;if(list)list->clearKeyboardSelection();}
        if(editor){PointerInput::forwardEvent(editor,event);return true;}
      }
    }
    if(m_orderChanged)if(auto *mouse=dynamic_cast<QMouseEvent *>(event)){
      auto *widget=qobject_cast<QWidget *>(object);
      auto *receiverMenu=widget?dynamic_cast<AppMenu *>(widget->window()):nullptr;
      while(receiverMenu&&receiverMenu!=this)receiverMenu=receiverMenu->cascadeParent();
      if(widget&&(widget->window()==this||
          (receiverMenu==this&&bodyRect().contains(mapFromGlobal(mouse->globalPosition().toPoint())))||
          (m_rowGesture.target()&&containsPointerRoute(mouse->globalPosition().toPoint())))){
        const auto point=mapFromGlobal(mouse->globalPosition().toPoint());
        if(event->type()==QEvent::MouseButtonPress&&mouse->button()==Qt::LeftButton){
          m_consumeRowDragRelease=false;
          auto *action=actionAt(point);m_rowGesture.press(action&&!action->isSeparator()&&!action->property("menuRowId").toString().isEmpty()?action:nullptr,point);
        }else if(event->type()==QEvent::MouseMove&&m_rowGesture.target()&&(mouse->buttons()&Qt::LeftButton)){
           if(m_rowGesture.thresholdReached(QPoint(m_rowGesture.origin().x(),point.y()))){
             const QPointer<AppMenu> guard(this);QPointer<QDrag> drag=createRowDrag();
             if(drag){
               if(const auto request=property("contextRequestStarted").toLongLong();request)
                 qInfo("file-context-command request=%lld result=row-drag",request);
               m_nativeRowDragExecuting=true;FileDragSource::executeNativeDrag(drag,Qt::MoveAction,Qt::MoveAction);
               if(guard){m_nativeRowDragExecuting=false;clearRowDrag();m_consumeRowDragRelease=true;reconcilePointer(PopupSurface::pointerPosition());}
               mouse->accept();return true;
             }
          }
          if(m_rowGesture.active()){mouse->accept();return true;}
        }else if(event->type()==QEvent::MouseButtonRelease&&mouse->button()==Qt::LeftButton){
          m_rowGesture.clear();
          if(m_consumeRowDragRelease){m_consumeRowDragRelease=false;mouse->accept();return true;}
        }
      }
    }
    if(dynamic_cast<QMouseEvent *>(event)||dynamic_cast<QEnterEvent *>(event))reconcilePointer(PopupSurface::pointerPositionForEvent(event));
    else if(event->type()==QEvent::Leave&&object==this){
      PopupSurface::reconcileAnchorHover(this);
      for(auto *child:findChildren<QMenu *>())if(child->isVisible()){
        PopupSurface::reconcileAnchorHover(child);
      }
      reconcilePointer(PopupSurface::pointerPosition());
    }else if(event->type()==QEvent::KeyPress){
      auto *widget=qobject_cast<QWidget *>(object);
      if(widget&&(widget==this||isAncestorOf(widget))){
        m_pointerSelection=false;
        for(auto *child:findChildren<QListView *>())
          if(auto *view=dynamic_cast<MenuList *>(child))view->reconcileKeyboardSelection(*static_cast<QKeyEvent *>(event));
      }
    }
    auto *widget=qobject_cast<QWidget *>(object);
    if(m_contentBusy&&widget&&widget->window()==window()&&(widget==this||isAncestorOf(widget))){
      bool command=widget==this;
      for(auto *parent=widget;parent&&parent!=this;parent=parent->parentWidget())
        if(qobject_cast<QAbstractButton *>(parent)||qobject_cast<QAbstractSpinBox *>(parent)||qobject_cast<QLineEdit *>(parent)){command=true;break;}
      bool block=false;
      if(command){
        if(auto *mouse=dynamic_cast<QMouseEvent *>(event))
          block=event->type()!=QEvent::MouseMove&&bodyRect().contains(mapFromGlobal(mouse->globalPosition().toPoint()));
        else if(auto *key=dynamic_cast<QKeyEvent *>(event)){
          const auto code=key->key();
          block=code!=Qt::Key_Escape&&code!=Qt::Key_Tab&&code!=Qt::Key_Backtab
            &&!(widget==this&&(code==Qt::Key_Up||code==Qt::Key_Down||code==Qt::Key_Left||code==Qt::Key_Right))
            &&!key->matches(QKeySequence::Copy)&&!key->matches(QKeySequence::SelectAll);
        }else block=event->type()==QEvent::ContextMenu;
      }
      if(block){
        if(auto *button=dynamic_cast<ActionButton *>(widget))button->cancelActivation();
        event->accept();return true;
      }
    }
  }
  if(object==parentWidget()&&cascadeParent()&&
     (event->type()==QEvent::Move||event->type()==QEvent::Resize))reposition();
  if(m_dropDownAnchor&&(object==m_dropDownAnchor||object==m_dropDownAnchor->window())&&
     (event->type()==QEvent::Move||event->type()==QEvent::Resize||event->type()==QEvent::LayoutRequest)){
    refreshMetrics();refreshContentLayout();
  }
  if(event->type()==QEvent::LayoutRequest&&m_contentActions.contains(qobject_cast<QWidget *>(object)))
    refreshContentLayout();
  if(event->type()==QEvent::LayoutRequest&&m_scrollContents.contains(qobject_cast<QWidget *>(object)))queueScrollableLayout();
  if((object==m_toggleAnchor||object==(m_toggleAnchor?m_toggleAnchor->window():nullptr))&&
     (event->type()==QEvent::Move||event->type()==QEvent::Resize||event->type()==QEvent::LayoutRequest))reposition();
  return QMenu::eventFilter(object,event);
}
bool AppMenu::containsPointerRoute(const QPoint &point)const{
  const auto body=bodyRect().translated(mapToGlobal(QPoint()));
  if(body.contains(point))return true;
  for(auto *action:actions()){
    auto *child=dynamic_cast<AppMenu *>(action->menu());
    if(!child||!child->isVisible())continue;
    if(child->containsPointerRoute(point))return true;
    if(activeAction()!=action&&!child->m_contentAnchor)continue;
    const auto target=child->bodyRect().translated(child->mapToGlobal(QPoint()));
    const auto row=child->cascadeRow().translated(mapToGlobal(QPoint()));
    const bool right=target.center().x()>body.center().x();
    const int left=right?body.right()+1:target.right()+1;
    const int end=right?target.left()-1:body.left()-1;
    const int top=qMin(row.top(),target.top()),bottom=qMax(row.bottom(),target.bottom());
    if(end>=left&&QRect(left,top,end-left+1,bottom-top+1).contains(point))return true;
  }
  return false;
}
void AppMenu::reconcilePointer(const QPoint &globalPosition){
  if(m_reconcilingPointer)return;
  const QScopedValueRollback<bool> transaction(m_reconcilingPointer,true);
  if(!PopupSurface::acceptsPointer(this,globalPosition)){
    m_pointerSelection=true;
    for(auto *widget:findChildren<QListView *>())if(widget->window()==this)
      if(auto *view=dynamic_cast<MenuList *>(widget))view->reconcilePointer(globalPosition);
    PopupSurface::reconcileContentHover(this,globalPosition);return;
  }
  if(bodyRect().contains(mapFromGlobal(globalPosition))){
    QList<QPointer<AppMenu>> retiring;
    for(auto *action:actions())if(auto *child=dynamic_cast<AppMenu *>(action->menu());child&&child->isVisible()&&
        !child->cascadeLane().contains(mapFromGlobal(globalPosition)))retiring.append(child);
    for(const auto &child:retiring)if(child)child->close();
  }
  for(auto *widget:findChildren<QListView *>())if(widget->window()==this)
    if(auto *view=dynamic_cast<MenuList *>(widget))view->reconcilePointer(globalPosition);
  PopupSurface::reconcileContentHover(this,globalPosition);
  if(containsPointerRoute(globalPosition)){m_pointerSelection=true;return;}
  if(m_pointerSelection){
    m_pointerSelection=false;
    auto *root=this;
    while(auto *parent=root->cascadeParent())root=parent;
    const bool insideChain=root->isVisible()&&root->containsPointerRoute(globalPosition);
    if(!insideChain){
      // SelectedFromAPI clears QMenu's action without retiring its submenu.
      // Snapshot before close signals; retire descendants, never this root.
      QList<QPointer<AppMenu>> retiring;
      for(auto *widget:findChildren<QMenu *>())
        if(auto *menu=dynamic_cast<AppMenu *>(widget);menu&&menu->isVisible()){
          auto *root=menu;
          while(auto *parent=root->cascadeParent())root=parent;
          if(root==this)retiring.prepend(menu);
        }
      for(const auto &menu:retiring)if(menu&&menu->isVisible())menu->close();
    }
    setActiveAction(nullptr);update();
  }
}
AppMenu::~AppMenu(){
  qApp->removeEventFilter(this);
  // Derived maps retire before QWidget destroys the nested scroll content.
  // Disconnect its destruction/layout route while those maps still exist.
  for(auto *content:m_scrollContents.keys()){
    content->removeEventFilter(this);disconnect(content,nullptr,this,nullptr);
  }
  m_scrollContents.clear();
  for(auto *content:m_contentActions.keys()){
    content->removeEventFilter(this);disconnect(content,nullptr,this,nullptr);
  }
  setAnchorActive(false);
}
int AppMenu::shadowInset(){return Theme::dp(28);}
int AppMenu::contentInset(){return Theme::dp(6);}
int AppMenu::formContentInset(){return Theme::dp(4);}
QVBoxLayout *AppMenu::contentLayout(QWidget *content,ContentLayout kind){
  if(!content||content->layout())qFatal("AppMenu content layout requires an empty content widget");
  const bool form=kind==ContentLayout::Form;content->setProperty("sharedMenuForm",form);
  auto *layout=new QVBoxLayout(content);const int inset=form?formContentInset():0;layout->setContentsMargins(inset,inset,inset,inset);
  layout->setSpacing(Theme::dp(Theme::controlSpacing));return layout;
}
QRect AppMenu::bodyRect() const{return rect().adjusted(shadowInset(),shadowInset(),-shadowInset(),-shadowInset());}
void AppMenu::setAnchorActive(bool active){
  if(cascadeParent()||m_anchorActive==active)return;
  m_anchorActive=active;
  if(auto *button=dynamic_cast<ActionButton *>(m_toggleAnchor.data()))button->setPopupActive(active);
}
void AppMenu::popup(const QPoint &position,QAction *at){
  QElapsedTimer elapsed;elapsed.start();
  m_popupBodyAnchor=position;
  QPoint origin=position-QPoint(shadowInset(),shadowInset());
  if(m_toggleAnchor){
    m_anchorOffset=QPointF(position-m_toggleAnchor->mapToGlobal(QPoint(0,m_toggleAnchor->height())))/Theme::scaleFactor();
    m_hasAnchorOffset=true;
    for(const auto &viewport:m_scrollContents){
      if(viewport&&viewport->property("sharedMenuForm").toBool()){
        // Use the same anchor and screen clamp before the native popup
        // opens and when its form changes size.
        origin=positionForSize(sizeHint());
        break;
      }
    }
  }
  QMenu::popup(origin,at);
  if(qEnvironmentVariableIsSet("FRAME_DIAG_POPUP_TIMING"))
    qInfo("popup-open class=%s elapsed_ms=%lld",metaObject()->className(),static_cast<long long>(elapsed.elapsed()));
}
void AppMenu::setScreenAnchor(std::function<QPoint()> anchor){m_screenAnchor=std::move(anchor);}
void AppMenu::setDropDownAnchor(QWidget *anchor,bool matchWidth){
  releaseContentWidthLimits();
  if(anchor&&anchor->parentWidget()&&anchor->parentWidget()->layout())anchor->parentWidget()->layout()->activate();
  m_dropDownAnchor=anchor;m_matchAnchorWidth=matchWidth;refreshMetrics();refreshContentLayout();
}
void AppMenu::setInputAnchor(QWidget *editor){
  m_inputAnchor=editor;m_inputNavigating=false;m_inputPointerPressed=false;setFocusPolicy(editor?Qt::NoFocus:Qt::StrongFocus);setFocusProxy(isVisible()?editor:nullptr);
  m_inputList.clear();
  for(auto *list:findChildren<MenuList *>())if(list->window()==this&&!list->isHidden()){
    list->setKeyboardAnchor(editor);if(editor&&!m_inputList)m_inputList=list;
  }
}
void AppMenu::retireInputPopup(QWidget *editor){
  auto *menu=dynamic_cast<AppMenu *>(QApplication::activePopupWidget());
  if(menu&&menu->m_inputAnchor==editor)menu->closeChainWithoutReplay();
}
QPoint AppMenu::anchoredPosition(QPoint anchor,QSize size,QRect available,int inset){
  // Align the painted body, not its transparent shadow, with the click.
  const QSize body(qMax(1,size.width()-2*inset),qMax(1,size.height()-2*inset));
  int x=anchor.x();
  if(x+body.width()>available.right()+1)x=anchor.x()-body.width();
  int y=anchor.y();
  if(y+body.height()>available.bottom()+1)y=anchor.y()-body.height();
  return QPoint(qBound(available.left(),x,qMax(available.left(),available.right()+1-body.width()))-inset,
                qBound(available.top(),y,qMax(available.top(),available.bottom()+1-body.height()))-inset);
}
AppMenu *AppMenu::cascadeParent()const{
  auto *parent=dynamic_cast<AppMenu *>(parentWidget());
  if(!parent)return nullptr;
  for(auto *action:parent->actions())if(action->menu()==this)return parent;
  return nullptr;
}
void AppMenu::setContentAnchor(QWidget *content,std::function<QRect()> row){
  m_contentAnchor=content;m_contentRow=std::move(row);
  if(auto *parent=dynamic_cast<AppMenu *>(parentWidget())){
    if(auto *embedded=parent->m_contentActions.value(content).data()){
      embedded->setMenu(this);menuAction()->setVisible(true);
    }else{
      menuAction()->setVisible(false);if(!parent->actions().contains(menuAction()))parent->addAction(menuAction());
    }
  }
}
QRect AppMenu::cascadeRow()const{
  if(auto *parent=cascadeParent()){
    if(m_contentAnchor&&m_contentRow){const auto row=m_contentRow();return QRect(m_contentAnchor->mapTo(parent,row.topLeft()),row.size());}
    return parent->actionGeometry(menuAction());
  }return {};
}
QRect AppMenu::cascadeLane()const{
  auto row=cascadeRow();
  if(auto *parent=cascadeParent();parent&&!row.isEmpty()){
    row.setLeft(parent->bodyRect().left());row.setRight(parent->bodyRect().right());
  }
  return row;
}
QPoint AppMenu::positionForSize(QSize desired)const{
  if(m_dropDownAnchor){
    return anchoredPosition(m_dropDownAnchor->mapToGlobal(QPoint(0,m_dropDownAnchor->height())),desired,m_dropDownAnchor->screen()->availableGeometry(),shadowInset());
  }
  const int inset=shadowInset();
  const QSize bodySize=desired-QSize(2*inset,2*inset);
  const auto clampBody=[inset,bodySize](QPoint point,const QRect &available){
    point.setX(qBound(available.left(),point.x(),qMax(available.left(),available.right()+1-bodySize.width())));
    point.setY(qBound(available.top(),point.y(),qMax(available.top(),available.bottom()+1-bodySize.height())));
    return point-QPoint(inset,inset);
  };
  if(auto *parent=cascadeParent();parent&&parent->isVisible()&&isVisible()){
    // Attach painted bodies, not the two transparent shadow rectangles.
    const QRect body(parent->mapToGlobal(parent->bodyRect().topLeft()),parent->bodyRect().size());
    const QRect row=cascadeRow();
    const QRect available=parent->screen()->availableGeometry();
    const int gap=Theme::dp(4);
    const int right=body.right()+1+gap,left=body.left()-gap-bodySize.width();
    const bool rightFits=right+bodySize.width()<=available.right()+1,leftFits=left>=available.left();
    bool openLeft=parent->layoutDirection()==Qt::RightToLeft;
    if(openLeft&&!leftFits&&rightFits)openLeft=false;
    else if(!openLeft&&!rightFits&&leftFits)openLeft=true;
    return clampBody({openLeft?left:right,parent->mapToGlobal(row.topLeft()).y()},available);
  }
  if(m_screenAnchor||(!m_toggleAnchor&&m_popupBodyAnchor)){
    const QPoint anchor=m_screenAnchor?m_screenPoint:*m_popupBodyAnchor;
    auto *target=QGuiApplication::screenAt(anchor);
    return anchoredPosition(anchor,desired,(target?target:screen())->availableGeometry(),inset);
  }
  if(!m_toggleAnchor||!m_hasAnchorOffset)return pos();
  const QPoint anchor=m_toggleAnchor->mapToGlobal(QPoint(0,m_toggleAnchor->height()))+
      (m_anchorOffset*Theme::scaleFactor()).toPoint();
  return clampBody(anchor,m_toggleAnchor->screen()->availableGeometry());
}
void AppMenu::reposition(){
  if(!isVisible())return;
  if(!m_transitionViewport){move(positionForSize(size()));return;}
  const QSize target=m_transitionMenuOrigin.size()+m_transitionViewportTarget-m_transitionViewportOrigin;
  const QPoint point=positionForSize(target);
  const auto blend=[this](int from,int to){return qRound(from+(to-from)*m_transitionProgress);};
  setGeometry(blend(m_transitionMenuOrigin.x(),point.x()),blend(m_transitionMenuOrigin.y(),point.y()),
              blend(m_transitionMenuOrigin.width(),target.width()),blend(m_transitionMenuOrigin.height(),target.height()));
}
void AppMenu::showEvent(QShowEvent *event){
  setAttribute(Qt::WA_NoMouseReplay,false);
  if(m_inputAnchor)setFocusProxy(m_inputAnchor);
  PopupSurface::trackHover(this);qApp->installEventFilter(this);m_pointerSelection=false;
  m_inputNavigating=false;if(m_inputAnchor)for(auto *list:findChildren<MenuList *>())if(list->window()==this)list->clearKeyboardSelection();
  if(!m_toggleAnchor)m_toggleAnchor=ActionButton::currentTrigger();
  if(!m_toggleAnchor)if(auto *menu=cascadeParent()){
    m_toggleAnchor=menu->m_toggleAnchor;m_anchorRect=menu->m_anchorRect;
  }
  QMenu::showEvent(event);
  // QWidget delivers showEvent before mapping the native window. Replace
  // Qt's full-window clamp with body placement before the first visible frame.
  reposition();
  syncInputCursor(PopupSurface::pointerPosition());
  setAnchorActive(true);
  if(windowHandle())windowHandle()->setProperty("instantPopupSurface",true);
}
bool AppMenu::event(QEvent *event){
  if(event->type()==QEvent::Close||
      (event->type()==QEvent::KeyPress&&static_cast<QKeyEvent *>(event)->key()==Qt::Key_Escape))
    setAnchorActive(false);
  return QMenu::event(event);
}
void AppMenu::setToggleAnchor(QWidget *anchor,QRect localRect){
  if(m_toggleAnchor){m_toggleAnchor->removeEventFilter(this);m_toggleAnchor->window()->removeEventFilter(this);}
  m_toggleAnchor=anchor;m_anchorRect=localRect;
  if(anchor){anchor->installEventFilter(this);anchor->window()->installEventFilter(this);}
}
QAction *AppMenu::exec(const QPoint &position,QAction *at){
  if(auto *button=ActionButton::currentTrigger())setToggleAnchor(button);
  const QRect anchorRect=m_toggleAnchor?(m_anchorRect.isValid()?m_anchorRect:m_toggleAnchor->rect()):QRect();
  const QPoint origin=m_toggleAnchor?
      m_toggleAnchor->mapToGlobal(anchorRect.bottomLeft()+QPoint(0,Theme::dp(4))):position;
  if(m_toggleAnchor){
    m_anchorOffset=QPointF(origin-m_toggleAnchor->mapToGlobal(QPoint(0,m_toggleAnchor->height())))/Theme::scaleFactor();
    m_hasAnchorOffset=true;
  }
  m_popupBodyAnchor=origin;
  m_commandResult.clear();
  QPointer<AppMenu> guard(this);
  QAction *result=QMenu::exec(origin-QPoint(shadowInset(),shadowInset()),at);
  return guard&&m_commandResult?m_commandResult.data():result;
}
void AppMenu::completeCommand(QAction *action){
  if(const auto request=property("contextRequestStarted").toLongLong();request){
    QElapsedTimer clock;clock.start();
    qInfo("file-context-command request=%lld stage=activation elapsed-ms=%lld",request,clock.msecsSinceReference()-request);
  }
  if(m_retainParentOnCommand&&cascadeParent()){
    m_commandResult=action;setAttribute(Qt::WA_NoMouseReplay,true);close();return;
  }
  for(AppMenu *menu=this;menu;menu=menu->cascadeParent())menu->m_commandResult=action;
  closeChainWithoutReplay();
}
void AppMenu::closeChainWithoutReplay(){
  QList<QPointer<AppMenu>> chain;
  for(AppMenu *menu=this;menu;menu=menu->cascadeParent()){
    menu->setAttribute(Qt::WA_NoMouseReplay,true);chain.append(menu);
  }
  for(const auto &menu:chain)if(menu){
    menu->close();
  }
}
bool AppMenu::forwardOutsidePress(QMouseEvent *event,QWidget *target){
  QPointer<QWidget> recipient=target;
  QPointer<QWidget> host=target?target->window():nullptr;
  if(!host||!host->windowHandle())return false;
  const QPointF global=event->globalPosition();
  closeChainWithoutReplay();
  if(host&&recipient){
    QMouseEvent press(QEvent::MouseButtonPress,global-QPointF(host->mapToGlobal(QPoint())),
        global,event->button(),event->buttons(),event->modifiers(),event->pointingDevice());
    press.setTimestamp(event->timestamp());
    PointerInput::forwardEvent(host->windowHandle(),&press);
  }
  event->accept();return true;
}
void AppMenu::mousePressEvent(QMouseEvent *event){
  const auto globalPoint=event->globalPosition().toPoint();
  if(m_dismissalGuard&&!bodyRect().contains(mapFromGlobal(globalPoint))&&
      m_dismissalGuard->rect().contains(m_dismissalGuard->mapFromGlobal(globalPoint))){
    // This one dismissal belongs to an explicitly guarded source list.
    // Ordinary popups retain Qt's normal replay and native mouse-down owner.
    setAttribute(Qt::WA_NoMouseReplay,true);close();event->accept();return;
  }
  for(auto *parent=bodyRect().contains(mapFromGlobal(globalPoint))?nullptr:cascadeParent();parent;parent=parent->cascadeParent()){
    if(!parent->bodyRect().contains(parent->mapFromGlobal(globalPoint)))continue;
    // The child owns Qt's popup grab. A repeated press on its plain anchor
    // must not close/reopen it; checkable anchors still route to their owner.
    if(parent==cascadeParent()&&event->button()==Qt::LeftButton&&cascadeRow().contains(parent->mapFromGlobal(globalPoint))){
      bool checkable=menuAction()->isCheckable();
      for(auto *action:parent->actions())if(action->menu()==this&&action->isCheckable())checkable=true;
      if(auto *view=qobject_cast<QAbstractItemView *>(m_contentAnchor?m_contentAnchor->parentWidget():nullptr)){
        const auto index=view->indexAt(view->viewport()->mapFromGlobal(globalPoint));
        checkable=index.flags().testFlag(Qt::ItemIsUserCheckable)||index.data(Qt::CheckStateRole).isValid();
      }
      if(!checkable){event->accept();return;}
    }
    QPointer<AppMenu> ancestor=parent;setAttribute(Qt::WA_NoMouseReplay,true);close();if(!ancestor||!ancestor->windowHandle())return;
    QMouseEvent forwarded(event->type(),QPointF(ancestor->mapFromGlobal(globalPoint)),event->globalPosition(),event->button(),event->buttons(),event->modifiers(),event->pointingDevice());
    forwarded.setTimestamp(event->timestamp());QApplication::sendEvent(ancestor->windowHandle(),&forwarded);event->accept();return;
  }
  AppMenu *root=this;
  while(auto *parent=root->cascadeParent())root=parent;
  QWidget *inputHost=root->m_toggleAnchor?root->m_toggleAnchor->window():
      root->parentWidget()?root->parentWidget()->window():nullptr;
  // A popup grab must not consume the first caption press. Retire the whole
  // chain before handing the original press to the existing native move owner.
  if(event->button()==Qt::LeftButton){
    auto *host=qobject_cast<FramelessWindow *>(inputHost);
    const QPoint global=event->globalPosition().toPoint();
    if(!bodyRect().contains(event->position().toPoint())&&host&&host->isTitleCaption(global)){
      closeChainWithoutReplay();
      host->beginTitleCommandMove(global);event->accept();return;
    }
  }
  // Consume an outside trigger press instead of replaying it into a new popup.
  if(!bodyRect().contains(event->position().toPoint())&&m_toggleAnchor&&
      (m_anchorRect.isValid()?m_anchorRect:m_toggleAnchor->rect()).contains(m_toggleAnchor->mapFromGlobal(event->globalPosition().toPoint()))){
    closeChainWithoutReplay();
    event->accept();
    return;
  }
  if((event->button()==Qt::LeftButton||event->button()==Qt::RightButton)&&bodyRect().contains(event->position().toPoint())){
    auto *target=actionAt(event->position().toPoint());
    // An embedded form has already received its child event. If an inert
    // region propagates to the menu, Qt must not treat it as a popup dismissal.
    if(qobject_cast<QWidgetAction *>(target)){event->accept();return;}
    if(!qobject_cast<QWidgetAction *>(target)){
      m_commandDragArmed=true;m_commandDragButton=event->button();m_commandDragOrigin=target;
      event->accept();return;
    }
  }
  if(!bodyRect().contains(event->position().toPoint())&&rect().contains(event->position().toPoint())){
    close();event->accept();return;
  }
  if((event->button()==Qt::LeftButton||event->button()==Qt::RightButton)&&!rect().contains(event->position().toPoint())&&inputHost){
    const QPointF global=event->globalPosition();
    QPointer<QWidget> target=QApplication::widgetAt(global.toPoint());
    QPointer<QWidget> host=inputHost;
    if(target&&target->window()==host&&host->windowHandle()){
      forwardOutsidePress(event,target);return;
    }
  }
  QMenu::mousePressEvent(event);
}
void AppMenu::mouseReleaseEvent(QMouseEvent *event){
  const bool armed=m_commandDragArmed;const auto button=m_commandDragButton;
  m_commandDragArmed=false;m_commandDragButton=Qt::NoButton;m_commandDragOrigin.clear();
  auto *target=bodyRect().contains(event->position().toPoint())?actionAt(event->position().toPoint()):nullptr;
  if(event->button()==button&&armed&&target&&target->isEnabled()&&!target->isSeparator()){
    if(target->menu()){setActiveAction(target);target->menu()->popup(mapToGlobal(actionGeometry(target).topRight()));}
    else {const QPointer<QAction> command=target;completeCommand(target);if(command)command->trigger();}
    event->accept();return;
  }
  if((event->button()==button&&armed)||qobject_cast<QWidgetAction *>(target)){event->accept();return;}
  QMenu::mouseReleaseEvent(event);
}
void AppMenu::mouseDoubleClickEvent(QMouseEvent *event){mousePressEvent(event);}
void AppMenu::mouseMoveEvent(QMouseEvent *event){
  const QPoint global=event->globalPosition().toPoint();
  if(m_commandDragButton!=Qt::NoButton&&event->buttons().testFlag(m_commandDragButton))
    if(auto *target=actionAt(event->position().toPoint());target&&target->isEnabled()&&!target->isSeparator())setActiveAction(target);
  if(!bodyRect().contains(mapFromGlobal(global))){
    // Qt routes grabbed submenu moves back to their parent. Keep that route,
    // but let the shared boundary owner alone retire outside hover state.
    for(auto *parent=cascadeParent();parent;
        parent=parent->cascadeParent()){
      if(parent->bodyRect().contains(parent->mapFromGlobal(global))){
        auto *action=parent->actionAt(parent->mapFromGlobal(global));
        if(parent==cascadeParent()&&!action&&cascadeLane().contains(parent->mapFromGlobal(global))){event->accept();return;}
        if(action&&action->property("sharedCommandRow").toBool())parent->setActiveCommand(action);else QMenu::mouseMoveEvent(event);
        event->accept();return;
      }
    }
    event->accept();return;
  }
  if(!actionAt(event->position().toPoint()))for(auto *action:actions()){
    auto *child=dynamic_cast<AppMenu *>(action->menu());
    if(child&&child->isVisible()&&child->cascadeLane().contains(event->position().toPoint())){event->accept();return;}
  }
  if(auto *action=actionAt(event->position().toPoint());action&&action->property("sharedCommandRow").toBool())setActiveCommand(action);
  QMenu::mouseMoveEvent(event);
}
void AppMenu::leaveEvent(QEvent *event){
  // QMenu's default leave clears even a keyboard-owned current action. Pointer
  // retirement already happens in reconcilePointer before native dispatch.
  if(!m_pointerSelection&&activeAction()){event->accept();return;}
  if(containsPointerRoute(PopupSurface::pointerPosition())){event->accept();return;}
  QMenu::leaveEvent(event);
}
void AppMenu::hideEvent(QHideEvent *event){
  m_popupBodyAnchor.reset();
  // A retired popup must not clear its external editor's focus when QWidget
  // later destroys the popup. The proxy is a visible-session binding only.
  if(m_inputAnchor)setFocusProxy(nullptr);
  qApp->removeEventFilter(this);m_pointerSelection=false;m_inputPointerPressed=false;m_commandDragArmed=false;m_commandDragButton=Qt::NoButton;m_commandDragOrigin.clear();
  if(m_inputCursorOwned){unsetCursor();m_inputCursorOwned=false;}
  clearRowDrag(true);m_consumeRowDragRelease=false;
  for(auto *widget:findChildren<QListView *>())
    if(auto *view=dynamic_cast<MenuList *>(widget))view->releaseEditor();
  setAnchorActive(false);
  QMenu::hideEvent(event);
}

AppMenu *AppMenu::addSubMenu(const QString &title) {
  auto *menu = new AppMenu(this);
  menu->setTitle(title);
  QMenu::addMenu(menu);
  return menu;
}

void AppMenu::paintEvent(QPaintEvent *event) {
  const auto requestStarted=property("contextRequestStarted").toLongLong();
  if(requestStarted&&!property("contextFirstPaintLogged").toBool()){
    setProperty("contextFirstPaintLogged",true);QElapsedTimer clock;clock.start();
    qInfo()<<"file-context-menu first-paint-ms"<<clock.msecsSinceReference()-requestStarted;
  }
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  {QPainterPath outline;outline.addRoundedRect(QRectF(bodyRect()),Theme::menuRadius,Theme::menuRadius);
   PopupSurface::clipOutlineWithoutCompositor(this,outline);}
  if(PopupSurface::compositorAvailable())
  WindowShadowPaint::paint(p,QRectF(rect()),shadowInset(),Theme::dp(Theme::menuRadius),WindowShadowPaint::Profile::Soft,(Theme::dark?.4:.5)/.72);
  const QRectF panel = QRectF(bodyRect());
  p.setPen(Qt::NoPen);
  PixelPaint::roundedSurface(p,panel,Theme::menuRadius,Theme::surface,Theme::menuOutlineColor());
  p.end();
  QMenu::paintEvent(event);
  QPainter separators(this);separators.setClipRect(bodyRect());
  for(auto *action:actions())if(action->isSeparator()&&action->isVisible()){
    const QRect geometry=actionGeometry(action);
    // Qt collapses leading/trailing/adjacent dividers to empty geometry.
    // Such actions have no layout slot and must not paint or accept a drop.
    if(geometry.isEmpty()||!bodyRect().intersects(geometry))continue;
    PixelPaint::separator(separators,QPointF(bodyRect().left()+Theme::dp(21),geometry.center().y()),
        QPointF(bodyRect().right()-Theme::dp(21),geometry.center().y()),Theme::dividerColor());
  }
}
