#include "icon_gallery.h"
#include "pointer_input.h"
#include "wrap_layout.h"
#include "app_toast.h"
#include "../theme/icons.h"
#include "../theme/raster_icons.h"
#include "../theme/pixel_paint.h"
#include "../theme/theme_appearance.h"
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QScrollArea>

namespace {
// Layout records only: no per-icon widgets, handlers, images or hidden controls.
class IconItem final : public QLayoutItem {
public:
    QSize sizeHint() const override{return {Theme::dp(Theme::galleryItemWidth),Theme::actionHeight()};}
    QSize minimumSize() const override{return sizeHint();}
    QSize maximumSize() const override{return sizeHint();}
    Qt::Orientations expandingDirections() const override{return {};}
    void setGeometry(const QRect &rect) override{m_rect=rect;}
    QRect geometry() const override{return m_rect;}
    bool isEmpty() const override{return false;}
private:
    QRect m_rect;
};
}
IconGallery::IconGallery(QWidget *parent):QWidget(parent),m_names(Icons::names()),
    m_flow(new WrapLayout(this,WrapLayout::Purpose::Gallery)){
    PointerInput::bindCancellation(this,[this]{m_pressed=-1;});
    setProperty("scaleManaged",true);setFocusPolicy(Qt::StrongFocus);setMouseTracking(true);
    QSizePolicy policy(QSizePolicy::Expanding,QSizePolicy::Preferred);policy.setHeightForWidth(true);setSizePolicy(policy);
    for(int i=0;i<count();++i)m_flow->addItem(new IconItem);
    const auto refresh=[this]{m_flow->invalidate();updateGeometry();update();};
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,refresh);
    connect(ThemeAppearance::instance(),&ThemeAppearance::changed,this,[this]{update();});
}
QRect IconGallery::itemRect(int index) const{
    auto *item=m_flow->itemAt(index);return item?item->geometry():QRect();
}
int IconGallery::hit(QPoint point) const{
    for(int i=0;i<count();++i)if(itemRect(i).contains(point))return i;
    return -1;
}
void IconGallery::paintEvent(QPaintEvent *event){
    QPainter p(this);p.setClipRegion(event->region());p.setFont(Theme::font(Theme::settingsFontPixels()));
    const int extent=Theme::actionHeight()-Theme::dp(Theme::controlSpacing),padding=Theme::dp(Theme::buttonPadding);
    for(int i=0;i<count();++i){
        const QRect row=itemRect(i);if(!event->region().intersects(row))continue;
        PixelPaint::menuRow(p,row,false,i==m_hover||(hasFocus()&&i==m_current));
        const bool rtl=layoutDirection()==Qt::RightToLeft;
        const QRectF icon(rtl?row.right()-padding-extent+1:row.left()+padding,
                          row.top()+(row.height()-extent)/2,extent,extent);
        const QString &name=m_names[i];
        if(name.endsWith("-artwork"))Icons::file(p,icon,name=="folder-artwork",name=="archive-artwork"?"sample.zip":"sample.txt",this);
        else if(QFile::exists(":/ui_runtime/resources/icons/ui/light/"+name+".png")){
            const auto image=RasterIcons::pixmap(name,Theme::dark,extent,devicePixelRatioF(),this);
            p.drawPixmap(icon,image,QRectF(image.rect()));
        }else Icons::paint(p,icon,name,Theme::text,this);
        QRect textRect=row.adjusted(padding,0,-padding,0);
        const int reserve=extent+Theme::dp(Theme::iconTextSpacing);
        if(rtl)textRect.adjust(0,0,-reserve,0);else textRect.adjust(reserve,0,0,0);
        p.setPen(Theme::text);p.drawText(textRect,(rtl?Qt::AlignRight:Qt::AlignLeft)|Qt::AlignVCenter,name);
    }
}
void IconGallery::mousePressEvent(QMouseEvent *event){
    if(event->button()==Qt::LeftButton){m_pressed=hit(event->position().toPoint());
        if(m_pressed>=0){m_current=m_pressed;setFocus(Qt::MouseFocusReason);update();event->accept();return;}}
    QWidget::mousePressEvent(event);
}
void IconGallery::mouseReleaseEvent(QMouseEvent *event){
    if(event->button()==Qt::LeftButton){const int pressed=m_pressed;m_pressed=-1;
        if(pressed>=0&&pressed==hit(event->position().toPoint())){copyName(pressed);event->accept();return;}}
    QWidget::mouseReleaseEvent(event);
}
void IconGallery::mouseMoveEvent(QMouseEvent *event){
    const int next=hit(event->position().toPoint());
    if(next!=m_hover){const int old=m_hover;m_hover=next;update(itemRect(old));update(itemRect(next));}
    setCursor(next>=0?Qt::PointingHandCursor:Qt::ArrowCursor);QWidget::mouseMoveEvent(event);
}
void IconGallery::leaveEvent(QEvent *event){const int old=m_hover;m_hover=-1;update(itemRect(old));QWidget::leaveEvent(event);}
void IconGallery::copyName(int index){
    if(index<0||index>=count())return;
    const QString &name=m_names[index];QApplication::clipboard()->setText(name);
    AppToast::show(this,QString::fromUtf16(u"\u5df2\u590d\u5236\u56fe\u6807\u540d\u79f0\uff1a")+name,AppToast::Level::Success);
}
void IconGallery::keyPressEvent(QKeyEvent *event){
    if(event->key()==Qt::Key_Return||event->key()==Qt::Key_Enter||event->key()==Qt::Key_Space){copyName(m_current);event->accept();return;}
    int step=0;
    if(event->key()==Qt::Key_Left||event->key()==Qt::Key_Up)step=-1;
    if(event->key()==Qt::Key_Right||event->key()==Qt::Key_Down)step=1;
    if(step){m_current=qBound(0,m_current+step,count()-1);update();
        for(auto *ancestor=parentWidget();ancestor;ancestor=ancestor->parentWidget())if(auto *area=qobject_cast<QScrollArea *>(ancestor)){
            const QPoint point=mapTo(area->widget(),itemRect(m_current).center());area->ensureVisible(point.x(),point.y());break;}
        event->accept();return;}
    QWidget::keyPressEvent(event);
}
