#include "proxy_settings.h"
#include "action_button.h"
#include "check_box.h"
#include "option_select.h"
#include "text_input.h"
#include "number_input.h"
#include "settings_commit.h"
#include "wrap_layout.h"
#include "../../runtime/proxy_settings.h"
#include "../../runtime/runtime_paths.h"
#include <QLabel>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <memory>

namespace {
constexpr int proxyRowSpacing=6;
struct Row {
    QWidget *widget;
    QWidget *slot;
    CheckBox *enabled;
    OptionSelect *protocol;
    TextInput *address;
    NumberInput *port;
};
}
ProxySettingsCard::ProxySettingsCard(QWidget *parent):Surface(Surface::Kind::Settings,parent) {
    setObjectName("proxySettingsSurface");setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
    contentLayout()->setAlignment(Qt::AlignTop);
    auto settings=RuntimePaths::settings();const auto current=ProxySettings::readSettings(settings);
    auto *heading=new QHBoxLayout;heading->setSpacing(Theme::dp(Theme::controlSpacing));
    auto *title=new QLabel(QString::fromUtf16(u"\u4ee3\u7406\u8bbe\u7f6e"),this);
    title->setObjectName("proxySettingsTitle");title->setFont(Theme::font(Theme::headingFontPixels(),QFont::DemiBold));heading->addWidget(title,0,Qt::AlignTop);
    auto *enabled=new CheckBox({},this);enabled->setObjectName("proxyEnabled");
    enabled->setIndicatorSize(18);
    enabled->setAccessibleName(QString::fromUtf16(u"\u542f\u7528\u4ee3\u7406"));enabled->setChecked(current.enabled);
    enabled->setToolTip(QString::fromUtf16(u"\u5f00\u542f\u540e\uff0c\u6309\u987a\u5e8f\u4f7f\u7528\u5df2\u52fe\u9009\u7684\u4ee3\u7406\uff1b\u8fde\u63a5\u5931\u8d25\u65f6\u81ea\u52a8\u5c1d\u8bd5\u4e0b\u4e00\u6761\u3002\u6ca1\u6709\u53ef\u7528\u4ee3\u7406\u65f6\u4e0d\u4f1a\u81ea\u52a8\u76f4\u8fde\u3002\u5173\u95ed\u540e\u8f6f\u4ef6\u76f4\u63a5\u8054\u7f51\u3002"));
    heading->addWidget(enabled,0,Qt::AlignTop);heading->addStretch();contentLayout()->addLayout(heading);
    const auto headingMetrics=[title,enabled]{title->setFont(Theme::font(Theme::headingFontPixels(),QFont::DemiBold));enabled->setFixedHeight(title->sizeHint().height()+Theme::dp(2));};
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,title,[headingMetrics](int){headingMetrics();});headingMetrics();
    auto *rowsContainer=new QWidget(this);rowsContainer->setObjectName("proxyRoutesContainer");
    auto *rowsLayout=new QVBoxLayout(rowsContainer);rowsLayout->setContentsMargins(0,Theme::dp(4),0,0);rowsLayout->setSpacing(0);contentLayout()->addWidget(rowsContainer);
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,rowsContainer,[rowsLayout]{rowsLayout->setContentsMargins(0,Theme::dp(4),0,0);});
    rowsContainer->setEnabled(current.enabled);
    connect(enabled,&QCheckBox::toggled,rowsContainer,&QWidget::setEnabled);
    auto rows=std::make_shared<QList<Row>>();
    auto *commit=new SettingsCommit(this,[rows,enabled]{
        ProxySettings::Settings value;value.enabled=enabled->isChecked();value.entries.clear();
        for(const auto &row:*rows){
            if(!row.port->hasAcceptableInput())return SettingsCommit::Result::Invalid;
            value.entries.append({{row.protocol->currentData().toString(),row.address->text().trimmed(),quint16(row.port->value())},row.enabled->isChecked()});
        }
        auto store=RuntimePaths::settings();
        switch(ProxySettings::saveSettings(store,value)){
        case ProxySettings::SaveResult::Unchanged:return SettingsCommit::Result::Unchanged;
        case ProxySettings::SaveResult::Saved:return SettingsCommit::Result::Saved;
        case ProxySettings::SaveResult::Invalid:return SettingsCommit::Result::Invalid;
        case ProxySettings::SaveResult::Failed:return SettingsCommit::Result::Failed;
        }
        return SettingsCommit::Result::Failed;
    });
    connect(enabled,&QCheckBox::clicked,commit,[commit,enabled,rowsContainer](bool checked){
        const auto result=commit->commit(true,QString::fromUtf16(checked?u"\u5df2\u542f\u7528\u4ee3\u7406":u"\u5df2\u5173\u95ed\u4ee3\u7406"));
        if(result==SettingsCommit::Result::Invalid||result==SettingsCommit::Result::Failed){
            auto settings=RuntimePaths::settings();const QSignalBlocker blocker(enabled);
             enabled->setChecked(ProxySettings::readSettings(settings).enabled);
             rowsContainer->setEnabled(enabled->isChecked());
        }
    });
    auto addRow=std::make_shared<std::function<void(const ProxySettings::Entry &)>>();
    const std::weak_ptr<std::function<void(const ProxySettings::Entry &)>> weakAdd=addRow;
    *addRow=[this,rows,rowsLayout,commit,weakAdd](const ProxySettings::Entry &entry){
        if(rowsLayout->count()>=32)return;
        const bool first=rows->isEmpty();
        auto *slot=new QWidget(rowsLayout->parentWidget());slot->setObjectName("proxyRouteSlot");
        auto *slotLayout=new QVBoxLayout(slot);slotLayout->setContentsMargins(0,first?0:Theme::dp(proxyRowSpacing),0,0);slotLayout->setSpacing(0);
        slotLayout->setSizeConstraint(QLayout::SetNoConstraint);slotLayout->setAlignment(Qt::AlignTop);
        auto *widget=new QWidget(slot);auto *layout=new WrapLayout(widget,WrapLayout::Purpose::Commands);layout->setDesignItemSpacing(proxyRowSpacing);slotLayout->addWidget(widget);
        auto *check=new CheckBox({},widget);check->setShape(CheckBox::Shape::Circle);check->setObjectName("proxyRouteEnabled");
        check->setAccessibleName(QString::fromUtf16(u"\u542f\u7528\u6b64\u4ee3\u7406\u7ebf\u8def"));check->setChecked(entry.enabled);
        auto *protocol=new OptionSelect(widget);protocol->setObjectName("proxyProtocolSelect");
        protocol->addItem("SOCKS5","socks5");protocol->addItem("HTTP","http");protocol->setCurrentIndex(protocol->findData(entry.configuration.protocol));
        auto *address=new TextInput(widget);address->setObjectName("proxyAddressInput");address->setText(entry.configuration.address);
        address->setPlaceholderText("127.0.0.1");address->setAccessibleName("IP");
        auto *port=new NumberInput(widget);port->setObjectName("proxyPortInput");port->setRange(1,65535);port->setValue(entry.configuration.port);
        port->setAccessibleName(QString::fromUtf16(u"\u7aef\u53e3"));
        auto *action=new QAction(widget);
        action->setToolTip(first?QString::fromUtf16(u"\u6dfb\u52a0\u4ee3\u7406"):QString::fromUtf16(u"\u5220\u9664\u4ee3\u7406"));
        auto *button=new ActionButton(action,first?"plus":"close-action",0,widget,ActionButton::Appearance::Plain);
        button->setGlyphScale(82);
        action->setParent(button);button->setObjectName(first?"addProxyRoute":"removeProxyRoute");
        if(!first)button->setConfirmationText(QString::fromUtf16(u"\u786e\u8ba4\u5220\u9664"));
        QWidget *command=button;
        if(!first){
            command=new QWidget(widget);command->setObjectName("proxyRemoveCommandSlot");
            auto *commandLayout=new QHBoxLayout(command);commandLayout->setContentsMargins(0,0,0,0);commandLayout->setSpacing(0);
            commandLayout->addWidget(button,0,Qt::AlignLeft|Qt::AlignVCenter);
        }
        layout->addWidget(check);layout->addWidget(protocol);layout->addWidget(address);layout->addWidget(port);layout->addWidget(command);
        rows->append({widget,slot,check,protocol,address,port});rowsLayout->addWidget(slot);
        const auto scale=[protocol,address,port,layout,slotLayout,first,button,command]{
            address->setFont(Theme::font(Theme::settingsFontPixels()));port->setFont(address->font());
            protocol->setFixedWidth(protocol->sizeHint().width());address->setFixedWidth(Theme::dp(200.0*2/3));port->setFixedWidth(Theme::dp(82));layout->invalidate();
            slotLayout->setContentsMargins(0,first?0:Theme::dp(proxyRowSpacing),0,0);
            if(!first)command->setFixedSize(button->maximumPresentationSize());
        };
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,widget,[scale](int){scale();});scale();
        commit->bind(address);commit->bind(port->findChild<QLineEdit *>());
        connect(port,&QSpinBox::valueChanged,commit,[commit](int){commit->schedule();});
        connect(protocol,&QComboBox::activated,commit,[commit](int){commit->commit();});
        connect(check,&QCheckBox::clicked,commit,[commit]{commit->commit();});
        if(first){
            connect(action,&QAction::triggered,this,[add=weakAdd.lock(),commit]{if(add){(*add)({});commit->commit();}});
        }else{
            connect(action,&QAction::triggered,this,[rows,slot,widget,commit]{
                for(qsizetype i=0;i<rows->size();++i)if(rows->at(i).widget==widget){rows->removeAt(i);break;}
                const int height=slot->height();widget->hide();widget->deleteLater();
                if(height>0&&slot->isVisible()){
                    slot->setFixedHeight(height);
                    auto *motion=new QVariantAnimation(slot);motion->setObjectName("proxyRouteRemovalMotion");
                    motion->setDuration(180);motion->setEasingCurve(QEasingCurve::InOutCubic);
                    motion->setStartValue(height);motion->setEndValue(0);
                    connect(motion,&QVariantAnimation::valueChanged,slot,[slot](const QVariant &value){slot->setFixedHeight(value.toInt());});
                    connect(motion,&QVariantAnimation::finished,slot,[slot]{slot->hide();slot->deleteLater();});motion->start();
                }else slot->deleteLater();
                commit->commit();
            });
        }
    };
    if(current.entries.isEmpty())(*addRow)({});else for(const auto &entry:current.entries)(*addRow)(entry);
}
