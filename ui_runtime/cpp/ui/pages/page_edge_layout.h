#pragma once
#include "../controls/navigation_splitter.h"
#include <QLayout>
#include <QWidget>

// Mark layouts whose left gutter meets the shared navigation boundary.
namespace PageEdgeLayout {
inline void refresh(QLayout *layout){
    if(!layout||!layout->parentWidget())return;
    auto *widget=layout->parentWidget();
    for(auto *parent=widget->parentWidget();parent;parent=parent->parentWidget()){
        if(auto *splitter=qobject_cast<NavigationSplitter *>(parent)){
            auto margins=layout->contentsMargins();
            margins.setLeft(qRound((1-splitter->navigationEdgeFraction())*layout->property("pageEdgeGutter").toInt()));
            layout->setContentsMargins(margins);return;
        }
    }
}
inline void registerLayout(QLayout *layout,int gutter){
    layout->setProperty("pageEdgeGutter",gutter);refresh(layout);
}
inline void refreshTree(QWidget *root){
    if(!root)return;
    for(auto *layout:root->findChildren<QLayout *>())
        if(layout->property("pageEdgeGutter").isValid())refresh(layout);
}
}
