#pragma once
#include <QWidget>
#include <QHash>
#include <QPointer>
class QAction;
class ActionButton;
class AppMenu;

class TitleMenuBar final : public QWidget {
    Q_OBJECT
public:
    explicit TitleMenuBar(QWidget *parent=nullptr);
    ActionButton *addMenu(const QString &id,const QString &label,const QList<QAction *> &actions);
    void closeMenu();
signals:
    void commandAdded(QWidget *button);
    void windowMoveRequested(QPoint pressGlobal);
    void popupActiveChanged(bool active);
protected:
    bool eventFilter(QObject *,QEvent *) override;
private:
    void openMenu(ActionButton *);
    QHash<ActionButton *,QList<QAction *>> m_actions;
    QPointer<AppMenu> m_menu;
    QPointer<ActionButton> m_active;
    QPointer<ActionButton> m_pressed;
    QPointF m_pressPosition;
    bool m_switching=false;
    bool m_popupPress=false;
};
