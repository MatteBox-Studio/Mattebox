#pragma once
#include <QWidget>
#include <QVariantAnimation>
#include <QElapsedTimer>
#include <QImage>
#include <QRegion>
#include <QPointer>
#include <QTransform>
#include <array>
#include <algorithm>
#include <vector>
#include <memory>
class QPainter;

// Public resource owner: one bounded star vector, five 64x64 shared glow images,
// one Qt animation clock. No worker, history buffer, permanent frame cache or business state.
// Star demand: clamp(round(logical width*height/190),1000,11000).
// Paused/hidden/minimized/finished: clock stopped. Waiting remains animated.
// Destructor retires all state.
class StarfieldWidget final : public QWidget {
  Q_OBJECT
public:
  explicit StarfieldWidget(QWidget *parent=nullptr);
  ~StarfieldWidget() override;
  void triggerWarp(); // Call only after the application's authentication succeeds.
  bool isRunning() const { return m_motion.state()==QAbstractAnimation::Running; }
  bool isWarping() const { return m_warp>=0; }
  qreal transitionOpacity() const;
  void fadeAway();
  void setInteractionPanel(QWidget *panel,QWidget *firstControl,QWidget *lastControl);
signals:
  void warpStarted();
  void warpFinished();
  void warpProgress(qreal progress);
  void formFadeProgress(qreal progress);
protected:
  void paintEvent(QPaintEvent *) override;
  void resizeEvent(QResizeEvent *) override;
  void showEvent(QShowEvent *) override;
  void hideEvent(QHideEvent *) override;
  bool eventFilter(QObject *,QEvent *) override;
private:
  struct Star { double x,y,z,size,alpha,brightness,phase,rate,vx,vy,ox=0,oy=0,sx,sy,sinPhase,cosPhase,age=1; int color; };
  double random();
  void seedStars();
  void tick();
  void syncTimer();
  void positionPanel();
  void updateStars(double dt);
  void paintStars(QPainter &p, quint32 *pixels=nullptr, int pixelWidth=0,
                  int pixelHeight=0, int stride=0, qreal ratio=1.,
                  QPointF origin={}, const QRegion &clip={});
  double interactionGain(const QPointF &pointer)const;
  double lifetimeOpacity(const Star &star,double inverseFadeDepth)const{
    if(m_recycleFade<=0)return birthOpacity(star);
    const double t=std::clamp((star.z-.12)*inverseFadeDepth,0.,1.);return birthOpacity(star)*t*t*(3-2*t);
  }
  double birthOpacity(const Star &star)const{if(m_recycleFade<=0)return 1;const double t=qBound(0.,star.age/m_recycleFade,1.);return t*t*(3-2*t);}
  static const std::array<QColor,5> colors;
  static std::shared_ptr<const std::array<QImage,5>> glows();
  std::shared_ptr<const std::array<QImage,5>> m_glows;
  QImage m_warpRaster;
  std::vector<Star> m_stars;
  QVariantAnimation m_motion;
  QElapsedTimer m_clock;
  qint64 m_previous=0;
  quint32 m_seed=42;
  double m_time=0,m_warp=-1,m_parallaxX=0,m_parallaxY=0;
  double m_leave=-1;
  double m_cruiseSpeed=.008;
  double m_recycleFade=.22;
  bool m_done=false,m_pointerActive=false,m_pointerDown=false;
  QPointF m_pointer;
  QRectF m_interactionExclusion;
  QPointer<QWidget> m_panel,m_firstControl,m_lastControl;
  qreal m_backgroundStrength=0.;
  qreal m_backgroundEntry=0.;
  qreal m_dayMix=0.;
};
