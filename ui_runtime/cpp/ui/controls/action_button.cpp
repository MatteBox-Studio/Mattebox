#include "action_button.h"
#include "activity_sweep.h"
#include "text_input.h"
#include "../theme/icons.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include "../theme/localized_text.h"
#include "../theme/pixel_paint.h"
#include <QEvent>
#include <QPointer>
#include <QScopedValueRollback>
#include <QVariantAnimation>
#include <QSignalBlocker>
#include <QLayout>
#include <QHBoxLayout>
#include <QStyle>
#include <QFocusEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include "popup_surface.h"

namespace {
QPointer<ActionButton> activeTrigger;
QColor successFill(bool enabled,bool hovered,bool down){
  const QColor base=Theme::successColor();
  if(!enabled)return Theme::disabledButtonFillColor(base);
  if(down)return base.darker(120);
  return hovered?base.lighter(108):base;
}
QColor commandFill(ActionButton::Appearance appearance,bool enabled,bool hovered,bool down,bool active,bool onInteractiveRow=false){
  if(appearance==ActionButton::Appearance::Primary)
    return Theme::primaryButtonFill(enabled,hovered||active,down);
  if(appearance==ActionButton::Appearance::Success)
    return successFill(enabled,hovered||active,down);
  const bool danger=appearance==ActionButton::Appearance::Danger;
  const QColor accent=Theme::dangerColor();
  QColor fill=danger?accent:Theme::surface;
  if(appearance==ActionButton::Appearance::OutlineOnly)fill=Qt::transparent;
  if(!enabled&&danger)fill=Theme::disabledButtonFillColor(accent);
  if(down)fill=danger?accent.darker(120):Theme::buttonPressedColor();
  else if(hovered||active)fill=danger?accent.lighter(108):Theme::buttonHoverColor(onInteractiveRow);
  return fill;
}
}
QColor ActionButton::paintFlat(QPainter &p,const QRectF &bounds,Appearance appearance,bool enabled,bool hovered,bool down,bool active,bool onInteractiveRow){
  if(appearance==Appearance::BorderOnly){
    const auto border=enabled&&(hovered||down||active)?Theme::accent:Theme::buttonOutlineColor();
    PixelPaint::roundedSurface(p,bounds,Theme::actionRadius(),Qt::transparent,border);
    return Qt::transparent;
  }
  const auto fill=commandFill(appearance,enabled,hovered,down,active,onInteractiveRow);
  const bool primary=appearance==Appearance::Primary||appearance==Appearance::Danger||appearance==Appearance::Success,
             outline=appearance==Appearance::Outline||appearance==Appearance::OutlineOnly;
  if(primary||outline||hovered||active||down)
    PixelPaint::roundedSurface(p,bounds,Theme::actionRadius(),fill,outline?Theme::buttonOutlineColor():QColor(Qt::transparent));
  return fill;
}
ActionButton *ActionButton::currentTrigger(){return activeTrigger.data();}

