#include "developer_settings.h"
#include "surface.h"
#include "action_button.h"
#include "option_select.h"
#include "check_box.h"
#include "text_input.h"
#include "settings_commit.h"
#include "app_toast.h"
#include "wrap_layout.h"
#include "../theme/theme.h"
#include "../../runtime/performance_policy.h"
#include "../../runtime/update/update_controller.h"
#include "../../windowing/window_shadow_policy.h"
#include "../../windowing/frameless_window.h"
#include <QVBoxLayout>
#include <QGridLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QRegularExpressionValidator>

DeveloperSettings::DeveloperSettings(QWidget *parent):Surface(Surface::Kind::Settings,parent),m_layout(contentLayout()){
    setObjectName("developerSettings");
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
    m_layout->setAlignment(Qt::AlignTop);
    connect(PerformancePolicy::instance(),&PerformancePolicy::changed,this,[this]{
        if(m_pending)return;m_pending=true;
        QMetaObject::invokeMethod(this,[this]{m_pending=false;rebuild();},Qt::QueuedConnection);
    });
    rebuild();
}
void DeveloperSettings::rebuild(){
    auto *policy=PerformancePolicy::instance();
    const QString effectiveText=QString::fromUtf16(u"\u81ea\u52a8\u6a21\u5f0f\uff1a\u7535\u8111\u5185\u5b58\u4e0d\u8d85\u8fc7 4 GB \u65f6\u7528\u4f4e\u5185\u5b58\u6863\uff0c\u5176\u4ed6\u7528\u666e\u901a\u6863\u3002");
    if(m_layout->count()&&m_renderedUnlocked==policy->unlocked()){
        for(auto *choice:findChildren<QCheckBox *>()){
            const QSignalBlocker blocker(choice);
            if(choice->objectName()=="autoTrimMemoryCheckBox")choice->setChecked(policy->autoTrim());
            else if(choice->objectName()=="uiPerformanceDiagnosticsCheckBox")choice->setChecked(policy->diagnostics());
            else if(choice->objectName()=="systemNativeShadowCheckBox")choice->setChecked(policy->systemNativeShadow());
        }
        if(auto *choice=findChild<QComboBox *>("resourceProfileSelect")){
            const QSignalBlocker blocker(choice);choice->setCurrentIndex(choice->findData(policy->profile()));
        }
        if(auto *summary=findChild<QLabel *>("effectiveMemoryProfile"))summary->setText(effectiveText);
        return;
    }
    m_renderedUnlocked=policy->unlocked();
    const auto clear=[](auto &&self,QLayout *layout)->void{
        while(auto *item=layout->takeAt(0)){
            if(auto *nested=item->layout())self(self,nested);
            delete item->widget();delete item;
        }
    };
    clear(clear,m_layout);
    auto *surface=this;auto *layout=m_layout;
    const auto label=[&](const QString &text){auto *value=new QLabel(text,surface);value->setWordWrap(true);value->setFont(Theme::font(Theme::settingsFontPixels()));value->setTextFormat(Qt::PlainText);return value;};
    auto *heading=new QHBoxLayout;heading->setSpacing(Theme::dp(Theme::controlSpacing));
    auto *title=label(QString::fromUtf16(u"\u5f00\u53d1\u8005\u9009\u9879"));title->setObjectName("developerSettingsTitle");
    title->setFont(Theme::font(Theme::headingFontPixels(),QFont::DemiBold));heading->addWidget(title,1);layout->addLayout(heading);
    const auto command=[&](const QString &text,const char *name,std::function<void()> callback){
        auto *action=new QAction(text,surface);action->setObjectName(name);auto *button=new ActionButton(action,{},0,surface,ActionButton::Appearance::Outline);
        action->setParent(button);
        connect(action,&QAction::triggered,surface,std::move(callback));return button;
    };
    auto *updates=UpdateProtocol::UpdateController::instance();
    auto *fields=new QGridLayout;fields->setSpacing(Theme::dp(Theme::controlSpacing));
    fields->setColumnStretch(2,1);layout->addLayout(fields);
    auto *codeLabel=label(QString::fromUtf16(u"\u5185\u6d4b\u66f4\u65b0\u7801"));
    codeLabel->setObjectName("internalUpdateCodeLabel");fields->addWidget(codeLabel,0,0,Qt::AlignVCenter);
    auto *code=new TextInput(surface);code->setObjectName("internalUpdateCodeInput");
    code->setFont(Theme::font(Theme::settingsFontPixels()));
    code->setPlaceholderText(QString::fromUtf16(u"6 \u4f4d\u6570\u5b57"));code->setMaxLength(6);
    code->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]{0,6}"),code));
    code->setInputMethodHints(Qt::ImhDigitsOnly);code->setText(updates->internalCode());
    fields->addWidget(code,0,1,Qt::AlignLeft|Qt::AlignVCenter);
    auto *codeCommit=new SettingsCommit(code,[updates,code]{
        if(code->text()==updates->internalCode())return SettingsCommit::Result::Unchanged;
        if(!code->text().isEmpty()&&code->text().size()!=6)return SettingsCommit::Result::Invalid;
        if(!updates->setInternalCode(code->text()))return SettingsCommit::Result::Failed;
        return SettingsCommit::Result::Saved;
    });
    codeCommit->bind(code);
    connect(updates,&UpdateProtocol::UpdateController::changed,code,[updates,code]{
        if(!code->hasFocus()){const QSignalBlocker blocker(code);code->setText(updates->internalCode());}
    });
    if(!policy->unlocked()){
        auto *input=new TextInput(surface);input->setObjectName("developerPasswordInput");input->setEchoMode(QLineEdit::Password);
        input->setFont(Theme::font(Theme::settingsFontPixels()));
        input->setPlaceholderText(QString::fromUtf16(u"\u9ed8\u8ba4\u7ef4\u62a4\u53e3\u4ee4\uff1acode"));
        auto *credentials=new QHBoxLayout;credentials->setSpacing(Theme::dp(8));
        layout->addLayout(credentials);credentials->addWidget(input,1);
        const auto unlock=[this,policy,input]{
            if(!policy->unlock(input->text())){
                AppToast::show(window(),QString::fromUtf16(policy->unlockFailure()==PerformancePolicy::UnlockFailure::WrongPassword?
                    u"\u53e3\u4ee4\u4e0d\u6b63\u786e":u"\u65e0\u6cd5\u4e3a\u6b64\u7535\u8111\u4fdd\u5b58\u5f00\u53d1\u8005\u94a5\u5319"),AppToast::Level::Error);
                input->selectAll();input->setFocus();return;
            }
            input->clear();AppToast::show(window(),QString::fromUtf16(u"\u5f00\u53d1\u8005\u9009\u9879\u5df2\u5f00\u542f"),AppToast::Level::Success);
        };
        credentials->addWidget(command(QString::fromUtf16(u"\u5f00\u542f"),"unlockDeveloper",unlock));
        connect(input,&QLineEdit::returnPressed,this,unlock);
    }else{
        heading->addWidget(command(QString::fromUtf16(u"\u4e0a\u9501"),"lockDeveloper",[this,policy]{
            const bool ok=policy->lock();AppToast::show(window(),QString::fromUtf16(ok?u"\u5f00\u53d1\u8005\u9009\u9879\u5df2\u5173\u95ed":u"\u5173\u95ed\u5f00\u53d1\u8005\u9009\u9879\u5931\u8d25"),ok?AppToast::Level::Success:AppToast::Level::Error);
        }),0,Qt::AlignRight);
        auto *select=new OptionSelect(surface);select->setObjectName("resourceProfileSelect");
        select->addItem(QString::fromUtf16(u"\u81ea\u52a8"),"auto");
        select->addItem(QString::fromUtf16(u"\u666e\u901a\uff0850 MB\uff09"),"normal");
        select->addItem(QString::fromUtf16(u"\u4f4e\u5185\u5b58\uff0830 MB\uff09"),"low-memory");
        const QString trimTip=QString::fromUtf16(u"\u5f00\u542f\u81ea\u52a8\u6e05\u7406\u540e\uff0c\u5185\u5b58\u7528\u5230%1\u65f6\uff0c\u8f6f\u4ef6\u4f1a\u5728\u7a7a\u95f2\u65f6\u6e05\u7406\u4e0d\u7528\u7684\u5185\u5b58\u3002");
        select->setItemData(0,effectiveText+trimTip.arg(QString::fromUtf16(u"\u6240\u9009\u6863\u4f4d\u7684 30 MB \u6216 50 MB ")),Qt::ToolTipRole);
        select->setItemData(1,trimTip.arg(" 50 MB "),Qt::ToolTipRole);
        select->setItemData(2,trimTip.arg(" 30 MB "),Qt::ToolTipRole);
        const auto syncWidths=[code,select]{
            code->setFont(select->font());
            const int width=select->sizeHint().width();
            code->setFixedWidth(width);select->setFixedWidth(width);
        };
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,code,[syncWidths](int){syncWidths();});
        syncWidths();
        auto *memoryLabel=label(QString::fromUtf16(u"\u5185\u5b58\u6863\u4f4d"));
        memoryLabel->setObjectName("memoryProfileLabel");fields->addWidget(memoryLabel,1,0,Qt::AlignVCenter);
        select->setCurrentIndex(select->findData(policy->profile()));fields->addWidget(select,1,1,Qt::AlignLeft|Qt::AlignVCenter);
        connect(select,&QComboBox::activated,this,[policy,select](int index){policy->setProfile(select->itemData(index).toString());});
        auto *summary=label(effectiveText);summary->setObjectName("effectiveMemoryProfile");
        fields->addWidget(summary,1,2,Qt::AlignVCenter);
        auto *automatic=new CheckBox(QString::fromUtf16(u"\u81ea\u52a8\u6e05\u7406\u6682\u65f6\u4e0d\u7528\u7684\u5185\u5b58\uff0830/50 MB\uff09"),surface);
        auto *options=new QVBoxLayout;options->setSpacing(0);layout->addLayout(options);
        automatic->setObjectName("autoTrimMemoryCheckBox");automatic->setChecked(policy->autoTrim());options->addWidget(automatic);
        connect(automatic,&QCheckBox::toggled,policy,&PerformancePolicy::setAutoTrim);
        auto *diagnostics=new CheckBox(QString::fromUtf16(u"\u8bb0\u5f55\u754c\u9762\u6027\u80fd\u8bca\u65ad"),surface);
        diagnostics->setObjectName("uiPerformanceDiagnosticsCheckBox");diagnostics->setChecked(policy->diagnostics());options->addWidget(diagnostics);
        connect(diagnostics,&QCheckBox::toggled,policy,&PerformancePolicy::setDiagnostics);
