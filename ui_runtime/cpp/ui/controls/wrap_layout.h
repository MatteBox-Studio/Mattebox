#pragma once
#include <QLayout>
#include <QWidget>
#include "../theme/theme.h"
#include "action_button.h"
#include <QSet>

// QWidget ownership stays with the host; this layout owns only layout items.
class WrapLayout final : public QLayout {
public:
    enum class Purpose { Commands, Gallery };
    explicit WrapLayout(QWidget *parent,Purpose purpose):QLayout(parent),m_purpose(purpose){
        setContentsMargins(0,0,0,0);setSizeConstraint(QLayout::SetMinimumSize);
    }
    ~WrapLayout() override {while(auto *item=takeAt(0))delete item;}
    void addItem(QLayoutItem *item) override {m_items.append(item);}
    void addStretchWidget(QWidget *widget){widget->setProperty("wrapExpanding",true);addWidget(widget);}
    int count() const override {return m_items.size();}
    QLayoutItem *itemAt(int index) const override {return m_items.value(index);}
    QLayoutItem *takeAt(int index) override {
        return index>=0&&index<m_items.size()?m_items.takeAt(index):nullptr;
    }
    Qt::Orientations expandingDirections() const override {return Qt::Horizontal;}
    bool hasHeightForWidth() const override {return true;}
    int heightForWidth(int width) const override {
        const auto m=contentsMargins();
        return arrange(QRect(0,0,qMax(0,width-m.left()-m.right()),0),false)+m.top()+m.bottom();
    }
    QSize sizeHint() const override {return minimumSize();}
    int maximumCommandWidth() const {
        int width=0,visible=0;
        for(auto *item:m_items)if(!item->isEmpty()){
            const auto *button=dynamic_cast<ActionButton *>(item->widget());
            width+=(button?button->maximumPresentationSize():item->sizeHint()).width();++visible;
        }
        const auto m=contentsMargins();return width+qMax(0,visible-1)*itemSpacing()+m.left()+m.right();
    }
    void setKeepLabelsVisible(bool value){if(m_keepLabels==value)return;m_keepLabels=value;invalidate();}
    void setItemSpacing(int value){if(m_spacing==value&&!m_designSpacing)return;m_spacing=value;m_designSpacing=false;invalidate();}
    void setDesignItemSpacing(int value){if(m_spacing==value&&m_designSpacing)return;m_spacing=value;m_designSpacing=true;invalidate();}
    int itemSpacing() const{return m_spacing<0?Theme::dp(m_purpose==Purpose::Gallery?Theme::gallerySpacing:Theme::controlSpacing):m_designSpacing?Theme::dp(m_spacing):m_spacing;}
    QSize minimumSize() const override {
        QSize result;
        for(auto *item:m_items)if(!item->isEmpty())result=result.expandedTo(item->minimumSize());
        if(m_keepLabels){
            int width=0,visible=0;
            for(auto *item:m_items)if(!item->isEmpty()){
                const auto *button=dynamic_cast<ActionButton *>(item->widget());
                width+=(button?button->maximumPresentationSize():item->sizeHint()).width();++visible;
            }
            result.setWidth(qMax(result.width(),width+qMax(0,visible-1)*itemSpacing()));
        }
        bool reserveReveal=false;
        if(m_purpose==Purpose::Commands)for(auto *item:m_items)if(!item->isEmpty())
            if(auto *button=dynamic_cast<ActionButton *>(item->widget());button&&button->labelRevealOnHover())reserveReveal=true;
        if(reserveReveal){
            int required=0,visible=0;
            for(auto *item:m_items)if(!item->isEmpty()){
                auto size=item->minimumSize();
                if(auto *button=dynamic_cast<ActionButton *>(item->widget())){
                    if(button->labelRevealOnHover())size=button->expandedPresentationSize();
                    else if(button->canCompactLabel())size=button->presentationSize(true);
                }
                required+=size.width();++visible;
            }
            result.setWidth(qMax(result.width(),required+qMax(0,visible-1)*itemSpacing()));
        }
        const auto m=contentsMargins();
        return result+QSize(m.left()+m.right(),m.top()+m.bottom());
    }
    void setGeometry(const QRect &rect) override {
        QLayout::setGeometry(rect);auto content=contentsRect();
        if(alignment().testFlag(Qt::AlignVCenter)||alignment().testFlag(Qt::AlignBottom)){
            const int demand=arrange(QRect(content.topLeft(),QSize(content.width(),0)),false);
            const int spare=qMax(0,content.height()-demand);
            content.translate(0,alignment().testFlag(Qt::AlignBottom)?spare:spare/2);
        }
        arrange(content,true);
    }
private:
    int arrange(const QRect &rect,bool apply) const {
        int y=rect.y();
        const int gap=itemSpacing();
        QSet<ActionButton *> compact;
        const auto adaptive=[this](QLayoutItem *item)->ActionButton *{
            if(m_purpose!=Purpose::Commands||m_keepLabels)return nullptr;
            auto *button=dynamic_cast<ActionButton *>(item->widget());return button&&button->canCompactLabel()?button:nullptr;
        };
        int required=0,visible=0;
        for(auto *item:m_items)if(!item->isEmpty()){auto *button=adaptive(item);required+=(button?button->presentationSize(false):item->sizeHint()).width();++visible;}
        required+=qMax(0,visible-1)*gap;
        for(int i=m_items.size()-1;i>=0&&required>rect.width();--i)if(!m_items[i]->isEmpty())if(auto *button=adaptive(m_items[i])){
            const int saved=button->presentationSize(false).width()-button->presentationSize(true).width();
            if(saved>0){compact.insert(button);required-=saved;}
        }
        const auto measure=[&](QLayoutItem *item){if(auto *button=adaptive(item))return button->presentationSize(compact.contains(button));return item->sizeHint();};
        const auto expands=[this](QLayoutItem *item){
            return item->widget()&&(item->widget()->property("wrapExpanding").toBool()||
                (m_keepLabels&&item->expandingDirections().testFlag(Qt::Horizontal)));
        };
        if(apply)for(auto *item:m_items)if(auto *button=adaptive(item))button->setIconOnly(compact.contains(button));
        for(int begin=0;begin<m_items.size();){
            int end=begin,x=rect.x(),rowHeight=0;
            for(;end<m_items.size();++end){
                auto *item=m_items[end];if(item->isEmpty())continue;
                const QSize size=measure(item);
                if(x>rect.x()&&x+size.width()>rect.x()+rect.width())break;
                x+=size.width()+gap;rowHeight=qMax(rowHeight,size.height());
            }
            if(apply){
                const int used=qMax(0,x-rect.x()-gap);
                int stretchCount=0;
                for(int i=begin;i<end;++i)if(!m_items[i]->isEmpty()&&expands(m_items[i]))++stretchCount;
                int extra=stretchCount?qMax(0,rect.width()-used):0;
                x=rect.x();
                if(alignment().testFlag(Qt::AlignRight))x+=qMax(0,rect.width()-used);
                else if(alignment().testFlag(Qt::AlignHCenter))x+=qMax(0,(rect.width()-used)/2);
                for(int i=begin;i<end;++i){
                    auto *item=m_items[i];if(item->isEmpty())continue;
                    QSize size=measure(item);
                    if(expands(item)&&stretchCount){const int share=extra/stretchCount;size.rwidth()+=share;extra-=share;--stretchCount;}
                    if(item->widget()&&item->widget()->property("wrapRightAligned").toBool()){
                        int trailing=0;for(int j=i+1;j<end;++j)if(!m_items[j]->isEmpty()){
                            auto *widget=m_items[j]->widget();if(!widget||!widget->property("wrapRightAligned").toBool())break;
                            trailing+=measure(m_items[j]).width()+gap;
                        }
                        x=qMax(x,rect.x()+rect.width()-size.width()-trailing);
                    }
                    if(item->widget()&&item->widget()->property("wrapCentered").toBool()){
                        int trailing=0;
                        for(int j=i+1;j<end;++j)if(!m_items[j]->isEmpty())trailing+=measure(m_items[j]).width()+gap;
                        x=qMax(x,qMin(rect.center().x()-size.width()/2,rect.x()+rect.width()-trailing-size.width()));
                    }
                    const int offset=m_purpose==Purpose::Gallery||alignment().testFlag(Qt::AlignTop)?0:
                        alignment().testFlag(Qt::AlignBottom)?rowHeight-size.height():(rowHeight-size.height())/2;
                    item->setGeometry(QRect(QPoint(x,y+offset),size));
                    x+=size.width()+gap;
                }
            }
            begin=end;y+=rowHeight+(end<m_items.size()?gap:0);
        }
        return y-rect.y();
    }
    QList<QLayoutItem *> m_items;
    Purpose m_purpose;
    int m_spacing=-1;
    bool m_designSpacing=false;
    bool m_keepLabels=false;
};
