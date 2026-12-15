#include "theme.h"
#include "theme_appearance.h"
#include <QApplication>
#include <QtGui/private/qfont_p.h>
#include <QWidget>
#include <QBoxLayout>
#include <QPointer>
#include <QSettings>
#include "../../runtime/runtime_paths.h"
#include <QWheelEvent>
#include <QMouseEvent>
#include <QFocusEvent>
#include <QComboBox>
#include <QSlider>
#include <QDial>
#include <QAbstractSpinBox>
#include <QAbstractScrollArea>
#include <QLineEdit>
#include <QTextEdit>
#include <QPlainTextEdit>
#include <QLabel>
#include <QDebug>
#include <QWindow>
#include <memory>
#include <cmath>

namespace {
int currentScale=100;
QColor mixColor(const QColor &base,const QColor &tint,qreal amount){
  return QColor::fromRgbF(base.redF()*(1-amount)+tint.redF()*amount,
      base.greenF()*(1-amount)+tint.greenF()*amount,base.blueF()*(1-amount)+tint.blueF()*amount);
}

struct LightInteractions {
  QColor hover,pressed;
  LightInteractions(){
    const auto tint=mixColor(Theme::accent,Theme::surface,.18);
    hover=mixColor(Theme::surface,tint,.46);pressed=mixColor(Theme::surface,tint,.60);
  }
};
const LightInteractions &lightInteractions(){
  static QColor previous,previousSurface;
  static LightInteractions colors;
  if(previous!=Theme::accent||previousSurface!=Theme::surface){
    previous=Theme::accent;previousSurface=Theme::surface;colors=LightInteractions();
  }
  return colors;
}
class ScaleInput final : public QObject {
  QPointer<QWidget> clickedAdjustment;
  static bool localWheelZoom(QWidget *widget){
    for(auto *current=widget;current;current=current->parentWidget()){
      if(current->property("sharedWheelZoom").toBool())return true;
      if(current->isWindow())break;
    }
    return false;
  }
  static QWidget *adjustment(QWidget *widget) {
    for(auto *current=widget;current;current=current->parentWidget()) {
      if(qobject_cast<QComboBox *>(current)||qobject_cast<QSlider *>(current)||
         qobject_cast<QDial *>(current)||qobject_cast<QAbstractSpinBox *>(current))return current;
      if(current->isWindow())break;
    }
    return nullptr;
  }
  static bool scrollPastAdjustment(QWidget *control,const QWheelEvent &wheel){
    if(control->isWindow())return false;
    bool routed=false;
    for(QPointer<QWidget> parent=control->parentWidget();parent;){
      auto *area=qobject_cast<QAbstractScrollArea *>(parent.data());
      if(area&&area->isEnabled()){
        auto *viewport=area->viewport();
        const auto global=wheel.globalPosition();
        const auto position=viewport->mapFromGlobal(global);
        if(viewport->rect().contains(position.toPoint())){
          QWheelEvent forwarded(position,global,wheel.pixelDelta(),wheel.angleDelta(),wheel.buttons(),
            wheel.modifiers(),wheel.phase(),wheel.inverted(),wheel.source(),wheel.pointingDevice());
          forwarded.setTimestamp(wheel.timestamp());
          forwarded.ignore();
          QApplication::sendEvent(viewport,&forwarded);
          if(forwarded.isAccepted())return true;
          routed=true;
        }
      }
      if(!parent||parent->isWindow())break;
      parent=parent->parentWidget();
    }
    // Qt also propagates spontaneous wheel events. Once the scroll owners
    // have seen this step, stop the original event from reaching them again.
    return routed;
  }
public:
  using QObject::QObject;
  bool eventFilter(QObject *object,QEvent *event) override {
    auto *widget=qobject_cast<QWidget *>(object);
    if(event->type()==QEvent::MouseButtonPress && widget) {
      auto *mouse=static_cast<QMouseEvent *>(event);
      if(mouse->button()==Qt::LeftButton && !QApplication::activePopupWidget()) {
        auto *next=adjustment(widget);
        if(clickedAdjustment && next!=clickedAdjustment && clickedAdjustment->hasFocus())clickedAdjustment->clearFocus();
        clickedAdjustment=next;
      }
    } else if(event->type()==QEvent::FocusOut && widget && adjustment(widget)==clickedAdjustment) {
      if(static_cast<QFocusEvent *>(event)->reason()!=Qt::PopupFocusReason)clickedAdjustment.clear();
    } else if(event->type()==QEvent::Hide && widget==clickedAdjustment)clickedAdjustment.clear();
    if(event->type()==QEvent::Wheel){
      auto *wheel=static_cast<QWheelEvent *>(event);
      QWidget *wheelWidget=widget;
      if(!wheelWidget)if(auto *nativeWindow=qobject_cast<QWindow *>(object)){
        for(auto *top:QApplication::topLevelWidgets())if(top->windowHandle()==nativeWindow){
          const auto local=top->mapFromGlobal(wheel->globalPosition().toPoint());
          wheelWidget=top->childAt(local);if(!wheelWidget)wheelWidget=top;break;
        }
      }
      if(!wheelWidget)wheelWidget=QApplication::widgetAt(wheel->globalPosition().toPoint());
      if(auto *control=adjustment(wheelWidget);control&&control->window()->property("sharedContentBusy").toBool()){
        wheel->accept();return true;
      }
      if(qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES"))qInfo()<<"widgets-wheel"<<object->metaObject()->className()
        <<(wheelWidget?wheelWidget->metaObject()->className():"null")<<(wheelWidget?wheelWidget->objectName():QString())<<wheel->angleDelta()<<wheel->modifiers();
      if(wheel->modifiers().testFlag(Qt::ControlModifier)&&localWheelZoom(wheelWidget)){
        // Native Windows wheel delivery first targets QWindow. Route that event
        // to the hit-tested local owner so its bounded zoom handler consumes it;
        // returning false here would only suppress global scale without ever
        // delivering the event to the preview viewport.
        if(!widget&&wheelWidget){
          const bool handled=QApplication::sendEvent(wheelWidget,wheel);
          if(handled||wheel->isAccepted()){wheel->accept();return true;}
        }
        return false;
      }
      if(wheel->modifiers().testFlag(Qt::ControlModifier)&&wheel->angleDelta().y()){
        Theme::setScalePercent(qRound(Theme::scalePercent()+(wheel->angleDelta().y()>0?100./14.3:-100./14.3)));
        wheel->accept();return true;
      }
      // Let QWidgetWindow perform its normal hit-testing and popup routing
      // first. Only the actual widget delivery may bypass an inactive editor.
      if(auto *control=adjustment(widget)) {
        const auto *focus=QApplication::focusWidget();
        if(clickedAdjustment!=control || !focus || (focus!=control&&!control->isAncestorOf(focus)) ||
           !control->rect().contains(control->mapFromGlobal(wheel->globalPosition().toPoint()))) {
          wheel->setAccepted(scrollPastAdjustment(control,*wheel));return true;
        }
      }
    }
    return false;
  }
};
struct Metric {
  QPointer<QWidget> widget;
  QSize minimum,maximum;
  QMargins padding,layoutPadding;
  int spacing=-1;
};
}
QColor Theme::buttonHoverColor(bool onInteractiveRow){const auto color=dark?hover:lightInteractions().hover;return onInteractiveRow?mixColor(color,Qt::white,.18):color;}
QColor Theme::captionTabHoverColor(){return dark?surface.lighter(112):buttonHoverColor();}
QColor Theme::captionTabSeparatorColor(){auto color=titleTextColor("caption");color.setAlphaF(.16);return color;}
int Theme::menuRowHeight(){return qMax(actionHeight(),QFontMetrics(font(bodyFontPixels())).height()+2*menuItemVerticalPadding());}
QColor Theme::disabledButtonFillColor(const QColor &accent){return mixColor(surface,accent,.14);}
QColor Theme::primaryButtonFill(bool enabled,bool hovered,bool down){
  if(!enabled)return disabledButtonFillColor(accent);
  const auto idle=accent.darker(120);
  if(down)return idle.darker(110);
  return hovered?accent:idle;
}
qreal Theme::relativeLuminance(const QColor &color){
  const auto linear=[](qreal value){return value<=.04045?value/12.92:std::pow((value+.055)/1.055,2.4);};
  return .2126*linear(color.redF())+.7152*linear(color.greenF())+.0722*linear(color.blueF());
}
QColor Theme::filledButtonTextColor(const QColor &fill,bool enabled){
  const qreal background=relativeLuminance(fill);
  if(!enabled)for(const auto &candidate:{disabledTextColor(),text}){
    const qreal foreground=relativeLuminance(candidate);
    if((qMax(background,foreground)+.05)/(qMin(background,foreground)+.05)>=4.5)return candidate;
  }
  // Night mode deliberately keeps white ink on brighter accent faces.
  const qreal whiteContrastThreshold=dark?2.09:3.5;
  if(enabled)return 1.05/(background+.05)>=whiteContrastThreshold?QColor(Qt::white):QColor(Qt::black);
  return background>.179?QColor(Qt::black):QColor(Qt::white);
}
QColor Theme::linkTextColor(){return dark?mixColor(accent,text,.42):QColor("#08375f");}
QColor Theme::buttonPressedColor(){return dark?pressed:lightInteractions().pressed;}
QColor Theme::scrollThumbColor(bool hovered,bool down,bool enabled){
  const auto tint=mixColor(text,accent,.55);
  return mixColor(surface,tint,!enabled?.24:down?.72:hovered?.60:.48);
}
QColor Theme::sliderTrackColor(){return mixColor(surface,accent,dark?.34:.23);}
QBrush Theme::progressFillBrush(const QRectF &rail,bool warning){
  const QColor base=warning?dangerColor():accent;
  QLinearGradient gradient(rail.topLeft(),rail.topRight());
  gradient.setColorAt(0.,base);
  gradient.setColorAt(1.,base.lighter(155));
  return QBrush(gradient);
}
QColor Theme::progressTrackColor(){
  const auto neutral=mixColor(surface,QColor("#808080"),dark?.24:.30);
  return dark?neutral:mixColor(neutral,accent,.12);
}
QColor Theme::avatarFillColor(){return mixColor(surface,accent,dark?.48:.38);}
QBrush Theme::avatarFaceBrush(const QRectF &bounds,const QColor &base){
  if(!dark)return QBrush(base);
  QLinearGradient gradient(bounds.topLeft(),bounds.bottomRight());
  gradient.setColorAt(0.,mixColor(base,Qt::white,.22));
  gradient.setColorAt(.5,base);
  gradient.setColorAt(1.,mixColor(base,Qt::black,.28));
  return QBrush(gradient);
}
QBrush Theme::avatarOutlineBrush(const QRectF &bounds){
  const auto base=buttonOutlineColor();
  if(!dark)return QBrush(base);
  const auto tintedEdge=mixColor(base,accent,.65);
  QLinearGradient gradient(bounds.topLeft(),bounds.bottomRight());
  gradient.setColorAt(0.,mixColor(tintedEdge,Qt::white,.45));
  gradient.setColorAt(1.,mixColor(tintedEdge,Qt::white,.18));
  return QBrush(gradient);
}
QColor Theme::rowHoverColor(){return dark?mixColor(surface,hover,.65):hover;}
QColor Theme::sliderTickColor(){auto color=accent;color.setAlphaF(dark?.65:.55);return color;}
QColor Theme::placeholderTextColor(){
  const int muted=(qGray(text.rgb())*3+qGray(surface.rgb())*2+2)/5;
  return QColor(muted,muted,muted);
}
QColor Theme::navigationFill(bool selected,bool hovered,bool down){
  if(selected)return primaryButtonFill(true,hovered,down);
  if(dark)return down?pressed:hovered?hover:QColor(Qt::transparent);
  const auto &colors=lightInteractions();
  return down?colors.pressed:hovered?colors.hover:QColor(Qt::transparent);
}
QColor Theme::navigationTextColor(bool selected,bool hovered,bool down){
  return selected?filledButtonTextColor(dark?navigationFill(true,hovered,down):accent):text;
}
QBrush Theme::backgroundBrush(const QWidget *widget){
  if(backgroundField.style()==Qt::NoBrush||!widget)return QBrush(background);
  const auto *root=widget->window();
  const auto origin=widget->mapTo(root,QPoint());
  auto brush=backgroundField;
  QTransform transform;transform.translate(-origin.x(),-origin.y());
  transform.scale(root->width()/48.,root->height()/48.);brush.setTransform(transform);
  return brush;
}
QBrush Theme::surfaceBrush(const QRectF &bounds){
  if(surfaceField.style()==Qt::NoBrush||bounds.isEmpty())return QBrush(surface);
  const qreal progress=qBound(0.,(bounds.width()/bounds.height()-1.5)*2,1.);
  const qreal blend=progress*progress*(3-2*progress);
  const qreal remaining=1-blend;
  const bool horizontal=remaining<1e-6;
  auto brush=horizontal?surfaceHorizontalField:surfaceField;QTransform transform;
  // Keep bilinear samples between endpoint pixel centers, not repeated tiles.
  if(horizontal){
    transform.translate(bounds.left(),bounds.top());transform.scale(bounds.width()/47.,bounds.height());
  }else{
    // Inverse sampling is (u, (1-blend)*v + blend*u), so direction changes
    // continuously without intermediate images or repaint animations.
    transform=QTransform(bounds.width()/47.,-bounds.height()*blend/(47*remaining),
        0,bounds.height()/(47*remaining),bounds.left(),bounds.top());
  }
  transform.translate(-.5,-.5);
  brush.setTransform(transform);return brush;
}
QColor Theme::surfaceOutlineColor(){
  if(!dark)return QColor(Qt::white);
  const auto *appearance=ThemeAppearance::instance();
  const qreal base=appearance->nightInputBase().lightness();
  const qreal defaultLevel=base+ThemeAppearance::nightCardMaximumLift*ThemeAppearance::defaultCardBrightness();
  const qreal currentLevel=base+ThemeAppearance::nightCardMaximumLift*appearance->cardBrightness();
  const int gray=defaultLevel>0?qBound(0,qRound(78*currentLevel/defaultLevel),255):78;
  return QColor(gray,gray,gray);
}
QColor Theme::buttonOutlineColor(){
  const int weight=dark?65:52;
  const auto mix=[weight](int base,int foreground){return (base*(255-weight)+foreground*weight+127)/255;};
  return QColor(mix(surface.red(),text.red()),mix(surface.green(),text.green()),mix(surface.blue(),text.blue()));
}
QColor Theme::inputFillColor(){
  if(!dark)return surface;
  const auto base=mixColor(ThemeAppearance::instance()->nightInputBase(),surface,.35);
  return mixColor(base,QColor(Qt::black),.08);
}
QColor Theme::inputOutlineColor(){return mixColor(mixColor(surface,dark?QColor(Qt::black):background,dark?.07:.65),text,dark?.13:.11);}
QColor Theme::inputOutlineColor(qreal hover){return mixColor(inputOutlineColor(),buttonOutlineColor(),qBound(0.,hover,1.));}
Theme::Notifier *Theme::notifier(){
  static QPointer<Notifier> owner;
  if(!owner){owner=new Notifier(qApp);qApp->installEventFilter(new ScaleInput(owner));}
  return owner;
}
int Theme::scalePercent(){return currentScale;}
qreal Theme::scaleFactor(){return 1.10*currentScale/100.;}
int Theme::dp(qreal value){return qRound(value*scaleFactor());}
void Theme::applyApplicationDefaults(){qApp->setFont(font());qApp->setPalette(palette());}
void Theme::initializePreferences(){
  bool ok=false;const int override=qEnvironmentVariableIntValue("WIDGETS_UI_SCALE",&ok);
  setScalePercent(ok?override:RuntimePaths::settings().value("ui/zoomPercent",100).toInt());
}
void Theme::setScalePercent(int percent){
  percent=qBound(85,percent,200);if(percent==currentScale)return;
  // Scaling is one layout transaction. Nested repaints from a control must
  // not publish new font/metrics with the preceding window/card geometry.
  QList<QPointer<QWidget>> presentations;
  for(auto *window:QApplication::topLevelWidgets())if(window->isVisible()&&window->updatesEnabled()){
    presentations.append(window);window->setUpdatesEnabled(false);
  }
  const qreal previous=scaleFactor();
  for(auto *widget:QApplication::allWidgets()){
    if(!widget->property("baseFontPixels").isValid()&&widget->font().pixelSize()>0)
      widget->setProperty("baseFontPixels",widget->font().pixelSize()/previous);
  }
  currentScale=percent;
  // Explicit test scale never overwrites the user's normal launch preference.
  if(!qEnvironmentVariableIsSet("WIDGETS_UI_SCALE"))RuntimePaths::settings().setValue("ui/zoomPercent",percent);
  qApp->setFont(font());
  for(auto *widget:QApplication::allWidgets()){
    if(widget->property("baseFontPixels").isValid()){
      auto f=widget->font();f.setPixelSize(qMax(1,qRound(widget->property("baseFontPixels").toReal()*scaleFactor())));
      widget->setFont(f);
    }
    widget->updateGeometry();widget->update();
  }
  emit notifier()->scaleChanged(percent);
  const auto settleLayouts=[](auto &&self,QWidget *window)->void{
    if(window->layout())window->layout()->activate();
    for(auto *child:window->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly))
      if(!child->isWindow())self(self,child);
  };
  for(const auto &window:presentations)if(window)settleLayouts(settleLayouts,window);
  for(const auto &window:presentations)if(window)window->setUpdatesEnabled(true);
  if(qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES"))
    qInfo().nospace()<<"widgets-scale percent="<<percent<<" widgets="<<QApplication::allWidgets().size();
}
void Theme::bindDesignMetrics(QWidget *root){
  if(root->property("designMetricsBound").toBool())return;
  root->setProperty("designMetricsBound",true);
  auto metrics=std::make_shared<QVector<Metric>>();
  const auto collect=[&](auto &&self,QWidget *widget)->void {
    if(widget->property("scaleManaged").toBool())return;
    Metric metric;metric.widget=widget;metric.minimum=widget->minimumSize();metric.maximum=widget->maximumSize();
    metric.padding=widget->contentsMargins();
    if(widget->layout()){metric.layoutPadding=widget->layout()->contentsMargins();metric.spacing=widget->layout()->spacing();}
    metrics->append(metric);
    for(auto *child:widget->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly))self(self,child);
  };
  collect(collect,root);
  const auto apply=[metrics](int){
    const auto margin=[](QMargins m){return QMargins(dp(m.left()),dp(m.top()),dp(m.right()),dp(m.bottom()));};
    for(const auto &entry:*metrics)if(auto *widget=entry.widget.data()){
      widget->setMinimumSize(dp(entry.minimum.width()),dp(entry.minimum.height()));
      widget->setMaximumSize(entry.maximum.width()==QWIDGETSIZE_MAX?QWIDGETSIZE_MAX:dp(entry.maximum.width()),
                            entry.maximum.height()==QWIDGETSIZE_MAX?QWIDGETSIZE_MAX:dp(entry.maximum.height()));
      widget->setContentsMargins(margin(entry.padding));
      if(widget->layout()&&!widget->property("layoutScaleManaged").toBool()){
        widget->layout()->setContentsMargins(margin(entry.layoutPadding));
        if(entry.spacing>=0)widget->layout()->setSpacing(dp(entry.spacing));
      }
    }
  };
  QObject::connect(notifier(),&Notifier::scaleChanged,root,apply);apply(currentScale);
}

