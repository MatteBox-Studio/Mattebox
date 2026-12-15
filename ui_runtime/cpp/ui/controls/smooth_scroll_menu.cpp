#include "smooth_scroll.h"
#include "app_menu.h"
#include <QApplication>
#include <QWheelEvent>

namespace {
class MenuWheelOwner final:public QObject {
    AppMenu *m_menu;
public:
    explicit MenuWheelOwner(AppMenu *menu):QObject(menu),m_menu(menu){setObjectName("sharedMenuWheel");menu->installEventFilter(this);}
    bool eventFilter(QObject *,QEvent *event)override{
        if(event->type()!=QEvent::Wheel)return false;
        auto *wheel=static_cast<QWheelEvent *>(event);const auto global=wheel->globalPosition().toPoint();
        for(auto *parent=m_menu->parentMenu();parent;parent=parent->parentMenu()){
            if(!parent->bodyRect().contains(parent->mapFromGlobal(global)))continue;
            QPointer<QWidget> target=parent->childAt(parent->mapFromGlobal(global));if(!target)target=parent;
            QPointer<AppMenu> ancestor=parent;m_menu->close();if(!target||!ancestor)return true;
            QWheelEvent projected(QPointF(target->mapFromGlobal(global)),wheel->globalPosition(),wheel->pixelDelta(),wheel->angleDelta(),wheel->buttons(),wheel->modifiers(),wheel->phase(),wheel->inverted());
            QApplication::sendEvent(target,&projected);wheel->setAccepted(projected.isAccepted());return true;
        }return false;
    }
};
}
void SmoothScroll::installMenu(AppMenu *menu){if(!menu->findChild<QObject *>("sharedMenuWheel",Qt::FindDirectChildrenOnly))new MenuWheelOwner(menu);}