ActionButton::ActionButton(QAction *action, QString icon, int width,
                           QWidget *parent, Appearance appearance, Density density)
    : QAbstractButton(parent), m_action(action), m_icon(std::move(icon)),
      m_appearance(appearance),m_designWidth(width),m_density(density) {
  setProperty("scaleManaged",true);
  PopupSurface::trackHover(this);
  const auto metrics=[this](int){refreshMetrics();};
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics(Theme::scalePercent());
  setCursor(Qt::PointingHandCursor);
  setFocusPolicy(Qt::StrongFocus);
  syncAction();
  connect(action, &QAction::changed, this, [this] { syncAction(); });
  setObjectName(action->objectName()+"Button");
  connect(this, &QAbstractButton::clicked, this, [this] {
    if(m_activationCancelled||!isEnabled()||!m_action->isEnabled())return;
    if(!m_confirmationText.isEmpty()&&!m_confirmationArmed){m_confirmationArmed=true;syncLabelReveal();update();return;}
    cancelConfirmation(true);
    const QPointer<ActionButton> self(this);const QPointer<QAction> action(m_action);const auto before=m_beforeTrigger;
    if(before)before();
    if(!self||!action||!action->isEnabled())return;
    QScopedValueRollback<QPointer<ActionButton>> owner(activeTrigger,self);
    action->trigger();
  });
}
void ActionButton::syncAction() {
  m_commandPending=m_action->property("sharedCommandPending").toBool();
  const auto label=m_confirmationText.isEmpty()?UiText::text(m_action->text()):m_confirmationText;
  m_fullLabel=label;
  setText(m_iconOnly||m_contentOnly?QString():label);
  setAccessibleName(label.isEmpty()?UiText::text(m_action->toolTip()):label);
  setToolTip(m_toolTipsEnabled?UiText::text(m_action->toolTip()):QString());
  setEnabled(m_action->isEnabled());
  refreshMetrics();
}
void ActionButton::setCommandPending(QAction *action,bool pending){
  if(!action||action->property("sharedCommandPending").toBool()==pending)return;
  action->setProperty("sharedCommandPending",pending);emit action->changed();
}
void ActionButton::setIconOnly(bool enabled){
  if(m_iconOnly==enabled)return;
  if(enabled)m_fullLabel=text();m_iconOnly=enabled;setText(enabled?QString():m_fullLabel);refreshMetrics();
}
void ActionButton::setLabelRevealOnHover(bool enabled){
  if(m_revealOnHover==enabled)return;m_revealOnHover=enabled;
  updateLabelTracking();if(enabled)setIconOnly(false);
  if(!enabled&&m_confirmationText.isEmpty()){m_labelKeyboardFocus=false;syncLabelReveal(true);return;}
  refreshMetrics();syncLabelReveal();
}
void ActionButton::setConfirmationText(const QString &text){
  m_confirmationText=UiText::text(text);m_confirmationArmed=false;
  releaseLabelMotion();m_labelProgress=0;
  updateLabelTracking();if(!m_confirmationText.isEmpty())setIconOnly(false);
  syncAction();syncLabelReveal();
}
void ActionButton::updateLabelTracking(){
  const bool needed=m_revealOnHover||!m_confirmationText.isEmpty();
  if(needed&&!m_labelTrackingOwned){m_labelPreviousTracking=hasMouseTracking();m_labelTrackingOwned=true;setMouseTracking(true);}
  else if(!needed&&m_labelTrackingOwned){setMouseTracking(m_labelPreviousTracking);m_labelTrackingOwned=false;}
}
void ActionButton::releaseLabelMotion(){
  auto *motion=m_labelMotion;m_labelMotion=nullptr;if(!motion)return;
  disconnect(motion,nullptr,this,nullptr);motion->stop();motion->deleteLater();
}
void ActionButton::cancelConfirmation(bool immediate){
  if(!m_confirmationArmed)return;m_confirmationArmed=false;syncLabelReveal(immediate);update();
}
void ActionButton::ensureLabelMotion(){
  if(m_labelMotion)return;
  m_labelMotion=new QVariantAnimation(this);m_labelMotion->setObjectName("hoverLabelReveal");
  m_labelMotion->setDuration(160);m_labelMotion->setEasingCurve(QEasingCurve::OutCubic);
  connect(m_labelMotion,&QVariantAnimation::valueChanged,this,[this](const QVariant &value){
    const QPointer<ActionButton> lifetime=this;m_labelProgress=value.toReal();refreshMetrics();
    if(lifetime&&parentWidget()&&parentWidget()->layout())parentWidget()->layout()->activate();
  });
  auto *motion=m_labelMotion;
  connect(motion,&QVariantAnimation::finished,this,[this,motion]{if(m_labelMotion==motion)releaseLabelMotion();});
}
void ActionButton::syncLabelReveal(bool reset){
  if(m_resettingLabel)return;
  if(reset){
    const QScopedValueRollback<bool> guard(m_resettingLabel,true);
    releaseLabelMotion();m_labelProgress=0;refreshMetrics();return;
  }
  if(!m_revealOnHover&&m_confirmationText.isEmpty())return;
  const bool reveal=m_confirmationText.isEmpty()?(m_popupActive||PopupSurface::pointerOver(this)||
      (hasFocus()&&m_labelKeyboardFocus)):m_confirmationArmed;
  const qreal target=isVisible()&&isEnabled()&&reveal?1.:0.;
  if(!m_labelMotion&&m_labelProgress==target)return;
  ensureLabelMotion();
  if(m_labelMotion->state()==QAbstractAnimation::Running&&m_labelMotion->endValue().toReal()==target)return;
  if(m_labelProgress==target&&m_labelMotion->state()!=QAbstractAnimation::Running)return;
  m_labelMotion->stop();
  {const QSignalBlocker configuring(m_labelMotion);m_labelMotion->setStartValue(m_labelProgress);m_labelMotion->setEndValue(target);}
  m_labelMotion->start();
}
void ActionButton::setFlexibleWidth(bool enabled){
  if(m_flexibleWidth==enabled)return;m_flexibleWidth=enabled;refreshMetrics();
}
void ActionButton::setLabel(const QString &value) {
  m_fullLabel=UiText::text(value);setText(m_iconOnly?QString():m_fullLabel);
  setAccessibleName(value);
  refreshMetrics();
}
void ActionButton::setSecondaryLabel(const QString &value){
  m_secondarySecretHidden=false;m_secondarySecretPrefix.clear();m_secondarySecretValue.clear();
  m_secondaryLabel=UiText::text(value);
  setAccessibleDescription(m_secondaryLabel);
  refreshMetrics();
}
void ActionButton::setSecondarySecretText(const QString &prefix,const QString &value,bool hidden){
  setSecondaryLabel(prefix+(hidden?TextInput::maskedText(value,this):value));
  m_secondarySecretPrefix=prefix;m_secondarySecretHidden=hidden&&!value.isEmpty();
  if(m_secondarySecretHidden)m_secondarySecretValue=value;
  refreshMetrics();
}
void ActionButton::setTrailingControl(ActionButton *control){
  setTrailingControls(control?QList<ActionButton *>{control}:QList<ActionButton *>{});
}
void ActionButton::setTrailingControls(const QList<ActionButton *> &controls){
  if(m_trailingControls.size()==controls.size()){
    bool same=true;for(int i=0;i<controls.size();++i)same&=m_trailingControls[i]==controls[i];
    if(same)return;
  }
  for(const auto &old:m_trailingControls)if(old&&!controls.contains(old.data()))delete old.data();
  m_trailingControls.clear();
  if(!m_trailingLayout){
    m_trailingLayout=new QHBoxLayout(this);
    m_trailingLayout->addStretch();
  }
  for(auto *control:controls){
    if(!control||control==this||control->isAncestorOf(this)||m_trailingControls.contains(control))continue;
    control->setParent(this);
    m_trailingLayout->removeWidget(control);
    m_trailingLayout->addWidget(control,0,Qt::AlignVCenter);
    m_trailingControls.append(control);
    control->show();
  }
  refreshMetrics();
}
int ActionButton::trailingControlsWidth()const{
  int width=0;for(const auto &control:m_trailingControls)
    if(control)width+=control->sizeHint().width()+Theme::dp(Theme::iconTextSpacing);
  return width;
}
void ActionButton::setGlyph(const QString &icon) {
  if(m_icon==icon)return;
  m_icon=icon;refreshMetrics();
}
void ActionButton::setLabelFont(int pixels,QFont::Weight weight) {
  setProperty("labelPixels",pixels);
  setProperty("labelWeight",int(weight));
  refreshMetrics();
}
QFont ActionButton::labelFont() const {
  const int pixels=property("labelPixels").isValid()?property("labelPixels").toInt():
      m_density==Density::Caption?Theme::captionActionFontPixels():Theme::actionFontPixels();
  // 字重也走属性：卡片标题这类要 16dp 加粗，按钮默认仍是正文字重。
  const auto weight=property("labelWeight").isValid()
      ?static_cast<QFont::Weight>(property("labelWeight").toInt()):Theme::commandTextWeight;
  return Theme::font(pixels,weight);
}
int ActionButton::glyphExtent() const {
  if(m_glyphExtentPixels>0)return m_glyphExtentPixels;
  const int slot=m_density==Density::Breadcrumb?Theme::dp(12):m_density==Density::Caption?Theme::captionActionIconSize():Theme::actionIconSize();
  return m_fitMenuGlyph?Theme::menuGlyphExtent(slot):qRound(slot*m_glyphScale/100.);
}
int ActionButton::glyphWidthExtent() const {
  if(m_glyphWidthExtentPixels>0)return m_glyphWidthExtentPixels;
  return glyphExtent();
}
int ActionButton::glyphSlotExtent() const{return m_glyphSlot?Theme::actionIconSize():glyphExtent();}
QSize ActionButton::sizeHint() const {return presentationSize(m_iconOnly);}
int ActionButton::paddedTextWidth(const QString &text,const QFont &font){return QFontMetrics(font).horizontalAdvance(text)+Theme::dp(2*Theme::buttonPadding);}
QSize ActionButton::presentationSize(bool iconOnly) const {
  auto size=unanimatedPresentationSize(iconOnly);
  if((m_revealOnHover||!m_confirmationText.isEmpty())&&!iconOnly)size.setWidth(qRound(size.height()+(size.width()-size.height())*m_labelProgress));
  return size;
}
QSize ActionButton::unanimatedPresentationSize(bool iconOnly,const QString *labelOverride) const {
  if(m_avatarPresentation){const int side=Theme::dp(68);return QSize(side,side);}
  const auto label=iconOnly?QString():labelOverride?*labelOverride:m_iconOnly?m_fullLabel:text();
  int height=m_density==Density::TitleBar?Theme::chromeHeight():
      m_density==Density::Segment?Theme::dp(24):m_density==Density::Compact||m_density==Density::Breadcrumb?Theme::dp(28):m_density==Density::Caption?Theme::captionActionHeight():Theme::actionHeight();
  if(m_designHeight>0)height=Theme::dp(m_designHeight);
  if(m_fixedHeightPixels>0)height=m_fixedHeightPixels;
  if(m_contentVerticalInset>=0){
    int contentHeight=QFontMetrics(labelFont()).height();
    if(layout()){
      const auto margins=layout()->contentsMargins();
      contentHeight=qMax(contentHeight,layout()->sizeHint().height()-margins.top()-margins.bottom());
    }
    height=contentHeight+2*Theme::dp(m_contentVerticalInset);
  }
  if(!iconOnly&&!m_secondaryLabel.isEmpty())
    height=qMax(height,QFontMetrics(labelFont()).height()*2+Theme::dp(2*Theme::buttonPadding));
  for(const auto &control:m_trailingControls)if(control)
    height=qMax(height,control->sizeHint().height()+Theme::dp(2*Theme::buttonPadding));
  if(m_trailingControls.isEmpty()&&label.isEmpty()&&(!m_icon.isEmpty()||!m_action->icon().isNull()))
    return QSize(m_fixedWidthPixels>0?m_fixedWidthPixels:height,height);
  const int icon=!m_glyphSlot&&m_icon.isEmpty()&&m_action->icon().isNull()?0:glyphSlotExtent();
  const int gap=icon&&!label.isEmpty()?Theme::dp(m_density==Density::Breadcrumb?4:Theme::iconTextSpacing):0;
  const int padding=m_density==Density::TitleBar?Theme::titleMenuPadding():
      m_density==Density::Segment?Theme::dp(5):m_density==Density::Breadcrumb?Theme::dp(4):m_density==Density::Caption?Theme::captionActionPadding():Theme::dp(Theme::buttonPadding);
  int textWidth=m_density==Density::Standard||m_density==Density::Compact?paddedTextWidth(label,labelFont()):QFontMetrics(labelFont()).horizontalAdvance(label)+2*padding;
  if(!iconOnly&&!m_secondaryLabel.isEmpty())
    textWidth=qMax(textWidth,paddedTextWidth(m_secondarySecretHidden?m_secondarySecretPrefix+m_secondarySecretValue:m_secondaryLabel,labelFont()));
  if(!iconOnly&&!m_secondaryLabel.isEmpty()&&m_primaryEmphasized){
    auto primary=labelFont();primary.setWeight(QFont::DemiBold);
    textWidth=qMax(textWidth,paddedTextWidth(label,primary));
  }
  const int trailing=trailingControlsWidth();
  const int content=textWidth+icon+gap+trailing+(m_trailingGlyph.isEmpty()?0:Theme::dp(24));
  const int width=m_fixedWidthPixels>0?m_fixedWidthPixels:
      qMax(m_density==Density::TitleBar?Theme::titleMenuMinimumWidth():Theme::dp(m_designWidth*.7),content);
  return QSize(width,height);
}
QRectF ActionButton::visualRect() const{
  const int visualHeight=m_density==Density::TitleBar?Theme::titleMenuVisualHeight():height();
  return QRectF(0,(height()-visualHeight)/2.0,width(),visualHeight);
}
void ActionButton::refreshMetrics(){
  if(m_trailingLayout)m_trailingLayout->setSpacing(Theme::dp(Theme::iconTextSpacing));
  if(m_trailingLayout)m_trailingLayout->setContentsMargins(
      Theme::dp(Theme::buttonPadding),Theme::dp(Theme::buttonPadding),
      Theme::dp(Theme::buttonPadding),Theme::dp(Theme::buttonPadding));
  if(m_contentVerticalInset>=0&&layout()){
    auto margins=layout()->contentsMargins();margins.setTop(Theme::dp(m_contentVerticalInset));margins.setBottom(Theme::dp(m_contentVerticalInset));layout()->setContentsMargins(margins);
  }
  setFont(labelFont());const auto size=sizeHint();
  if(m_avatarPresentation)setFixedSize(size);
  else if(m_flexibleWidth){setMinimumSize(0,size.height());setMaximumSize(QWIDGETSIZE_MAX,size.height());setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);}
  else if(!m_confirmationText.isEmpty()){
    setMinimumSize(size.height(),size.height());setMaximumSize(size);setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
    if(!parentWidget()||!parentWidget()->layout())resize(size);
  }
  else setFixedSize(size);
  updateGeometry();update();
  if(m_presentationChanged)m_presentationChanged();
}
void ActionButton::cancelActivation(){m_activationCancelled=true;setDown(false);cancelConfirmation(true);}
QPixmap ActionButton::dragPreview(){
  QPixmap preview((QSizeF(size())*devicePixelRatioF()).toSize());preview.setDevicePixelRatio(devicePixelRatioF());preview.fill(Qt::transparent);
  const QScopedValueRollback<bool> rendering(m_renderingPreview,true);QPainter painter(&preview);
  render(&painter,QPoint(),QRegion(),QWidget::DrawChildren);return preview;
}
void ActionButton::setActivityRunning(bool running){
  m_activityRequested=running;
  if(running&&isVisible()&&!m_sweep)m_sweep=new ActivitySweep(this);
  else if(!running||!isVisible()){delete m_sweep;m_sweep=nullptr;}
  update();
}
void ActionButton::setAvatarPresentation(bool enabled){
  if(m_avatarPresentation==enabled)return;
  m_avatarPresentation=enabled;refreshMetrics();syncAvatarPulse();update();
}
void ActionButton::setAvatarStatus(const QColor &color){
  m_avatarStatus=color;syncAvatarPulse();update();
  if(m_avatarGlowHost)m_avatarGlowHost->update();
}
QRectF ActionButton::avatarStatusBounds() const{
  const qreal disc=Theme::dp(54),side=Theme::dp(10),ring=Theme::dp(2);
  const qreal offset=disc*.353553390593;
  const QPointF center=QRectF(rect()).center()+QPointF(offset,offset);
  return QRectF(center-QPointF(side/2+ring,side/2+ring),QSizeF(side+2*ring,side+2*ring));
}
void ActionButton::syncAvatarPulse(){
  const bool needed=m_avatarPresentation&&m_avatarStatus.isValid()&&m_avatarGlowHost&&isVisible();
  if(!needed){if(m_avatarPulse)m_avatarPulse->invalidate();delete m_avatarPulse;m_avatarPulse=nullptr;return;}
  if(!m_avatarPulse)m_avatarPulse=new ActivitySweep(this);
  else m_avatarPulse->invalidate();
  const auto bounds=avatarStatusBounds();
  const QPointF center=mapTo(m_avatarGlowHost,bounds.center());
  const qreal radius=bounds.width()*.925+Theme::dp(2);
  m_avatarPulse->setUpdateRegion(m_avatarGlowHost,QRectF(center-QPointF(radius,radius),QSizeF(radius*2,radius*2)).toAlignedRect());
  m_avatarPulse->invalidate();
}
void ActionButton::setPopupActive(bool active){
  if(m_popupActive==active)return;
  if(!active)PopupSurface::reconcileAnchorHover(this);
  m_popupActive=active;syncLabelReveal();update();
}
bool ActionButton::event(QEvent *event){
  if(m_avatarGlowHost)switch(event->type()){
  case QEvent::Move:case QEvent::Resize:case QEvent::Show:case QEvent::Hide:
    m_avatarGlowHost->update();break;
  case QEvent::ParentAboutToChange:
    setAvatarGlowHost(nullptr);break;
  default:break;
  }
  if(m_confirmationArmed){
    const bool escape=event->type()==QEvent::KeyPress&&static_cast<QKeyEvent *>(event)->key()==Qt::Key_Escape;
    if(escape||event->type()==QEvent::Leave||event->type()==QEvent::FocusOut||event->type()==QEvent::Hide||
       event->type()==QEvent::WindowDeactivate||(event->type()==QEvent::EnabledChange&&!isEnabled())){
      cancelConfirmation(event->type()==QEvent::Hide||!isEnabled());
      if(escape){event->accept();return true;}
    }
  }
  if(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick){m_pointerPress=static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton;if(m_pointerPress)m_activationCancelled=false;}
  else if(event->type()==QEvent::MouseButtonRelease||event->type()==QEvent::KeyPress||event->type()==QEvent::Hide||event->type()==QEvent::UngrabMouse)m_pointerPress=false;
  if(event->type()==QEvent::KeyPress){const auto key=static_cast<QKeyEvent *>(event)->key();if(key==Qt::Key_Space||key==Qt::Key_Return||key==Qt::Key_Enter)m_activationCancelled=false;}
  if(event->type()==QEvent::EnabledChange){
    setCursor(isEnabled()?Qt::PointingHandCursor:Qt::ArrowCursor);update();
  }
  if(event->type()==QEvent::Enter||event->type()==QEvent::Leave)update();
  if(event->type()==QEvent::DynamicPropertyChange){
    const auto name=static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName();
    if(name=="labelPixels"||name=="subtle")refreshMetrics();
  }
  if(m_revealOnHover||!m_confirmationText.isEmpty()){
    if(event->type()==QEvent::FocusIn){
      const auto reason=static_cast<QFocusEvent *>(event)->reason();
      m_labelKeyboardFocus=reason==Qt::TabFocusReason||reason==Qt::BacktabFocusReason||reason==Qt::ShortcutFocusReason;
    }else if(event->type()==QEvent::FocusOut||event->type()==QEvent::MouseButtonPress||
             event->type()==QEvent::MouseButtonDblClick||event->type()==QEvent::Hide||event->type()==QEvent::WindowDeactivate)
      m_labelKeyboardFocus=false;
  }
  const QPointer<ActionButton> self(this);
  const bool cancelledMove=m_activationCancelled&&event->type()==QEvent::MouseMove;
  if(cancelledMove)event->accept();
  const bool handled=cancelledMove||QAbstractButton::event(event);
  if(!self)return handled;
  if(event->type()==QEvent::Show||event->type()==QEvent::Hide)setActivityRunning(m_activityRequested);
  if(event->type()==QEvent::Show||event->type()==QEvent::Hide||event->type()==QEvent::Move||event->type()==QEvent::Resize)syncAvatarPulse();
  if(m_revealOnHover||!m_confirmationText.isEmpty())switch(event->type()){
  case QEvent::Hide:syncLabelReveal(true);break;
  case QEvent::WindowDeactivate:syncLabelReveal(!m_popupActive);break;
  case QEvent::Enter:case QEvent::Leave:case QEvent::MouseMove:case QEvent::Move:case QEvent::Resize:
  case QEvent::FocusIn:case QEvent::FocusOut:case QEvent::EnabledChange:syncLabelReveal(!isEnabled());break;
  case QEvent::MouseButtonPress:case QEvent::MouseButtonRelease:case QEvent::UngrabMouse:syncLabelReveal();break;
  default:break;
  }
  return handled;
}
void ActionButton::setAvatarGlowHost(QWidget *host){
  if(host==this||(host&&!host->isAncestorOf(this))||m_avatarGlowHost==host)return;
  if(m_avatarGlowHost){
    m_avatarGlowHost->removeEventFilter(this);
    m_avatarGlowHost->update();
  }
  if(m_avatarGlowParent)m_avatarGlowParent->removeEventFilter(this);
  disconnect(m_avatarGlowTheme);
  m_avatarGlowHost=host;
  m_avatarGlowParent=host&&parentWidget()!=host?parentWidget():nullptr;
  if(!host){syncAvatarPulse();return;}
  host->installEventFilter(this);
  if(m_avatarGlowParent)m_avatarGlowParent->installEventFilter(this);
  m_avatarGlowTheme=connect(ThemeAppearance::instance(),&ThemeAppearance::changed,this,[this]{
    if(m_avatarGlowHost)m_avatarGlowHost->update();
  });
  syncAvatarPulse();
  host->update();
}

