#pragma once
#include <QSplitter>
#include <QVariantAnimation>
class SideNavigation;
class NavigationSplitter final : public QSplitter {
    Q_OBJECT
public:
    static QSplitter *workspace(Qt::Orientation direction, QWidget *owner) {
        auto *splitter = new QSplitter(direction, owner);
        splitter->setChildrenCollapsible(false);
        return splitter;
    }
    NavigationSplitter(SideNavigation *,QWidget *content,QWidget *parent=nullptr);
    void beginWidthDrag();
    void endWidthDrag();
    bool widthDragActive()const;
    bool navigationVisible()const{return m_navigationVisible;}
    bool navigationTransitioning()const{return m_widthMotion.state()==QAbstractAnimation::Running;}
    qreal navigationEdgeFraction()const{return m_edgeFraction;}
    void setNavigationVisible(bool visible);
    void revealNavigation();
    void toggleNavigationVisible(){setNavigationVisible(!m_navigationVisible);}
    void enablePreferences();
signals:
    void navigationVisibilityChanged(bool visible);
    void navigationEdgeChanged();
    void navigationTransitionChanged(bool active);
protected:
    QSplitterHandle *createHandle() override;
    void hideEvent(QHideEvent *) override;
private:
    SideNavigation *m_navigation;
    void restoreWidth();
    void savePreferences();
    QVariantAnimation m_widthMotion;
    bool m_navigationVisible=true;
    bool m_configuringReveal=false;
    qreal m_edgeFraction=1;
    bool m_preferences=false;
    bool m_preferencesDirty=false;
    qreal m_savedDesignWidth=0;
};
