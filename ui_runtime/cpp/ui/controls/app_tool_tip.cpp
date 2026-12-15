#include "app_tool_tip.h"
#include "tool_tip_target.h"
#include "popup_surface.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QApplication>
#include <QAbstractItemView>
#include <QAbstractButton>
#include <QLineEdit>
#include <QComboBox>
#include <QHelpEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScreen>
#include <QEnterEvent>
#include <QTimer>
#include <functional>
#include <QTextLayout>
#include <QTextOption>
#include <QFontMetricsF>
#include <QtMath>

AppToolTip::Layout AppToolTip::layout(const QRect &anchor,QSize size,const QRect &available,Placement preferred){
    const int arrow=Theme::dp(8),gap=Theme::dp(7),edge=Theme::dp(8);
    const QRect screen=available.adjusted(edge,edge,-edge,-edge);
    auto side=preferred==Placement::Auto?Placement::Above:preferred;
    const int above=anchor.top()-screen.top(),below=screen.bottom()-anchor.bottom();
    const int left=anchor.left()-screen.left(),right=screen.right()-anchor.right();
    if(side==Placement::Above&&above<size.height()+arrow+gap&&below>above)side=Placement::Below;
    else if(side==Placement::Below&&below<size.height()+arrow+gap&&above>below)side=Placement::Above;
    else if(side==Placement::Left&&left<size.width()+arrow+gap&&right>left)side=Placement::Right;
    else if(side==Placement::Right&&right<size.width()+arrow+gap&&left>right)side=Placement::Left;
    const bool horizontal=side==Placement::Left||side==Placement::Right;
    size.setWidth(qBound(1,size.width(),qMax(1,screen.width()-(horizontal?arrow:0))));
    size.setHeight(qBound(1,size.height(),qMax(1,screen.height()-(horizontal?0:arrow))));
    QRect geometry(QPoint(),size+QSize(horizontal?arrow:0,horizontal?0:arrow));geometry.moveCenter(anchor.center());
    if(side==Placement::Above)geometry.moveBottom(anchor.top()-gap);
    if(side==Placement::Below)geometry.moveTop(anchor.bottom()+gap);
    if(side==Placement::Left)geometry.moveRight(anchor.left()-gap);
    if(side==Placement::Right)geometry.moveLeft(anchor.right()+gap);
    geometry.moveLeft(qBound(screen.left(),geometry.left(),qMax(screen.left(),screen.right()-geometry.width()+1)));
    geometry.moveTop(qBound(screen.top(),geometry.top(),qMax(screen.top(),screen.bottom()-geometry.height()+1)));
    QRect body(QPoint(),size);
    if(side==Placement::Right)body.translate(arrow,0);
    if(side==Placement::Below)body.translate(0,arrow);
    const int x=qBound(qMin(Theme::dp(14),body.width()/2),anchor.center().x()-geometry.left(),qMax(body.width()/2,body.width()-Theme::dp(14)));
    const int y=qBound(qMin(Theme::dp(14),body.height()/2),anchor.center().y()-geometry.top(),qMax(body.height()/2,body.height()-Theme::dp(14)));
    const QPoint tip=horizontal?QPoint(side==Placement::Right?0:geometry.width(),y):QPoint(x,side==Placement::Below?0:geometry.height());
    return {geometry,body,tip,side};
}

QPainterPath AppToolTip::outline(const Layout &layout){
    const QRectF body(layout.body);
    const qreal l=body.left(),r=body.right(),t=body.top(),b=body.bottom();
    const qreal radius=qMin(qreal(Theme::dp(6)),qMin(body.width(),body.height())/2);
    const qreal a=Theme::dp(8),x=layout.arrow.x(),y=layout.arrow.y();
    QPainterPath path;path.moveTo(l+radius,t);
    if(layout.placement==Placement::Below){path.lineTo(x-a,t);path.lineTo(x,y);path.lineTo(x+a,t);}
    path.lineTo(r-radius,t);path.quadTo(r,t,r,t+radius);
    if(layout.placement==Placement::Left){path.lineTo(r,y-a);path.lineTo(x,y);path.lineTo(r,y+a);}
    path.lineTo(r,b-radius);path.quadTo(r,b,r-radius,b);
    if(layout.placement==Placement::Above){path.lineTo(x+a,b);path.lineTo(x,y);path.lineTo(x-a,b);}
    path.lineTo(l+radius,b);path.quadTo(l,b,l,b-radius);
    if(layout.placement==Placement::Right){path.lineTo(l,y+a);path.lineTo(x,y);path.lineTo(l,y-a);}
    path.lineTo(l,t+radius);path.quadTo(l,t,l+radius,t);path.closeSubpath();return path;
}

