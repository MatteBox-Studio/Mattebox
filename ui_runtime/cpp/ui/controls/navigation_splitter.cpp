#include "navigation_splitter.h"
#include "side_navigation.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QMouseEvent>
#include <QPainter>
#include <QDebug>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include "../../runtime/runtime_paths.h"

namespace {
class NavigationHandle final : public QSplitterHandle {
    NavigationSplitter *m_owner;
public:
    explicit NavigationHandle(NavigationSplitter *owner):QSplitterHandle(Qt::Horizontal,owner),m_owner(owner) {
        setObjectName("navigationResizeHandle");setCursor(Qt::SplitHCursor);
        setContentsMargins(Theme::dp(Theme::controlSpacing/2),0,Theme::dp(Theme::controlSpacing/2),0);
        setAttribute(Qt::WA_MouseNoMask,true);
    }
protected:
    void resizeEvent(QResizeEvent *event)override{
        // Keep Qt's zero-layout-width, overlapping contents-margin grab route,
        // but scale its hit slop instead of Qt's fixed two-pixel tiny handle.
        const int margin=Theme::dp(Theme::controlSpacing/2);setContentsMargins(margin,0,margin,0);clearMask();
        QWidget::resizeEvent(event);
    }
    void enterEvent(QEnterEvent *event)override{QSplitterHandle::enterEvent(event);update();}
    void leaveEvent(QEvent *event)override{QSplitterHandle::leaveEvent(event);update();}
    void mousePressEvent(QMouseEvent *event) override {
        static const bool trace=qEnvironmentVariableIsSet("WIDGETS_TRACE_NAVIGATION");
        if(trace)qInfo()<<"navigation-press"<<event->globalPosition()<<event->position()<<geometry()<<m_owner->sizes();
        if(event->button()==Qt::LeftButton)m_owner->beginWidthDrag();
        if(trace)qInfo()<<"navigation-press-ready"<<geometry()<<m_owner->sizes();
        // Qt expands a zero-width handle for grabbing. Its drag offset must
        // remain relative to the nominal splitter boundary, not that overlap.
        const qreal overlap=qMax(0,width()-m_owner->handleWidth())/2.0;
        QMouseEvent press(event->type(),event->position()-QPointF(overlap,0),
            event->scenePosition(),event->globalPosition(),event->button(),event->buttons(),
            event->modifiers(),event->pointingDevice());
        QSplitterHandle::mousePressEvent(&press);event->setAccepted(press.isAccepted());
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        QSplitterHandle::mouseReleaseEvent(event);
        if(event->button()==Qt::LeftButton)m_owner->endWidthDrag();
        static const bool trace=qEnvironmentVariableIsSet("WIDGETS_TRACE_NAVIGATION");
        if(trace)qInfo()<<"navigation-release"<<event->globalPosition()<<event->position()<<geometry()<<m_owner->sizes();
    }
    void paintEvent(QPaintEvent *) override {}
};
}
NavigationSplitter::NavigationSplitter(SideNavigation *navigation,QWidget *content,QWidget *parent)
    :QSplitter(Qt::Horizontal,parent),m_navigation(navigation) {
    setObjectName("navigationSplitter");setChildrenCollapsible(false);
    m_widthMotion.setParent(this);m_widthMotion.setObjectName("sidebarWidthTransition");
    addWidget(navigation);addWidget(content);setStretchFactor(0,0);setStretchFactor(1,1);
    connect(navigation,&SideNavigation::collapsedChanged,this,[this]{if(!m_navigation->widthDragActive()&&!m_configuringReveal){restoreWidth();savePreferences();}});
    m_widthMotion.setDuration(160);m_widthMotion.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_widthMotion,&QVariantAnimation::stateChanged,this,[this](QAbstractAnimation::State state){emit navigationTransitionChanged(state==QAbstractAnimation::Running);});
    // Update the page gutter before resizing the splitter so one animation tick
    // settles both geometry changes in the same layout pass.
    connect(&m_widthMotion,&QVariantAnimation::valueChanged,this,[this](const QVariant &value){const int side=value.toInt();const int full=qMax(1,m_widthMotion.endValue().toInt()>0?m_widthMotion.endValue().toInt():m_widthMotion.startValue().toInt());m_edgeFraction=qBound(qreal(0),qreal(side)/full,qreal(1));emit navigationEdgeChanged();setSizes({side,qMax(1,width()-side)});});
    connect(&m_widthMotion,&QVariantAnimation::finished,this,&NavigationSplitter::restoreWidth);
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{if(!m_navigation->widthDragActive())restoreWidth();});
    connect(this,&QSplitter::splitterMoved,this,[this] {
        if(m_navigation->widthDragActive())m_navigation->setCollapsed(m_navigation->width()<Theme::dp(96));
        else m_navigation->rememberExpandedWidth(m_navigation->width());
    });
    restoreWidth();
}
QSplitterHandle *NavigationSplitter::createHandle(){return new NavigationHandle(this);}
void NavigationSplitter::restoreWidth() {
    m_widthMotion.stop();if(!m_navigationVisible)m_navigation->hide();m_navigation->setWidthTransitionActive(false);
    m_navigation->setVisible(m_navigationVisible);setCollapsible(0,false);m_edgeFraction=m_navigationVisible?1:0;emit navigationEdgeChanged();
    // Qt keeps an overlapping grab region for zero-width handles. The resize
    // target must not add a second gutter between navigation and every page.
    setHandleWidth(0);
    if(!m_navigationVisible){if(m_preferencesDirty)savePreferences();return;}
    const int side=m_savedDesignWidth?Theme::dp(m_savedDesignWidth):(m_navigation->isCollapsed()?Theme::dp(SideNavigation::CompactDesignWidth):m_navigation->expandedWidth());
    setSizes({side,qMax(1,width()-side-handleWidth())});
    refresh();
    if(m_preferencesDirty)savePreferences();
}
void NavigationSplitter::hideEvent(QHideEvent *event){if(m_preferencesDirty)savePreferences();QSplitter::hideEvent(event);}
void NavigationSplitter::setNavigationVisible(bool visible){
    if(m_navigationVisible==visible)return;
    if(!visible&&m_widthMotion.state()!=QAbstractAnimation::Running)m_savedDesignWidth=m_navigation->width()/Theme::scaleFactor();
    const int start=m_navigation->isHidden()?0:m_navigation->width();m_widthMotion.stop();
    m_navigationVisible=visible;m_preferencesDirty=m_preferences;emit navigationVisibilityChanged(visible);
    if(!isVisible()){restoreWidth();return;}
    m_navigation->setWidthTransitionActive(true);setCollapsible(0,true);
    // Reset the splitter's stored size before showing its previously hidden
    // child; otherwise ShowToParent lays it out at the old expanded size first.
    setSizes({start,qMax(1,width()-start)});m_navigation->show();refresh();
    const int target=visible?(m_savedDesignWidth?Theme::dp(m_savedDesignWidth):(m_navigation->isCollapsed()?Theme::dp(SideNavigation::CompactDesignWidth):m_navigation->expandedWidth())):0;
    {
        // A stopped QVariantAnimation retains its final time. Changing its
        // endpoints can publish that old-time value before start() rewinds it.
        const QSignalBlocker configuring(m_widthMotion);
        m_widthMotion.setStartValue(start);m_widthMotion.setEndValue(target);
    }
    m_widthMotion.start();
}
void NavigationSplitter::revealNavigation(){
    if(m_navigationVisible)return;
    m_savedDesignWidth=SideNavigation::CompactDesignWidth;
    {const QScopedValueRollback<bool> configuring(m_configuringReveal,true);m_navigation->setCollapsed(true);}
    setNavigationVisible(true);
}
void NavigationSplitter::beginWidthDrag(){m_widthMotion.stop();m_savedDesignWidth=0;m_navigation->setWidthTransitionActive(false);m_navigation->setWidthDragActive(true);}
bool NavigationSplitter::widthDragActive()const{return m_navigation->widthDragActive();}
void NavigationSplitter::endWidthDrag(){
    if(!m_navigation->isCollapsed())m_navigation->rememberExpandedWidth(m_navigation->width());
    m_navigation->setWidthDragActive(false);restoreWidth();savePreferences();
}
void NavigationSplitter::enablePreferences(){
    if(m_preferences)return;
    auto settings=RuntimePaths::settings();
    m_navigationVisible=settings.value("navigation/sidebarVisible",true).toBool();
    const bool compact=settings.value("navigation/sidebarCompact",true).toBool();
    const qreal width=settings.value("navigation/sidebarWidth",compact?SideNavigation::CompactDesignWidth:180).toReal();
    m_savedDesignWidth=compact?SideNavigation::CompactDesignWidth:qBound(qreal(120),width,qreal(360));
    m_navigation->setCollapsed(compact);restoreWidth();m_preferences=true;
    emit navigationVisibilityChanged(m_navigationVisible);
}
void NavigationSplitter::savePreferences(){
    if(!m_preferences)return;
    auto settings=RuntimePaths::settings();
    settings.setValue("navigation/sidebarVisible",m_navigationVisible);
    settings.setValue("navigation/sidebarCompact",m_navigation->isCollapsed());
    const qreal width=m_savedDesignWidth?m_savedDesignWidth:m_navigation->width()/Theme::scaleFactor();
    settings.setValue("navigation/sidebarWidth",width);settings.sync();
    m_preferencesDirty=false;
    if(settings.status()!=QSettings::NoError)qWarning("Cannot persist sidebar presentation");
}
