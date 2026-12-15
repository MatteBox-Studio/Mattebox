#include "option_select.h"
#include "app_menu.h"
#include "popup_surface.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include "../theme/icons.h"
#include <QPainter>
#include <QHideEvent>
#include <QAbstractItemModel>
namespace {
constexpr int textLeadingInset=10,textTrailingInset=30;
}
OptionSelect::OptionSelect(QWidget *parent):QComboBox(parent){
    setFocusPolicy(Qt::StrongFocus);
    PopupSurface::trackInputOutline(this);
    const auto metrics=[this]{setFont(Theme::font(Theme::settingsFontPixels()));setMinimumHeight(Theme::actionHeight());updateGeometry();update();};
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics();
    setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
}
OptionSelect::~OptionSelect(){
    if(m_menu){m_menu->disconnect(this);delete m_menu.data();}
}
QSize OptionSelect::sizeHint() const{
    int width=fontMetrics().horizontalAdvance(placeholderText());for(int i=0;i<count();++i)width=qMax(width,fontMetrics().horizontalAdvance(itemText(i)));
    return QSize(width+Theme::dp(textLeadingInset+textTrailingInset+Theme::controlSpacing),Theme::actionHeight());
}
void OptionSelect::showPopup(){
    if(m_menu)return;
    if(count()==0){
        QComboBox::hidePopup();
        return;
    }
    auto *menu=new AppMenu(this);menu->setToggleAnchor(this);m_menu=menu;update();
    connect(menu,&QMenu::aboutToHide,this,[this,menu]{
        if(m_menu==menu){m_menu.clear();PopupSurface::reconcileAnchorHover(this);QComboBox::hidePopup();update();}
        menu->deleteLater();
    });
    for(int index=0;index<count();++index){
        auto *action=menu->addAction(itemText(index));action->setCheckable(true);action->setChecked(index==currentIndex());
        const QString tip=itemData(index,Qt::ToolTipRole).toString();
        if(!tip.isEmpty()){action->setToolTip(tip);menu->setToolTipsVisible(true);}
        action->setEnabled(model()->flags(model()->index(index,modelColumn(),rootModelIndex())).testFlag(Qt::ItemIsEnabled));
        connect(action,&QAction::triggered,this,[this,index]{
            QPointer<OptionSelect> alive(this);
            setCurrentIndex(index);
            if(alive)emit activated(index);
        });
    }
    menu->popup(mapToGlobal(QPoint(0,height())));
}
void OptionSelect::hidePopup(){
    if(m_menu)m_menu->close();
    else QComboBox::hidePopup();
}
void OptionSelect::hideEvent(QHideEvent *event){
    hidePopup();QComboBox::hideEvent(event);
}
void OptionSelect::paintEvent(QPaintEvent *){
    QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
    if(!isEnabled())painter.setOpacity(.42);
    painter.setFont(font());
    if(m_onInteractiveRow){paintField(painter,rect(),currentIndex()<0?placeholderText():currentText(),PopupSurface::pointerOver(this)||m_menu,hasFocus(),true);return;}
    PixelPaint::roundedSurface(painter,QRectF(rect()),Theme::actionRadius(),
        PopupSurface::pointerOver(this)||m_menu?Theme::buttonHoverColor():Theme::inputFillColor(),hasFocus()?Theme::accent:Theme::inputOutlineColor(PopupSurface::inputOutlineProgress(this)));
    painter.setPen(Theme::text);
    painter.drawText(rect().adjusted(Theme::dp(textLeadingInset),0,-Theme::dp(textTrailingInset),0),Qt::AlignVCenter,currentIndex()<0?placeholderText():currentText());
    Icons::paint(painter,QRectF(width()-Theme::dp(24),(height()-Theme::dp(16))/2.,Theme::dp(16),Theme::dp(16)),"chevron",Theme::text);
}
void OptionSelect::paintField(QPainter &painter,const QRectF &rect,const QString &text,bool hovered,bool focused,bool transparent){
    PixelPaint::roundedSurface(painter,rect,Theme::actionRadius(),transparent?QColor(Qt::transparent):hovered?Theme::buttonHoverColor():Theme::inputFillColor(),focused?Theme::accent:Theme::inputOutlineColor());
    painter.setPen(Theme::text);
    const auto field=rect.adjusted(Theme::dp(textLeadingInset),0,-Theme::dp(textTrailingInset),0);
    painter.drawText(field,Qt::AlignVCenter|Qt::AlignLeft,painter.fontMetrics().elidedText(text,Qt::ElideRight,qMax(0,qRound(field.width()))));
    Icons::paint(painter,QRectF(rect.right()-Theme::dp(24),rect.center().y()-Theme::dp(8),Theme::dp(16),Theme::dp(16)),"chevron",Theme::text);
}