bool ActionButton::eventFilter(QObject *watched,QEvent *event){
  auto *host=m_avatarGlowHost.data();
  if(host&&watched==host&&event->type()==QEvent::Paint&&m_avatarPresentation&&isVisibleTo(host)){
    QPainter painter(host);
    paintAvatarGlow(painter,mapTo(host,QRectF(rect()).center()));
    if(m_avatarPulse){
      const auto bounds=avatarStatusBounds();
      m_avatarPulse->paintPulse(painter,bounds.translated(mapTo(host,QPoint())),m_avatarStatus);
    }
  }else if(host&&watched==m_avatarGlowParent){
    switch(event->type()){
    case QEvent::Move:case QEvent::Resize:case QEvent::Show:case QEvent::Hide:
      syncAvatarPulse();host->update();break;
    case QEvent::ParentAboutToChange:
      setAvatarGlowHost(nullptr);break;
    default:break;
    }
  }
  return QAbstractButton::eventFilter(watched,event);
}

void ActionButton::paintAvatarGlow(QPainter &painter, const QPointF &center) const {
  if(!m_avatarPresentation||!Theme::dark)return;
  const QPointF glowCenter=center+QPointF(0,Theme::dp(8));
  const qreal radius=Theme::dp(42);
  constexpr qreal horizontalStretch=1.17;
  const qreal padding=Theme::dp(2);
  const qreal horizontal=radius*horizontalStretch+padding,vertical=radius+padding;
  const QRectF bounds(glowCenter-QPointF(horizontal,vertical),QSizeF(2*horizontal,2*vertical));
  auto tint=Theme::accent.lighter(155);
  tint.setAlphaF(.92);
  painter.save();
  painter.setOpacity(painter.opacity()*m_presentationOpacity);
  PixelPaint::perspectiveHighlight(painter,bounds,0.,glowCenter,tint,radius/bounds.height(),horizontalStretch);
  painter.restore();
}

