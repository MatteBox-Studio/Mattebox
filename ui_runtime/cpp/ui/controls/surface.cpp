#include "surface.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include "../theme/theme_appearance.h"
#include "popup_surface.h"
#include "navigation_splitter.h"
#include "smooth_scroll.h"
#include "../../windowing/window_shadow_paint.h"
#include <QEvent>
#include <QPointer>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>
#include <QAbstractScrollArea>
#include <QScrollBar>
#include <QScopedValueRollback>
#include <QApplication>
#include <QGraphicsEffect>
#include <QMouseEvent>
#include <QVariantAnimation>
#include <QVector3D>
#include <QChildEvent>
#include <QHash>
#include <QtMath>

namespace {
class SurfacePerspective final : public QGraphicsEffect {
public:
  explicit SurfacePerspective(Surface *surface):QGraphicsEffect(surface),m_surface(surface){
    setObjectName("sharedSurfacePerspective");watch(surface);qApp->installEventFilter(this);
    connect(&m_motion,&QVariantAnimation::valueChanged,this,[this](const QVariant &value){
      const auto v=value.value<QVector3D>();m_position=QPointF(v.x(),v.y());
      m_glowOpacity=m_hovered?v.z():m_fadeStart*qMax(0.,1.-m_motion.currentTime()/150.);update();
    });
    connect(&m_motion,&QVariantAnimation::finished,this,[this]{if(!m_hovered){m_position=QPointF();update();}});
  }
  ~SurfacePerspective() override {qApp->removeEventFilter(this);for(auto it=m_tracking.begin();it!=m_tracking.end();++it)if(it.key())it.key()->setMouseTracking(it.value());}
protected:
  QRectF boundingRectFor(const QRectF &source) const override {
    const qreal margin=qCeil(qMax(source.width(),source.height())*.04)+2;
    return source.adjusted(-margin,-margin,margin,margin);
  }
  bool eventFilter(QObject *object,QEvent *event) override {
    if(auto *widget=qobject_cast<QWidget *>(object)){
      if(event->type()==QEvent::ChildAdded && m_tracking.contains(widget)){
        auto *child=static_cast<QChildEvent *>(event)->child();if(auto *w=qobject_cast<QWidget *>(child))watch(w);
      }
      if(event->type()==QEvent::Destroy)m_tracking.remove(widget);
      if(widget==m_surface&&(event->type()==QEvent::Hide||event->type()==QEvent::EnabledChange)&&(!m_surface->isVisible()||!m_surface->isEnabled())){m_hovered=false;m_motion.stop();m_position=QPointF();m_glowOpacity=0;update();}
      if(event->type()==QEvent::MouseMove && (widget==m_surface||m_surface->isAncestorOf(widget)) && m_surface->isEnabled()){
        auto *mouse=static_cast<QMouseEvent *>(event);const QPointF p=m_surface->mapFromGlobal(mouse->globalPosition().toPoint());
        if(m_surface->rect().contains(p.toPoint())){m_hovered=true;m_glowPosition=p;const QPointF center=m_surface->rect().center();animate(QPointF(qBound(-1.,(p.x()-center.x())/qMax(1.,center.x()),1.),qBound(-1.,(p.y()-center.y())/qMax(1.,center.y()),1.)));}
      }
      if(event->type()==QEvent::Leave&&widget==m_surface){m_hovered=false;animate(QPointF());}
    }
    return false;
  }
  void draw(QPainter *painter) override {
    const qreal dpr=m_surface->devicePixelRatioF()*1.0;const QSize size=m_surface->size();
    if((!m_hovered&&m_position.isNull()&&m_motion.state()!=QAbstractAnimation::Running)||qint64(qCeil(size.width()*dpr))*qCeil(size.height()*dpr)*4>16*1024*1024){drawSource(painter);return;}
    QPoint offset;const QPixmap source=sourcePixmap(Qt::LogicalCoordinates,&offset,QGraphicsEffect::NoPad);
    if(source.isNull()){drawSource(painter);return;}
    const QPointF center=m_surface->rect().center();QTransform transform;transform.translate(center.x(),center.y());
    transform.rotate(-m_position.x()*8,Qt::YAxis);transform.rotate(-m_position.y()*8,Qt::XAxis);
    const qreal scale=1.+0.01*qMin(1.,qSqrt(QPointF::dotProduct(m_position,m_position)));transform.scale(scale,scale);transform.translate(-center.x(),-center.y());
    painter->save();painter->setRenderHint(QPainter::Antialiasing,true);painter->setRenderHint(QPainter::SmoothPixmapTransform,true);painter->setTransform(transform,true);painter->drawPixmap(offset,source);
    if(m_glowOpacity>0){painter->setOpacity(painter->opacity()*m_glowOpacity);PixelPaint::perspectiveHighlight(*painter,m_surface->bodyRect(),m_surface->cornerRadius(),m_glowPosition);}
    painter->restore();
  }
private:
  void watch(QWidget *widget){if(m_tracking.contains(widget))return;m_tracking.insert(widget,widget->hasMouseTracking());connect(widget,&QObject::destroyed,this,[this,widget]{m_tracking.remove(widget);});widget->setMouseTracking(true);for(auto *child:widget->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly))watch(child);}
  void animate(const QPointF &target){m_motion.stop();m_fadeStart=m_glowOpacity;m_motion.setDuration(m_hovered?120:300);m_motion.setEasingCurve(QEasingCurve::OutQuad);m_motion.setStartValue(QVector3D(m_position.x(),m_position.y(),m_glowOpacity));m_motion.setEndValue(QVector3D(target.x(),target.y(),m_hovered?1:0));m_motion.start();}
  Surface *m_surface;QHash<QWidget *,bool> m_tracking;QVariantAnimation m_motion;QPointF m_position,m_glowPosition;qreal m_glowOpacity=0,m_fadeStart=0;bool m_hovered=false;
};
class SurfaceShadow final : public QWidget {
public:
  int radius=0;
  qreal strength=1;
  QPoint paintOffset;
  QSize paintSize;
  explicit SurfaceShadow(QWidget *parent):QWidget(parent){
    setObjectName("sharedSurfaceShadow");setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);setAutoFillBackground(false);
  }
protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    WindowShadowPaint::paint(painter,QRectF(paintOffset,paintSize.isValid()?paintSize:size()),Surface::elevationShadowInset(),radius,WindowShadowPaint::Profile::Surface,strength);
  }
};
class SurfaceElevation final : public QObject {
public:
  explicit SurfaceElevation(QWidget *target):QObject(target),m_target(target){
    setObjectName("sharedSurfaceElevation");target->installEventFilter(this);
    connect(ThemeAppearance::instance(),&ThemeAppearance::changed,this,[this]{synchronize();});
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{synchronize();});
    synchronize();
  }
  ~SurfaceElevation() override {clearAncestors();retireEdge();retireShadow(m_shadow&&m_shadow->parentWidget()&&!m_shadow->parentWidget()->isVisible());}
  qreal opacity()const{return m_opacity;}
  qreal strength()const{return (Theme::dark?m_nightStrength:m_dayStrength)*m_hoverStrength;}
  void setHoverStrength(qreal value){if(m_hoverStrength==value)return;m_hoverStrength=value;refreshStrength();}
  void setOpacity(qreal value){
    value=qBound(qreal(0),value,qreal(1));if(m_opacity==value)return;m_opacity=value;
    synchronize();
  }
  void setNightStrength(qreal value){value=qBound(qreal(1),value,qreal(2.5));if(m_nightStrength==value)return;m_nightStrength=value;refreshStrength();m_target->update();}
  void setDayStrength(qreal value){value=qBound(qreal(1),value,qreal(2.5));if(m_dayStrength==value)return;m_dayStrength=value;refreshStrength();m_target->update();}
