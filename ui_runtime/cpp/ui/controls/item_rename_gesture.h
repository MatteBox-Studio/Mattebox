#pragma once
#include <QAbstractItemView>
#include <QPersistentModelIndex>

// Admission only; the view's SelectedClicked timer still owns delayed editing.
class ItemRenameGesture final {
public:
    static bool singleSelectedRow(const QAbstractItemView *,const QModelIndex &);
    bool matches(const QModelIndex &index)const{return index.isValid()&&index.siblingAtColumn(0)==m_index;}
    bool ready(const QAbstractItemView *,const QModelIndex &)const;
    void remember(const QModelIndex &index){m_index=index.siblingAtColumn(0);}
    void clear(){m_index=QPersistentModelIndex();}
private:
    QPersistentModelIndex m_index;
};
