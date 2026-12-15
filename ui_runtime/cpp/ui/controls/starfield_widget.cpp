#include "starfield_widget.h"
#include "../scene/thin_line_raster.h"
#include <QPainter>
#include <QScopeGuard>
#include <QDebug>
#include <QPaintEngine>
#include <QPainterPath>
#include <QMouseEvent>
#include <QCursor>
#include <QLayout>
#include <QWindow>
#include <QResizeEvent>
#include <QWindowStateChangeEvent>
#include <QEasingCurve>
#include "../theme/theme.h"
#include <QApplication>
#include <cmath>
#include <algorithm>

namespace {
constexpr double pageFadeSeconds=.14;
constexpr double warpFadeStartSeconds=1.65;
constexpr double warpFadeSeconds=.5;
void drawDot(quint32 *pixels,int stride,const QRectF &r,const QRect &clip,quint32 rgb,double opacity){
  const int left=std::max(clip.left(),int(std::floor(r.left()))),right=std::min(clip.right(),int(std::ceil(r.right()))-1);
  const int top=std::max(clip.top(),int(std::floor(r.top()))),bottom=std::min(clip.bottom(),int(std::ceil(r.bottom()))-1);
  for(int y=top;y<=bottom;++y){
    const double vertical=std::max(0.,std::min(r.bottom(),double(y+1))-std::max(r.top(),double(y)));
    auto row=pixels+y*stride;
    for(int x=left;x<=right;++x){
      const double horizontal=std::max(0.,std::min(r.right(),double(x+1))-std::max(r.left(),double(x)));
      const int alpha=int(std::clamp(horizontal*vertical*opacity*255+.5,0.,255.));if(!alpha)continue;
      const quint32 dst=row[x],inverse=255-alpha;
      quint32 rb=(rgb&0xff00ff)*alpha+(dst&0xff00ff)*inverse+0x800080,g=(rgb&0xff00)*alpha+(dst&0xff00)*inverse+0x8000;
      const quint32 a=alpha*255+(dst>>24)*inverse+128;
      row[x]=(((a+(a>>8))>>8)<<24)|(((rb+((rb>>8)&0xff00ff))>>8)&0xff00ff)|(((g+((g>>8)&0xff00))>>8)&0xff00);
    }
  }
}
}
const std::array<QColor,5> StarfieldWidget::colors={QColor("#f5f6fb"),QColor("#7ab1fe"),QColor("#6dcbf4"),QColor("#fa994c"),QColor("#f87915")};
std::shared_ptr<const std::array<QImage,5>> StarfieldWidget::glows(){
  // Shared by source-color identity. The weak owner retains no pixels after the last widget.
  static std::weak_ptr<const std::array<QImage,5>> cache;
  if(auto shared=cache.lock())return shared;
  auto result=std::make_shared<std::array<QImage,5>>();
    for(int i=0;i<5;++i){
      QImage image{64,64,QImage::Format_ARGB32_Premultiplied}; image.fill(Qt::transparent);
      QRadialGradient gradient(32,32,32);
      gradient.setColorAt(0,Qt::white); gradient.setColorAt(.045,Qt::white);
      for(auto stop:{std::pair<double,int>{.1,232},{.22,102},{.45,32},{1,0}}){
        QColor color=colors[i]; color.setAlpha(stop.second); gradient.setColorAt(stop.first,color);
      }
      QPainter painter(&image); painter.fillRect(image.rect(),gradient); painter.end(); (*result)[i]=image;
    }
  cache=result;return result;
}
StarfieldWidget::StarfieldWidget(QWidget *parent):QWidget(parent){
  setMouseTracking(true); setAttribute(Qt::WA_OpaquePaintEvent,false);
  m_motion.setStartValue(0.);
  m_motion.setEndValue(1.);
  m_motion.setDuration(1000);
  m_motion.setLoopCount(-1);
  connect(&m_motion,&QVariantAnimation::valueChanged,this,[this]{if(isRunning())tick();});
  m_clock.start();m_glows=glows();
  setAttribute(Qt::WA_TransparentForMouseEvents);
}
StarfieldWidget::~StarfieldWidget()=default;
void StarfieldWidget::fadeAway(){
  m_leave=0;
  if(!isVisible()||window()->isMinimized()){
    m_motion.stop();hide();deleteLater();
  }
}
double StarfieldWidget::random(){m_seed=quint32(quint64(m_seed)*16807%2147483647);return (m_seed-1)/2147483646.;}
void StarfieldWidget::seedStars(){
  m_seed=42; m_stars.clear();
  const int count=std::clamp(qRound(double(width())*height()/190),1000,11000);
  m_stars.reserve(count);
  for(int i=0;i<count;++i){
    Star s{}; s.z=.45+2.8*random(); s.x=(random()-.5)*width()*s.z*1.06; s.y=(random()-.5)*height()*s.z*1.06;
    double n=random(),color=random(); s.size=.3+.48*random();
    if(n>=.992)s.size=1.9+.8*random();else if(n>=.88)s.size=.85+.7*random();
    s.alpha=n<.88?.15+.35*random():.4+.5*random(); s.brightness=s.alpha;
    s.phase=random()*3.14159265358979323846*2; s.rate=.3+.65*random(); s.vx=(random()-.5)*1.6; s.vy=(random()-.5)*1.3;
    s.sinPhase=std::sin(s.phase);s.cosPhase=std::cos(s.phase);
    s.sx=s.x/s.z+width()/2.;s.sy=s.y/s.z+height()/2.;
    const double thresholds[]={.52,.7,.85,.93,1};s.color=0;while(s.color<4&&color>=thresholds[s.color])++s.color;
    m_stars.push_back(s);
  }
  updateStars(0); // Canvas paints the initial projection and twinkle at dt=0.
}
void StarfieldWidget::triggerWarp(){
  if(m_done||m_warp>=0)return;
  emit warpStarted();
  m_previous=m_clock.nsecsElapsed();
  for(auto &s:m_stars){s.x=(s.sx-width()/2.)*s.z;s.y=(s.sy-height()/2.)*s.z;s.ox=s.oy=0;}
  m_warp=0;m_pointerActive=m_pointerDown=false;syncTimer();
}
qreal StarfieldWidget::transitionOpacity()const{
  if(m_done)return 0;
  // The page reveal and starfield share this ease-out progress.
  static const auto easing=[] {QEasingCurve curve(QEasingCurve::BezierSpline);curve.addCubicBezierSegment(QPointF(0,0),QPointF(.58,1),QPointF(1,1));return curve;}();
  const double t=std::clamp((m_warp-warpFadeStartSeconds)/warpFadeSeconds,0.,1.);return 1-easing.valueForProgress(t);
}
void StarfieldWidget::syncTimer(){
  const bool active=!m_done&&isVisible()&&!window()->isMinimized();
  if(active&&!isRunning()){m_previous=m_clock.nsecsElapsed();m_motion.start();}
  else if(!active)m_motion.stop();
}
void StarfieldWidget::tick(){
  const auto now=m_clock.nsecsElapsed();const double elapsed=(now-m_previous)/1e9;m_previous=now;
  double dt=std::min(elapsed,.04);m_time+=dt;if(m_warp>=0)m_warp+=elapsed;
  if(m_warp<0&&window()->isActiveWindow()){
    m_pointer=mapFromGlobal(QCursor::pos());
    m_pointerActive=rect().contains(m_pointer.toPoint());
  }
  updateStars(dt);
  if(m_leave>=0){
    m_leave+=elapsed;
    if(m_leave>=pageFadeSeconds){m_motion.stop();hide();deleteLater();return;}
  }else if(m_warp>=0){
    emit formFadeProgress(std::clamp((m_warp-1.25)/.70,0.,1.));
    emit warpProgress(1-transitionOpacity());
    if(m_warp>=warpFadeStartSeconds+warpFadeSeconds){
      m_done=true;m_motion.stop();hide();emit warpFinished();deleteLater();return;
    }
  }
  m_backgroundEntry=qMin(1.,m_backgroundEntry+elapsed/pageFadeSeconds);
  const qreal strength=m_leave>=0?qMax(0.,m_backgroundStrength*(1-m_leave/pageFadeSeconds)):
      m_backgroundEntry*transitionOpacity();
  auto *host=window();
  const int shade=qRound(strength*255);
  if(shade!=qRound(host->property("starfieldBackgroundStrength").toReal()*255)){
    host->setProperty("starfieldBackgroundStrength",shade/255.);
    host->update();
  }
  if(m_leave<0)m_backgroundStrength=strength;
  const qreal step=elapsed/.24;
  m_dayMix=Theme::dark?qMax(0.,m_dayMix-step):qMin(1.,m_dayMix+step);
  update();
}
double StarfieldWidget::interactionGain(const QPointF &pointer)const{
  if(m_interactionExclusion.isEmpty())return 1;
  const double dx=std::max({m_interactionExclusion.left()-pointer.x(),0.,pointer.x()-m_interactionExclusion.right()});
  const double dy=std::max({m_interactionExclusion.top()-pointer.y(),0.,pointer.y()-m_interactionExclusion.bottom()});
  const double t=std::clamp(std::hypot(dx,dy)/160.,0.,1.);return t*t*(3-2*t);
}