protected:
  bool eventFilter(QObject *watched,QEvent *event) override {
    if(watched!=m_target){if(event->type()==QEvent::Move||event->type()==QEvent::Resize||event->type()==QEvent::Show||event->type()==QEvent::Hide)syncEdge();return false;}
    switch(event->type()){
    case QEvent::ParentAboutToChange:case QEvent::Hide:
      retireEdge();clearAncestors();retireShadow(m_shadow&&m_shadow->parentWidget()&&!m_shadow->parentWidget()->isVisible());break;
    case QEvent::Show:case QEvent::Move:case QEvent::Resize:case QEvent::ParentChange:case QEvent::ZOrderChange:
      synchronize();break;
    default:break;
    }
    return false;
  }
private:
  void retireEdge(){if(!m_edge)return;auto edge=m_edge;m_edge.clear();edge->hide();m_retiringEdge=edge;connect(edge,&QObject::destroyed,this,[this]{m_retiringEdge.clear();syncEdge();});edge->deleteLater();}
  void clearAncestors(){for(const auto &item:m_ancestors)if(item)item->removeEventFilter(this);m_ancestors.clear();for(const auto &connection:m_scrollConnections)disconnect(connection);m_scrollConnections.clear();}
  void syncEdge(){
    if(m_syncingEdge)return;QScopedValueRollback<bool> guard(m_syncingEdge,true);
    auto *parent=m_target->parentWidget();if(!parent||!m_shadow||!m_target->isVisible()){retireEdge();return;}
    NavigationSplitter *splitter=nullptr;QAbstractScrollArea *scroll=nullptr;
    for(auto *item=parent;item;item=item->parentWidget()){
      if(!m_ancestors.contains(item)){m_ancestors.append(item);item->installEventFilter(this);
        if(auto *area=qobject_cast<QAbstractScrollArea *>(item)){
          m_scrollConnections.append(connect(area->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{syncEdge();}));
          m_scrollConnections.append(connect(area->horizontalScrollBar(),&QScrollBar::valueChanged,this,[this]{syncEdge();}));
        }
        if(auto *owner=qobject_cast<NavigationSplitter *>(item)){
          m_scrollConnections.append(connect(owner,&NavigationSplitter::navigationEdgeChanged,this,[this]{syncEdge();}));
          m_scrollConnections.append(connect(owner,&QSplitter::splitterMoved,this,[this]{syncEdge();}));
        }}
      if(!scroll)scroll=qobject_cast<QAbstractScrollArea *>(item);
      if((splitter=qobject_cast<NavigationSplitter *>(item)))break;
    }
    if(!splitter||!scroll||!splitter->navigationVisible()){retireEdge();return;}
    if(auto *navigation=splitter->widget(0);navigation&&!m_ancestors.contains(navigation)){m_ancestors.append(navigation);navigation->installEventFilter(this);}
    auto *navigation=splitter->widget(0);if(!navigation||!navigation->isVisible()){retireEdge();return;}
    const QRect full(m_target->mapTo(splitter,QPoint())+m_shadow->geometry().topLeft()-m_target->pos(),m_shadow->size());
    const QRect navigationRect(navigation->mapTo(splitter,QPoint()),navigation->size());
    const QRect viewportRect(scroll->viewport()->mapTo(splitter,QPoint()),scroll->viewport()->size());
    const QRect verticalClip(navigationRect.left(),viewportRect.top(),navigationRect.width(),viewportRect.height());
    const QRect fragment=full.intersected(navigationRect).intersected(verticalClip);
    if(fragment.isEmpty()){retireEdge();return;}
    if(m_retiringEdge)return;auto *host=splitter->parentWidget();if(!host){retireEdge();return;}
    if(!m_edge){m_edge=new SurfaceShadow(host);m_edge->setObjectName("sharedSurfaceEdgeShadow");}
    m_edge->radius=m_shadow->radius;m_edge->strength=m_shadow->strength;m_edge->paintOffset=full.topLeft()-fragment.topLeft();m_edge->paintSize=full.size();
    m_edge->setGeometry(QRect(splitter->mapTo(host,fragment.topLeft()),fragment.size()));m_edge->raise();m_edge->show();m_edge->update();
  }
  void retireShadow(bool deferred){
    if(!m_shadow)return;auto shadow=m_shadow;m_shadow.clear();
    if(!deferred){delete shadow.data();return;}
    m_retiringShadow=shadow;shadow->hide();connect(shadow,&QObject::destroyed,this,[this]{m_retiringShadow.clear();synchronize();});shadow->deleteLater();
  }
  void synchronize(){
    auto *parent=m_target->parentWidget();
    if(m_opacity<=0||Theme::surfaceShadowOpacity()<=0||!parent||m_target->isWindow()||!m_target->isVisible()||m_target->size().isEmpty()){
      retireShadow(m_shadow&&m_shadow->parentWidget()&&!m_shadow->parentWidget()->isVisible());return;
    }
    if(m_retiringShadow)return;
    if(!m_shadow)m_shadow=new SurfaceShadow(parent);
    refreshStrength();
    QRectF body(m_target->rect());
    int radius=Theme::surfaceRadius();
    if(auto *surface=dynamic_cast<Surface *>(m_target)){body=surface->bodyRect();radius=surface->cornerRadius();}
    if(m_shadow->radius!=radius){m_shadow->radius=radius;m_shadow->update();}
    const int spread=Surface::elevationShadowInset();
    const QRect geometry=body.translated(m_target->pos()).adjusted(-spread,-spread,spread,spread)
        .translated(0,Surface::elevationShadowOffset()).toAlignedRect();
    if(m_shadow->geometry()!=geometry)m_shadow->setGeometry(geometry);
    m_shadow->stackUnder(m_target);m_shadow->show();syncEdge();
  }
  QWidget *m_target;
  QPointer<SurfaceShadow> m_shadow,m_retiringShadow;
  QPointer<SurfaceShadow> m_edge,m_retiringEdge;
  bool m_syncingEdge=false;
  QList<QPointer<QWidget>> m_ancestors;
  QList<QMetaObject::Connection> m_scrollConnections;
  qreal m_opacity=1;
  qreal m_nightStrength=1,m_dayStrength=1,m_hoverStrength=1;
  void refreshStrength(){if(m_shadow){m_shadow->strength=m_opacity*strength();m_shadow->update();}if(m_edge){m_edge->strength=m_opacity*strength();m_edge->update();}}
};
}
void Surface::installElevation(QWidget *target){
  if(!target->findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly))new SurfaceElevation(target);
}
void Surface::setElevationOpacity(QWidget *target,qreal opacity){
  installElevation(target);
  auto *elevation=static_cast<SurfaceElevation *>(target->findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly));
  elevation->setOpacity(opacity);
}
qreal Surface::elevationOpacity(const QWidget *target){
  const auto *elevation=static_cast<const SurfaceElevation *>(target->findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly));
  return elevation?elevation->opacity():1;
}
void Surface::setNightElevationStrength(QWidget *target,qreal strength){
  installElevation(target);
  auto *elevation=static_cast<SurfaceElevation *>(target->findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly));
  elevation->setNightStrength(strength);
}
void Surface::setDayElevationStrength(QWidget *target,qreal strength){
  installElevation(target);
  auto *elevation=static_cast<SurfaceElevation *>(target->findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly));
  elevation->setDayStrength(strength);
}
void Surface::setNotificationElevation(QWidget *target){
  setDayElevationStrength(target,1.5);
  setNightElevationStrength(target,1.35);
}
qreal Surface::elevationStrength(const QWidget *target){
  const auto *elevation=static_cast<const SurfaceElevation *>(target->findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly));
  return elevation?elevation->strength():1;
}

