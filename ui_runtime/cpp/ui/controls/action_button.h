#pragma once
#include <QAbstractButton>
#include <QAction>
#include <QPointer>
#include <functional>
#include "../theme/pixel_paint.h"
class ActivitySweep;
class QVariantAnimation;
class QHBoxLayout;

class ActionButton final : public QAbstractButton {
public:
  enum class Appearance { Plain, Primary, Outline, Danger, BorderOnly, OutlineOnly,
                          // 第 4 轮：Success = 绿色实心按钮（Theme::successColor），
                          // 只给 MatteBox 的“开始抠像 / 继续”主按钮用（CC 定好的绿色，
                          // 模板原来没有绿）。页面不自己写 QSS。
                          Success };
  enum class Density { Standard, Compact, TitleBar, Caption, Segment, Breadcrumb };
  // Zero design width uses content metrics and shared padding only.
  ActionButton(QAction *action, QString icon, int width,
               QWidget *parent = nullptr,
               Appearance appearance = Appearance::Plain, Density density = Density::Standard);
  void setLabel(const QString &text);
  void setSecondaryLabel(const QString &text);
  void setSecondarySecretText(const QString &prefix,const QString &value,bool hidden);
  void setPrimaryLabelEmphasized(bool emphasized){m_primaryEmphasized=emphasized;refreshMetrics();}
  // Transfers ownership; the trailing command receives its own input.
  void setTrailingControl(ActionButton *control);
  void setTrailingControls(const QList<ActionButton *> &controls);
  void setGlyph(const QString &icon);
  // 标签字号/字重覆盖：卡片标题这类要独立一档时用，默认跟随密度字号。
  void setLabelFont(int pixels, QFont::Weight weight = QFont::Normal);
  QString glyph()const{return m_icon;}
  void setTrailingGlyph(const QString &icon){m_trailingGlyph=icon;refreshMetrics();}
  void setGlyphSlotEnabled(bool enabled){m_glyphSlot=enabled;refreshMetrics();}
  void setMenuGlyphFitting(){m_fitMenuGlyph=true;}
  void setGlyphScale(int percent){m_glyphScale=qBound(60,percent,200);m_glyphExtentPixels=0;update();}
  // 图标图形（不是按钮背景）的精确像素边长，用来和同一行标签的字形高度对齐。
  void setGlyphExtentPixels(int pixels){m_glyphExtentPixels=qMax(0,pixels);update();}
  // 非方形图标的精确像素宽度（高度仍用 glyphExtent），0 表示沿用方形边长。
  void setGlyphWidthPixels(int pixels){m_glyphWidthExtentPixels=qMax(0,pixels);update();}
  void setIdleGlyphOpacity(qreal opacity){m_idleGlyphOpacity=qBound(qreal(0),opacity,qreal(1));update();}
  void setPresentationOpacity(qreal opacity){m_presentationOpacity=qBound(qreal(0),opacity,qreal(1));update();}
  qreal presentationOpacity()const{return m_presentationOpacity;}
  void setIconOnly(bool enabled);
  void setLabelRevealOnHover(bool enabled);
  bool labelRevealOnHover() const{return m_revealOnHover;}
  void setConfirmationText(const QString &text);
  bool confirmationArmed()const{return m_confirmationArmed;}
  QSize expandedPresentationSize() const{return unanimatedPresentationSize(false);}
  QSize maximumPresentationSize() const{return m_confirmationText.isEmpty()?unanimatedPresentationSize(false):unanimatedPresentationSize(false).expandedTo(unanimatedPresentationSize(false,&m_confirmationText));}
  void setFlexibleWidth(bool enabled);
  void setLeadingAligned(bool enabled){m_leadingAligned=enabled;update();}
  void setOnInteractiveRow(bool enabled){m_onInteractiveRow=enabled;update();}
  void setEmphasizedHover(bool enabled){m_emphasizedHover=enabled;update();}
  void setToolTipsEnabled(bool enabled){m_toolTipsEnabled=enabled;syncAction();}
  void setBeforeTrigger(std::function<void()> callback){m_beforeTrigger=std::move(callback);}
  void setPresentationChanged(std::function<void()> callback){m_presentationChanged=std::move(callback);}
  void setAppearance(Appearance appearance){if(m_appearance!=appearance){m_appearance=appearance;update();}}
  void setBackgroundPaintedByParent(bool enabled){if(m_externalBackground!=enabled){m_externalBackground=enabled;update();}}
  void setMaterial(PixelPaint::ButtonMaterial material){if(m_material!=material){m_material=material;update();}}
  // Circular color commands share normal activation, focus and hover handling.
  void setColorSwatch(const QColor &color){m_colorSwatch=color;m_circle=true;update();}
  void setCircular(bool enabled){m_circle=enabled;update();}
  void setSurfaceRadius(int radius){m_surfaceRadius=radius;update();}
  void setDesignHeight(int height){m_designHeight=qMax(0,height);refreshMetrics();}
  // 精确像素高度：与同一行标签的字体高度对齐时用，不受 dp 取整影响。
  void setFixedHeightPixels(int pixels){m_fixedHeightPixels=qMax(0,pixels);refreshMetrics();}
  // 精确像素宽度：图标背景比图形大一圈时用，按钮之间由布局间距隔开不重叠。
  void setFixedWidthPixels(int pixels){m_fixedWidthPixels=qMax(0,pixels);refreshMetrics();}
  void setContentVerticalInset(int inset){m_contentVerticalInset=qMax(0,inset);refreshMetrics();}
  void setContentOnly(bool enabled){m_contentOnly=enabled;syncAction();}
  void setAvatarPresentation(bool enabled);
  void setAvatarStatus(const QColor &color);
  // The existing layout ancestor must leave its content area unpainted.
  void setAvatarGlowHost(QWidget *host);
  PixelPaint::ButtonMaterial material() const{return m_material;}
  QSize sizeHint() const override;
  QSize presentationSize(bool iconOnly)const;
  static int paddedTextWidth(const QString &text,const QFont &font);
  bool canCompactLabel()const{return !m_revealOnHover&&m_confirmationText.isEmpty()&&!m_fullLabel.isEmpty()&&(!m_icon.isEmpty()||!m_action->icon().isNull());}
  QRectF visualRect() const;
  static QColor paintFlat(QPainter &,const QRectF &,Appearance,bool enabled=true,bool hovered=false,bool down=false,bool active=false,bool onInteractiveRow=false);
  static ActionButton *currentTrigger();
  // Pending commands keep their presentation while remaining non-executable.
  static void setCommandPending(QAction *action,bool pending);
  bool commandPending()const{return m_commandPending;}
  void cancelActivation();
  QPixmap dragPreview();
  void setPopupActive(bool active);
  void setActivityRunning(bool running);
  bool activityRunning() const{return m_activityRequested;}

protected:
  void paintEvent(QPaintEvent *) override;
  bool event(QEvent *) override;
  bool eventFilter(QObject *,QEvent *) override;

private:
  void paintAvatarGlow(QPainter &painter, const QPointF &center) const;
  QRectF avatarStatusBounds() const;
  void syncAvatarPulse();
  QPointer<QWidget> m_avatarGlowHost;
  QPointer<QWidget> m_avatarGlowParent;
  QMetaObject::Connection m_avatarGlowTheme;
  int m_glyphScale=100;
  int m_glyphExtentPixels=0;
  int m_glyphWidthExtentPixels=0;
  qreal m_idleGlyphOpacity=1;
  qreal m_presentationOpacity=1;
  bool m_iconOnly=false;
  bool m_flexibleWidth=false;
  bool m_externalBackground=false;
  bool m_leadingAligned=false;
  bool m_onInteractiveRow=false;
  bool m_emphasizedHover=false;
  bool m_commandPending=false;
  bool m_glyphSlot=false;
  bool m_toolTipsEnabled=true;
  std::function<void()> m_beforeTrigger;
  std::function<void()> m_presentationChanged;
  void syncAction();
  void refreshMetrics();
  QSize unanimatedPresentationSize(bool iconOnly,const QString *labelOverride=nullptr) const;
  void syncLabelReveal(bool reset=false);
  void ensureLabelMotion();
  void releaseLabelMotion();
  void updateLabelTracking();
  void cancelConfirmation(bool immediate=false);
  QFont labelFont() const;
  int glyphExtent() const;
  int glyphWidthExtent() const;
  int glyphSlotExtent() const;
  QAction *m_action;
  QString m_icon;
  QString m_fullLabel;
  QString m_secondaryLabel;
  QString m_secondarySecretPrefix;
  QString m_secondarySecretValue;
  bool m_secondarySecretHidden=false;
  QList<QPointer<ActionButton>> m_trailingControls;
  int trailingControlsWidth() const;
  QHBoxLayout *m_trailingLayout=nullptr;
  QString m_trailingGlyph;
  QString m_confirmationText;
  bool m_confirmationArmed=false,m_revealOnHover=false;
  Appearance m_appearance;
  int m_designWidth;
  Density m_density;
  bool m_activationCancelled=false;
  bool m_pointerPress=false,m_renderingPreview=false;
  bool m_popupActive=false;
  bool m_primaryEmphasized=false,m_activityRequested=false;
  bool m_circle=false;
  int m_surfaceRadius=-1;
  int m_designHeight=0;
  int m_fixedHeightPixels=0;
  int m_fixedWidthPixels=0;
  int m_contentVerticalInset=-1;
  bool m_avatarPresentation=false;
  bool m_contentOnly=false;
  bool m_fitMenuGlyph=false;
  QColor m_avatarStatus;
  QColor m_colorSwatch;
  PixelPaint::ButtonMaterial m_material=PixelPaint::ButtonMaterial::Flat;
  ActivitySweep *m_sweep=nullptr;
  ActivitySweep *m_avatarPulse=nullptr;
  QVariantAnimation *m_labelMotion=nullptr;
  qreal m_labelProgress=0;
  bool m_resettingLabel=false;
  bool m_labelPreviousTracking=false;
  bool m_labelTrackingOwned=false;
  bool m_labelKeyboardFocus=false;
};
