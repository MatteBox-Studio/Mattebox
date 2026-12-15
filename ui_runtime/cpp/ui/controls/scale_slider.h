#pragma once
#include <QSlider>

class ScaleSlider final : public QSlider {
  Q_OBJECT
public:
  enum class Purpose { UiScale, Palette, ViewZoom };
  explicit ScaleSlider(QWidget *parent = nullptr,Purpose purpose=Purpose::UiScale);
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;
  struct TickLabel {int value;QString text;QRect bounds;};
  QList<TickLabel> tickLabels() const;
protected:
  void sliderChange(SliderChange change) override;
  void paintEvent(QPaintEvent *) override;
  bool event(QEvent *) override;
  void mousePressEvent(QMouseEvent *) override;
  void mouseMoveEvent(QMouseEvent *) override;
  void mouseReleaseEvent(QMouseEvent *) override;
private:
  Purpose m_purpose;
  bool m_frozenGesture = false;
  bool m_gestureUpsideDown = false;
  int m_gestureMinimum = 0;
  int m_gestureMaximum = 0;
  int m_globalTrackStart = 0;
  int m_trackSpan = 0;
  qreal m_pointerOffset = 0;
};
