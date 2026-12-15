#pragma once
#include <QWidget>
#include <QPointer>

class QAbstractButton;
class QAction;
class TitleBar final : public QWidget {
    Q_OBJECT
public:
    explicit TitleBar(QWidget *parent = nullptr);
    QAbstractButton *minimizeButton;
    QAbstractButton *maximizeButton;
    QAbstractButton *closeButton;
    QAbstractButton *pinButton;
    QAbstractButton *themeButton;
    QAbstractButton *paletteButton;
    void setTitle(const QString &title);
    void setMaximized(bool maximized);
    void setPinned(bool pinned);
    void addCommandWidget(QWidget *widget);
    void addLeadingCommandWidget(QWidget *widget);
    QAbstractButton *addLeadingCommandButton(QAction *action);
    void addStatusWidget(QWidget *widget);
    void setPageTabs(QWidget *widget);
    void setPageTabsVisible(bool visible);
    QWidget *auxiliaryRevealHandle()const{return m_revealHandle;}
    QWidget *auxiliaryContent()const{return m_auxGroup;}
    void setAuxiliaryHold(bool held){m_auxCommandHeld=held;refreshAuxiliaryReveal();}
    void hideLeadingAuxiliaryContent();
    void resetTransientState();
    void setNativeInteractionActive(bool active);
signals:
    void commandWidgetAdded(QWidget *widget);
    void windowMoveRequested(QPoint pressGlobal);
    void windowMaximizeRequested();
    void windowSystemMenuRequested(QPoint globalPosition);
    void pointerPositionChanged(QPoint globalPosition,bool insideWindow);
    void nativeInteractionChanged(bool active);
protected:
    bool eventFilter(QObject *object,QEvent *event) override;
private:
    class QLabel *m_title;
    QWidget *m_center;
    QWidget *m_auxGroup;
    class QHBoxLayout *m_centerLayout;
    class QHBoxLayout *m_auxLayout;
    QWidget *m_revealHandle=nullptr;
    class QVariantAnimation *m_auxAnimation=nullptr;
    class QTimer *m_revealDwell=nullptr;
    QPointer<QWidget> m_pageTabs;
    QWidget *m_commands=nullptr;
    class QSpacerItem *m_commandStretch=nullptr;
    QList<QPointer<QWidget>> m_auxPopups;
    QPoint m_pointerGlobal;
    QPointF m_handlePress;
    bool m_tabsVisible=false,m_revealExpanded=false,m_pointerInWindow=false,m_handleDown=false,m_headerPressed=false;
    bool m_updatingReveal=false;
    bool m_auxCommandHeld=false;
    bool m_auxiliaryHidden=false;
    bool m_nativeInteractionActive=false;
    bool m_pointerNeedsMotion=false;
    void refreshAuxiliaryReveal(bool animated=true);
    int auxiliaryTargetWidth()const;
    void setAuxiliaryExpanded(bool expanded,bool animated);
};
