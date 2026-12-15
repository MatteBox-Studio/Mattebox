#pragma once
#include <QObject>
#include <QMenu>
#include <QEvent>
#include <functional>

class MenuShowProbe final:public QObject {
public:
    QWidget *owner=nullptr;
    QString menuName;
    std::function<void(QMenu *)> shown;
    bool eventFilter(QObject *object,QEvent *event)override{
        if(event->type()==QEvent::Show)
            if(auto *menu=qobject_cast<QMenu *>(object);menu&&menu->parentWidget()==owner&&
               (menuName.isEmpty()?(menu->objectName()=="appMenu"||menu->objectName()=="fileContextMenu"):menu->objectName()==menuName)&&shown)shown(menu);
        return false;
    }
};