void Theme::setDark(bool enabled) {
  if(dark==enabled)return;
  ThemeAppearance::instance()->flushPreview();
  dark=enabled;
  background=QColor(dark?"#202020":"#fcfcfc");
  surface=QColor(dark?"#292929":"#ffffff");
  text=dark?QColor("#e8e8e8"):dayTextColor();
  strongText=dark?QColor("#ffffff"):dayStrongTextColor();
  border=QColor(dark?"#444444":"#edebe9");
  selection=QColor(dark?"#184567":"#eaf3fd");
  hover=QColor(dark?"#363636":"#f3f3f3");
  pressed=QColor(dark?"#484848":"#e8e8e8");
  divider=QColor(dark?"#3c3c3c":"#f0efee");
  ThemeAppearance::instance()->applyColors();
}

QFont Theme::font(int pixels, QFont::Weight weight) {
  static const QStringList families{QStringLiteral("Segoe UI"),QStringLiteral("Microsoft YaHei UI"),
      QStringLiteral("Noto Sans CJK SC"),QStringLiteral("sans-serif")};
  QFont result;
  result.setFamilies(families);
  result.setPixelSize(qMax(1,dp(pixels)));
  result.setWeight(weight);
  return result;
}

QFont Theme::compactLabelFont(int pixels, QFont::Weight weight) {
  auto result=font(pixels,weight);
  result.setHintingPreference(QFont::PreferNoHinting);
  return result;
}