Surface::Surface(Kind kind,QWidget *parent):QWidget(parent),m_kind(kind){
  setProperty("sharedSurfaceNightGradient",true);
  if(kind==Kind::Background || kind==Kind::WorkspaceBar || kind==Kind::TrackingBar || kind==Kind::Groove)setAttribute(Qt::WA_OpaquePaintEvent);
  else installElevation(this);
  if(kind==Kind::Settings)ensureContentLayout();
}
void Surface::setNightGradientEnabled(bool enabled){
  if(property("sharedSurfaceNightGradient").toBool()==enabled)return;
  setProperty("sharedSurfaceNightGradient",enabled);update();
  for(auto *child:findChildren<QWidget *>())child->update();
}
void Surface::setInteractive(bool interactive){if(m_interactive==interactive)return;m_interactive=interactive;setMouseTracking(interactive);
  m_hoverElevationEnabled=interactive;
  m_hovered=interactive&&isVisible()&&PopupSurface::pointerOver(this);
  refreshHoverElevation();update();}
void Surface::refreshHoverElevation(){
  auto *elevation=static_cast<SurfaceElevation *>(findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly));
  if(elevation)elevation->setHoverStrength(m_hoverElevationEnabled&&m_hovered?1.8:1.);
}
void Surface::setHoverElevationEnabled(bool enabled){if(m_hoverElevationEnabled==enabled)return;m_hoverElevationEnabled=enabled;refreshHoverElevation();}
void Surface::setPerspectiveEnabled(bool enabled){
  auto *effect=dynamic_cast<SurfacePerspective *>(graphicsEffect());
  if(enabled&&!graphicsEffect()){setGraphicsEffect(new SurfacePerspective(this));update();}
  else if(!enabled&&effect){setGraphicsEffect(nullptr);update();}
}
bool Surface::event(QEvent *event){
  if(event->type()==QEvent::Hide&&m_sectionMotion)
    m_sectionMotion->setCurrentTime(m_sectionMotion->duration());
  if(m_interactive&&(event->type()==QEvent::Enter||event->type()==QEvent::Leave||event->type()==QEvent::Hide)){
    m_hovered=event->type()==QEvent::Enter;refreshHoverElevation();update();
  }
  return QWidget::event(event);
}
QVBoxLayout *Surface::ensureContentLayout(){
  if(!m_contentLayout){
    setProperty("layoutScaleManaged",true);
    m_contentLayout=new QVBoxLayout(this);
    const auto refresh=[this](int){refreshContentMetrics();};
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,refresh);refresh(0);
  }
  return m_contentLayout;
}
void Surface::refreshContentMetrics(){
  if(!m_contentLayout)return;
  const int horizontal=Theme::dp(m_contentInset>=0?m_contentInset:m_kind==Kind::Table?Theme::controlSpacing:SettingsHorizontalInset);
  const int vertical=Theme::dp(m_contentVerticalInset>=0?m_contentVerticalInset:
      m_contentInset>=0?m_contentInset:m_kind==Kind::Table?Theme::controlSpacing:SettingsVerticalInset);
  m_contentLayout->setContentsMargins(horizontal,vertical,horizontal,vertical);
  m_contentLayout->setSpacing(Theme::dp(m_contentSpacing>=0?m_contentSpacing:Theme::controlSpacing));
}
void Surface::setContentInset(int inset){m_contentInset=qMax(0,inset);refreshContentMetrics();}
void Surface::setContentVerticalInset(int inset){m_contentVerticalInset=qMax(0,inset);refreshContentMetrics();}
void Surface::setContentSpacing(int spacing){m_contentSpacing=qMax(0,spacing);refreshContentMetrics();}

