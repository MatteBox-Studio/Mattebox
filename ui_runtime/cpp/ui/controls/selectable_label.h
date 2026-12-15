#pragma once
#include <QLabel>
#include <QPointer>
class AppMenu;


// Native selection/shaping remains in QLabel; menus have one public owner.
class SelectableLabel : public QLabel {
    Q_OBJECT
public:
    explicit SelectableLabel(QWidget *parent=nullptr);
    SelectableLabel(const QString &text,QWidget *parent,bool keyboard=false,bool selectionOnDemand=false);
signals:
    void menuOpened(AppMenu *);
    void menuSelectionChanged();
protected:
    void contextMenuEvent(QContextMenuEvent *) override;
    void hideEvent(QHideEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
private:
    void activateSelection();
    QPointer<AppMenu> m_menu;
    bool m_selectionOnDemand=false;
};