#ifdef Q_OS_WIN
        CheckBox *systemShadow=nullptr;
        const auto *frame=qobject_cast<FramelessWindow *>(window());
        const bool automaticSystem=useSystemWindowShadow(windowShadowCapabilities());
        if(!automaticSystem||(frame&&frame->externalWindowShadow())){
            systemShadow=new CheckBox(QString::fromUtf16(u"\u7cfb\u7edf\u539f\u751f\u9634\u5f71"),surface);
            systemShadow->setObjectName("systemNativeShadowCheckBox");systemShadow->setChecked(policy->systemNativeShadow());options->addWidget(systemShadow);
            systemShadow->setToolTip(QString::fromUtf16(u"\u91cd\u542f\u540e\u751f\u6548"));
            connect(systemShadow,&QCheckBox::toggled,this,[this,policy](bool checked){
                if(policy->setSystemNativeShadow(checked))AppToast::show(window(),QString::fromUtf16(u"\u91cd\u542f\u540e\u751f\u6548"),AppToast::Level::Success);
            });
        }
#endif
        auto *commit=SettingsCommit::observe(select,[policy]{return QVariant(QVariantList{policy->profile(),policy->autoTrim(),policy->diagnostics(),policy->systemNativeShadow()});});
        commit->bind(select);commit->bind(automatic);commit->bind(diagnostics);
#ifdef Q_OS_WIN
        if(systemShadow)commit->bind(systemShadow);
#endif
    }
}