void Surface::setSectionExpanded(QWidget *section,QWidget *scrollContent,bool expanded){
  const int start=section->isHidden()?0:section->height();
  // The section is a clip around live content. Its layout supplies the natural
  // endpoint independently of the height currently assigned by the animation.
  const int end=expanded?section->layout()->sizeHint().height():0;
  delete m_sectionMotion.data();
  const auto finish=[section,expanded]{
    section->setVisible(expanded);
    section->setMinimumHeight(0);
    section->setMaximumHeight(QWIDGETSIZE_MAX);
  };
  if(!isVisible()||start==end){finish();return;}

  section->setFixedHeight(start);
  section->show();
  auto *motion=new QVariantAnimation(section);
  m_sectionMotion=motion;
  motion->setObjectName("surfaceSectionMotion");
  motion->setDuration(180);
  motion->setEasingCurve(QEasingCurve::InOutCubic);
  motion->setStartValue(start);
  motion->setEndValue(end);
  const QPointer<QWidget> page=scrollContent;
  connect(motion,&QVariantAnimation::valueChanged,section,[this,section,page](const QVariant &value){
    const auto resize=[section,height=value.toInt()]{section->setFixedHeight(height);};
    if(isVisible())SmoothScroll::preserveViewportDuringLayout(page,resize);
    else resize();
  });
  connect(motion,&QVariantAnimation::finished,section,[this,motion,finish]{
    m_sectionMotion.clear();
    finish();
    motion->deleteLater();
  });
  motion->start();
}

