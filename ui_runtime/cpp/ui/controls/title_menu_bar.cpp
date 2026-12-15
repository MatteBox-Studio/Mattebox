#include "title_menu_bar.h"
#include "action_button.h"
#include "app_menu.h"
#include "../theme/theme.h"
#include <QApplication>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QScopedValueRollback>

TitleMenuBar::TitleMenuBar(QWidget *parent):QWidget(parent){
    setObjectName("titleMenuBar");
    auto *row=new QHBoxLayout(this);row->setContentsMargins(0,0,0,0);
  row->setAlignment(Qt::AlignLeading|Qt::AlignVCenter);
    const auto spacing=[row](int){row->setSpacing(Theme::dp(Theme::captionButtonSpacing));};
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,spacing);spacing(0);
    qApp->installEventFilter(this);
}
ActionButton *TitleMenuBar::addMenu(const QString &id,const QString &label,const QList<QAction *> &actions){
    auto *command=new QAction(label,this);command->setObjectName(id+"TitleMenu");
    auto *button=new ActionButton(command,{},52,this,ActionButton::Appearance::Plain,ActionButton::Density::TitleBar);
    button->setProperty("labelPixels",Theme::titleMenuFontPixels());
    layout()->addWidget(button);m_actions.insert(button,actions);
    connect(command,&QAction::triggered,this,[this,button]{
        if(m_menu&&m_active==button)closeMenu();else openMenu(button);
    });
    emit commandAdded(button);return button;
}
void TitleMenuBar::closeMenu(){if(m_menu)m_menu->close();}
void TitleMenuBar::openMenu(ActionButton *button){
    if(m_switching||!m_actions.contains(button))return;
    QScopedValueRollback<bool> guard(m_switching,true);
    closeMenu();
    auto *menu=new AppMenu(this);menu->setObjectName(button->objectName()+"Popup");
    for(auto *action:m_actions.value(button))menu->addAction(action);
    menu->setToggleAnchor(button);m_menu=menu;m_active=button;
    connect(menu,&QMenu::aboutToHide,this,[this,menu]{
        if(m_menu==menu){m_menu.clear();m_active.clear();emit popupActiveChanged(false);}
        menu->deleteLater();
    });
    emit popupActiveChanged(true);menu->popup(button->mapToGlobal(QPoint(0,button->height()+Theme::dp(2))));
}
bool TitleMenuBar::eventFilter(QObject *object,QEvent *event){
    auto *button=qobject_cast<QAbstractButton *>(object);
    ActionButton *target=nullptr;
    for(auto it=m_actions.cbegin();it!=m_actions.cend();++it)if(it.key()==button){target=it.key();break;}
    if(m_menu&&(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick)){
        auto *mouse=static_cast<QMouseEvent *>(event);
        if(mouse->button()==Qt::LeftButton){
            for(auto it=m_actions.cbegin();it!=m_actions.cend();++it){
                auto *candidate=it.key();
                if(candidate->rect().contains(candidate->mapFromGlobal(mouse->globalPosition().toPoint()))){
                    m_pressed=candidate;m_pressPosition=mouse->globalPosition();m_popupPress=true;
                    return true;
                }
            }
        }
    }
    if(m_popupPress&&event->type()==QEvent::MouseButtonRelease){
        auto *mouse=static_cast<QMouseEvent *>(event);
        if(mouse->button()==Qt::LeftButton){
            const QPointer<ActionButton> pressed=m_pressed;
            m_pressed.clear();m_popupPress=false;
            if(pressed&&pressed->rect().contains(pressed->mapFromGlobal(mouse->globalPosition().toPoint()))){
                if(m_active==pressed)closeMenu();else openMenu(pressed);
            }
            return true;
        }
    }
    if(event->type()==QEvent::MouseMove){
        auto *mouse=static_cast<QMouseEvent *>(event);
        if(m_pressed&&(mouse->buttons()&Qt::LeftButton)&&
           Theme::titleDragThresholdExceeded(m_pressPosition,mouse->globalPosition())){
            m_pressed->cancelActivation();m_pressed.clear();m_popupPress=false;
            closeMenu();emit windowMoveRequested(m_pressPosition.toPoint());return true;
        }
        if(m_menu&&!m_switching&&mouse->buttons()==Qt::NoButton){
            for(auto it=m_actions.cbegin();it!=m_actions.cend();++it)
                if(it.key()!=m_active&&it.key()->rect().contains(it.key()->mapFromGlobal(mouse->globalPosition().toPoint()))){
                    openMenu(it.key());break;
                }
        }
    }else if(target&&event->type()==QEvent::MouseButtonPress){
        auto *mouse=static_cast<QMouseEvent *>(event);
        if(mouse->button()==Qt::LeftButton){m_pressed=target;m_pressPosition=mouse->globalPosition();}
    }else if(event->type()==QEvent::MouseButtonRelease||event->type()==QEvent::UngrabMouse){
        m_pressed.clear();m_popupPress=false;
    }
    return QWidget::eventFilter(object,event);
}
