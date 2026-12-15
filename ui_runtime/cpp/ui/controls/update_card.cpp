#include "update_card.h"
#include "version_history_menu.h"
#include "app_dialog.h"
#include <QPointer>
#include "action_button.h"
#include "task_progress.h"
#include "app_toast.h"
#include "app_menu.h"
#include "release_notes_view.h"
#include "text_input.h"
#include "selectable_label.h"
#include "elided_label.h"
#include "../windows/child_window_host.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include "runtime/update/update_controller.h"
#include "runtime/update/update_presentation.h"
#include <QGridLayout>
#include <QApplication>
#include <QLabel>
#include <QVBoxLayout>

namespace {
QString text(const char16_t *value) { return QString::fromUtf16(value); }
class VersionLabel final : public SelectableLabel {
public:
    using SelectableLabel::SelectableLabel;
    QSize minimumSizeHint() const override { return {0, QLabel::minimumSizeHint().height()}; }
};
class UpdateDialogs final : public QObject {
public:
    static UpdateDialogs *forController(UpdateProtocol::UpdateController *controller) {
        for(auto *child:controller->children())if(auto *owner=dynamic_cast<UpdateDialogs *>(child))return owner;
        return new UpdateDialogs(controller);
    }
    void observe(QWidget *host) { if(!m_host)m_host=host; }
    void activate(QWidget *host) { m_host=host; }
private:
    explicit UpdateDialogs(UpdateProtocol::UpdateController *owner):QObject(owner) {
        const QPointer<UpdateProtocol::UpdateController> controller=owner;
        connect(owner,&UpdateProtocol::UpdateController::historySaved,this,[this]{
            auto *host=m_host?m_host->window():QApplication::activeWindow();
            if(host)AppToast::show(host,text(u"\u4fdd\u5b58\u6210\u529f"),AppToast::Level::Success);
        });
        connect(owner,&UpdateProtocol::UpdateController::historyError,this,[this](const QString &message){
            auto *host=m_host?m_host->window():QApplication::activeWindow();
            if(host)AppToast::show(host,message,AppToast::Level::Warning);
        });
        connect(owner,&UpdateProtocol::UpdateController::maintenanceNoticeRequested,this,[this] {
            auto *host=m_host?m_host->window():QApplication::activeWindow();if(!host)return;
            AppDialog::message(host,UpdateProtocol::maintenanceMessage(),UpdateProtocol::maintenanceMessage(true));
        });
        connect(owner,&UpdateProtocol::UpdateController::downloadCompleted,this,[this,controller] {
            auto *host=m_host?m_host->window():QApplication::activeWindow();if(!host||!controller)return;
            if(controller->snapshot().fullPasswordChanged){showPassword(controller);return;}
            AppDialog::choice(host,text(u"\u66f4\u65b0\u5df2\u4e0b\u8f7d"),
                controller->productName()+" v"+controller->snapshot().release.latestVersion
                    +text(u" \u5df2\u4e0b\u8f7d\u5b8c\u6210\uff0c\u662f\u5426\u5173\u95ed\u8f6f\u4ef6\u8fdb\u884c\u66f4\u65b0\uff1f"),
                text(u"\u5173\u95ed\u8f6f\u4ef6\u5e76\u66f4\u65b0"),
                [controller]{if(controller)controller->requestRestartToApply();},
                text(u"\u7b49\u4e00\u4f1a"),[]{});
        });
        connect(owner,&UpdateProtocol::UpdateController::fullPackagePasswordRequested,this,[this,controller]{
            if(controller)showPassword(controller);
        });
        connect(owner,&UpdateProtocol::UpdateController::changed,this,[this,controller]{
            if(!m_password||!controller)return;
            const auto value=controller->snapshot();
            m_password->setPending(value.busy);
            if(!value.busy&&!value.error.isEmpty())m_password->setMessage(UpdateProtocol::updateErrorMessage(value.error));
            if(!value.busy&&(!value.passwordRequired||value.state==UpdateProtocol::UpdateSnapshot::State::Preparing||value.replacement||value.maintenancePaused))m_password->close();
        });
        connect(owner,&UpdateProtocol::UpdateController::downloadedCandidateUpdateAvailable,this,[this,controller] {
            auto *host=m_host?m_host->window():QApplication::activeWindow();
            if(!host||!controller||!controller->snapshot().replacement)return;
            AppDialog::choice(host,text(u"\u68c0\u6d4b\u5230\u66f4\u65b0\u5305\u53d8\u5316"),
                text(u"\u7ebf\u4e0a\u66f4\u65b0\u5305\u5df2\u53d1\u751f\u53d8\u5316\uff0c\u672c\u5730\u5df2\u4e0b\u8f7d\u7684\u5305\u5df2\u4fdd\u7559\u3002"),
                text(u"\u4f18\u5148\u4e0b\u8f7d\u6700\u65b0\u7684"),
                [controller]{if(controller)controller->downloadLatestInsteadOfApplying();},
                text(u"\u7ee7\u7eed\u5b89\u88c5\u672c\u5730\u7684"),
                [controller]{if(controller)controller->continueApplyingDownloadedUpdate();});
        });
    }
    void showPassword(QPointer<UpdateProtocol::UpdateController> controller){
        if(m_password||!controller)return;
        auto *host=m_host?m_host->window():QApplication::activeWindow();if(!host)return;
        const auto message=controller->snapshot().error.isEmpty()
            ?text(u"\u5b8c\u6574\u5305\u5bc6\u7801\u5df2\u66f4\u6362\uff0c\u8bf7\u8f93\u5165\u65b0\u5bc6\u7801\u540e\u66f4\u65b0\u3002\u53d6\u6d88\u4e0d\u4f1a\u5173\u95ed\u8f6f\u4ef6\u6216\u5220\u9664\u4e0b\u8f7d\u5305\u3002")
            :UpdateProtocol::updateErrorMessage(controller->snapshot().error);
        m_password=AppDialog::password(host,text(u"\u5b8c\u6574\u5305\u89e3\u538b\u5bc6\u7801"),message,[this,controller](QString value){
            if(controller&&controller->submitFullPackagePassword(value))return;
            if(m_password){m_password->setPending(false);m_password->setMessage(text(u"\u8bf7\u8f93\u5165\u6709\u6548\u7684\u5bc6\u7801\uff08\u6700\u591a 1024 \u5b57\u8282\uff09"));}
        },[controller]{if(controller&&controller->snapshot().portableOffline)controller->cancel();});
        connect(m_password,&QObject::destroyed,this,[controller]{
            if(controller&&controller->snapshot().busy&&controller->snapshot().state==UpdateProtocol::UpdateSnapshot::State::Refreshing)controller->cancel();
        });
    }
    QPointer<QWidget> m_host;
    QPointer<AppDialog> m_password;
};
}
UpdateCard::UpdateCard(QWidget *parent, UpdateProtocol::UpdateController *controller)
    : Surface(Kind::Settings, parent), m_controller(controller ? controller : UpdateProtocol::UpdateController::instance()) {
    setObjectName("applicationUpdateCard");
    UpdateDialogs::forController(m_controller)->observe(this);
    auto *layout = contentLayout();
    auto *row = new QGridLayout; row->setContentsMargins(0, 0, 0, 0);
    row->setColumnStretch(3, 1);
    m_version = new VersionLabel(this); m_version->setObjectName("updateVersion");
    m_version->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    m_status = new QLabel(this); m_status->setObjectName("updateStatus"); m_status->setWordWrap(true);
    m_status->setMinimumWidth(0); m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_detail = new ElidedLabel(this); m_detail->setObjectName("updateDetail");
    m_progress = new TaskProgress(this); m_progress->setObjectName("updateProgress");
    m_rollback = new QAction(this); m_rollback->setObjectName("applicationVersionHistory");
    m_rollback->setToolTip(text(u"\u67e5\u770b\u548c\u5207\u6362\u672c\u5730\u4fdd\u7559\u7684\u7248\u672c"));
    auto *historyButton = new ActionButton(m_rollback, "restore", 0, this,
        ActionButton::Appearance::Outline, ActionButton::Density::Caption);
    m_action = new QAction(this); m_action->setObjectName("applicationUpdateAction");
    m_actionButton = new ActionButton(m_action, {}, 0, this,
        ActionButton::Appearance::Primary, ActionButton::Density::Caption);
    m_preview = new QAction(text(u"\u9884\u89c8\u65b0\u529f\u80fd"), this);
    m_preview->setObjectName("previewApplicationUpdate");
    m_previewButton = new ActionButton(m_preview, {}, 0, this,
        ActionButton::Appearance::Plain, ActionButton::Density::Caption);
    row->addWidget(m_version, 0, 0); row->addWidget(historyButton, 0, 1);
    row->addWidget(m_actionButton, 0, 2); row->addWidget(m_status, 0, 3);
    row->addWidget(m_previewButton, 0, 4, Qt::AlignRight);
    layout->addLayout(row); layout->addWidget(m_detail); layout->addWidget(m_progress);
    connect(m_action, &QAction::triggered, this, [this] {
        if(m_controller->snapshot().state!=UpdateProtocol::UpdateSnapshot::State::Disabled)
            UpdateDialogs::forController(m_controller)->activate(window());
        using Command = UpdateProtocol::UpdatePresentation::Command;
        const auto presentation = UpdateProtocol::presentUpdate(m_controller->snapshot());
        switch (presentation.command) {
        case Command::Check: m_controller->check(); break;
        case Command::Download: m_controller->download(); break;
        case Command::Stop: m_controller->cancel(); break;
        case Command::Restart: m_controller->requestRestartToApply(); break;
        case Command::None: break;
        }
    });
    connect(m_rollback, &QAction::triggered, this, [this, historyButton] {
        UpdateDialogs::forController(m_controller)->activate(this);
        showVersionHistoryMenu(this,historyButton,m_controller);
    });
    connect(m_preview, &QAction::triggered, this, [this] {
        if (!UpdateProtocol::presentUpdate(m_controller->snapshot()).previewVisible) return;
        const auto notes = m_controller->snapshot().release.notes;
        const QPointer<UpdateProtocol::UpdateController> controller=m_controller;
        ChildWindowHost::forOwner(window())->open("update-preview", text(u"\u9884\u89c8\u65b0\u529f\u80fd"), [notes,controller] {
            auto *view = new ReleaseNotesView(nullptr,ReleaseNotesView::Scope::LatestVersion);view->setMarkdownText(notes);
            connect(controller,&UpdateProtocol::UpdateController::changed,view,[view,controller,notes=QString(notes)]()mutable{
                if(!controller)return;
                const auto current=controller->snapshot().release.notes;
                if(current!=notes){notes=current;view->setMarkdownText(notes);}
            });
            return view;
        });
    });
    connect(m_controller, &UpdateProtocol::UpdateController::changed, this, &UpdateCard::refresh);
    connect(m_controller, &UpdateProtocol::UpdateController::operationRejected, this, [this](const QString &message) {
        if (ActionButton::currentTrigger() == m_actionButton)
            AppToast::show(window(), message, AppToast::Level::Warning);
    });
    connect(Theme::notifier(), &Theme::Notifier::scaleChanged, this, [this] { refresh(); });
    connect(ThemeAppearance::instance(), &ThemeAppearance::changed, this, &UpdateCard::refresh);
    refresh();
    m_controller->refreshHistory();
}
void UpdateCard::refresh() {
    const auto value = m_controller->snapshot(); const auto presentation = UpdateProtocol::presentUpdate(value);
    auto version = m_controller->currentVersion();
    if (version.endsWith("-release")) version.chop(8);
    if (!version.startsWith('v', Qt::CaseInsensitive)) version.prepend('v');
    m_version->setText(text(u"\u7248\u672c: ") + m_controller->productName() + ' ' + version);
    m_version->setAccessibleName(m_version->text());m_version->setFont(Theme::font(Theme::settingsFontPixels()));
    m_version->setMaximumWidth(m_version->fontMetrics().horizontalAdvance(m_version->text()) + Theme::dp(2));
    m_status->setFont(Theme::font(Theme::settingsFontPixels())); m_detail->setFont(Theme::font(Theme::bodyFontPixels()));
    m_action->setText(presentation.buttonText); m_action->setEnabled(presentation.buttonEnabled);
    m_actionButton->setVisible(presentation.buttonVisible);
    m_actionButton->setAppearance(presentation.attention ? ActionButton::Appearance::Danger : ActionButton::Appearance::Primary);
    m_actionButton->setActivityRunning(presentation.actionActivity);
    m_previewButton->setVisible(presentation.previewVisible);
    m_status->setText(presentation.statusText); m_status->setVisible(!presentation.statusText.isEmpty());
    auto statusPalette = Theme::palette(this);
    statusPalette.setColor(QPalette::WindowText, presentation.attention || presentation.error ?
        Theme::updateAttentionTextColor() : Theme::updateStatusTextColor());
    m_status->setPalette(statusPalette);
    auto detailPalette = Theme::palette(this); detailPalette.setColor(QPalette::WindowText, Theme::disabledTextColor());
    m_detail->setPalette(detailPalette);
    m_detail->setText(presentation.detailText); m_detail->setVisible(presentation.progressVisible);
    m_progress->setProgress(value.received, value.release.asset.size); m_progress->setVisible(presentation.progressVisible);
    setPalette(Theme::palette(this));
    layout()->setSpacing(Theme::dp(Theme::taskProgressSpacing));
    if (auto *grid = qobject_cast<QGridLayout *>(layout()->itemAt(0)->layout())) grid->setSpacing(Theme::dp(6));
}
