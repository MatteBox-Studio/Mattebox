#pragma once
#include <QWidget>

class QLabel;
class QVBoxLayout;
class ScaleSlider;
class QAbstractButton;
class ApplicationBehavior;

class LayoutSettingsPage final : public QWidget {
  Q_OBJECT
public:
  explicit LayoutSettingsPage(QWidget *parent = nullptr,ApplicationBehavior *behavior=nullptr);
  ScaleSlider *scaleSlider() const { return m_slider; }
private:
  void refreshScale(int percent);
  QLabel *m_title;
  QLabel *m_label;
  QLabel *m_value;
  ScaleSlider *m_slider;
  QAbstractButton *m_reset;
  QVBoxLayout *m_layout;
};
