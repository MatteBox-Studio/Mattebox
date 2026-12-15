#include "side_navigation.h"
#include <QHideEvent>
#include <QStringList>

namespace {const QStringList pageKeys{"import","select","matte","refine","export","template"};}
QString SideNavigation::pageKey(int page){return pageKeys.value(page,"import");}
int SideNavigation::pageFromKey(const QString &key){const int page=pageKeys.indexOf(key);return page<0?ImportPage:page;}
#include "activity_sweep.h"
#include "popup_surface.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include "../theme/raster_icons.h"
#include "../theme/icons.h"
#include "../theme/application_branding.h"
#include <QAbstractButton>
#include <QEvent>
#include <QLabel>
#include <QPainter>
#include <QVBoxLayout>

namespace {
// One painted button implementation owns hover, selection and compact layout.
class NavigationButton final : public QAbstractButton {
public:
  // MatteBox 的导航按钮：6 个页面 + 左下角设置按钮（模型管理）。
  enum Kind { Import, Select, Matte, Refine, Export, TemplateDemo, Settings };
  NavigationButton(Kind kind, const QString &label, QWidget *parent)
      : QAbstractButton(parent), m_kind(kind) {
    PopupSurface::trackHover(this);
    setProperty("scaleManaged", true);
    setText(label);
    setAccessibleName(label);
    setToolTip(label);
    setProperty("toolTipPlacement","right");
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }
  bool compact = false;
  PixelPaint::ButtonMaterial material=PixelPaint::ButtonMaterial::Flat;
  bool attention=false;
  ActivitySweep *sweep=nullptr;
  bool selectionSliding=false;
protected:
  void nextCheckState() override {} // setCurrentPage owns the checked state.
  bool event(QEvent *event) override {
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave)
      update();
    return QAbstractButton::event(event);
  }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool glass=PixelPaint::isGlassMaterial(material);
    if (!isEnabled()&&!glass) p.setOpacity(0.42);
    const auto d = [](qreal v) { return Theme::dp(v); };
    const qreal radius=PixelPaint::materialRadius(rect(),d(5),material);
    const bool hovered=PopupSurface::pointerOver(this);
    QColor foreground = Theme::navigationTextColor(isChecked(),hovered,isDown());
    const QColor fill = attention?(isDown()?Theme::dangerColor().darker(120):hovered?Theme::dangerColor().lighter(112):Theme::dangerColor()):Theme::navigationFill(isChecked(),hovered,isDown());
    if(attention)foreground=Qt::white;
    if(glass)foreground=PixelPaint::glassButton(p,rect(),radius,attention?Theme::dangerColor():Theme::accent,
        {isEnabled(),hovered,isDown(),isChecked(),false},material);
    else if(!selectionSliding||attention)PixelPaint::roundedSurface(p, QRectF(rect()), d(5), fill);
    if(sweep)sweep->paint(p,rect(),radius,fill,.52,23);
    if (isChecked() && !compact)
      PixelPaint::roundedSurface(p, QRectF(d(4), (height()-d(20))/2, d(3), d(20)),
                                 d(1.5), attention?QColor(Qt::white):Theme::accent);
    const qreal iconSize=compact ? Theme::dp(24) : Theme::chromeIconSize();
    const qreal x = compact ? (width()-iconSize)/2 : d(11);
    // 参考图（CC 2026-12-11 12:36）：折叠导航是图标在上、中文名在下，
    // 上下排，项与项之间留白大。图标放按钮上半，名字放下半居中；
    // 非折叠态还是原来的图标左、文字右。
    const qreal labelHeight = compact ? d(18) : 0;
    const qreal y = compact ? (height()-iconSize-labelHeight-d(4))/2
                            : (height()-iconSize)/2;
    // 图标名走模板的 RasterIcons 符号表（Lucide PNG，见 docs/ICONS.md）：
    // import（导入）、scan（粗选）、wand-sparkles（抠像）、
    // paintbrush（精修）、upload（导出）、layout-template（模板演示）、
    // settings（设置按钮）。以前粗选是 people、抠像是 eye、模板演示
    // 和导入共用 folder，意思都对不上，2026-12-11 换掉。
    const QString icon=m_kind==Import?"import":m_kind==Select?"scan":m_kind==Matte?"wand-sparkles":m_kind==Refine?"paintbrush":m_kind==Export?"upload":m_kind==TemplateDemo?"layout-template":"settings";
    const bool lightGlyph=attention||((glass||(Theme::dark&&isChecked()))?Theme::relativeLuminance(foreground)>.5:Theme::dark);
    const auto image=RasterIcons::symbol(icon,lightGlyph,qRound(iconSize*devicePixelRatioF()),foreground);
    if (image.isNull() && compact) {
      // 图标资源缺失时的兜底（Linux 本机没有模板图标文件，Windows
      // 构建从模板仓库复制图标后走下面那条正常路）：图标画不出来
      // 就画两个字，导航不能是空白。图标在时这里不画，不改瘦导航
      // 图标-only 的样子。
      p.setFont(Theme::font(Theme::auxiliaryFontPixels(), isChecked() ? QFont::DemiBold : QFont::Normal));
      p.setPen(foreground);
      p.drawText(rect(), Qt::AlignCenter, text().left(2));
    } else {
      p.setRenderHint(QPainter::SmoothPixmapTransform);
      p.drawPixmap(QRectF(x,y,iconSize,iconSize),image,QRectF(image.rect()));
    }
    if (compact) {
      // 折叠态：图标下面写中文名，居中，太长截尾巴。
      p.setFont(Theme::font(Theme::bodyFontPixels(), isChecked() ? QFont::DemiBold : QFont::Normal));
      p.setPen(foreground);
      const QRect labelRect(0, qRound(y+iconSize+d(4)), width(), qRound(labelHeight));
      p.drawText(labelRect, Qt::AlignCenter,
                 p.fontMetrics().elidedText(text(), Qt::ElideRight, width()-d(8)));
    } else {
      p.setFont(Theme::font(Theme::bodyFontPixels(), isChecked() ? QFont::DemiBold : QFont::Normal));
      p.setPen(foreground);
      const QRect label(d(36), 0, qMax(0, width()-d(44)), height());
      p.drawText(label, Qt::AlignVCenter | Qt::AlignLeft,
                 p.fontMetrics().elidedText(text(), Qt::ElideRight, label.width()));
    }
    if (hasFocus() && window()->testAttribute(Qt::WA_KeyboardFocusChange))
      PixelPaint::roundedSurface(p, QRectF(rect()).adjusted(d(2),d(2),-d(2),-d(2)),
                                 glass?qMax(0.,radius-d(2)):d(4), Qt::transparent, Theme::accent);
  }