QFont Theme::latinFont(int pixels, QFont::Weight weight) {
  auto result=font(pixels,weight);
  result.setFamilies({result.families().constFirst()});
  result.setStyleStrategy(QFont::NoFontMerging);
  return result;
}

QFont Theme::fontF(qreal pixels, QFont::Weight weight) {
  auto result=font(auxiliaryFontPixels(),weight);
  const qreal pointsPerPixel=72./QFontPrivate::get(result)->dpi;
  result.setPointSizeF(qMax(1.,pixels*scaleFactor())*pointsPerPixel);
  return result;
}

QPalette Theme::palette(const QWidget *widget) {
  QPalette p;
  p.setColor(QPalette::Window, background);
  p.setColor(QPalette::Base, surface);
  if(widget&&widget->property("themeTransparentItemBase").toBool())p.setColor(QPalette::Base,Qt::transparent);
  if(widget&&widget->property("sharedRoundedInput").toBool()){
    p.setColor(QPalette::Base,Qt::transparent);p.setColor(QPalette::Window,Qt::transparent);
  }
  p.setColor(QPalette::Button, surface);
  p.setColor(QPalette::AlternateBase, hover);
  p.setColor(QPalette::Mid, border);
  p.setColor(QPalette::ToolTipBase, surface);
  p.setColor(QPalette::ToolTipText, text);
  p.setColor(QPalette::Text, text);
  for(auto group:{QPalette::Active,QPalette::Inactive,QPalette::Disabled})
    p.setColor(group,QPalette::PlaceholderText,placeholderTextColor());
  p.setColor(QPalette::WindowText, text);
  p.setColor(QPalette::ButtonText, text);
  if(widget&&!widget->property("themeTextRole").toString().isEmpty()){
    const auto role=widget->property("themeTextRole").toString();
    p.setColor(QPalette::WindowText,role=="status-success"?statusSuccessTextColor():role=="status-error"?statusErrorTextColor():role=="secondary"?secondaryTextColor():titleTextColor(role));
  }
  if(widget&&widget->property("themeMenuText").toBool())
    for(auto group:{QPalette::Active,QPalette::Inactive})
      for(auto role:{QPalette::Text,QPalette::WindowText,QPalette::ButtonText})p.setColor(group,role,menuEnabledTextColor());
  p.setColor(QPalette::Link,linkTextColor());
    for(auto role:{QPalette::Text,QPalette::WindowText,QPalette::ButtonText})
      p.setColor(QPalette::Disabled,role,disabledTextColor());
  const QWidget *owner=widget;
  if(widget)if(const auto *area=qobject_cast<const QAbstractScrollArea *>(widget->parentWidget()))
    if(widget==area->viewport())owner=area;
  const auto *label=qobject_cast<const QLabel *>(owner);
  const bool selectable=qobject_cast<const QLineEdit *>(owner)||qobject_cast<const QTextEdit *>(owner)
    ||qobject_cast<const QPlainTextEdit *>(owner)||(label&&(label->textInteractionFlags().testFlag(Qt::TextSelectableByMouse)
      ||label->textInteractionFlags().testFlag(Qt::TextSelectableByKeyboard)));
  p.setColor(QPalette::Highlight,owner&&owner->property("cardListPresentation").toBool()?QColor(Qt::transparent):selectable?textSelectionColor():
      widget&&widget->property("themeMenuText").toBool()?buttonHoverColor():selection);
  p.setColor(QPalette::HighlightedText, strongText);
  return p;
}
