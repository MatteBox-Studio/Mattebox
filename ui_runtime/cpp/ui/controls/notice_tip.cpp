#include "notice_tip.h"
#include "app_tool_tip.h"
#include "action_button.h"
#include "popup_surface.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QApplication>
#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QTimer>

namespace {
class NoticeBubble final : public QWidget {
public:
    NoticeBubble(QWidget *anchor,NoticeTip *owner):QWidget(anchor->window(),Qt::Tool|Qt::WindowDoesNotAcceptFocus),m_owner(owner){
        setObjectName("sharedNoticeTip");PopupSurface::prepare(this);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }
    void refresh(const QRect &anchor,const QRect &available,const QString &text,AppToolTip::Placement placement,bool dismissible,bool informational){
        m_informational=informational;
        const bool passThrough=informational&&!dismissible;
        setAttribute(Qt::WA_TransparentForMouseEvents,passThrough);
        if(windowFlags().testFlag(Qt::WindowTransparentForInput)!=passThrough)setWindowFlag(Qt::WindowTransparentForInput,passThrough);
        if(dismissible&&!m_close){
            m_closeAction=new QAction(this);m_closeAction->setToolTip(QString::fromUtf16(u"\u5173\u95ed\u63d0\u793a"));
            m_close=new ActionButton(m_closeAction,"close-action",0,this,ActionButton::Appearance::Danger,ActionButton::Density::Caption);m_close->setObjectName("noticeTipClose");
            connect(m_closeAction,&QAction::triggered,m_owner,[owner=m_owner]{owner->dismissFor(60*60*1000);});
        }else if(!dismissible&&m_close){delete m_close;m_close=nullptr;delete m_closeAction;m_closeAction=nullptr;}
        m_text=text;setAccessibleName(text);setFont(Theme::font(Theme::bodyFontPixels()));
        const int margin=Theme::tipShadowMargin(),leading=Theme::dp(10),gap=Theme::dp(4),trailing=gap;
        // Full-width punctuation has invisible trailing advance. Align to its
        // ink edge; retain the complete text rectangle so native shaping is intact.
        const int inkWidth=qMax(0,fontMetrics().tightBoundingRect(text).right()+1);
        if(m_close)m_close->setPalette(Theme::palette(m_close));
        const QSize body(inkWidth+leading+(m_close?gap+m_close->width()+trailing:leading),qMax(fontMetrics().height()+Theme::dp(14),Theme::dp(34)));
        m_layout=AppToolTip::layout(anchor,body,
            available.adjusted(margin,margin,-margin,-margin),placement);
        m_layout.body.translate(margin,margin);m_layout.arrow+=QPoint(margin,margin);
        m_layout.geometry.adjust(-margin,-margin,margin,margin);setGeometry(m_layout.geometry);
        if(m_close){m_close->move(m_layout.body.right()-trailing-m_close->width()+1,m_layout.body.top()+(m_layout.body.height()-m_close->height())/2);m_close->show();}
        m_textRect=QRect(m_layout.body.left()+leading,m_layout.body.top(),fontMetrics().horizontalAdvance(text),m_layout.body.height());
        setProperty("noticeBody",m_layout.body);setProperty("noticeText",m_textRect);setProperty("noticePlacement",int(m_layout.placement));
        PopupSurface::clipOutlineWithoutCompositor(this,AppToolTip::outline(m_layout));update();
    }
protected:
    void paintEvent(QPaintEvent *) override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        PopupSurface::paintShadow(p,m_layout.body,Theme::dp(6),Theme::tipShadowStrength());
        PixelPaint::outlinedPath(p,AppToolTip::outline(m_layout),m_informational?Theme::surface:Theme::dangerColor(),m_informational?Theme::outerOutlineColor():QColor(255,255,255,199));
        p.setFont(font());p.setPen(m_informational?Theme::text:QColor(Qt::white));
        p.drawText(m_textRect,Qt::AlignVCenter|Qt::AlignLeft,m_text);
    }
    void mouseReleaseEvent(QMouseEvent *event) override{
        if(event->button()==Qt::LeftButton&&m_layout.body.contains(event->position().toPoint()))emit m_owner->activated();
    }
private:
    NoticeTip *m_owner;
    ActionButton *m_close=nullptr;
    QAction *m_closeAction=nullptr;
    bool m_informational=false;
    AppToolTip::Layout m_layout;
    QRect m_textRect;
    QString m_text;
};
}
NoticeTip::NoticeTip(QWidget *anchor):QObject(anchor),m_anchor(anchor),m_expiry(new QTimer(this)){
    setObjectName("sharedNoticeTipOwner");m_expiry->setSingleShot(true);
    connect(m_expiry,&QTimer::timeout,this,[this]{m_dismissedKey.clear();refresh();});
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{refresh();});
    qApp->installEventFilter(this);
}
NoticeTip::~NoticeTip(){delete m_bubble;}
QWidget *NoticeTip::bubble() const{return m_bubble.data();}
void NoticeTip::setBoundaryAnchor(QWidget *boundary){m_boundary=boundary;refresh();}
void NoticeTip::setRequested(bool visible,const QString &key,const QString &text){
    m_requested=visible;m_key=key;m_text=text;refresh();
}
void NoticeTip::dismissFor(int milliseconds){m_dismissedKey=m_key;m_expiry->start(qMax(1,milliseconds));refresh();}
void NoticeTip::refresh(){
    auto *host=m_boundary&&m_boundary->parentWidget()?m_boundary->parentWidget():m_anchor.data();
    // The bubble is an owned, non-activating Tool window: native z-order moves
    // it behind another application together with its host. Application focus
    // is therefore not visibility state and must not destroy/recreate a live
    // notice every time the user switches windows.
    const bool show=m_requested&&m_anchor&&host&&PopupSurface::hasVisibleGeometry(host)&&
        (!m_expiry->isActive()||m_dismissedKey!=m_key);
    if(!show){if(m_bubble){m_bubble->hide();m_bubble->deleteLater();m_bubble.clear();}return;}
    if(!m_bubble)m_bubble=new NoticeBubble(m_anchor,this);
    const auto local=m_anchorRect.isValid()?m_anchorRect:m_anchor->rect();QRect anchor(m_anchor->mapToGlobal(local.topLeft()),local.size());
    if(m_boundary){
        const auto edge=m_boundary->isVisible()?m_boundary->mapToGlobal(QPoint(m_boundary->width(),0)):host->mapToGlobal(QPoint());
        anchor.setLeft(edge.x());anchor.setWidth(1);
    }
    auto available=host->screen()->availableGeometry();if(m_placementBounds&&m_placementBounds->isVisible())available=available.intersected(QRect(m_placementBounds->mapToGlobal(QPoint()),m_placementBounds->size()));
    static_cast<NoticeBubble *>(m_bubble.data())->refresh(anchor,available,m_text,m_placement,m_dismissible,m_informational);m_bubble->show();
}
bool NoticeTip::eventFilter(QObject *object,QEvent *event){
    auto *widget=qobject_cast<QWidget *>(object);
    if(widget&&m_anchor&&(widget==m_anchor||widget->isAncestorOf(m_anchor)))switch(event->type()){
    case QEvent::Show:case QEvent::Hide:case QEvent::Move:case QEvent::Resize:
    case QEvent::WindowStateChange:refresh();break;
    case QEvent::Paint:if(widget==m_anchor)refresh();break;
    default:break;
    }
    return false;
}
