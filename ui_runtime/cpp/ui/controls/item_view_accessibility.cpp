#include "item_view_accessibility.h"
#include <QAccessible>
#include <QAbstractItemView>
#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QPointer>
#include <QTreeView>

namespace {
void invalidate(QAbstractItemView *view){
    if(!QAccessible::isActive())return;
    QAccessibleTableModelChangeEvent event(view,QAccessibleTableModelChangeEvent::ModelReset);
    QAccessible::updateAccessibility(&event);
}
class Activation final:public QObject,public QAccessible::ActivationObserver {
    struct Entry {QPointer<QAbstractItemView> view;QPointer<QObject> binding;};
    QList<Entry> m_entries;
    void attach(Entry &entry){
        delete entry.binding.data();entry.binding=nullptr;
        auto *view=entry.view.data();
        if(!QAccessible::isActive()||!view||!view->model())return;
        auto *owner=new QObject(view);owner->setObjectName("itemViewAccessibility");entry.binding=owner;
        const auto reset=[view]{invalidate(view);};
        auto *model=view->model();
        // Qt's native accessible cell cache is keyed by visible row number.
        // Persistent model indices alone cannot preserve that mapping after
        // sort, move or tree expansion. Publish one native reset at commit.
        connect(model,&QAbstractItemModel::layoutChanged,owner,reset);
        connect(model,&QAbstractItemModel::rowsMoved,owner,reset);
        connect(model,&QAbstractItemModel::rowsInserted,owner,reset);
        connect(model,&QAbstractItemModel::rowsRemoved,owner,reset);
        if(auto *tree=qobject_cast<QTreeView *>(view)){
            connect(tree,&QTreeView::expanded,owner,reset);
            connect(tree,&QTreeView::collapsed,owner,reset);
        }
    }
public:
    explicit Activation(QObject *parent):QObject(parent){QAccessible::installActivationObserver(this);}
    ~Activation()override{QAccessible::removeActivationObserver(this);}
    void add(QAbstractItemView *view){
        for(auto it=m_entries.begin();it!=m_entries.end();)if(!it->view)it=m_entries.erase(it);else ++it;
        for(auto &entry:m_entries)if(entry.view==view){attach(entry);return;}
        m_entries.append(Entry{view,{}});attach(m_entries.last());
    }
    void accessibilityActiveChanged(bool)override{for(auto &entry:m_entries)attach(entry);}
};
}
void ItemViewAccessibility::bind(QAbstractItemView *view){
    if(!view||!QCoreApplication::instance())return;
    static QPointer<Activation> owner;
    if(!owner)owner=new Activation(QCoreApplication::instance());
    owner->add(view);
}
