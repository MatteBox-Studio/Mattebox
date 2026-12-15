#include "layout_settings_page.h"
#include "page_edge_layout.h"
#include "../controls/scale_slider.h"
#include "../controls/action_button.h"
#include "../controls/page_title.h"
#include "../controls/title_bar_settings.h"
#include "../controls/surface.h"
#include "../controls/developer_settings.h"
#include "../controls/proxy_settings.h"
#include "../controls/settings_commit.h"
#include "../controls/option_select.h"
#include "../controls/check_box.h"
#include "../controls/app_toast.h"
#include "../controls/wrap_layout.h"
#include "../controls/separator.h"
#include "../../runtime/application_behavior.h"
#include "../theme/theme.h"
#include <QLabel>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QAction>

LayoutSettingsPage::LayoutSettingsPage(QWidget *parent,ApplicationBehavior *behavior) : QWidget(parent),
    m_title(new PageTitle(QString::fromUtf16(u"\u5e03\u5c40"), this)),
    m_label(new QLabel(QString::fromUtf16(u"\u5b57\u4f53\u5927\u5c0f\uff08Ctrl+\u6eda\u8f6e\uff09"), this)),
    m_value(new QLabel(this)), m_slider(new ScaleSlider(this)),
    m_reset(new ActionButton(new QAction(QString::fromUtf16(u"\u91cd\u7f6e"),this),QString(),56,this,ActionButton::Appearance::Outline)),
    m_layout(new QVBoxLayout(this)) {
  setProperty("scaleManaged", true);
  setObjectName("layoutSettingsPage");
  m_slider->setObjectName("fontScaleSlider");
  m_reset->setObjectName("resetFontScaleButton");
  m_value->setObjectName("fontScaleValue");m_label->setObjectName("fontScaleLabel");
  m_reset->setProperty("labelPixels",Theme::settingsFontPixels());m_reset->setProperty("subtle",true);
  m_reset->setProperty("scaleManaged", true);
  m_label->setBuddy(m_slider);
  for (auto *label : {m_title, m_label, m_value}) {
    label->setProperty("scaleManaged", true);
    label->setWordWrap(label==m_title);
  }
  m_layout->addWidget(m_title);
  auto *basic=new Surface(Surface::Kind::Settings,this);basic->setObjectName("basicSettingsSurface");
  auto *basicLayout=basic->contentLayout();
  auto *row=new QHBoxLayout;row->setSpacing(Theme::dp(Theme::controlSpacing));
  row->addWidget(m_label);row->addWidget(m_value);row->addWidget(m_reset);row->addStretch();
  basicLayout->addLayout(row);basicLayout->addWidget(m_slider);
  auto *separator=new Separator(Qt::Horizontal,basic);separator->setObjectName("applicationBehaviorSeparator");separator->setStrength(.4);basicLayout->addWidget(separator);
  auto *preferences=behavior?behavior:ApplicationBehavior::instance();
  auto *closeLabel=new QLabel(QString::fromUtf16(u"\u5173\u95ed\u7a97\u53e3\u65f6"),basic);
  auto *closeChoice=new OptionSelect(basic);closeChoice->setObjectName("closeWindowAction");
  closeChoice->addItems({QString::fromUtf16(u"\u5f39\u7a97\u63d0\u793a"),QString::fromUtf16(u"\u9000\u51fa\u7a0b\u5e8f"),QString::fromUtf16(u"\u6700\u5c0f\u5316\u5230\u6258\u76d8")});
  closeLabel->setBuddy(closeChoice);
  auto *closeRow=new WrapLayout(nullptr,WrapLayout::Purpose::Commands);closeRow->addWidget(closeLabel);closeRow->addWidget(closeChoice);basicLayout->addLayout(closeRow);
  auto *autoStart=new CheckBox(QString::fromUtf16(u"\u5f00\u673a\u81ea\u52a8\u542f\u52a8"),basic);autoStart->setObjectName("loginAutoStart");closeRow->addWidget(autoStart);
  const auto sync=[preferences,closeChoice,autoStart]{
    QSignalBlocker closeBlock(closeChoice),startupBlock(autoStart);
    closeChoice->setCurrentIndex(int(preferences->closeAction()));
    autoStart->setChecked(preferences->autoStartEnabled());autoStart->setEnabled(!preferences->autoStartBusy());
    autoStart->setToolTip(preferences->autoStartState().value("error").toString());
  };
  connect(preferences,&ApplicationBehavior::closeActionChanged,this,sync);
  connect(preferences,&ApplicationBehavior::autoStartChanged,this,sync);
  connect(closeChoice,&QComboBox::activated,this,[preferences,sync](int index){preferences->setCloseAction(static_cast<ApplicationBehavior::CloseAction>(index));sync();});
  connect(autoStart,&QCheckBox::clicked,preferences,&ApplicationBehavior::setAutoStartEnabled);
  connect(preferences,&ApplicationBehavior::operationFinished,this,[this](bool ok,const QString &message){AppToast::show(this,message,ok?AppToast::Level::Success:AppToast::Level::Error);});
  const auto metrics=[closeLabel]{closeLabel->setFont(Theme::font(Theme::settingsFontPixels()));};
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics();sync();preferences->refreshAutoStart();
  m_layout->addWidget(basic);
  auto *status=new Surface(Surface::Kind::Settings,this);status->setObjectName("titleStatusSettingsSurface");
  status->contentLayout()->addWidget(new TitleBarSettings(status));m_layout->addWidget(status);
  m_layout->addWidget(new ProxySettingsCard(this));
  m_layout->addWidget(new DeveloperSettings(this));
  m_layout->addStretch();
  connect(m_slider, &QSlider::valueChanged, this, [this](int percent) {
    m_value->setText(QStringLiteral("%1%").arg(percent));
    Theme::setScalePercent(percent);
  });
  connect(m_slider, &QSlider::sliderReleased, this, [this] {
    refreshScale(Theme::scalePercent());
  });
  connect(m_reset, &QAbstractButton::clicked, this, [this] {
    Theme::setScalePercent(100);
    refreshScale(Theme::scalePercent());
  });
  connect(qobject_cast<Theme::Notifier *>(Theme::notifier()), &Theme::Notifier::scaleChanged,
          this, &LayoutSettingsPage::refreshScale);
  refreshScale(Theme::scalePercent());
  auto *commit=SettingsCommit::observe(this,[preferences]{return QVariant(QVariantList{Theme::scalePercent(),int(preferences->closeAction())});});
  commit->bind(m_slider);commit->bind(m_reset);commit->bind(closeChoice);
}
void LayoutSettingsPage::refreshScale(int percent) {
  if (!m_slider->isSliderDown()) {
    const QSignalBlocker blocker(m_slider);
    m_slider->setValue(percent);
    m_value->setText(QStringLiteral("%1%").arg(m_slider->value()));
  }
  m_label->setFont(Theme::font(Theme::settingsFontPixels()));
  m_value->setFont(Theme::font(Theme::settingsFontPixels()));
  m_reset->setFont(Theme::font(Theme::settingsFontPixels()));
  const auto applyColor = [](QLabel *label, QColor color) {
    QPalette palette = label->palette();
    palette.setColor(QPalette::WindowText, color);
    label->setPalette(palette);
  };
  applyColor(m_title, Theme::titleTextColor("brand"));
  applyColor(m_label, Theme::text);
  applyColor(m_value, Theme::text);
  m_layout->setContentsMargins(Theme::pageMargins());
  PageEdgeLayout::registerLayout(m_layout,Theme::pageMargins().left());
  m_layout->setSpacing(Theme::dp(Theme::controlSpacing));
  updateGeometry();
}