void StarfieldWidget::updateStars(double dt){
  const bool warp=m_warp>=0;const double j=warp?std::min(1.,m_warp/1.5):0,speed=warp?m_cruiseSpeed+6.2*std::pow(j,2.5):m_cruiseSpeed;
  const double w=width(),h=height(),centerX=w/2.,centerY=h/2.;
  const double targetX=m_pointerActive&&!warp?(m_pointer.x()/w-.5)*12:0;
  const double targetY=m_pointerActive&&!warp?(m_pointer.y()/h-.5)*12:0;
  const double parallaxEase=1-std::exp(-2*dt);
  m_parallaxX+=(targetX-m_parallaxX)*parallaxEase;
  m_parallaxY+=(targetY-m_parallaxY)*parallaxEase;
  const double driftSin=std::sin(.19*m_time),driftCos=std::cos(.19*m_time),driftYSin=std::sin(.14*m_time),driftYCos=std::cos(.14*m_time);
  const bool flow=true;
  const double easePush=1-std::exp(-7*dt),easeReturn=1-std::exp(-2.8*dt);
  const double interaction=m_pointerActive?interactionGain(m_pointer):0;
  for(auto &s:m_stars){
    s.age=std::min(1.,s.age+dt);
    s.z-=dt*speed;if(!warp){s.x+=s.vx*dt;s.y+=s.vy*dt;}
    if(s.z<.12){
      if(warp&&flow){s.z=2.65+random();double px,py,r2;do{px=2*random()-1;py=2*random()-1;r2=px*px+py*py;}while(r2>=1||random()>1-r2);s.x=px*1.025*w;s.y=py*1.025*h;}
      else{s.z=3.15;s.x=(random()-.5)*w*(warp?1.45:3.3);s.y=(random()-.5)*h*(warp?1.45:3.3);}
      s.ox=s.oy=0;s.age=0;
    }
    double x=s.x/s.z+centerX,y=s.y/s.z+centerY,boost=0;
    if(!warp){
      x+=m_parallaxX/s.z+(driftSin*s.cosPhase+driftCos*s.sinPhase)*3;
      y+=m_parallaxY/s.z+(driftYCos*s.cosPhase-driftYSin*s.sinPhase)*2;
      if(x<-40||x>w+40||y<-40||y>h+40){s.x=(random()-.5)*w*s.z;s.y=(random()-.5)*h*s.z;x=s.x/s.z+centerX;y=s.y/s.z+centerY;s.age=0;}
      double ox=0,oy=0;
      if(interaction>0){double dx=x-m_pointer.x(),dy=y-m_pointer.y(),r2=dx*dx+dy*dy;
        if(r2<36100&&r2>1e-4){double r=std::sqrt(r2),k=1-r/190,force=interaction*k*k*54*(m_pointerDown?1.8:1);ox=dx/r*force;oy=dy/r*force;boost=interaction*.28*k;}}
      double ease=ox||oy?easePush:easeReturn;s.ox+=(ox-s.ox)*ease;s.oy+=(oy-s.oy)*ease;x+=s.ox;y+=s.oy;
      s.brightness=std::min(1.,s.alpha*(.78+.22*std::sin(m_time*s.rate+s.phase))+boost);
    }
    s.sx=x;s.sy=y;
  }
}
void StarfieldWidget::paintEvent(QPaintEvent *){
  if(m_done)return;
  const bool trace=Theme::starfieldDiagnosticsEnabled();
  QElapsedTimer paintTime;
  if(trace&&m_warp>=0)paintTime.start();
  const char *path="painter";
  const auto report=qScopeGuard([&]{
    if(paintTime.isValid()){
      const auto timing=Theme::starfieldFieldTiming;
      qInfo()<<"starfield-paint"<<m_warp<<path<<paintTime.nsecsElapsed()/1e6
             <<"root-ms"<<timing.rootNs/1e6<<"surface-ms"<<timing.surfaceNs/1e6;
    }
    if(trace)Theme::starfieldFieldTiming={};
  });
  QPainter painter(this);
  auto *engine=painter.paintEngine();
  auto *device=engine?engine->paintDevice():nullptr;
  auto *backing=device&&device->devType()==QInternal::Image?static_cast<QImage *>(device):nullptr;
  const auto transform=painter.deviceTransform();
  if(backing&&backing->isDetached()&&engine->type()==QPaintEngine::Raster&&
     (backing->format()==QImage::Format_ARGB32_Premultiplied||backing->format()==QImage::Format_RGB32)&&
     transform.type()<=QTransform::TxScale&&transform.m11()>0&&qFuzzyCompare(transform.m11(),transform.m22())){
    auto clip=transform.map(QRegion(rect())).intersected(backing->rect());
    if(!engine->systemClip().isEmpty())clip&=engine->systemClip();
    path="direct";
    if(!clip.isEmpty()){
      auto *pixels=reinterpret_cast<quint32 *>(backing->bits());
      const int stride=backing->bytesPerLine()/4;
      const QPointF origin(transform.dx(),transform.dy());
      if(clip.rectCount()==1){
        const QRect area=clip.boundingRect();
        paintStars(painter,pixels+area.y()*stride+area.x(),area.width(),area.height(),
                   stride,transform.m11(),origin-area.topLeft());
      }else{
        paintStars(painter,pixels,backing->width(),backing->height(),stride,
                   transform.m11(),origin,clip);
      }
    }
    return;
  }
  if(m_warp<=.12){paintStars(painter);return;}
  // The premultiplied warp buffer is owned by this scene, never by the live
  // widget paint engine. Keep the original device resolution within 16 MiB.
  const qreal maxPixels=4194304.;
  const qreal ratio=qMin(painter.device()->devicePixelRatioF(),std::sqrt(maxPixels/qMax(1.,double(width())*height())));
  const QSize physical(qMax(1,int(width()*ratio)),qMax(1,int(height()*ratio)));
  if(m_warpRaster.size()!=physical){
    m_warpRaster={};
    m_warpRaster=QImage(physical,QImage::Format_ARGB32_Premultiplied);
  }
  if(m_warpRaster.isNull()){paintStars(painter);return;}
  path="buffer";
  m_warpRaster.fill(Qt::transparent);
  auto *pixels=reinterpret_cast<quint32 *>(m_warpRaster.bits());
  {
    QPainter raster(&m_warpRaster);
    raster.scale(ratio,ratio);
    paintStars(raster,pixels,physical.width(),physical.height(),m_warpRaster.bytesPerLine()/4,ratio);
  }
  painter.drawImage(rect(),m_warpRaster);
}
void StarfieldWidget::paintStars(QPainter &p,quint32 *pixels,int pixelWidth,int pixelHeight,int stride,qreal rasterScale,QPointF origin,const QRegion &clip){
  p.setRenderHint(QPainter::Antialiasing);p.setRenderHint(QPainter::SmoothPixmapTransform);
  const qreal fade=m_leave>=0?qMax(0.,1-m_leave/pageFadeSeconds):transitionOpacity();
  auto palette=colors;
  static const std::array<QColor,5> daylight={QColor("#ffffff"),QColor("#398cff"),
      QColor("#5beaff"),QColor("#ffdb54"),QColor("#d98523")};
  for(size_t i=0;i<palette.size();++i){
    const auto day=daylight[i];
    const auto night=colors[i];
    palette[i]=QColor(qRound(night.red()+(day.red()-night.red())*m_dayMix),
                      qRound(night.green()+(day.green()-night.green())*m_dayMix),
                      qRound(night.blue()+(day.blue()-night.blue())*m_dayMix));
  }
  const bool warp=m_warp>=0;
  const bool hasTrail=m_warp>.12;
  const double j=warp?std::min(1.,m_warp/1.5):0.;
  const double speed=m_cruiseSpeed+6.2*std::pow(j,2.5);
  const double inverseFadeDepth=1/std::max(1e-9,.18*speed);
  const double inverseTrailDepth=1/std::max(1e-9,.08*speed);
  const double tailLength=std::min(.5,.046*speed);
  const double brighten=j*j*(3-2*j);
  const double centerX=width()/2.,centerY=height()/2.;
  const QRectF canvas=rect();
  for(const auto &s:m_stars){
    const double ratio=hasTrail?s.z/(s.z+tailLength):1.;
    const QPointF start(centerX+(s.sx-centerX)*ratio,centerY+(s.sy-centerY)*ratio);
    if(qMax(start.x(),s.sx)<-24||qMin(start.x(),s.sx)>canvas.width()+24||
       qMax(start.y(),s.sy)<-24||qMin(start.y(),s.sy)>canvas.height()+24)continue;

    const double alpha=warp?std::min(1.,s.brightness+(s.alpha-s.brightness)*brighten+.3*brighten):s.brightness;
    const double opacity=fade*alpha*lifetimeOpacity(s,inverseFadeDepth);
    if(opacity<=0)continue;
    if(!pixels||s.size>.84)p.setOpacity(opacity);
    const double originalTrailDiameter=std::min(s.size*(.66+.6/s.z),5.);
    const double d=originalTrailDiameter>1.8
        ?1.8+.65*(1-std::exp(-(originalTrailDiameter-1.8)/.65)):originalTrailDiameter;
    double trailOpacity=opacity;
    if(hasTrail){
      const double t=std::clamp((s.z-.12)*inverseTrailDepth,0.,1.);
      trailOpacity=fade*alpha*birthOpacity(s)*t*t*(3-2*t);
    }
    if(hasTrail&&pixels){
      const QPointF a=start*rasterScale+origin;
      const QPointF b=QPointF(s.sx,s.sy)*rasterScale+origin;
      const qreal radius=std::min(2.,.7*originalTrailDiameter)*rasterScale/2;
      if(clip.isEmpty()){
        ThinLineRaster::draw(pixels,pixelWidth,pixelHeight,stride,a.x(),a.y(),b.x(),b.y(),
                             radius,palette[s.color].rgb(),trailOpacity);
      }else{
        const qreal margin=radius+1.;
        const QRectF footprint=QRectF(a,b).normalized().adjusted(-margin,-margin,margin,margin);
        for(const auto &area:clip){
          if(!footprint.intersects(QRectF(area)))continue;
          ThinLineRaster::draw(pixels+area.y()*stride+area.x(),area.width(),area.height(),stride,
                               a.x()-area.x(),a.y()-area.y(),b.x()-area.x(),b.y()-area.y(),
                               radius,palette[s.color].rgb(),trailOpacity);
        }
      }
    }else if(hasTrail){
      p.setOpacity(trailOpacity);
      QPen pen(palette[s.color],std::min(2.,.7*originalTrailDiameter),Qt::SolidLine,Qt::RoundCap);
      p.setPen(pen);
      QPainterPath trail(start);
      trail.lineTo(s.sx,s.sy);
      p.drawPath(trail);
      p.setOpacity(opacity);
    }
    if(s.size>.84){
      const double extent=9*d;
      p.drawImage(QRectF(s.sx-extent/2,s.sy-extent/2,extent,extent),(*m_glows)[s.color]);
    }else if(pixels){
      const QRectF dot(s.sx*rasterScale+origin.x(),s.sy*rasterScale+origin.y(),d*rasterScale,d*rasterScale);
      if(clip.isEmpty())drawDot(pixels,stride,dot,QRect(0,0,pixelWidth,pixelHeight),palette[s.color].rgb(),opacity);
      else for(const auto &area:clip)drawDot(pixels,stride,dot,area,palette[s.color].rgb(),opacity);
    }else p.fillRect(QRectF(s.sx,s.sy,d,d),palette[s.color]);
  }
}
void StarfieldWidget::setInteractionPanel(QWidget *panel,QWidget *firstControl,QWidget *lastControl){
  m_panel=panel;
  m_firstControl=firstControl;
  m_lastControl=lastControl;
  positionPanel();
}
void StarfieldWidget::positionPanel(){
  if(!m_panel)return;
  const QRect area=window()->rect();
  const QSize desired(qMin(m_panel->maximumWidth(),qMax(0,area.width()-48)),
                      qMin(m_panel->sizeHint().height(),area.height()));
  m_panel->setGeometry(QRect(area.center()-QPoint(desired.width()/2,desired.height()/2),desired));
  m_panel->layout()->activate();
  if(m_firstControl&&m_lastControl)
    m_interactionExclusion=QRectF(m_firstControl->geometry().united(m_lastControl->geometry()).translated(m_panel->pos()));

}
void StarfieldWidget::resizeEvent(QResizeEvent *){
  if(m_done)return;
  seedStars();
  positionPanel();
}
void StarfieldWidget::showEvent(QShowEvent *){
  setGeometry(window()->rect());
  if(m_stars.empty())seedStars();
  positionPanel();
  const auto *handle=window()->windowHandle();
  m_backgroundEntry=handle&&handle->isExposed()?0.:1.;
  m_backgroundStrength=m_backgroundEntry;
  window()->setProperty("starfieldBackgroundStrength",m_backgroundStrength);
  m_dayMix=Theme::dark?0.:1.;
  qApp->installEventFilter(this);
  syncTimer();
}
void StarfieldWidget::hideEvent(QHideEvent *){qApp->removeEventFilter(this);m_warpRaster={};window()->setProperty("starfieldBackgroundStrength",QVariant());window()->update();m_pointerActive=m_pointerDown=false;syncTimer();if(m_leave>=0)deleteLater();}
bool StarfieldWidget::eventFilter(QObject *object,QEvent *e){
  if(object==window()){
    if(e->type()==QEvent::WindowStateChange)syncTimer();
    if(e->type()==QEvent::Resize)setGeometry(window()->rect());
    if(e->type()==QEvent::WindowDeactivate)m_pointerActive=m_pointerDown=false;
  }
  if(isVisible()&&m_warp<0&&(e->type()==QEvent::MouseMove||e->type()==QEvent::MouseButtonPress||e->type()==QEvent::MouseButtonRelease)){
    auto widget=qobject_cast<QWidget*>(object);
    if(widget&&widget->window()==window()){
      auto mouse=static_cast<QMouseEvent*>(e);m_pointer=mapFromGlobal(mouse->globalPosition().toPoint());m_pointerActive=rect().contains(m_pointer.toPoint());
      m_pointerDown=mouse->buttons()!=Qt::NoButton;
    }
  }
  return false;
}
