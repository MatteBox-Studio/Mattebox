// MatteBox：左侧导航。模板的 SideNavigation 是共享控件（一个公开 owner），
// 这里按 MatteBox 的页面扩展它，而不是另造一个导航。
// 改动（相对模板）：
//   - Page 从模板演示的 6 页改成 MatteBox 的 6 页：导入 / 粗选 / 抠像 /
//     精修 / 导出 / 模板演示。图标只用模板已有的符号：folder（导入）、
//     people（粗选）、eye（抠像）、details（精修）、share（导出）、
//     folder（模板演示）。
//   - 左下角设置按钮：不在 Page 里，点它发 settingsRequested()，
//     主窗口用 ChildWindowHost 打开模型管理窗口。
//   - 删掉模板演示的更新提醒（setUpdateSnapshot / NoticeTip）：MatteBox 的
//     更新提醒走 Python 桥（Phase 2），不在导航里挂模板的 UpdateController。
//     setUpdateSnapshot 只留一个空实现，让模板演示窗口 TemplateWindow 还能编译。

#pragma once
#include <QWidget>
#include "selection_slide.h"
#include "../theme/pixel_paint.h"

class QAbstractButton;
class QVBoxLayout;
class QVariantAnimation;
class QHideEvent;
namespace UpdateProtocol {struct UpdateSnapshot;}

class SideNavigation final : public QWidget {
  Q_OBJECT
  Q_PROPERTY(bool collapsed READ isCollapsed WRITE setCollapsed NOTIFY collapsedChanged)
public:
  // 瘦导航折叠宽：CC 2026-12-11 12:26 要求加宽、图标放大，
  // 2026-12-11 12:36 参考图要求图标在上、中文名在下、留白大：
  // 44dp→104dp，图标 30dp，按钮 72dp 高，项与项之间留 12dp。
  static constexpr int CompactDesignWidth=72;
  enum Page { ImportPage, SelectPage, MattePage, RefinePage, ExportPage, TemplateDemoPage, PageCount };
  explicit SideNavigation(QWidget *parent = nullptr);
  bool isCollapsed() const { return m_collapsed; }
  int currentPage() const { return m_currentPage; }
  static QString pageKey(int page);
  static int pageFromKey(const QString &key);
  int expandedWidth() const;
  void setMaterial(PixelPaint::ButtonMaterial);
  void rememberExpandedWidth(int width);
  void setWidthDragActive(bool active);
  void setWidthTransitionActive(bool active);
  bool widthDragActive() const { return m_widthDragActive; }
  // MatteBox：更新提醒走 Python 桥（Phase 2）。空实现，只为让模板演示窗口
  // TemplateWindow 还能编译；MatteBoxMainWindow 不调用它。
  void setUpdateSnapshot(const UpdateProtocol::UpdateSnapshot &);
  // 缺模块的页是“置灰”不是“藏起来”（CC 2026-12-10 决定）：
  // 导航项一直可见，按钮禁用（模板主题会画成 0.42 透明度），
  // tooltip 写清缺什么、去哪下。以前这里是把导航项整个藏起来
  // （高度动画收到 0 + setVisible(false)），现已改掉，见 .cpp。
  // 注意：改的是 MatteBox 这份拷贝里的控件行为，不动上游
  // CRoundedFrame-cc 仓库，也不改 ~/workspace/winbox_new/。
  void setPageAvailable(int page,bool available);
  bool pageAvailable(int page)const;
  // 缺模块时 tooltip 里写的理由，如“粗选还没装：去模型管理下载 SAM2”。
  // 没设过理由时用默认文案。只在 unavailable 时显示。
  void setPageUnavailableTip(int page, const QString &tip);
  // 任务进行中锁住左导航（CC 2026-12-10 决定），任务跑着不允许切页，
  // 等用户点了“停止”或任务跑完再解开。
  // 锁住时 6 个页按钮 + 左下角设置按钮全部禁用，tooltip 写
  // “任务进行中，点“停止”停掉它再切页，或等它跑完。”；解开后恢复各自的可用状态。
  void setNavigationLocked(bool locked);
  bool navigationLocked() const { return m_navigationLocked; }
  // 界面重设计（CC 2026-12-10）：模型管理不在左导航里，改从顶部菜单栏开。
  // 左下角那个“设置”按钮（原来开模型管理）就藏起来，别让用户从两个地方进。
  void hideSettingsButton();
public slots:
  void setCurrentPage(int page);
  void setCollapsed(bool collapsed);
  void toggleCollapsed();
signals:
  void pageRequested(int page);
  // 左下角设置按钮被点（不是页面切换）。
  void settingsRequested();
  void collapsedChanged(bool collapsed);
  void collapsedAboutToChange();
protected:
  void paintEvent(QPaintEvent *) override;
  void hideEvent(QHideEvent *) override;
private:
  void refreshMetrics();
  void stopSelectionMotion();
  // 按“锁住 / 缺模块 / 正常”三档刷新每个导航按钮的启用状态和 tooltip。
  // 锁住优先：锁住时不管缺不缺模块都禁用；解开后按 m_available 恢复。
  void refreshPageStates();
  QRectF selectionBounds(int page) const;
  QVBoxLayout *m_layout;
  QAbstractButton *m_pages[PageCount];
  // 左下角设置按钮（打开模型管理）：不是页面，不参与 setCurrentPage；
  // 点它发 settingsRequested()。
  // 界面重设计后主窗口会调 hideSettingsButton() 把它藏起来
  // （模型管理改从顶部菜单栏开），m_settingsHidden 为 true 时
  // refreshPageStates 不再把它亮出来。
  QAbstractButton *m_settingsButton = nullptr;
  bool m_settingsHidden = false;
  QWidget *m_pageSlots[PageCount];
  QVariantAnimation *m_pageMotion[PageCount]={};
  SelectionSlide m_selectionSlide;
  qreal m_pageReveal[PageCount]={1,1,1,1,1,1};
  bool m_available[PageCount]={true,true,true,true,true,true};
  // 缺模块时各页 tooltip 里写的理由（setPageUnavailableTip 设）。
  QString m_unavailableTip[PageCount];
  // 任务进行中锁导航（setNavigationLocked 设）。锁住时所有页按钮
  // 和设置按钮都禁用；解开后按 m_available 恢复。
  bool m_navigationLocked = false;
  bool m_collapsed = false;
  bool m_widthDragActive = false;
  bool m_widthTransitionActive = false;
  int m_currentPage = 0;
  qreal m_expandedDesignWidth = 180;
};