private:
  Kind m_kind;
};
}

SideNavigation::SideNavigation(QWidget *parent) : QWidget(parent), m_layout(new QVBoxLayout(this)) {
  setProperty("scaleManaged", true);
  // 导航栏顶部的品牌区（CC 2026-12-11 12:36 参考图）：主图标在上，
  // 软件名在下。图标是 MatteBox 自己的主图标（紫蓝渐变圆角方块 +
  // 白色 M，dev/assets/branding/application-source.png），
  // 不是模板里的功能图标。名字写 MatteBox，下面一行小字“视频抠像”。
  {
    auto *brand = new QWidget(this);
    auto *brandLayout = new QVBoxLayout(brand);
    brandLayout->setContentsMargins(0, Theme::dp(10), 0, Theme::dp(6));
    brandLayout->setSpacing(Theme::dp(4));
    brandLayout->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    auto *brandIcon = new QLabel(brand);
    const int brandSize = Theme::dp(36);
    brandIcon->setPixmap(ApplicationBranding::icon().pixmap(
        QSize(brandSize, brandSize),
        devicePixelRatioF()));
    brandIcon->setAlignment(Qt::AlignCenter);
    brandIcon->setToolTip(QStringLiteral("MatteBox 视频抠像"));
    brandLayout->addWidget(brandIcon);
    auto *brandName = new QLabel(QStringLiteral("MatteBox"), brand);
    brandName->setFont(Theme::font(Theme::bodyFontPixels(), QFont::DemiBold));
    brandName->setAlignment(Qt::AlignCenter);
    brandLayout->addWidget(brandName);
    auto *brandSub = new QLabel(QStringLiteral("视频抠像"), brand);
    brandSub->setFont(Theme::font(Theme::auxiliaryFontPixels(), QFont::Normal));
    brandSub->setAlignment(Qt::AlignCenter);
    brandLayout->addWidget(brandSub);
    m_layout->addWidget(brand);
  }
  // MatteBox 的 6 个页：导入 / 粗选 / 抠像 / 精修 / 导出 / 模板演示。
  m_pages[0] = new NavigationButton(NavigationButton::Import, QString::fromUtf16(u"\u5bfc\u5165"), this);
  m_pages[1] = new NavigationButton(NavigationButton::Select, QString::fromUtf16(u"\u7c97\u9009"), this);
  m_pages[2] = new NavigationButton(NavigationButton::Matte, QString::fromUtf16(u"\u62a0\u50cf"), this);
  m_pages[3] = new NavigationButton(NavigationButton::Refine, QString::fromUtf16(u"\u7cbe\u4fee"), this);
  m_pages[4] = new NavigationButton(NavigationButton::Export, QString::fromUtf16(u"\u5bfc\u51fa"), this);
  m_pages[5] = new NavigationButton(NavigationButton::TemplateDemo, QString::fromUtf16(u"\u6a21\u677f\u6f14\u793a"), this);
  for (int i:{ImportPage,SelectPage,MattePage,RefinePage,ExportPage,TemplateDemoPage}) {
    m_pages[i]->setCheckable(true);
    m_pages[i]->setObjectName(QStringLiteral("navigationPage%1").arg(i));
    auto *slot=new QWidget(this);m_pageSlots[i]=slot;slot->setAutoFillBackground(false);
    auto *slotLayout=new QVBoxLayout(slot);slotLayout->setContentsMargins(0,0,0,0);slotLayout->setSpacing(0);
    slotLayout->setSizeConstraint(QLayout::SetNoConstraint);slotLayout->setAlignment(Qt::AlignTop);
    slotLayout->addWidget(m_pages[i]);m_layout->addWidget(slot);
    auto policy=m_pages[i]->sizePolicy();policy.setRetainSizeWhenHidden(true);m_pages[i]->setSizePolicy(policy);
    connect(m_pages[i], &QAbstractButton::clicked, this, [this,i] {
      setCurrentPage(i);
      emit pageRequested(i);
    });
  }
  m_layout->addStretch();
  // 左下角设置按钮（模型管理）：不是页面，点它打开模型管理窗口
  //（主窗口用 ChildWindowHost 打开）。
  m_settingsButton = new NavigationButton(NavigationButton::Settings, QString::fromUtf16(u"\u8bbe\u7f6e"), this);
  m_settingsButton->setObjectName(QStringLiteral("navigationSettings"));
  m_layout->addWidget(m_settingsButton);
  connect(m_settingsButton, &QAbstractButton::clicked, this, [this] {
    emit settingsRequested();
  });
  m_pages[0]->setChecked(true);
  connect(qobject_cast<Theme::Notifier *>(Theme::notifier()), &Theme::Notifier::scaleChanged,
          this, [this](int) { refreshMetrics(); });
  refreshMetrics();
}
void SideNavigation::setMaterial(PixelPaint::ButtonMaterial material){
  if(PixelPaint::isGlassMaterial(material)&&m_selectionSlide.active())stopSelectionMotion();
  for(auto *button:m_pages){static_cast<NavigationButton *>(button)->material=material;button->update();}
}
void SideNavigation::setCurrentPage(int page) {
  // 任务进行中锁住导航（CC 2026-12-10 决定）：正在跑的页销毁后
  // 回包就没人收了，所以跑着不允许切页。锁住时按钮本身就是禁用的
  // （点不出来），这里再拦一道，防着主窗口/快捷键直接调进来。
  if (m_navigationLocked) return;
  if (!pageAvailable(page)||page==m_currentPage) return;
  const auto previous=static_cast<NavigationButton *>(m_pages[m_currentPage]);
  const auto next=static_cast<NavigationButton *>(m_pages[page]);
  const auto from=selectionBounds(m_currentPage);
  const bool slide=isVisible()&&!window()->isMinimized()&&previous->isVisible()&&next->isVisible()&&
      !PixelPaint::isGlassMaterial(next->material)&&!previous->attention&&!next->attention;
  m_currentPage = page;
  for(int i=0;i<PageCount;++i){
    auto *button=static_cast<NavigationButton *>(m_pages[i]);
    button->selectionSliding=slide;
    button->setChecked(i==page);
    button->update();
  }
  if(!slide)stopSelectionMotion();
  else m_selectionSlide.start(this,"navigationSelectionMotion",from,
      [this]{return selectionBounds(m_currentPage);},[this]{stopSelectionMotion();});
}
QRectF SideNavigation::selectionBounds(int page) const{
  auto *button=m_pages[page];
  return QRectF(button->mapTo(this,QPoint()),button->size());
}
void SideNavigation::stopSelectionMotion(){
  m_selectionSlide.stop(this);
  for(auto *pageButton:m_pages){
    auto *button=static_cast<NavigationButton *>(pageButton);
    button->selectionSliding=false;
    button->update();
  }
}
bool SideNavigation::pageAvailable(int page)const{return page>=0&&page<PageCount&&m_available[page];}
void SideNavigation::setPageUnavailableTip(int page, const QString &tip) {
  if (page < 0 || page >= PageCount) return;
  m_unavailableTip[page] = tip;
  refreshPageStates();
}
void SideNavigation::setNavigationLocked(bool locked) {
  if (m_navigationLocked == locked) return;
  m_navigationLocked = locked;
  refreshPageStates();
}
void SideNavigation::hideSettingsButton() {
  m_settingsHidden = true;
  if (m_settingsButton) {
    m_settingsButton->setVisible(false);
  }
}
void SideNavigation::refreshPageStates() {
  // 锁住优先：锁住时 6 个页 + 设置按钮全部禁用，tooltip 统一写锁的理由。
  // 解开后按 m_available 恢复：缺模块的页禁用 + 缺模块的 tooltip，
  // 正常的页启用 + 原来的页名 tooltip。
  // 注意：按钮禁用后 NavigationButton::paintEvent 会画成 0.42 透明度
  // （模板主题自带，见上面 NavigationButton），不用另写样式。
  static const QStringList kPageLabels{QString::fromUtf16(u"\u5bfc\u5165"),
      QString::fromUtf16(u"\u7c97\u9009"), QString::fromUtf16(u"\u62a0\u50cf"),
      QString::fromUtf16(u"\u7cbe\u4fee"), QString::fromUtf16(u"\u5bfc\u51fa"),
      QString::fromUtf16(u"\u6a21\u677f\u6f14\u793a")};
  for (int i = 0; i < PageCount; ++i) {
    auto *button = m_pages[i];
    button->setEnabled(!m_navigationLocked && m_available[i]);
    if (m_navigationLocked) {
      // R19：以前只写“跑完才能切页”，没提停止按钮——用户不知道
      // 点“停止”能主动解开，会干等最长 60 分钟。
      button->setToolTip(QString::fromUtf16(
          u"\u4efb\u52a1\u8fdb\u884c\u4e2d\uff0c\u70b9\u201c\u505c\u6b62\u201d"
          u"\u505c\u6389\u5b83\u518d\u5207\u9875\uff0c\u6216\u7b49\u5b83\u8dd1\u5b8c\u3002"));
    } else if (!m_available[i]) {
      button->setToolTip(m_unavailableTip[i].isEmpty()
          ? QString::fromUtf16(u"\u8fd9\u4e2a\u9875\u9762\u8fd8\u6ca1\u88c5\uff1a"
              u"\u53bb\u6a21\u578b\u7ba1\u7406\u4e0b\u8f7d\u5bf9\u5e94\u7684\u6a21\u578b")
          : m_unavailableTip[i]);
    } else {
      button->setToolTip(kPageLabels.value(i));
    }
    button->update();
  }
  if (m_settingsButton) {
    m_settingsButton->setEnabled(!m_navigationLocked);
    m_settingsButton->setVisible(!m_settingsHidden);
    m_settingsButton->setToolTip(m_navigationLocked
        ? QString::fromUtf16(u"\u4efb\u52a1\u8fdb\u884c\u4e2d\uff0c\u70b9\u201c\u505c\u6b62\u201d"
                             u"\u505c\u6389\u5b83\u518d\u5207\u9875\uff0c\u6216\u7b49\u5b83\u8dd1\u5b8c\u3002")
        : QString::fromUtf16(u"\u8bbe\u7f6e"));
    m_settingsButton->update();
  }
}
void SideNavigation::setPageAvailable(int page,bool available){
  // CC 2026-12-10 决定：缺模块的页是“置灰”不是“藏起来”。
  // 以前这里是把导航项整个藏起来：m_pageSlots 高度动画收到 0 再
  // setVisible(false)，用户根本看不到这个页，也不知道缺了什么。
  // 现在只改启用状态和 tooltip，导航项一直可见：
  // 禁用 + 0.42 透明度（NavigationButton::paintEvent，模板主题自带），
  // tooltip 写清缺什么、去哪下（setPageUnavailableTip 设的理由）。
  // 旧的隐藏动画全部删掉：m_pageMotion/m_pageReveal 只剩 refreshMetrics
  // 里算 slot 高度时用，值恒为 1，不再参与显隐。
  if(page<0||page>=PageCount||m_available[page]==available)return;
  m_available[page]=available;
  if(auto *motion=m_pageMotion[page]){motion->stop();motion->deleteLater();m_pageMotion[page]=nullptr;}
  m_pageReveal[page]=1.;
  m_pageSlots[page]->setVisible(true);
  m_pageSlots[page]->setFixedHeight(qRound((m_pages[page]->height()+Theme::dp(4))*m_pageReveal[page]));
  refreshPageStates();
}
void SideNavigation::setUpdateSnapshot(const UpdateProtocol::UpdateSnapshot &) {
  // MatteBox：更新提醒走 Python 桥（Phase 2），不在导航里挂模板的
  // UpdateController。空实现，只为让模板演示窗口 TemplateWindow 还能编译。
}
void SideNavigation::setCollapsed(bool collapsed) {
  if (m_collapsed == collapsed) return;
  emit collapsedAboutToChange();
  m_collapsed = collapsed;
  refreshMetrics();
  emit collapsedChanged(collapsed);
}
void SideNavigation::toggleCollapsed() { setCollapsed(!m_collapsed); }
void SideNavigation::setWidthDragActive(bool active){m_widthDragActive=active;refreshMetrics();}
void SideNavigation::setWidthTransitionActive(bool active){
  if(m_widthTransitionActive==active)return;
  m_widthTransitionActive=active;
  auto policy=sizePolicy();policy.setHorizontalPolicy(active?QSizePolicy::Ignored:QSizePolicy::Preferred);setSizePolicy(policy);
  refreshMetrics();
}
int SideNavigation::expandedWidth() const { return Theme::dp(m_expandedDesignWidth); }
void SideNavigation::rememberExpandedWidth(int width) {
  if (!m_collapsed)
    m_expandedDesignWidth = qBound(qreal(120), width / Theme::scaleFactor(), qreal(360));
}
void SideNavigation::refreshMetrics() {
  // CC 2026-12-11 14:05：上一轮 104dp 太大了，和原来 44dp 中和一下。
  // 折叠宽 44dp→104dp→72dp（中间值），图标 17dp→30dp→24dp，
  // 按钮高 35dp→72dp→54dp（图标 24 + 间距 4 + 名字 18 + 上下留白 8），
  // 项间距 12dp→8dp。图标在上、中文名在下的上下排样式不变，
  // 六项完整显示，选中高亮不变，左上角品牌区跟着收一点（图标 36dp）。
  setMinimumWidth(m_widthTransitionActive?0:Theme::dp(m_widthDragActive||m_collapsed ? SideNavigation::CompactDesignWidth : 120));
  setMaximumWidth(Theme::dp(!m_widthDragActive&&!m_widthTransitionActive&&m_collapsed ? SideNavigation::CompactDesignWidth : 360));
  const int margin = Theme::dp(4);
  const int horizontalMargins = Theme::dp(9);
  const int leftMargin = horizontalMargins / 2;
  const int rightMargin = horizontalMargins - leftMargin;
  m_layout->setContentsMargins(leftMargin, margin, rightMargin, margin);
  // 折叠态项与项之间留 8dp（参考图留白大，12dp 时整体又显大）。
  m_layout->setSpacing(m_collapsed ? Theme::dp(8) : 0);
  for (int i=0;i<PageCount;++i) {auto *button=m_pages[i];
    static_cast<NavigationButton *>(button)->compact = m_collapsed;
    // Derive both axes from the same rounded physical layout width. Rounding
    // the button independently can differ by a pixel from the layout width.
    // 折叠态按钮 54dp 高：图标 24 + 间距 4 + 名字 18 + 上下留白 8，
    // 图标+文字上下排才放得下。
    button->setFixedHeight(m_collapsed?Theme::dp(54):Theme::dp(36));
    m_pageSlots[i]->setFixedHeight(qRound((m_pages[i]->height()+Theme::dp(4))*m_pageReveal[i]));
    button->update();
  }
  // 左下角设置按钮跟页面按钮用同样的折叠/高度规矩。
  if (m_settingsButton) {
    static_cast<NavigationButton *>(m_settingsButton)->compact = m_collapsed;
    m_settingsButton->setFixedHeight(m_collapsed?Theme::dp(54):Theme::dp(36));
    m_settingsButton->update();
  }
  // Hidden navigation still owns semantic command slots used by boundary tips.
  m_layout->invalidate();m_layout->activate();
  m_layout->setGeometry(QRect(QPoint(),size().expandedTo(m_layout->sizeHint())));
  updateGeometry();
  update();
}
void SideNavigation::hideEvent(QHideEvent *event){
  stopSelectionMotion();
  for(int i=0;i<PageCount;++i)if(auto *motion=m_pageMotion[i]){
    // 缺模块的页是置灰不是藏起来（CC 2026-12-10）：窗口隐藏再显示时
    // 也不能把导航项藏掉，reveal 恒为 1，slot 一直可见。
    motion->stop();motion->deleteLater();m_pageMotion[i]=nullptr;m_pageReveal[i]=1.;
    m_pageSlots[i]->setFixedHeight(qRound((m_pages[i]->height()+Theme::dp(4))*m_pageReveal[i]));m_pageSlots[i]->setVisible(true);
  }
  QWidget::hideEvent(event);
}
void SideNavigation::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  Theme::paintField(p,rect(),this);
  if(m_selectionSlide.active())
    PixelPaint::roundedSurface(p,m_selectionSlide.frame(),Theme::dp(5),Theme::navigationFill(true,false,false));
}
