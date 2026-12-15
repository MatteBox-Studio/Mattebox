#include "scroll_style.h"
#include "pointer_input.h"
#include "smooth_scroll.h"
#include "app_tool_tip.h"
#include "popup_surface.h"
#include <QTreeView>
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include "../theme/raster_icons.h"
#include <QEvent>
#include <QApplication>
#include <QAbstractScrollArea>
#include <QPainter>
#include <QScrollBar>
#include <QStyleOptionSlider>
#include <QStyleOptionMenuItem>
#include <QMenu>
#include <QFontMetricsF>
#include <QVariantAnimation>
#include <QPauseAnimation>
#include <QEnterEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QAbstractButton>
#include <QLineEdit>
#include <QComboBox>
#include <QAbstractSpinBox>
#include <algorithm>

namespace {
class ScrollMotion final : public QObject {
    QPointer<QWidget> m_overlapHover,m_overlapPress;
    QPoint m_overlapOrigin;
    QPointF m_dragAnchor;
    bool m_overlapDragging=false;
    void overlapHover(QWidget *target,const QPointF &global){
        if(target==m_overlapHover)return;
        const QPointer<QWidget> previous=m_overlapHover;m_overlapHover=target;
        if(previous){QEvent leave(QEvent::Leave);PointerInput::forwardEvent(previous,&leave);}
        if(m_overlapHover){
            auto *widget=m_overlapHover.data();
            QEnterEvent enter(global-QPointF(widget->mapToGlobal(QPoint())),global-QPointF(widget->window()->mapToGlobal(QPoint())),global);
            PointerInput::forwardEvent(widget,&enter);
        }
    }
public:
    explicit ScrollMotion(QScrollBar *bar):QObject(bar),m_bar(bar),m_animation(this),m_visibility(this),m_idle(this){
        setObjectName("sharedScrollMotion");bar->setAttribute(Qt::WA_Hover);
        bar->setContextMenuPolicy(Qt::PreventContextMenu);
        bar->setAutoFillBackground(false);bar->setAttribute(Qt::WA_NoSystemBackground);
        bar->setAttribute(Qt::WA_OpaquePaintEvent,false);bar->installEventFilter(this);
        m_animation.setEasingCurve(QEasingCurve::OutCubic);m_animation.setDuration(420);
        connect(&m_animation,&QVariantAnimation::valueChanged,this,[this](const QVariant &v){
            m_bar->setProperty("scrollExpansion",v);m_bar->update();
        });
        m_visibility.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_visibility,&QVariantAnimation::valueChanged,this,[this](const QVariant &v){
            m_bar->setProperty("scrollVisibility",v);m_bar->update();
        });
        m_idle.setObjectName("sharedScrollIdle");m_idle.setDuration(2000);
        connect(&m_idle,&QPauseAnimation::finished,this,[this]{if(!m_pointerInside&&!m_bar->isSliderDown())animateVisibility(false);});
        connect(bar,&QScrollBar::actionTriggered,this,[this]{
            animateVisibility(true);if(!m_pointerInside&&!m_bar->isSliderDown())scheduleRetirement();
        });
        for(QWidget *parent=bar->parentWidget();parent;parent=parent->parentWidget()){
            if(auto *area=qobject_cast<QAbstractScrollArea *>(parent)){
                SmoothScroll::observeUserIntent(area,this,[this]{
                    if(m_bar->maximum()>m_bar->minimum()){
                        animateVisibility(true);if(!m_pointerInside&&!m_bar->isSliderDown())scheduleRetirement();
                    }
                });
                break;
            }
        }
        connect(bar,&QScrollBar::sliderPressed,this,[this]{m_idle.stop();animateVisibility(true);animate(true);});
        connect(bar,&QScrollBar::sliderReleased,this,[this]{
            const auto pointer=PopupSurface::pointerPosition();
            m_pointerInside=m_bar->rect().contains(m_bar->mapFromGlobal(pointer))&&PopupSurface::acceptsPointer(m_bar,pointer);
            animate(m_pointerInside);if(!m_pointerInside)scheduleRetirement();
        });
    }
protected:
    bool eventFilter(QObject *,QEvent *event) override {
        const QPointer<ScrollMotion> lifetime(this);
        if(auto *enter=dynamic_cast<QEnterEvent *>(event))overlapHover(ScrollStyle::overlapInputTarget(m_bar,enter->globalPosition().toPoint()),enter->globalPosition());
        if(!lifetime)return true;
        if(auto *mouse=dynamic_cast<QMouseEvent *>(event);mouse&&!PointerInput::isForwarded(event)){
            const auto global=mouse->globalPosition();
            if(m_overlapPress&&qobject_cast<QAbstractButton *>(m_overlapPress.data())&&event->type()==QEvent::MouseMove&&mouse->buttons().testFlag(Qt::LeftButton)&&
               (global.toPoint()-m_overlapOrigin).manhattanLength()>=QApplication::startDragDistance()&&m_bar->maximum()>m_bar->minimum()){
                const QPointer<QWidget> pressed=m_overlapPress;m_overlapPress.clear();
                const QPointF outside(-1,-1);
                QMouseEvent cancel(QEvent::MouseButtonRelease,outside,global,Qt::LeftButton,Qt::NoButton,mouse->modifiers(),mouse->pointingDevice());
                cancel.setTimestamp(mouse->timestamp());PointerInput::forwardEvent(pressed,&cancel);
                if(!lifetime)return true;overlapHover(nullptr,global);if(!lifetime)return true;
                QStyleOptionSlider option;option.initFrom(m_bar);option.rect=m_bar->rect();option.orientation=m_bar->orientation();
                option.minimum=m_bar->minimum();option.maximum=m_bar->maximum();option.pageStep=m_bar->pageStep();option.sliderPosition=m_bar->sliderPosition();
                option.upsideDown=m_bar->orientation()==Qt::Vertical?m_bar->invertedAppearance():m_bar->isRightToLeft()!=m_bar->invertedAppearance();
                m_dragAnchor=m_bar->style()->subControlRect(QStyle::CC_ScrollBar,&option,QStyle::SC_ScrollBarSlider,m_bar).center();m_overlapDragging=true;
                QMouseEvent press(QEvent::MouseButtonPress,m_dragAnchor,global,Qt::LeftButton,Qt::LeftButton,mouse->modifiers(),mouse->pointingDevice());
                press.setTimestamp(mouse->timestamp());PointerInput::forwardEvent(m_bar,&press);
                if(!lifetime)return true;
            }
            if(m_overlapDragging){
                const auto local=m_dragAnchor+global-QPointF(m_overlapOrigin);
                QMouseEvent dragged(event->type(),local,global,mouse->button(),mouse->buttons(),mouse->modifiers(),mouse->pointingDevice());
                dragged.setTimestamp(mouse->timestamp());PointerInput::forwardEvent(m_bar,&dragged);
                if(!lifetime)return true;
                if(event->type()==QEvent::MouseButtonRelease&&mouse->buttons()==Qt::NoButton)m_overlapDragging=false;
                event->accept();return true;
            }
            QPointer<QWidget> target=m_overlapPress?m_overlapPress.data():!m_bar->isSliderDown()?ScrollStyle::overlapInputTarget(m_bar,global.toPoint()):nullptr;
            overlapHover(target,global);
            if(!lifetime)return true;
            if(target){
                if(event->type()==QEvent::MouseButtonPress){m_overlapPress=target;m_overlapOrigin=global.toPoint();}
                QMouseEvent forwarded(event->type(),global-QPointF(target->mapToGlobal(QPoint())),global,mouse->button(),mouse->buttons(),mouse->modifiers(),mouse->pointingDevice());
                forwarded.setTimestamp(mouse->timestamp());
                if(event->type()==QEvent::MouseButtonRelease&&mouse->buttons()==Qt::NoButton)m_overlapPress.clear();
                PointerInput::forwardEvent(target,&forwarded);event->setAccepted(forwarded.isAccepted());return true;
            }
        }
        if(event->type()==QEvent::Leave){
            const auto global=PopupSurface::pointerPosition();
            // Leaving the overlay for the same underlying control transfers
            // hover back to Qt; it must not cancel an armed confirmation.
            if(m_overlapHover&&m_overlapHover->rect().contains(m_overlapHover->mapFromGlobal(global)))m_overlapHover.clear();
            else overlapHover(nullptr,global);
        }
        if(event->type()==QEvent::Hide)overlapHover(nullptr,{});
        if(!lifetime)return true;
        if(event->type()==QEvent::Hide){
            if(auto *button=qobject_cast<QAbstractButton *>(m_overlapPress.data()))button->setDown(false);
            if(m_overlapPress){QEvent cancelled(QEvent::UngrabMouse);PointerInput::forwardEvent(m_overlapPress,&cancelled);}
            if(!lifetime)return true;
            if(m_overlapDragging)m_bar->setSliderDown(false);
            m_overlapPress.clear();m_overlapDragging=false;
        }
        if(event->type()==QEvent::Enter){m_pointerInside=true;m_idle.stop();animateVisibility(true);animate(true);}
        if(event->type()==QEvent::Leave&&!m_bar->isSliderDown()){m_pointerInside=false;animate(false);scheduleRetirement();}
        if(event->type()==QEvent::Hide){
            m_idle.stop();m_animation.stop();m_visibility.stop();
            m_bar->setProperty("scrollExpansion",0.0);m_bar->setProperty("scrollVisibility",0.0);
        }
        return false;
    }
private:
    void animate(bool expanded){
        m_animation.stop();m_animation.setStartValue(m_bar->property("scrollExpansion").toReal());
        m_animation.setEndValue(expanded?1.0:0.0);m_animation.start();
    }
    void animateVisibility(bool visible){
        const qreal target=visible?1.0:0.0;
        if(m_visibility.state()==QAbstractAnimation::Running&&qFuzzyCompare(m_visibility.endValue().toReal()+1.,target+1.))return;
        const qreal current=m_bar->property("scrollVisibility").toReal();
        if(qFuzzyCompare(current+1.,target+1.)){m_visibility.stop();return;}
        m_visibility.stop();m_visibility.setDuration(visible?140:260);
        m_visibility.setStartValue(current);m_visibility.setEndValue(target);m_visibility.start();
    }
    void scheduleRetirement(){
        // 常驻滑条（scrollPersistent，比如模型管理卡片区）：不淡出，
        // 一直看得见，用户才知道下面还有内容能往下滚。
        if(m_bar->property("scrollPersistent").toBool())return;
        m_idle.stop();m_idle.start();
    }
    QScrollBar *m_bar;
    QVariantAnimation m_animation;
    QVariantAnimation m_visibility;
    QPauseAnimation m_idle;
    bool m_pointerInside=false;
};
}
ScrollStyle::ScrollStyle():QProxyStyle("Fusion"){AppToolTip::install();}
QWidget *ScrollStyle::overlapInputTarget(QScrollBar *bar,const QPoint &global){
    if(!bar||!bar->isVisible()||bar->isSliderDown())return nullptr;
    QAbstractScrollArea *area=nullptr;
    for(auto *parent=bar->parentWidget();parent&&!area;parent=parent->parentWidget())area=qobject_cast<QAbstractScrollArea *>(parent);
    if(!area)return nullptr;
    auto *viewport=area->viewport();const auto point=viewport->mapFromGlobal(global);
    if(!viewport->rect().contains(point))return nullptr;
    for(auto *target=viewport->childAt(point);target&&target!=viewport;target=target->parentWidget()){
        if(!target->isEnabled()||!target->isVisible())return nullptr;
        if(qobject_cast<QAbstractButton *>(target)||qobject_cast<QLineEdit *>(target)||qobject_cast<QComboBox *>(target)||qobject_cast<QAbstractSpinBox *>(target))return target;
    }
    return nullptr;
}
bool ScrollStyle::install(){
    PointerInput::install();
    auto *application=qobject_cast<QApplication *>(QCoreApplication::instance());
    if(!application)return false;
    if(!dynamic_cast<ScrollStyle *>(application->style()))application->setStyle(new ScrollStyle);
    return true;
}
QRect ScrollStyle::subElementRect(SubElement element,const QStyleOption *option,const QWidget *widget) const{
    if(element==SE_TreeViewDisclosureItem&&option&&widget&&widget->property("fileViewKind").toString()=="tree")
        if(auto *tree=qobject_cast<const QTreeView *>(widget))return treeDisclosureRect(tree,option->rect);
    return QProxyStyle::subElementRect(element,option,widget);
}
QRect ScrollStyle::treeDisclosureRect(const QTreeView *view,const QRect &branch){
    return branch.translated(view->isRightToLeft()?-view->indentation():view->indentation(),0);
}
void ScrollStyle::polish(QWidget *widget){
    QProxyStyle::polish(widget);
    const auto colors=Theme::palette(widget);
    if(colors.color(QPalette::Highlight)!=Theme::selection){
        auto palette=widget->palette();palette.setColor(QPalette::Highlight,colors.color(QPalette::Highlight));
        widget->setPalette(palette);
    }
    if(auto *area=qobject_cast<QAbstractScrollArea *>(widget))SmoothScroll::install(area);
    if(auto *bar=qobject_cast<QScrollBar *>(widget))
        if(!bar->findChild<QObject *>("sharedScrollMotion",Qt::FindDirectChildrenOnly))new ScrollMotion(bar);
}
void ScrollStyle::unpolish(QWidget *widget){
    delete widget->findChild<QObject *>("sharedWheelScroll",Qt::FindDirectChildrenOnly);
    delete widget->findChild<QObject *>("sharedScrollMotion",Qt::FindDirectChildrenOnly);
    QProxyStyle::unpolish(widget);
}
int ScrollStyle::pixelMetric(PixelMetric metric,const QStyleOption *option,const QWidget *widget) const {
    if(widget&&widget->property("sharedMenuSurface").toBool()&&
       (metric==PM_IndicatorWidth||metric==PM_IndicatorHeight))return Theme::menuCheckSlot();
    if(metric==PM_ToolTipLabelFrameWidth)return Theme::dp(7);
    if(metric==PM_ScrollBarExtent)return Theme::scrollTriggerWidth();
    if(metric==PM_ScrollView_ScrollBarOverlap)return Theme::scrollTriggerWidth();
    if(metric==PM_ScrollBarSliderMin)return Theme::dp(32);
    if(metric==PM_SliderLength||metric==PM_SliderControlThickness)return Theme::dp(20);
    if(metric==PM_SliderThickness)return Theme::dp(32);
    if(metric==PM_MenuScrollerHeight)return Theme::dp(19);
    return QProxyStyle::pixelMetric(metric,option,widget);
}
void ScrollStyle::paintMenuDropIndicator(QPainter &p,const QRectF &rect){
    auto fill=Theme::accent;fill.setAlphaF(.12);
    if(rect.height()<=2)PixelPaint::separator(p,QPointF(rect.left(),rect.center().y()),QPointF(rect.right()+1,rect.center().y()),Theme::accent);
    else PixelPaint::roundedSurface(p,rect.adjusted(1,1,-1,-1),Theme::surfaceRadius(),fill,Theme::accent);
}
void ScrollStyle::drawPrimitive(PrimitiveElement element,const QStyleOption *option,QPainter *p,const QWidget *widget) const{
    if(element==PE_IndicatorItemViewItemDrop){
        // Query the registered QObject type without linking the base style
        // library back to a concrete UI control. This is not an object-name role.
        const QWidget *owner=widget;while(owner&&!owner->inherits("MenuList"))owner=owner->parentWidget();
        if(owner){
            paintMenuDropIndicator(*p,option->rect);
            return;
        }
    }
    if((element==PE_IndicatorArrowRight||element==PE_IndicatorArrowLeft)&&widget&&widget->property("sharedMenuSurface").toBool()){
        PixelPaint::chevron(*p,option->rect,element==PE_IndicatorArrowRight?Qt::RightArrow:Qt::LeftArrow,
                           option->state&State_Enabled?Theme::text:Theme::disabledTextColor());return;
    }
    if(element==PE_IndicatorMenuCheckMark&&widget&&widget->property("sharedMenuSurface").toBool()){
        QRect clip=option->rect;QFont font=widget->font();QString text;
        if(auto *menu=qobject_cast<const QMenu *>(widget))if(auto *action=menu->actionAt(option->rect.center())){
            clip=menu->actionGeometry(action);
            font=action->font().resolve(menu->font());text=action->text();
        }
        p->save();p->setRenderHint(QPainter::Antialiasing);
        // The stylesheet's native tick clip is narrower than the reserved slot.
        // Own only this indicator rectangle; the paint device system clip stays.
        p->setClipRect(clip,Qt::ReplaceClip);
        PixelPaint::menuCheck(*p,option->rect,clip,font,text,option->state&State_Enabled);
        p->restore();return;
    }
    QProxyStyle::drawPrimitive(element,option,p,widget);
}
int ScrollStyle::styleHint(StyleHint hint,const QStyleOption *option,const QWidget *widget,QStyleHintReturn *data) const {
    if(hint==SH_Slider_AbsoluteSetButtons)return Qt::LeftButton;
    if(hint==SH_Slider_PageSetButtons)return Qt::NoButton;
    if(hint==SH_ToolTip_WakeUpDelay)return Theme::hoverTipDelayMs;
    if(hint==SH_ScrollBar_Transient)return 1;
    if(hint==SH_Menu_Scrollable)return 1;
    return QProxyStyle::styleHint(hint,option,widget,data);
}
void ScrollStyle::drawControl(ControlElement control,const QStyleOption *option,QPainter *p,const QWidget *widget) const {
    if(control!=CE_MenuScroller){QProxyStyle::drawControl(control,option,p,widget);return;}
    paintMenuScroller(*p,option->rect,option->state&State_DownArrow);
}
void ScrollStyle::paintMenuScroller(QPainter &painter,const QRectF &rect,bool down){
    auto *p=&painter;
    QColor solid=Theme::surface;solid.setAlphaF(1.);
    p->save();PixelPaint::edgeFade(*p,rect,down,[solid](QPainter &painter,const QRectF &stripe){painter.fillRect(stripe,solid);},true);
    const int size=Theme::dp(14);
    const auto image=RasterIcons::pixmap("chevron-right",Theme::dark,size,p->device()->devicePixelRatioF());
    p->translate(rect.center());p->rotate(down?90:-90);
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    p->drawPixmap(QRectF(-size/2.,-size/2.,size,size),image,QRectF(image.rect()));p->restore();
}
QRect ScrollStyle::subControlRect(ComplexControl control,const QStyleOptionComplex *option,SubControl part,const QWidget *widget) const {
    const auto *slider=qstyleoption_cast<const QStyleOptionSlider *>(option);
    if(control==CC_Slider&&slider&&widget&&widget->property("scaleSliderLabels").toBool()){
        QStyleOptionSlider track=*slider;
        track.rect.setBottom(track.rect.bottom()-QFontMetrics(Theme::font(Theme::settingsFontPixels())).height()-Theme::dp(4));
        return QProxyStyle::subControlRect(control,&track,part,widget);
    }
    if(control!=CC_ScrollBar||!slider)return QProxyStyle::subControlRect(control,option,part,widget);
    const bool vertical=slider->orientation==Qt::Vertical;
    const QRect rect=slider->rect;
    const int length=vertical?rect.height():rect.width();
    const qint64 range=qint64(slider->maximum)-slider->minimum;
    const qint64 total=range+slider->pageStep;
    const int thumb=total>0?qBound(qMin(Theme::dp(32),length),int(qint64(length)*slider->pageStep/total),length):length;
    const int offset=sliderPositionFromValue(slider->minimum,slider->maximum,slider->sliderPosition,length-thumb,slider->upsideDown);
    auto section=[&](int start,int extent){return vertical?QRect(rect.x(),rect.y()+start,rect.width(),extent):QRect(rect.x()+start,rect.y(),extent,rect.height());};
    if(part==SC_ScrollBarGroove)return rect;
    if(part==SC_ScrollBarSlider)return section(offset,thumb);
    if(part==(slider->upsideDown?SC_ScrollBarAddPage:SC_ScrollBarSubPage))return section(0,offset);
    if(part==(slider->upsideDown?SC_ScrollBarSubPage:SC_ScrollBarAddPage))return section(offset+thumb,length-offset-thumb);
    return {};
}
QStyle::SubControl ScrollStyle::hitTestComplexControl(ComplexControl control,const QStyleOptionComplex *option,const QPoint &point,const QWidget *widget) const {
    if(control!=CC_ScrollBar)return QProxyStyle::hitTestComplexControl(control,option,point,widget);
    for(auto part:{SC_ScrollBarSlider,SC_ScrollBarSubPage,SC_ScrollBarAddPage})
        if(subControlRect(control,option,part,widget).contains(point))return part;
    return SC_None;
}
void ScrollStyle::drawComplexControl(ComplexControl control,const QStyleOptionComplex *option,QPainter *p,const QWidget *widget) const {
    const auto *slider=qstyleoption_cast<const QStyleOptionSlider *>(option);
    if(control!=CC_ScrollBar||!slider){QProxyStyle::drawComplexControl(control,option,p,widget);return;}
    if(slider->maximum<=slider->minimum)return;
    const qreal expanded=widget?std::clamp(widget->property("scrollExpansion").toReal(),0.0,1.0):0;
    // 常驻滑条（scrollPersistent）：不管淡出动画现在是多少，都按
    // 完全可见画，滑条从一开始就看得见，不用等悬停/滚动才出现。
    const qreal visible=(widget&&widget->property("scrollPersistent").toBool())?1.0:(widget?std::clamp(widget->property("scrollVisibility").toReal(),0.0,1.0):0);
    if(visible<=0)return;
    const qreal thickness=Theme::dp(5)+(Theme::scrollThumbWidth()-Theme::dp(5))*expanded;
    QRectF thumb=subControlRect(control,option,SC_ScrollBarSlider,widget);
    if(slider->orientation==Qt::Vertical)thumb.adjust((thumb.width()-thickness)/2,0,-(thumb.width()-thickness)/2,0);
    else thumb.adjust(0,(thumb.height()-thickness)/2,0,-(thumb.height()-thickness)/2);
    const bool hovered=(slider->state&State_MouseOver)&&(slider->activeSubControls&SC_ScrollBarSlider);
    QColor color=Theme::scrollThumbColor(hovered,slider->state&State_Sunken,slider->state&State_Enabled);
    p->save();p->setRenderHint(QPainter::Antialiasing);p->setPen(Qt::NoPen);
    color.setAlphaF(.86*visible);
    PixelPaint::roundedSurface(*p,thumb,thickness/2,color);p->restore();
}