namespace {
constexpr int textFlags=Qt::AlignLeft|Qt::AlignVCenter|Qt::TextWordWrap|Qt::TextWrapAnywhere;
class HoverTip final : public QWidget {
public:
    HoverTip(QWidget *source,const QString &text,const QRect &anchor,AppToolTip::Placement preferred)
        :QWidget(nullptr,Qt::ToolTip){
        setObjectName("sharedHoverTip");PopupSurface::prepare(this,PopupSurface::Input::Passive);
        setProperty("sharedToolTip",true);setFont(Theme::font(Theme::bodyFontPixels()));
        refresh(source,text,anchor,preferred);
    }
    void refresh(QWidget *source,const QString &text,const QRect &anchor,AppToolTip::Placement preferred){
        const auto currentFont=Theme::font(Theme::bodyFontPixels());setFont(currentFont);
        if(m_text==text&&m_anchor==anchor&&m_preferred==preferred&&m_measuredFont==currentFont&&m_measuredScale==Theme::scalePercent())return;
        m_measuredFont=currentFont;m_measuredScale=Theme::scalePercent();
        m_anchor=anchor;m_preferred=preferred;
        m_text=text;setAccessibleName(text);
        const int margin=Theme::tipShadowMargin();
        const auto screen=source->screen()->availableGeometry().adjusted(margin,margin,-margin,-margin);
        int width=qMin(Theme::dp(360),qMax(1,screen.width()-Theme::dp(40)));
        if(preferred==AppToolTip::Placement::Left||preferred==AppToolTip::Placement::Right){
            const int room=qMax(anchor.left()-screen.left(),screen.right()-anchor.right());
            if(room<Theme::dp(80))preferred=AppToolTip::Placement::Auto;
            else width=qMin(width,qMax(1,room-Theme::dp(43)));
        }
        const int natural=qCeil(QFontMetricsF(currentFont,this).horizontalAdvance(text))+1;
        const int content=qBound(qMin(Theme::dp(100),width),natural,width);
        m_textLayout.setText(QString(text).replace('\n',QChar::LineSeparator));m_textLayout.setFont(currentFont);
        QTextOption option;option.setWrapMode(natural<=content?QTextOption::NoWrap:QTextOption::WrapAtWordBoundaryOrAnywhere);m_textLayout.setTextOption(option);
        m_textLayout.beginLayout();qreal height=0;int lines=0;
        while(height<screen.height()-Theme::dp(40)){
            auto line=m_textLayout.createLine();if(!line.isValid())break;
            line.setLineWidth(content);line.setPosition(QPointF(0,height));height+=line.height();++lines;
        }
        m_textLayout.endLayout();
        m_layout=AppToolTip::layout(anchor,QSize(content+Theme::dp(20),qCeil(height)+Theme::dp(14)),screen,preferred);
        m_layout.body.translate(margin,margin);m_layout.arrow+=QPoint(margin,margin);
        m_layout.geometry.adjust(-margin,-margin,margin,margin);
        setProperty("toolTipBody",m_layout.body);setProperty("toolTipArrow",m_layout.arrow);
        PopupSurface::clipOutlineWithoutCompositor(this,AppToolTip::outline(m_layout));
        setProperty("toolTipResolvedPlacement",int(m_layout.placement));setGeometry(m_layout.geometry);update();
        setProperty("toolTipTextLineCount",lines);setProperty("toolTipTextHeight",qCeil(height));
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        PopupSurface::paintShadow(p,m_layout.body,Theme::dp(6),Theme::tipShadowStrength());
        PixelPaint::outlinedPath(p,AppToolTip::outline(m_layout),Theme::surface,Theme::outerOutlineColor());
        p.setPen(Theme::text);p.setFont(font());
        p.save();p.setClipRect(m_layout.body);m_textLayout.draw(&p,m_layout.body.topLeft()+QPoint(Theme::dp(10),Theme::dp(7)));p.restore();
    }
private:
    QString m_text;AppToolTip::Layout m_layout;QRect m_anchor;
    QTextLayout m_textLayout;QFont m_measuredFont;int m_measuredScale=0;
    AppToolTip::Placement m_preferred=AppToolTip::Placement::Auto;
};
class Controller final : public QObject {
public:
    Controller():QObject(qApp),m_delay(this){
        setObjectName("sharedToolTipController");qApp->installEventFilter(this);m_delay.setSingleShot(true);
        connect(&m_delay,&QTimer::timeout,this,[this]{
            const auto source=m_pending;const auto text=m_pendingText;const auto anchor=m_pendingAnchor;const auto placement=m_pendingPlacement;
            show(source,text,anchor,placement);
        });
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{hide();});
    }
    void hide(){m_delay.stop();m_pending=nullptr;m_pendingText.clear();m_pendingAnchor={};
        disconnect(m_destroyed);delete m_tip.data();m_tip=nullptr;m_source=nullptr;}
    void show(QWidget *source,const QString &text,QRect anchor,AppToolTip::Placement preferred){
        // 禁用控件也要能看提示：置灰原因就写在 tooltip 里，禁了还不给看
        // 等于没写。可见性照查，启用状态不查。
        if(!source||!source->isVisible()||text.isEmpty()){hide();return;}
        if(!anchor.isValid())anchor=source->rect();
        const QRect global(source->mapToGlobal(anchor.topLeft()),anchor.size());
        if(m_source==source&&m_tip){m_anchor=global;m_tip->refresh(source,text,global,preferred);return;}
        hide();m_source=source;m_anchor=global;
        m_destroyed=connect(source,&QObject::destroyed,this,[this]{hide();});
        m_tip=new HoverTip(source,text,m_anchor,preferred);m_tip->show();
    }
    void refreshGeometry(QWidget *source){
        if(!source||(m_pending!=source&&m_source!=source))return;
        const auto *provider=dynamic_cast<const ToolTipTarget *>(source);if(!provider)return;
        QString text;QRect anchor;
        if(!provider->toolTipTarget(source->mapFromGlobal(PopupSurface::pointerPosition()),text,anchor)){hide();return;}
        if(m_pending==source){m_pendingAnchor=anchor;m_pendingText=text;}
        if(m_source==source&&m_tip){m_anchor=QRect(source->mapToGlobal(anchor.topLeft()),anchor.size());m_tip->refresh(source,text,m_anchor,m_pendingPlacement);}
    }
protected:
    void request(QWidget *source,QPoint point){
        // 禁用控件收不到 Enter/MouseMove，事件落在父控件上：先找指针下
        // 最深的子控件，是禁用且带 tooltip 的就按它出提示（置灰原因）。
        if(source->toolTip().isEmpty()){
            // 禁用控件可能被透明覆盖层盖住，childAt 只走到覆盖层。
            // 递归找指针下禁用且带 tooltip 的后代（面积最小的那个，
            // 免得选中外层容器）。
            const QPoint global=source->mapToGlobal(point);
            QWidget *best=nullptr;
            const std::function<void(QWidget *)> walk=[&](QWidget *w){
                for(QWidget *child:w->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly)){
                    if(!child->isVisible())continue;
                    const QRect r(child->mapToGlobal(QPoint(0,0)),child->size());
                    if(r.contains(global)&&!child->isEnabled()&&!child->toolTip().isEmpty()&&
                       (!best||child->width()*child->height()<best->width()*best->height()))
                        best=child;
                    walk(child);
                }
            };
            // 事件可能落在覆盖层上，按钮不在它子树里：从整个窗口找。
            walk(source->window());
            if(best){point=best->mapFromGlobal(global);source=best;}
        }
        QString text=source->toolTip();QRect anchor=source->rect();
        if(const auto *provider=dynamic_cast<const ToolTipTarget *>(source)){
            if(!provider->toolTipTarget(point,text,anchor)){hide();return;}
        }
        // Persistent row editors may cover the viewport without owning a hint.
        // Resolve their model hint through the same view, not a second tooltip.
        if(text.isEmpty()&&!qobject_cast<QAbstractButton *>(source)&&!qobject_cast<QLineEdit *>(source)){
            for(auto *parent=source->parentWidget();parent;parent=parent->parentWidget()){
                auto *view=qobject_cast<QAbstractItemView *>(parent);
                if(!view||!view->viewport()->isAncestorOf(source))continue;
                const auto index=view->indexAt(source->mapTo(view->viewport(),point));
                text=index.data(Qt::ToolTipRole).toString();
                if(index.isValid()){const auto row=view->visualRect(index);anchor=QRect(source->mapFrom(view->viewport(),row.topLeft()),row.size());}
                break;
            }
        }
        if(auto *view=qobject_cast<QAbstractItemView *>(source->parentWidget());view&&source==view->viewport()){
            const auto index=view->indexAt(point);text=index.data(Qt::ToolTipRole).toString();anchor=view->visualRect(index);
        }else if(auto *choice=qobject_cast<QComboBox *>(source)){
            const QString selected=choice->currentData(Qt::ToolTipRole).toString();
            if(!selected.isEmpty())text=selected;
        }else if(auto *menu=qobject_cast<QMenu *>(source);menu&&menu->toolTipsVisible()){
            if(auto *action=menu->actionAt(point)){
                text=action->toolTip()==action->text()?QString():action->toolTip();anchor=menu->actionGeometry(action);
            }
        }
        if(text.isEmpty()||!source->isVisible()){hide();return;}
        using P=AppToolTip::Placement;const auto position=source->property("toolTipPlacement").toString();
        const auto placement=position=="right"?P::Right:position=="left"?P::Left:position=="below"?P::Below:P::Auto;
        if(m_source==source&&m_tip&&m_anchor==QRect(source->mapToGlobal(anchor.topLeft()),anchor.size())){
            m_tip->refresh(source,text,m_anchor,placement);return;
        }
        if(m_pending==source&&m_pendingAnchor==anchor){m_pendingText=text;return;}
        hide();m_pending=source;m_pendingText=text;m_pendingAnchor=anchor;m_pendingPlacement=placement;
        m_destroyed=connect(source,&QObject::destroyed,this,[this]{hide();});
        // Intent timing starts on target entry, not Qt's later native-help event.
        m_delay.start(Theme::hoverTipDelayMs);
    }
    bool eventFilter(QObject *object,QEvent *event) override {
        auto *widget=qobject_cast<QWidget *>(object);
        if(event->type()==QEvent::ToolTip&&widget){
            const auto global=PopupSurface::pointerPosition();const auto point=widget->mapFromGlobal(global);
            if(PopupSurface::acceptsPointer(widget,global)&&widget->rect().contains(point))request(widget,point);
            event->accept();return true;
        }
        auto *active=m_pending?m_pending.data():m_source.data();
        if(widget&&(event->type()==QEvent::Enter||event->type()==QEvent::MouseMove)&&
            !(active&&widget!=active&&widget->isAncestorOf(active))){
            if(event->type()==QEvent::Enter){
                const auto global=PopupSurface::pointerPositionForEvent(event);const auto point=widget->mapFromGlobal(global);
                if(PopupSurface::acceptsPointer(widget,global)&&widget->rect().contains(point))request(widget,point);
            }
            else if(static_cast<QMouseEvent *>(event)->buttons()==Qt::NoButton){
                const auto global=PopupSurface::pointerPositionForEvent(event);
                const auto point=widget->mapFromGlobal(global);
                if(PopupSurface::acceptsPointer(widget,global)&&widget->rect().contains(point))request(widget,point);
            }
        }
        active=m_pending?m_pending.data():m_source.data();
        if(!active)return false;
        const QRect activeAnchor=m_pending?QRect(active->mapToGlobal(m_pendingAnchor.topLeft()),m_pendingAnchor.size()):m_anchor;
        if(event->type()==QEvent::MouseMove&&!activeAnchor.contains(static_cast<QMouseEvent *>(event)->globalPosition().toPoint()))hide();
        else if(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::Wheel||event->type()==QEvent::KeyPress)hide();
        else if(widget&&(widget==active||widget->isAncestorOf(active))&&
            (event->type()==QEvent::Hide||event->type()==QEvent::Move||event->type()==QEvent::Resize||event->type()==QEvent::WindowDeactivate||event->type()==QEvent::Leave))hide();
        return false;
    }
private:
    QPointer<HoverTip> m_tip;QPointer<QWidget> m_source;QRect m_anchor;
    QMetaObject::Connection m_destroyed;
    QTimer m_delay;
    QPointer<QWidget> m_pending;
    QString m_pendingText;
    QRect m_pendingAnchor;
    AppToolTip::Placement m_pendingPlacement=AppToolTip::Placement::Auto;
};
Controller *controller(bool create=true){static QPointer<Controller> instance;if(!instance&&create)instance=new Controller;return instance;}
}
void AppToolTip::install(){controller();}
void AppToolTip::show(QWidget *source,const QString &text,QRect anchor,Placement preferred){controller()->show(source,text,anchor,preferred);}
void AppToolTip::hide(){if(auto *existing=controller(false))existing->hide();}
void AppToolTip::targetGeometryChanged(QWidget *source){controller()->refreshGeometry(source);}
