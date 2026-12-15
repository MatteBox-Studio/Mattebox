#pragma once
#include <QObject>
#include <QPointer>
#include <QPersistentModelIndex>
#include <QVariantAnimation>
#include <functional>
class QAbstractItemView;
class QPainter;
class QRectF;
class ItemAttention final:public QObject {
public:
    // No observer or animation exists before an admitted visible request.
    using Resolve = std::function<QModelIndexList()>;
    static void reveal(QAbstractItemView *,const QModelIndexList &,bool allowScroll=true,Resolve resolve={});
    static void paint(QPainter &,const QAbstractItemView *,const QModelIndex &,const QRectF &);
    static qreal opacity(const QAbstractItemView *,const QModelIndex &);
protected:
    bool eventFilter(QObject *,QEvent *)override;
private:
    explicit ItemAttention(QAbstractItemView *,QList<QPersistentModelIndex>,bool allowScroll,Resolve);
    void retire();
    void start(bool allowScroll);
    QPointer<QAbstractItemView> m_view;
    QPersistentModelIndex m_root;
    QList<QPersistentModelIndex> m_items;
    QVariantAnimation m_motion;
    bool m_rebinding=false;
};
