#include "item_rename_gesture.h"
#include <QApplication>
#include <QItemSelectionModel>

bool ItemRenameGesture::singleSelectedRow(const QAbstractItemView *view,const QModelIndex &index){
    if(!index.isValid()||index.model()!=view->model()||!view->selectionModel()->isSelected(index))return false;
    const auto ranges=view->selectionModel()->selection();
    if(ranges.isEmpty())return false;
    for(const auto &range:ranges)if(range.parent()!=index.parent()||range.top()!=index.row()||range.bottom()!=index.row())return false;
    return true;
}
bool ItemRenameGesture::ready(const QAbstractItemView *view,const QModelIndex &index)const{
    return matches(index)&&singleSelectedRow(view,index);
}
