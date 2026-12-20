#pragma once
#include <QColor>
#include <QFont>
#include <QPalette>
#include <QObject>
#include <QMargins>
#include <QBrush>
#include <QRectF>
class QWidget;
class QPainter;

namespace Theme {
inline bool uiDiagnosticsEnabled=false;
inline bool starfieldDiagnosticsEnabled(){
  static const bool enabled=qEnvironmentVariableIsSet("CRF_TRACE_STARFIELD");
  return enabled;
}
struct StarfieldFieldTiming {
  qint64 rootNs=0;
  qint64 surfaceNs=0;
};
inline thread_local StarfieldFieldTiming starfieldFieldTiming;
inline bool frameDiagnosticsEnabled(){
  static const bool explicitTrace=qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES");
  return uiDiagnosticsEnabled||explicitTrace;
}
class Notifier final : public QObject {
  Q_OBJECT
public:
  using QObject::QObject;
signals:
  void scaleChanged(int percent);
};
Notifier *notifier();
int scalePercent();
qreal scaleFactor();
int dp(qreal value);
inline int chromeHeight(){return qMax(36,dp(36));}
inline constexpr int captionButtonSpacing=4;
inline int chromeButtonSize(){return qMax(dp(20),qRound(chromeHeight()*.8));}
inline qreal titleContentScale(){return qreal(chromeHeight())/qMax(1,dp(34));}
inline int titleMenuVisualHeight(){return qMin(qRound(dp(28)*titleContentScale()),qMax(qRound(dp(24)*titleContentScale()),chromeHeight()-dp(4)));}
inline int titleMenuPadding(){return qRound(dp(7)*titleContentScale());}
inline int titleMenuMinimumWidth(){return qRound(dp(34)*titleContentScale());}
inline int chromeIconSize(){return qMax(14,qRound(qRound(dp(34)*.8)*.62));}
inline int actionHeight(){return dp(32);}
inline int actionIconSize(){return dp(18);}
inline int menuGlyphExtent(int slot){return qRound(slot*.89);}
// 字号统一：全界面只用 12 设计像素一档（CC 2026-12-16 定）。
// 层级靠字重和颜色，不靠放大字号；页面里不许再写字号字面量。
// 实际像素 = 设计像素 × scaleFactor。
// 节点画布/文件网格的视图缩放、文档内容字号不在这套界面字号里。
inline int auxiliaryFontPixels(){return 12;}   // 说明小字、角标、时间线刻度
inline int bodyFontPixels(){return 12;}        // 参数名/数值/菜单/标签页/按钮/输入框
inline int headingFontPixels(){return 12;}     // 卡片标题、小节标题、页面标题、弹窗标题
inline int viewerOverlayFontPixels(){return 12;} // 查看器画面提示
inline int brandFontPixels(){return 12;}       // 品牌字：关于页、登录页
inline int actionFontPixels(){return bodyFontPixels();}
inline int captionActionHeight(){return dp(24);}
inline int captionActionIconSize(){return qMax(14,qRound(captionActionHeight()*.62));}
inline int captionActionFontPixels(){return bodyFontPixels();}
inline int captionTabFontPixels(){return actionFontPixels();}
inline int captionActionPadding(){return dp(10);}
inline int settingsFontPixels(){return actionFontPixels();}
inline int dialogBodyFontPixels(){return bodyFontPixels();}
QColor sliderTrackColor();
QColor progressTrackColor();
QBrush progressFillBrush(const QRectF &rail,bool warning);
QColor avatarFillColor();
QBrush avatarFaceBrush(const QRectF &bounds,const QColor &base);
QBrush avatarOutlineBrush(const QRectF &bounds);
QColor sliderTickColor();
QColor placeholderTextColor();
inline constexpr QFont::Weight commandTextWeight=QFont::Normal;
inline int actionRadius(){return dp(6);}
inline int surfaceRadius(){return dp(10);}
inline constexpr int windowCornerRadius=10;
inline constexpr int controlSpacing = 8;
inline QColor starColor(){return QColor(225,166,20);}
inline int treeIndentation(int zoom=100){return qRound(dp(20)*qBound(80,zoom,160)/100.);}
inline constexpr int galleryItemWidth = 200;
inline constexpr int gallerySpacing = controlSpacing+4;
inline constexpr int taskProgressSpacing = controlSpacing;
inline constexpr int taskProgressTrackHeight = 8;
inline constexpr int iconTextSpacing = 6;
inline int menuCheckSlot(){return dp(24);}
inline int menuCheckDiameter(){return dp(18);}
inline int menuCheckTextPadding(){return dp(4);}
inline int menuItemVerticalPadding(){return dp(6);}
inline constexpr int buttonPadding = 8;
inline constexpr int wheelStep = 72;
inline constexpr int wheelAnimationMs = 70;
inline constexpr int hoverTipDelayMs=650;
inline int titleMenuFontPixels(){return bodyFontPixels();}
inline constexpr qreal titleButtonDragThreshold=5;
inline bool titleDragThresholdExceeded(QPointF press,QPointF current){
  const auto delta=current-press;
  return QPointF::dotProduct(delta,delta)>titleButtonDragThreshold*titleButtonDragThreshold;
}
inline constexpr int captionRevealDurationMs=160;
QColor captionTabHoverColor();
QColor captionTabSeparatorColor();
inline constexpr int toastDurationMs=3500;
inline int tipShadowMargin(){return dp(10);}
inline int tipShadowSpread(){return dp(8);}
inline int scrollEdgeInset(){return dp(3);}
inline int scrollThumbWidth(){return dp(10);}
inline int scrollTriggerWidth(){return scrollThumbWidth()+scrollEdgeInset()*2;}
void setScalePercent(int percent);
void initializePreferences();
// Register the base-100 layout once. Context destruction releases the binding.
void bindDesignMetrics(QWidget *root);
inline QColor background("#fcfcfc");
inline QBrush backgroundField;
inline QBrush surfaceField;
inline QBrush surfaceHorizontalField;
QBrush backgroundBrush(const QWidget *widget);
QBrush surfaceBrush(const QRectF &bounds);
void paintField(QPainter &painter,const QRectF &bounds,const QWidget *owner,
                const QRectF &surfaceBounds=QRectF(),qreal radius=-1,bool drawOutline=true);
qsizetype fieldRasterScratchBytes();
QColor surfaceOutlineColor();
QColor buttonOutlineColor();
QColor inputFillColor();
QColor inputOutlineColor();
QColor inputOutlineColor(qreal hover);
inline QColor dayTextColor(){return QColor("#010101");}
inline QColor dayStrongTextColor(){return QColor("#000000");}
inline QColor text=dayTextColor();
inline QColor strongText=dayStrongTextColor();
inline QColor border("#edebe9");
inline QColor accent("#106ebe");
inline QColor primaryText(Qt::white);
inline QColor primaryTextColor(){return primaryText;}
inline QColor dangerColor(){return QColor("#b42318");}
// 第 4 轮：MatteBox 主按钮（开始抠像 / 继续）的绿色是 CC 定好的产品色，
// 模板原来只有蓝（Primary）和红（Danger）两种实心按钮，没有绿。
// 绿放在 Theme 这里当模板色，页面不自己写 QSS。
inline QColor successColor(){return QColor("#1faa59");}
inline QColor selection("#eaf3fd");
inline QColor surface(Qt::white);
// Shared night foundation for authored card fields and the active tab face.
// Lower values darken both without changing hue or geometry.
inline constexpr int nightSurfaceLift=6;
inline constexpr int nightPreviewSurfaceLift=8;
inline QColor hover("#f3f3f3");
inline QColor pressed("#e8e8e8");
inline QColor divider("#f0efee");
inline bool dark = false;
inline QColor statusSuccessTextColor(){return QColor(dark?"#43e58a":"#008a45");}
inline QColor statusSuccessMarkerColor(){return statusSuccessTextColor();}
inline QColor avatarStatusRingColor(){return background;}
QColor rowHoverColor();
inline QColor secondaryTextColor(){return dark?QColor("#a8a8a8"):QColor("#666666");}
inline QColor updateAttentionTextColor(){return QColor(dark?"#ff806b":"#b42318");}
inline QColor statusErrorTextColor(){return dark?QColor("#ff514a"):dangerColor();}
inline int statusDotSize(){return dp(7);}
inline qreal tipShadowStrength(){return dark ? 1.05 : .35;}
inline QColor shadowColor(){return QColor(Qt::black);}
inline QColor textSelectionColor(){return dark?selection:QColor("#b9d7f5");}
inline QColor titleTextColor(const QString &role){return dark?(role=="caption"?text:strongText):QColor(role=="caption"?"#090909":role=="brand"?"#191918":"#121212");}
inline QColor menuEnabledTextColor(){return dark?strongText:QColor("#040404");}
inline QColor disabledTextColor(){return QColor(dark?"#a19f9d":"#51504f");}
QColor disabledButtonFillColor(const QColor &accent);
QColor filledButtonTextColor(const QColor &fill, bool enabled=true);
QColor primaryButtonFill(bool enabled,bool hovered,bool down);
qreal relativeLuminance(const QColor &color);
QColor linkTextColor();
inline QColor updateStatusTextColor(){return linkTextColor();}
inline QColor outerOutlineColor(){
  QColor color=dark?QColor("#666666"):accent;
  if(!dark)color.setAlphaF(.45);
  return color;
}
inline QColor windowOutlineColor(){
  if(!dark){auto color=surfaceOutlineColor();color.setAlphaF(.5);return color;}
  auto color=outerOutlineColor();color.setAlpha(qRound(color.alpha()*.72));return color;
}
inline QColor menuOutlineColor(){return dark?outerOutlineColor():windowOutlineColor();}
inline qreal windowShadowOpacity() { return dark ? 1.0 : 0.5; }
inline qreal popupShadowOpacity() { return dark ? 0.65 : 0.25; }
inline qreal surfaceShadowOpacity() { return dark?0.40:0.14; }
inline int surfaceShadowInset() { return dp(15); }
void setDark(bool enabled);
inline int rowHeight() { return dp(61); }
inline int headerHeight() { return actionHeight()+dp(controlSpacing); }
inline int headerResizeGripHeight() { return dp(18); }
inline QColor dividerColor() {
  return QColor((surface.red()*3+text.red()+2)/4,
      (surface.green()*3+text.green()+2)/4,(surface.blue()*3+text.blue()+2)/4);
}
inline QColor headerResizeGripColor(){return dividerColor();}
inline constexpr int pageGutter = 8;
inline constexpr int pageTopGutter = 6;
inline QMargins pageMargins(){return {dp(pageGutter),dp(pageTopGutter),dp(pageGutter),dp(pageGutter)};}
inline int tableSelectionWidth() { return dp(40); }
inline int tableNameTextInset() { return dp(70); }
inline constexpr int menuRadius = windowCornerRadius;
inline int menuRowInset(){return dp(1);}
inline QRectF menuRowBounds(QRectF row){return row.adjusted(0,menuRowInset(),0,-menuRowInset());}
// 默认字号 = 正文档：忘了显式设字号的控件只会落到正文，不会变成大标题
// （以前默认 18px，参数行的标签/数值就是这么被撑大的）。
QFont font(int pixels = bodyFontPixels(), QFont::Weight weight = QFont::Normal);
// Compact labels: preserve glyph proportions without grid fitting.
QFont compactLabelFont(int pixels, QFont::Weight weight = QFont::Normal);
QFont latinFont(int pixels, QFont::Weight weight = QFont::Normal);
void applyApplicationDefaults();
QFont fontF(qreal pixels, QFont::Weight weight = QFont::Normal);
int menuRowHeight();
QPalette palette(const QWidget *widget=nullptr);
QColor buttonHoverColor(bool onInteractiveRow=false);
QColor buttonPressedColor();
QColor scrollThumbColor(bool hovered,bool pressed,bool enabled=true);
QColor navigationFill(bool selected,bool hovered,bool down);
QColor navigationTextColor(bool selected,bool hovered=false,bool down=false);
} // namespace Theme