void ActionButton::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setOpacity(m_presentationOpacity);
  p.setRenderHint(QPainter::Antialiasing);
  if(m_avatarPresentation){
    const qreal disc=Theme::dp(54);
    const auto center=QRectF(rect()).center();
    const QRectF bounds(center-QPointF(disc/2.,disc/2.),QSizeF(disc,disc));
    const auto icon=m_action->icon();
    const auto fill=icon.isNull()?Theme::accent:Theme::avatarFillColor();
    const auto outline=Theme::avatarOutlineBrush(bounds);
    const auto face=Theme::avatarFaceBrush(bounds,fill);
    if(!icon.isNull()){
      const auto circle=PixelPaint::circleSurfaceBrush(p,bounds,face,QBrush());
      p.save();
      PixelPaint::clipCircle(p,circle);
      icon.paint(&p,circle.toAlignedRect());
      p.restore();
      PixelPaint::circleSurfaceBrush(p,bounds,QBrush(),outline);
    }
    else {
      PixelPaint::circleSurfaceBrush(p,bounds,face,outline);
      const auto initial=m_action->property("avatarInitial").toString();
      p.setFont(Theme::font(Theme::brandFontPixels(),QFont::DemiBold));
      p.setPen(Theme::primaryTextColor());
      const auto ink=QFontMetricsF(p.font(),p.device()).tightBoundingRect(initial);
      p.drawText(bounds.center()-ink.center(),initial);
    }
    if(m_avatarStatus.isValid()){
      const qreal ring=Theme::dp(2);
      PixelPaint::statusCircle(p,avatarStatusBounds(),ring,m_avatarStatus,Theme::avatarStatusRingColor());
    }
    return;
  }
  const auto appearance=m_confirmationArmed?Appearance::Danger:m_appearance;
  const bool primary = appearance == Appearance::Primary || appearance == Appearance::Danger || appearance == Appearance::Success;
  const bool enabled=isEnabled();
  const bool presentedEnabled=enabled||m_commandPending;
  const bool hovered=enabled&&!m_renderingPreview&&PopupSurface::pointerOver(this);
  const auto pointer=PopupSurface::pointerPosition();
  const bool pressedHere=PopupSurface::acceptsPointer(this,pointer)&&rect().contains(mapFromGlobal(pointer));
  const bool down=enabled&&!m_renderingPreview&&!m_activationCancelled&&isDown()&&(!m_pointerPress||pressedHere),popupActive=enabled&&!m_renderingPreview&&m_popupActive;
  const QColor primaryColor = appearance == Appearance::Danger ? Theme::dangerColor() : appearance == Appearance::Success ? Theme::successColor() : Theme::accent;
  QColor fill=commandFill(appearance,presentedEnabled,hovered,down,popupActive);
  const bool glass=appearance!=Appearance::BorderOnly&&PixelPaint::isGlassMaterial(m_material);
  const qreal radius=PixelPaint::materialRadius(visualRect(),m_surfaceRadius<0?Theme::actionRadius():Theme::dp(m_surfaceRadius),m_material);
  QColor glassForeground;
  if(m_circle){
    fill=m_colorSwatch.isValid()?m_colorSwatch:QColor(Qt::transparent);
    const QColor outline=hovered?Theme::buttonOutlineColor():QColor(Qt::transparent);
    PixelPaint::circleSurface(p,visualRect(),fill,outline);
  }else if(glass){
    glassForeground=PixelPaint::glassButton(p,visualRect(),radius,primaryColor,
        {presentedEnabled,hovered,down,popupActive||isChecked()||m_action->isChecked(),primary},m_material);
  }else if(!m_contentOnly&&!m_externalBackground){
    if(m_surfaceRadius>=0){fill=commandFill(appearance,presentedEnabled,hovered,down,popupActive);if(primary||hovered||down||popupActive)PixelPaint::roundedSurface(p,visualRect(),radius,fill,Qt::transparent);}
    else fill=paintFlat(p,visualRect(),appearance,presentedEnabled,hovered,down,popupActive,m_onInteractiveRow);
    if(m_emphasizedHover&&hovered&&!down&&!popupActive){fill=Theme::buttonPressedColor();PixelPaint::roundedSurface(p,visualRect(),Theme::actionRadius(),fill,Qt::transparent);}
  }
  if(m_sweep)m_sweep->paint(p,visualRect(),radius,primary?primaryColor:fill);
  const auto contrastFill=Theme::dark||!presentedEnabled?fill:primaryColor;
  QColor foreground = primary ? Theme::filledButtonTextColor(contrastFill,presentedEnabled) : m_density==Density::TitleBar?Theme::titleTextColor("caption"):Theme::text;
  if(!presentedEnabled&&!primary)foreground=Theme::disabledTextColor();
  if(glass)foreground=glassForeground;
  p.setFont(labelFont());
  const int iconWidth=!m_glyphSlot&&m_icon.isEmpty()&&m_action->icon().isNull()?0:
      (m_glyphSlot?glyphSlotExtent():glyphWidthExtent());
  const int desiredGap=iconWidth&&!text().isEmpty()?Theme::dp(m_density==Density::Breadcrumb?4:Theme::iconTextSpacing):0;
  const int trailingWidth=trailingControlsWidth();
  const QString label=m_contentOnly?QString():m_confirmationText.isEmpty()&&m_trailingControls.isEmpty()?text():
      p.fontMetrics().elidedText(text(),Qt::ElideRight,qMax(0,width()-trailingWidth-iconWidth-desiredGap-Theme::dp(2*Theme::buttonPadding)));
  const int gap=label.isEmpty()?0:desiredGap;
  const int textWidth=p.fontMetrics().horizontalAdvance(label);
  qreal left=m_leadingAligned?
      (isRightToLeft()?width()-Theme::dp(Theme::buttonPadding)-iconWidth-gap-textWidth:Theme::dp(Theme::buttonPadding)):
      (width()-trailingWidth-iconWidth-gap-textWidth)/2.0+(isRightToLeft()?trailingWidth:0);
  const bool twoLines=!m_iconOnly&&!m_secondaryLabel.isEmpty();
  if(twoLines)left=isRightToLeft()?width()-Theme::dp(Theme::buttonPadding)-iconWidth:Theme::dp(Theme::buttonPadding);
  if((m_revealOnHover||!m_confirmationText.isEmpty())&&!m_iconOnly){
    const qreal compactLeft=((m_flexibleWidth?width():height())-iconWidth)/2.;
    const qreal fullLeft=m_leadingAligned?Theme::dp(Theme::buttonPadding):
        ((m_flexibleWidth?width():unanimatedPresentationSize(false).width())-iconWidth-gap-textWidth)/2.;
    // Confirmation reveals text beside a fixed compact glyph slot. Using the
    // currently elided label to recenter this slot made it jump every time an
    // additional character fitted during the width animation.
    const qreal centeredLeft=(width()-iconWidth)/2.;
    const qreal confirmationLeft=isRightToLeft()?width()-(height()+iconWidth)/2.: (height()-iconWidth)/2.;
    left=m_confirmationText.isEmpty()?compactLeft+(fullLeft-compactLeft)*m_labelProgress:
        (m_labelProgress<=0?centeredLeft:confirmationLeft);
  }
  if (iconWidth) {
    p.save();
    if(!hovered&&!down&&!popupActive)p.setOpacity(p.opacity()*m_idleGlyphOpacity);
    const int ink=glyphExtent();const int inkWidth=m_glyphSlot?ink:glyphWidthExtent();
    QRectF iconRect(left+(iconWidth-inkWidth)/2.,(height()-ink)/2.,inkWidth,ink);
    if(m_icon.endsWith("-artwork"))Icons::file(p,iconRect,m_icon=="folder-artwork",m_icon=="archive-artwork"?"file.7z":"file.txt");
    else if(!m_icon.isEmpty()){
      const auto explicitColor=presentedEnabled?(property("glyphColor").isValid()?property("glyphColor"):m_action->property("glyphColor")).value<QColor>():QColor();
      Icons::paint(p,iconRect,m_icon,explicitColor.isValid()?explicitColor:foreground,nullptr,m_fitMenuGlyph);
    }
    else m_action->icon().paint(&p,iconRect.toRect(),Qt::AlignCenter,presentedEnabled?QIcon::Normal:QIcon::Disabled);
    p.restore();
  }
  if(!m_trailingGlyph.isEmpty())Icons::paint(p,QRectF(width()-Theme::dp(Theme::buttonPadding+16),(height()-Theme::dp(16))/2.,Theme::dp(16),Theme::dp(16)),m_trailingGlyph,foreground);
  const bool animatedLabel=m_revealOnHover||!m_confirmationText.isEmpty();
  if(twoLines){
    const int padding=Theme::dp(Theme::buttonPadding);
    const int trailing=trailingControlsWidth();
    const int lineHeight=p.fontMetrics().height();
    const QRect logical(padding+iconWidth+gap,(height()-2*lineHeight)/2,
                        qMax(0,width()-2*padding-iconWidth-gap-trailing),2*lineHeight);
    const auto bounds=QStyle::visualRect(layoutDirection(),rect(),logical);
    const auto alignment=Qt::AlignVCenter|(isRightToLeft()?Qt::AlignRight:Qt::AlignLeft);
    p.setPen(foreground);
    const auto secondaryFont=p.font();
    if(m_primaryEmphasized){auto primary=secondaryFont;primary.setWeight(QFont::DemiBold);p.setFont(primary);}
    p.drawText(QRect(bounds.topLeft(),QSize(bounds.width(),lineHeight)),alignment,
               p.fontMetrics().elidedText(text(),Qt::ElideRight,bounds.width()));
    p.setFont(secondaryFont);
    const QRect line(bounds.topLeft()+QPoint(0,lineHeight),QSize(bounds.width(),lineHeight));
    if(m_secondarySecretHidden){
      p.save();p.setClipRect(line,Qt::IntersectClip);
      const auto prefix=p.fontMetrics().elidedText(m_secondarySecretPrefix,Qt::ElideRight,line.width());
      p.drawText(line,Qt::AlignVCenter|Qt::AlignLeft|Qt::TextForceLeftToRight,prefix);
      const int x=line.left()+p.fontMetrics().horizontalAdvance(prefix);
      const auto secret=m_secondaryLabel.mid(m_secondarySecretPrefix.size());
      const qreal step=QFontMetricsF(p.font()).horizontalAdvance(m_secondarySecretValue)/secret.size();
      p.setFont(TextInput::maskedDisplayFont(p.font(),step,this));
      const QFontMetricsF metrics(p.font());
      const qreal baseline=line.top()+(line.height()-metrics.height())/2.+metrics.ascent();
      const int shift=PixelPaint::centeredGlyphShift(this,secret.front(),baseline,line,p.font());
      const qreal advance=metrics.horizontalAdvance(secret.front());
      for(int i=0;i<secret.size()&&x+i*step<line.right()+1;++i)
        p.drawText(QPointF(x+(i+.5)*step-advance/2.,baseline-shift),QString(secret.front()));
      p.restore();
    }else p.drawText(line,alignment,p.fontMetrics().elidedText(m_secondaryLabel,Qt::ElideRight,bounds.width()));
  }else if (!text().isEmpty()&&(!animatedLabel||m_labelProgress>0)) {
    p.save();
    if(animatedLabel){
      const qreal textLeft=left+iconWidth+gap;
      p.setClipRect(QRectF(textLeft,0,qMax(0.,width()-Theme::dp(Theme::buttonPadding)-textLeft),height()),Qt::IntersectClip);
      p.setOpacity(m_labelProgress);
    }
    p.setPen(foreground);
    if(m_density==Density::Breadcrumb){
      const auto ink=QFontMetricsF(p.font()).tightBoundingRect(label);
      p.drawText(QPointF(left+iconWidth+gap,height()/2.-ink.center().y()),label);
    }else p.drawText(QRectF(left+iconWidth+gap,0,textWidth,height()),Qt::AlignVCenter|Qt::AlignLeft,label);
    p.restore();
  }
  if (enabled&&hasFocus()&&window()->testAttribute(Qt::WA_KeyboardFocusChange)) {
    PixelPaint::roundedSurface(p,QRectF(rect()).adjusted(3,3,-3,-3),qMax(0.,radius-3),Qt::transparent,Theme::accent);
  }
}
