#include "title_bar_settings.h"
#include "check_box.h"
#include "settings_commit.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include "wrap_layout.h"
#include "../../runtime/resource_monitor.h"
#include <QLabel>
#include <QVBoxLayout>
#include <QSignalBlocker>

TitleBarSettings::TitleBarSettings(QWidget *parent):QWidget(parent){
    setObjectName("titleBarSettings");
    auto *layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(Theme::dp(Theme::controlSpacing));
    auto *label=new QLabel(QString::fromUtf16(u"\u6807\u9898\u680f\u72b6\u6001"),this);label->setFont(Theme::font(Theme::settingsFontPixels()));
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,label,[label](int){label->setFont(Theme::font(Theme::settingsFontPixels()));});
    auto *rowHost=new QWidget(this);auto *row=new WrapLayout(rowHost,WrapLayout::Purpose::Commands);layout->addWidget(rowHost);
    row->addWidget(label);
    auto *appearance=ThemeAppearance::instance();
    auto *color=new CheckBox(QString::fromUtf16(u"\u8c03\u8272\u6309\u94ae"),this);color->setObjectName("showColorButton");
    color->setChecked(appearance->colorButtonVisible());row->addWidget(color);
    connect(color,&QCheckBox::toggled,appearance,&ThemeAppearance::setColorButtonVisible);
    connect(appearance,&ThemeAppearance::colorButtonVisibilityChanged,color,[color](bool value){const QSignalBlocker block(color);color->setChecked(value);});
    const struct {ResourceMonitor::Option option;const char *name;const char16_t *label;} entries[]={
        {ResourceMonitor::Cpu,"showTitleBarCpu",u"CPU"},
        {ResourceMonitor::Memory,"showTitleBarMemory",u"\u5185\u5b58"},
        {ResourceMonitor::Gpu,"showTitleBarGpu",u"GPU"},
        {ResourceMonitor::MemoryPercent,"showTitleBarMemoryPercent",u"\u6309\u767e\u5206\u6bd4\u663e\u793a\u5185\u5b58"}};
    auto *monitor=ResourceMonitor::instance();
    auto *commit=SettingsCommit::observe(this,[appearance,monitor]{
        QVariantList values{appearance->colorButtonVisible()};
        for(auto option:{ResourceMonitor::Cpu,ResourceMonitor::Memory,ResourceMonitor::Gpu,ResourceMonitor::MemoryPercent})
            values.append(monitor->enabled(option));
        return QVariant(values);
    });
    commit->bind(color);
    for(const auto &entry:entries){
        auto *box=new CheckBox(QString::fromUtf16(entry.label),this);box->setObjectName(entry.name);
        box->setChecked(monitor->enabled(entry.option));row->addWidget(box);
        connect(box,&QCheckBox::toggled,monitor,[monitor,option=entry.option](bool value){monitor->setEnabled(option,value);});
        commit->bind(box);
        connect(monitor,&ResourceMonitor::optionsChanged,box,[monitor,box,option=entry.option]{const QSignalBlocker block(box);box->setChecked(monitor->enabled(option));});
    }
}
