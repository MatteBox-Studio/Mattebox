#pragma once
#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QPointer>
#include <QHash>
#include <QScrollBar>
#include "ui/controls/app_menu.h"

// Checks real painted sibling input slots, including intermediate animation
// frames. Different containers/windows may intentionally overlay each other.
class InteractiveGeometryProbe final:public QObject {
    QPointer<QWidget> m_root;
    static bool scrollClips(const QAbstractButton *button,const QWidget *parent){
        if(dynamic_cast<AppMenu *>(button->window()))return false;
        const auto *area=qobject_cast<const QAbstractScrollArea *>(parent->parentWidget());
        if(!area||area->viewport()!=parent)return false;
        const QRect bounds=button->geometry(),clip=parent->rect();const auto *bar=area->verticalScrollBar();
        return bounds.intersects(clip)&&bounds.left()>=clip.left()&&bounds.right()<=clip.right()&&
            (bounds.top()>=clip.top()||bar->value()>bar->minimum())&&
            (bounds.bottom()<=clip.bottom()||bar->value()<bar->maximum());
    }
public:
    QString failure;
    explicit InteractiveGeometryProbe(QWidget *root):m_root(root){qApp->installEventFilter(this);}
    void sample(){
        if(!m_root||!failure.isEmpty())return;
        QHash<QWidget *,QList<QAbstractButton *>> groups;
        for(auto *button:m_root->findChildren<QAbstractButton *>())if(button->isVisible())groups[button->parentWidget()].append(button);
        for(auto it=groups.cbegin();it!=groups.cend();++it){
            const auto &buttons=it.value();
            for(int i=0;i<buttons.size();++i){
                auto *one=buttons[i];
                const auto clip=it.key()->rect();
                if(!clip.contains(one->geometry())&&!scrollClips(one,it.key())){failure="Interactive command exceeds its parent: "+one->objectName();return;}
                if(auto *menu=dynamic_cast<AppMenu *>(one->window())){
                    const auto position=one->mapTo(menu,QPoint());
                    if(position.x()<menu->bodyRect().left()||position.x()+one->width()>menu->bodyRect().right()+1){failure="Interactive command exceeds menu body: "+one->objectName();return;}
                }
                for(int j=i+1;j<buttons.size();++j)if(one->geometry().intersected(clip).intersects(buttons[j]->geometry().intersected(clip))){
                    failure="Interactive commands overlap: "+one->objectName()+" / "+buttons[j]->objectName();return;
                }
            }
        }
    }
protected:
    bool eventFilter(QObject *object,QEvent *event)override{
        auto *widget=qobject_cast<QWidget *>(object);
        if(m_root&&widget&&event->type()==QEvent::Paint&&(widget==m_root||m_root->isAncestorOf(widget)))sample();
        return false;
    }
};
