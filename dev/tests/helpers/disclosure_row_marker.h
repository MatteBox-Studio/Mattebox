#pragma once
#include <QPainter>
#include <QStyledItemDelegate>

// Color the unaffected siblings so a missing row can be detected in the actual viewport.
class DisclosureRowMarker final : public QStyledItemDelegate {
public:
    static QColor color(){return QColor(245,18,187);}
    void paint(QPainter *p,const QStyleOptionViewItem &option,const QModelIndex &index) const override {
        QStyledItemDelegate::paint(p,option,index);
        if(!index.parent().isValid() && index.row()>0)
            p->fillRect(option.rect.adjusted(4,4,-4,-4),color());
    }
};