int Surface::shadowInset() const {return m_kind==Kind::Toolbar?Theme::dp(4):0;}
int Surface::cornerRadius() const {return Theme::surfaceRadius();}
int Surface::elevationShadowInset(){return Theme::surfaceShadowInset();}
int Surface::elevationShadowOffset(){return Theme::dp(2);}
QRectF Surface::bodyRect() const {
  if(isWindow()&&testAttribute(Qt::WA_TranslucentBackground)){const auto inset=elevationShadowInset();return QRectF(rect()).adjusted(inset,inset,-inset,-inset-elevationShadowOffset());}
  return QRectF(rect()).adjusted(0,0,0,-shadowInset());
}
QBrush Surface::backgroundBrush(const QWidget *child){
  for(auto *host=child;host;host=host->parentWidget())if(auto *surface=dynamic_cast<const Surface *>(host)){
    const QPoint origin=child->mapTo(surface,QPoint());
    return Theme::surfaceBrush(surface->bodyRect().translated(-origin));
  }
  return QBrush(Theme::surface);
}

void Surface::paintGroove(QPainter &p, const QRect &area, Qt::Orientation split, bool hover, bool singleBrightLine) {
  const bool vertical=split==Qt::Horizontal;
  const int extent=vertical ? area.width() : area.height();
  if(singleBrightLine){
    // 节点工作区三处分隔（查看器/节点、参数面板、时间轴上方）：
    // 宽度不变，只留正中一条亮线，不再灰+亮+灰多层边。
    p.fillRect(area,Theme::background);
    const QColor bright=hover ? Theme::accent
                              : (Theme::dark ? QColor("#858588") : QColor(Qt::white));
    const int offset=qMax(0,extent/2);
    p.fillRect(vertical ? QRect(area.left()+offset,area.top(),1,area.height())
                        : QRect(area.left(),area.top()+offset,area.width(),1),bright);
    return;
  }
  p.fillRect(area,hover ? Theme::accent : QColor(Theme::dark ? "#39393b" : "#dadadd"));
  auto edge=[&](int offset,const QColor &color){
    p.fillRect(vertical ? QRect(area.left()+offset,area.top(),1,area.height())
                        : QRect(area.left(),area.top()+offset,area.width(),1),color);
  };
  const QColor shadow(Theme::dark ? "#09090b" : "#a3a3a7");
  edge(0,shadow);
  edge(1,Theme::dark ? QColor("#565659") : QColor(Qt::white));
  edge(extent-2,shadow);
  edge(extent-1,Theme::dark ? QColor("#858588") : QColor(Qt::white));
}
void Surface::paintEvent(QPaintEvent *) {
  QPainter p(this);
  if(m_kind==Kind::Groove)return paintGroove(p,rect(),Qt::Vertical,false,true);
  if(m_kind==Kind::WorkspaceBar || m_kind==Kind::TrackingBar){
    p.fillRect(rect(),Theme::dark ? QColor(m_kind==Kind::WorkspaceBar ? "#242426" : "#303033")
                                   : QColor(m_kind==Kind::WorkspaceBar ? "#eeeeef" : "#f8f8f9"));
    p.fillRect(0,0,width(),1,QColor(Theme::dark ? "#08080a" : "#aaaaae"));
    p.fillRect(0,1,width(),1,QColor(Theme::dark ? "#505053" : "#ffffff"));
    p.fillRect(0,height()-1,width(),1,QColor(Theme::dark ? "#101012" : "#c2c2c5"));
    return;
  }
  if(m_kind==Kind::Background){Theme::paintField(p,rect(),this);return;}
  if(isWindow()&&testAttribute(Qt::WA_TranslucentBackground)){
    {QPainterPath outline;outline.addRoundedRect(bodyRect(),cornerRadius(),cornerRadius());
     PopupSurface::clipOutlineWithoutCompositor(this,outline);}
    const int inset=elevationShadowInset();
    const QRectF outer=bodyRect().adjusted(-inset,-inset,inset,inset).translated(0,elevationShadowOffset());
    if(PopupSurface::compositorAvailable())
    WindowShadowPaint::paint(p,outer,inset,cornerRadius(),WindowShadowPaint::Profile::Surface,elevationStrength(this));
  }
  Theme::paintField(p,bodyRect(),this,bodyRect(),cornerRadius(),m_tone==Tone::Normal);
  const bool perspective=dynamic_cast<SurfacePerspective *>(graphicsEffect());
  if(m_interactive&&!Theme::dark){auto tint=Theme::background;tint.setAlpha(m_hovered&&!perspective?12:22);PixelPaint::roundedSurface(p,bodyRect(),cornerRadius(),tint,Qt::transparent);}
  if(m_interactive&&m_hovered&&!perspective){auto lift=Theme::strongText;lift.setAlpha(Theme::dark?8:0);if(lift.alpha())PixelPaint::roundedSurface(p,bodyRect(),cornerRadius(),lift,Qt::transparent);}
  if(Theme::dark&&m_nightSurfaceLift>Theme::nightSurfaceLift){
    const int delta=m_nightSurfaceLift-Theme::nightSurfaceLift;QColor lift=Theme::surface;
    lift.setRed(qMin(255,lift.red()+delta));lift.setGreen(qMin(255,lift.green()+delta));lift.setBlue(qMin(255,lift.blue()+delta));lift.setAlpha(128);
    PixelPaint::roundedSurface(p,bodyRect(),cornerRadius(),lift,Qt::transparent);
  }
  if(m_tone!=Tone::Normal){
    QColor color=m_tone==Tone::Success?QColor(24,145,75):m_tone==Tone::Warning?QColor(195,135,12):QColor(205,58,65);
    QColor fill=color;fill.setAlpha(Theme::dark?44:25);color.setAlpha(150);
    PixelPaint::roundedSurfaceBrush(p,bodyRect(),cornerRadius(),fill,color,PixelPaint::BoundsMode::WidgetClip);
  }
}
void Surface::paintBackground(QPainter &painter,const QRectF &bounds,const QWidget *child){
  for(auto *host=child;host;host=host->parentWidget())if(auto *surface=dynamic_cast<const Surface *>(host)){
    const QPoint origin=child->mapTo(surface,QPoint());
    Theme::paintField(painter,bounds,child,surface->bodyRect().translated(-origin));return;
  }
  painter.fillRect(bounds,Theme::surface);
}
void Surface::paintBody(QPainter &painter,const QRectF &bounds,const QWidget *owner){
  Theme::paintField(painter,bounds,owner,bounds,Theme::surfaceRadius());
}
