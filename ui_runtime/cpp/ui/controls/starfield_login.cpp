#include "starfield_login.h"
#include "starfield_widget.h"
#include "action_button.h"
#include "text_input.h"
#include "../theme/theme.h"
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QVBoxLayout>

QWidget *createStarfieldLogin(StarfieldWidget *stars){
    auto *panel=new QWidget(stars->parentWidget());
    panel->setObjectName("itemsStarfieldLogin");
    panel->setMaximumWidth(360);
    auto layout=new QVBoxLayout(panel);layout->setContentsMargins(20,20,20,20);layout->setSpacing(16);
    auto title=new QLabel(QStringLiteral("登录服务器"),panel);title->setAlignment(Qt::AlignCenter);title->setFont(Theme::font(Theme::brandFontPixels(),QFont::DemiBold));
    auto subtitle=new QLabel(QStringLiteral("从这里，开启新的旅程"),panel);subtitle->setAlignment(Qt::AlignCenter);
    auto account=new TextInput(panel);account->setPlaceholderText(QStringLiteral("账号（演示，无需填写）"));account->setAccessibleName(QStringLiteral("演示账号"));account->setMinimumHeight(40);
    auto password=new TextInput(panel);password->setEchoMode(QLineEdit::Password);password->setPlaceholderText(QStringLiteral("密码（不会保存或发送）"));password->setAccessibleName(QStringLiteral("演示密码"));password->setMinimumHeight(40);
    auto *login=new QAction(QStringLiteral("演示登录成功  →"),panel);
    login->setObjectName("itemsStarfieldContinue");
    auto button=new ActionButton(login,{},0,panel,ActionButton::Appearance::Primary);button->setMinimumHeight(42);button->setFlexibleWidth(true);
    auto note=new QLabel(QStringLiteral("独立界面演示 · 不连接真实认证"),panel);note->setAlignment(Qt::AlignCenter);note->setFont(Theme::font(Theme::auxiliaryFontPixels()));
    layout->addWidget(title);layout->addWidget(subtitle);layout->addSpacing(20);
    layout->addWidget(account);layout->addWidget(password);layout->addSpacing(4);layout->addWidget(button);layout->addSpacing(8);layout->addWidget(note);
    QObject::connect(login,&QAction::triggered,panel,[stars,panel,login,account,password]{
        if(stars->isWarping())return;
        login->setEnabled(false);
        account->clear();
        password->clear();
        auto *fade=new QGraphicsOpacityEffect(panel);
        fade->setOpacity(1);
        panel->setGraphicsEffect(fade);
        QObject::connect(stars,&StarfieldWidget::formFadeProgress,fade,[fade](qreal progress){fade->setOpacity(1-progress);});
        stars->triggerWarp();
    });
    QObject::connect(password,&QLineEdit::returnPressed,login,&QAction::trigger);
    stars->setInteractionPanel(panel,account,button);
    return panel;
}
