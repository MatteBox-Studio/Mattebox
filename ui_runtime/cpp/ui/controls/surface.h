#pragma once
#include <QWidget>
#include <QBrush>
#include <QPointer>
class QVBoxLayout;
class QPainter;
class QVariantAnimation;

class Surface : public QWidget {
public:
  enum class Kind { Toolbar, Table, Settings, Background, WorkspaceBar, TrackingBar, Groove };
  static void paintGroove(QPainter &p, const QRect &area, Qt::Orientation split, bool hover=false, bool singleBrightLine=false);
  enum class Tone { Normal, Success, Warning, Error };
  static constexpr int SettingsHorizontalInset=16;
  static constexpr int SettingsVerticalInset=14;
  void setTone(Tone tone){m_tone=tone;update();}
  void setNightSurfaceLift(int lift){m_nightSurfaceLift=qMax(-1,lift);update();}
  explicit Surface(Kind kind, QWidget *parent = nullptr);
  QVBoxLayout *contentLayout() const {return m_contentLayout;}
  QVBoxLayout *ensureContentLayout();
  void setContentInset(int logicalPixels);
  void setContentVerticalInset(int logicalPixels);
  void setContentSpacing(int logicalPixels);
  void setSectionExpanded(QWidget *section,QWidget *scrollContent,bool expanded);
  void setInteractive(bool interactive);
  void setHoverElevationEnabled(bool enabled);
  void setPerspectiveEnabled(bool enabled);
  void setNightGradientEnabled(bool enabled);
  int shadowInset() const;
  int cornerRadius() const;
  QRectF bodyRect() const;
  static QBrush backgroundBrush(const QWidget *child);
  static void paintBackground(QPainter &painter,const QRectF &bounds,const QWidget *child);
  static void installElevation(QWidget *target);
  static void setElevationOpacity(QWidget *target,qreal opacity);
  static qreal elevationOpacity(const QWidget *target);
  static void setDayElevationStrength(QWidget *target,qreal strength);
  static void setNightElevationStrength(QWidget *target,qreal strength);
  static void setNotificationElevation(QWidget *target);
  static qreal elevationStrength(const QWidget *target);
  static int elevationShadowInset();
  static int elevationShadowOffset();
  static void paintBody(QPainter &painter,const QRectF &bounds,const QWidget *owner=nullptr);

protected:
  bool event(QEvent *) override;
  void paintEvent(QPaintEvent *) override;

private:
  Kind m_kind;
  Tone m_tone=Tone::Normal;
  QVBoxLayout *m_contentLayout=nullptr;
  QPointer<QVariantAnimation> m_sectionMotion;
  int m_contentInset=-1;
  int m_contentVerticalInset=-1;
  int m_contentSpacing=-1;
  int m_nightSurfaceLift=-1;
  bool m_interactive=false,m_hovered=false,m_hoverElevationEnabled=false;
  void refreshContentMetrics();
  void refreshHoverElevation();
};
