#include "title_bar.h"
#include "../ui/theme/theme.h"
#include "../ui/theme/localized_text.h"
#include "../ui/theme/pixel_paint.h"
#include "../ui/theme/raster_icons.h"
#include "../ui/controls/separator.h"
#include <QTimer>
#include "../ui/controls/popup_surface.h"
#include <QAbstractButton>
#include <QAction>
#include <QCursor>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QPainter>
#include <QPixmapCache>
#include <QApplication>
#include <QMouseEvent>
#include <QEnterEvent>
#include <QContextMenuEvent>
#include <QVariantAnimation>
#include <QScopedValueRollback>
#include <cmath>
#include <QMenu>
#include <QWindow>
#include <algorithm>

namespace {
int captionIconSize(){return Theme::chromeIconSize();}
int captionButtonSize(){return Theme::chromeButtonSize();}
QPixmap captionIcon(const QString &name,bool dark,qreal dpr) {
    return RasterIcons::pixmap(name,dark,captionIconSize(),dpr);
}
class CaptionSeparator final : public Separator {
public:
    explicit CaptionSeparator(QWidget *parent,int width=12):Separator(Qt::Vertical,parent){
        const auto metrics=[this,width](int){setFixedSize(Theme::dp(width),Theme::headerResizeGripHeight());};
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics(Theme::scalePercent());
    }
};
class CaptionButton final : public QAbstractButton {
public:
    CaptionButton(const QString &kind,QWidget *parent):QAbstractButton(parent),m_kind(kind){
        const auto metrics=[this](int){setFixedSize(captionButtonSize(),captionButtonSize());update();};
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics(Theme::scalePercent());setFocusPolicy(Qt::StrongFocus);
        setObjectName(kind+"WindowButton");setAccessibleName(UiText::text(kind));
        if(kind!="Minimize"&&kind!="Maximize"&&kind!="Close")setToolTip(UiText::text(kind));
        PopupSurface::trackHover(this);
    }
    QString m_kind;
    bool restored=false;
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const bool hovered=PopupSurface::pointerOver(this,QCursor::pos());
        if(hovered||isDown()){
            PixelPaint::roundedSurface(p,QRectF(rect()),6,
                m_kind=="Close"?QColor("#c42b1c"):(isDown()?Theme::buttonPressedColor():Theme::buttonHoverColor()));
        }
        QString name=m_kind.toLower();
        if(m_kind=="Maximize"&&restored)name="restore";
        if(m_kind=="Pin"&&isChecked())name="pin-filled";
        if(m_kind=="Theme")name=Theme::dark?"sun":"moon";
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QPointF center=QRectF(rect()).center();
        const QSizeF size(captionIconSize(),captionIconSize());
        const QRect target=QRectF(center-QPointF(size.width()/2,size.height()/2),size).toAlignedRect();
        if(m_kind=="Command")icon().paint(&p,target,Qt::AlignCenter,isEnabled()?QIcon::Normal:QIcon::Disabled);
        else {
            const auto pixmap=captionIcon(name,Theme::dark||(m_kind=="Close"&&hovered),devicePixelRatioF());
            if(!pixmap.isNull()){
                p.drawPixmap(QRectF(center-QPointF(size.width()/2,size.height()/2),size),pixmap,QRectF(pixmap.rect()));
            }
            // 第 4 轮：图标文件缺失时不再画矢量兜底字形（CC 说那不是模板图标，
            // 看着不协调）。图标文件在上游私有仓库 cc-silence/CRoundedFrame-cc
            // 里，公开访问返回 404，本地也没有副本，ui_runtime/resources/icons/ui/
            // 两个目录还是空的——标题栏按钮暂时没有图标（悬停底色还在，功能不变），
            // 等拿到模板图标文件放进这两个目录就自动恢复。不要再画新的兜底字形。
        }
        if(hasFocus()&&window()->testAttribute(Qt::WA_KeyboardFocusChange)){
            PixelPaint::roundedSurface(p,QRectF(rect()).adjusted(1,1,-1,-1),6,Qt::transparent,Theme::accent);
        }
    }
};
}
TitleBar::TitleBar(QWidget *parent):QWidget(parent){
    setObjectName("sharedTitleBar");setFixedHeight(Theme::chromeHeight());
    auto *layout=new QHBoxLayout(this);layout->setContentsMargins(14,0,5,0);layout->setSpacing(Theme::dp(Theme::captionButtonSpacing));
    auto *windowCommands=new QHBoxLayout;
    windowCommands->setContentsMargins(0,0,0,0);
    m_center=new QWidget(this);m_center->setObjectName("captionCenter");
    m_centerLayout=new QHBoxLayout(m_center);m_centerLayout->setContentsMargins(0,0,0,0);m_centerLayout->setSpacing(0);
    m_auxGroup=new QWidget(m_center);m_auxGroup->setObjectName("captionAuxiliaryContent");
    m_auxLayout=new QHBoxLayout(m_auxGroup);m_auxLayout->setContentsMargins(0,0,0,0);m_auxLayout->setSpacing(Theme::dp(Theme::captionButtonSpacing));m_auxLayout->setSizeConstraint(QLayout::SetNoConstraint);
    m_auxGroup->installEventFilter(this);
    m_title=new QLabel(m_auxGroup);m_title->setObjectName("captionTitle");m_title->setFont(Theme::font(Theme::bodyFontPixels()));
    m_title->setProperty("themeTextRole","caption");m_title->setPalette(Theme::palette(m_title));
    const auto metrics=[this,layout,windowCommands](int){
        setFixedHeight(Theme::chromeHeight());
        layout->setContentsMargins(Theme::dp(14),0,Theme::dp(5),0);layout->setSpacing(Theme::dp(Theme::captionButtonSpacing));
        m_title->setFont(Theme::font(Theme::bodyFontPixels()));
        m_auxLayout->setSpacing(Theme::dp(Theme::captionButtonSpacing));
        windowCommands->setSpacing(Theme::dp(2));
        if(m_revealHandle)m_revealHandle->setFixedSize(Theme::dp(18),height());
        refreshAuxiliaryReveal(false);
    };
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics(Theme::scalePercent());
    m_title->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);m_auxLayout->addWidget(m_title,1);
    m_centerLayout->addWidget(m_auxGroup,1);m_centerLayout->addStretch(0);m_commandStretch=m_centerLayout->itemAt(1)->spacerItem();
    layout->addWidget(m_center,1);
    themeButton=new CaptionButton("Theme",this);themeButton->setToolTip(UiText::text("Switch theme"));
    paletteButton=new CaptionButton("Palette",this);
    pinButton=new CaptionButton("Pin",this);pinButton->setCheckable(true);
    minimizeButton=new CaptionButton("Minimize",this);
    maximizeButton=new CaptionButton("Maximize",this);
    closeButton=new CaptionButton("Close",this);
    // 标题栏按钮的中文提示（CC 2026-12-10：第 3 轮）：以前最小化/
    // 最大化/关闭三个按钮根本没 tooltip，鼠标放上去不知道是干嘛的。
    themeButton->setToolTip(tr("切换主题（深色 / 浅色）"));
    paletteButton->setToolTip(tr("主题颜色"));
    pinButton->setToolTip(tr("固定窗口（置顶）"));
    minimizeButton->setToolTip(tr("最小化"));
    maximizeButton->setToolTip(tr("最大化 / 还原"));
    closeButton->setToolTip(tr("关闭"));
    for(auto *button:{paletteButton,themeButton,pinButton,minimizeButton,maximizeButton,closeButton}){
        if(button==minimizeButton){
            auto *separator=new CaptionSeparator(this,8);
            separator->setObjectName("captionWindowControlDivider");
            windowCommands->addWidget(separator,0,Qt::AlignVCenter);
        }
        windowCommands->addWidget(button,0,Qt::AlignVCenter);
    }
    layout->addLayout(windowCommands);
    window()->installEventFilter(this);
    connect(qApp,&QApplication::focusChanged,this,[this]{if(m_tabsVisible)refreshAuxiliaryReveal();});
}
bool TitleBar::eventFilter(QObject *object,QEvent *event){
    if(object==window()&&(event->type()==QEvent::Hide||event->type()==QEvent::WindowDeactivate||event->type()==QEvent::WindowStateChange)){
        resetTransientState();m_pointerInWindow=false;m_handleDown=false;m_headerPressed=false;
        if(m_tabsVisible)refreshAuxiliaryReveal(false);
    }
    if(!m_tabsVisible||m_nativeInteractionActive)return QWidget::eventFilter(object,event);
    auto *widget=qobject_cast<QWidget *>(object);
    if((event->type()==QEvent::Show||event->type()==QEvent::Hide)&&widget&&qobject_cast<QMenu *>(widget)&&m_auxGroup->isAncestorOf(widget)){
        m_auxPopups.removeIf([widget](const QPointer<QWidget> &popup){return !popup||popup==widget;});
        if(event->type()==QEvent::Show&&m_auxPopups.size()<32)m_auxPopups.append(widget);
        refreshAuxiliaryReveal();
    }
    if(event->type()==QEvent::MouseMove||event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonRelease||event->type()==QEvent::Enter||event->type()==QEvent::Leave){
        if(m_pointerNeedsMotion&&event->type()!=QEvent::MouseMove&&event->type()!=QEvent::MouseButtonPress)
            return QWidget::eventFilter(object,event);
        m_pointerNeedsMotion=false;
        m_pointerGlobal=PopupSurface::pointerPositionForEvent(event);
        const auto *native=qobject_cast<QWindow *>(object);
        if(event->type()==QEvent::Leave){if(object==window()||(native&&native==window()->windowHandle())){m_pointerGlobal=PopupSurface::pointerPositionForWindowBoundary(event);m_pointerInWindow=window()->rect().contains(window()->mapFromGlobal(m_pointerGlobal));}}
        else if(event->type()!=QEvent::Enter||static_cast<QEnterEvent *>(event)->globalPosition().toPoint()==m_pointerGlobal)
            m_pointerInWindow=(widget&&widget->window()==window())||(native&&native==window()->windowHandle());
        emit pointerPositionChanged(m_pointerGlobal,m_pointerInWindow);
        if(event->type()==QEvent::MouseButtonPress&&m_pointerInWindow&&rect().contains(mapFromGlobal(m_pointerGlobal)))m_headerPressed=true;
        if(event->type()==QEvent::MouseButtonRelease)m_headerPressed=false;
        refreshAuxiliaryReveal();
    }
    if(object==m_auxGroup&&event->type()==QEvent::LayoutRequest)refreshAuxiliaryReveal();
    if(object==this&&event->type()==QEvent::Resize)refreshAuxiliaryReveal(false);
    if(object==m_revealHandle&&event->type()==QEvent::MouseButtonPress){
        auto *mouse=static_cast<QMouseEvent *>(event);if(mouse->button()==Qt::LeftButton){m_handleDown=true;m_handlePress=mouse->globalPosition();event->accept();return true;}
    }
    if(m_handleDown&&event->type()==QEvent::MouseMove){
        auto *mouse=static_cast<QMouseEvent *>(event);
        if((mouse->buttons()&Qt::LeftButton)&&Theme::titleDragThresholdExceeded(m_handlePress,mouse->globalPosition())){m_handleDown=false;m_headerPressed=false;emit windowMoveRequested(m_handlePress.toPoint());return true;}
    }
    if(event->type()==QEvent::MouseButtonRelease||event->type()==QEvent::UngrabMouse)m_handleDown=false;
    if(object==m_revealHandle&&event->type()==QEvent::MouseButtonDblClick&&static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton){emit windowMaximizeRequested();return true;}
    if(object==m_revealHandle&&event->type()==QEvent::ContextMenu){emit windowSystemMenuRequested(static_cast<QContextMenuEvent *>(event)->globalPos());return true;}
    return QWidget::eventFilter(object,event);
}
void TitleBar::resetTransientState(){
    // Native caption dispatch can hide a window before Qt delivers Leave/release.
    for(auto *button:findChildren<QAbstractButton *>()){
        button->setAttribute(Qt::WA_UnderMouse,false);button->setDown(false);button->update();
    }
}
void TitleBar::setNativeInteractionActive(bool active){
    if(m_nativeInteractionActive==active)return;
    m_nativeInteractionActive=active;
    if(m_revealDwell)m_revealDwell->stop();
    m_pointerInWindow=false;m_handleDown=false;m_headerPressed=false;
    m_pointerNeedsMotion=true;
    PopupSurface::setNativePointerOwner(window(),active);
    emit nativeInteractionChanged(active);
    if(active){
        resetTransientState();
        if(m_auxAnimation&&m_auxAnimation->state()==QAbstractAnimation::Running)m_auxAnimation->pause();
    }else if(m_auxAnimation&&m_auxAnimation->state()==QAbstractAnimation::Paused&&!m_auxCommandHeld&&m_auxPopups.isEmpty()){
        m_auxAnimation->resume();
    }
}
void TitleBar::setTitle(const QString &title){m_title->setText(title);m_title->setToolTip(title);refreshAuxiliaryReveal();}
void TitleBar::hideLeadingAuxiliaryContent(){
    if(m_auxiliaryHidden)return;
    auto *row=qobject_cast<QHBoxLayout *>(layout());const int end=row->count()-1;
    for(int i=0;i<end;++i)if(auto *widget=row->itemAt(i)->widget())if(widget!=m_center)widget->hide();
    paletteButton->hide();
    m_auxiliaryHidden=true;
}
void TitleBar::addStatusWidget(QWidget *widget){
    if(m_auxiliaryHidden){widget->setParent(this);widget->hide();return;}
    auto *row=qobject_cast<QHBoxLayout *>(layout());row->insertWidget(row->count()-1,widget,0,Qt::AlignVCenter);
}
void TitleBar::addCommandWidget(QWidget *widget){
    if(m_auxiliaryHidden){widget->setParent(this);widget->hide();return;}
    Q_ASSERT(!m_commands);m_commands=widget;widget->setParent(m_auxGroup);
    m_title->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Preferred);
    m_auxLayout->setStretch(m_auxLayout->indexOf(m_title),0);m_auxLayout->addWidget(widget,0,Qt::AlignVCenter);
    m_centerLayout->setStretch(m_centerLayout->indexOf(m_auxGroup),0);
    for(int i=0;i<m_centerLayout->count();++i)if(m_centerLayout->itemAt(i)==m_commandStretch)m_centerLayout->setStretch(i,1);
    m_commandStretch->changeSize(0,0,QSizePolicy::Expanding,QSizePolicy::Minimum);
    if(qobject_cast<QAbstractButton *>(widget))emit commandWidgetAdded(widget);
    else for(auto *button:widget->findChildren<QAbstractButton *>())emit commandWidgetAdded(button);
}
void TitleBar::setPageTabs(QWidget *widget){
    if(m_pageTabs==widget)return;Q_ASSERT(!m_pageTabs);m_pageTabs=widget;
    if(!m_revealHandle){
        m_revealHandle=new QWidget(m_center);m_revealHandle->setObjectName("captionAuxiliaryReveal");
        m_revealHandle->setAccessibleName(QString::fromUtf16(u"\u6807\u9898\u680f\u83dc\u5355"));m_revealHandle->setFocusPolicy(Qt::StrongFocus);m_revealHandle->setMouseTracking(true);
        m_revealHandle->setFixedSize(Theme::dp(18),height());auto *line=new QHBoxLayout(m_revealHandle);line->setContentsMargins(0,0,0,0);
        line->addWidget(new CaptionSeparator(m_revealHandle),0,Qt::AlignCenter);m_revealHandle->hide();m_revealHandle->installEventFilter(this);
        m_centerLayout->insertWidget(0,m_revealHandle,0,Qt::AlignVCenter);emit commandWidgetAdded(m_revealHandle);
    }
    widget->setParent(m_center);m_centerLayout->insertWidget(m_centerLayout->indexOf(m_auxGroup)+1,widget,0,Qt::AlignVCenter);
    setPageTabsVisible(false);emit commandWidgetAdded(widget);
}
void TitleBar::setPageTabsVisible(bool visible){
    if(!m_pageTabs)return;m_pageTabs->setVisible(visible);if(m_tabsVisible==visible)return;m_tabsVisible=visible;
    if(m_auxAnimation)m_auxAnimation->stop();if(m_revealDwell)m_revealDwell->stop();m_auxPopups.clear();m_revealExpanded=false;m_handleDown=false;m_headerPressed=false;
    m_revealHandle->setVisible(visible);m_auxGroup->setVisible(!visible);
    m_title->setSizePolicy(visible?QSizePolicy::Ignored:m_commands?QSizePolicy::Preferred:QSizePolicy::Expanding,QSizePolicy::Preferred);
    m_auxLayout->setStretch(m_auxLayout->indexOf(m_title),visible||!m_commands?1:0);m_auxLayout->setContentsMargins(0,0,visible?Theme::dp(Theme::captionButtonSpacing):0,0);
    if(visible){m_auxGroup->setFixedWidth(0);qApp->installEventFilter(this);}
    else {qApp->removeEventFilter(this);m_auxGroup->setMinimumWidth(0);m_auxGroup->setMaximumWidth(QWIDGETSIZE_MAX);}
    m_centerLayout->setStretch(m_centerLayout->indexOf(m_pageTabs),visible?1:0);m_centerLayout->setStretch(m_centerLayout->indexOf(m_auxGroup),!visible&&!m_commands?1:0);
    if(m_commandStretch)m_commandStretch->changeSize(0,0,visible?QSizePolicy::Fixed:QSizePolicy::Expanding,QSizePolicy::Minimum);
    if(m_commandStretch)for(int i=0;i<m_centerLayout->count();++i)if(m_centerLayout->itemAt(i)==m_commandStretch)m_centerLayout->setStretch(i,!visible&&m_commands?1:0);
    m_centerLayout->invalidate();
}
void TitleBar::addLeadingCommandWidget(QWidget *widget){
    if(m_auxiliaryHidden){widget->setParent(this);widget->hide();return;}
    auto *row=qobject_cast<QHBoxLayout *>(layout());row->insertWidget(row->indexOf(m_center),widget,0,Qt::AlignVCenter);
    const auto metrics=[this,widget,row](int){
        const auto margins=row->contentsMargins();row->setContentsMargins(qMax(0,(height()-captionButtonSize())/2),margins.top(),margins.right(),margins.bottom());
    };
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,widget,metrics);metrics(Theme::scalePercent());emit commandWidgetAdded(widget);
}
void TitleBar::refreshAuxiliaryReveal(bool animated){
    if(!m_tabsVisible||m_updatingReveal||m_nativeInteractionActive||!m_revealHandle)return;
    m_auxPopups.removeIf([](const QPointer<QWidget> &popup){return !popup;});
    const bool popupHeld=m_auxCommandHeld||std::any_of(m_auxPopups.cbegin(),m_auxPopups.cend(),[](const QPointer<QWidget> &popup){return popup&&popup->isVisible();});
    const auto inside=[this](QWidget *widget){return widget->isVisible()&&widget->rect().contains(widget->mapFromGlobal(m_pointerGlobal));};
    const auto *focus=QApplication::focusWidget();
    const bool keyboard=window()->testAttribute(Qt::WA_KeyboardFocusChange)&&focus&&(focus==m_revealHandle||m_auxGroup->isAncestorOf(focus));
    const QRect corridor(m_revealHandle->mapToGlobal(QPoint()),QSize(m_revealHandle->width()+auxiliaryTargetWidth(),height()));
    const bool retained=m_revealExpanded&&corridor.contains(m_pointerGlobal);
    const bool hovered=m_pointerInWindow&&PopupSurface::acceptsPointer(this,m_pointerGlobal)&&(inside(m_revealHandle)||inside(m_auxGroup)||retained);
    if(hovered&&!m_revealExpanded&&!popupHeld&&!keyboard){
        if(!m_revealDwell){m_revealDwell=new QTimer(this);m_revealDwell->setSingleShot(true);m_revealDwell->setInterval(200);
            connect(m_revealDwell,&QTimer::timeout,this,[this]{if(m_tabsVisible&&!m_nativeInteractionActive&&m_pointerInWindow&&m_revealHandle->rect().contains(m_revealHandle->mapFromGlobal(m_pointerGlobal))&&PopupSurface::acceptsPointer(this,m_pointerGlobal))setAuxiliaryExpanded(true,true);});}
        if(!m_revealDwell->isActive())m_revealDwell->start();
    }else if(m_revealDwell)m_revealDwell->stop();
    setAuxiliaryExpanded(popupHeld||keyboard||(hovered&&m_revealExpanded),animated);
    if(m_auxAnimation){
        const bool held=popupHeld||m_headerPressed;
        if(held&&m_auxAnimation->state()==QAbstractAnimation::Running)m_auxAnimation->pause();
        else if(!held&&m_auxAnimation->state()==QAbstractAnimation::Paused)m_auxAnimation->resume();
    }
}
void TitleBar::setAuxiliaryExpanded(bool expanded,bool animated){
    if(!m_tabsVisible||m_updatingReveal)return;const QScopedValueRollback<bool> transaction(m_updatingReveal,true);
    if(!expanded&&!m_revealExpanded&&m_auxGroup->width()==0)return;
    const int target=expanded?auxiliaryTargetWidth():0;
    if(m_revealExpanded==expanded&&((m_auxAnimation&&m_auxAnimation->state()!=QAbstractAnimation::Stopped&&m_auxAnimation->endValue().toInt()==target)||m_auxGroup->width()==target))return;
    m_revealExpanded=expanded;const int before=m_auxGroup->width();
    if(m_auxAnimation)m_auxAnimation->stop();
    if(!animated||!isVisible()){m_auxGroup->setFixedWidth(target);m_auxGroup->setVisible(target>0);return;}
    if(!m_auxAnimation){
        m_auxAnimation=new QVariantAnimation(this);m_auxAnimation->setObjectName("captionAuxiliaryAnimation");m_auxAnimation->setDuration(Theme::captionRevealDurationMs);m_auxAnimation->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_auxAnimation,&QVariantAnimation::valueChanged,this,[this](const QVariant &value){m_auxGroup->setFixedWidth(value.toInt());});
        connect(m_auxAnimation,&QVariantAnimation::finished,this,[this]{if(m_tabsVisible&&m_auxGroup->width()==0)m_auxGroup->hide();});
    }
    m_auxGroup->show();m_auxAnimation->setStartValue(before);m_auxAnimation->setEndValue(target);m_auxAnimation->start();
}
int TitleBar::auxiliaryTargetWidth()const{
    if(!m_revealHandle||!m_pageTabs)return 0;
    const int titleWidth=m_title->isHidden()?0:QFontMetrics(m_title->font(),m_title).horizontalAdvance(m_title->text());
    const int content=titleWidth+(m_commands?m_commands->sizeHint().width()+(titleWidth?m_auxLayout->spacing():0):0)+Theme::dp(Theme::captionButtonSpacing);
    const int available=qMax(0,m_center->width()-m_revealHandle->width()-m_pageTabs->minimumSizeHint().width());
    return qMin(qMin(content,Theme::dp(420)),available);
}
QAbstractButton *TitleBar::addLeadingCommandButton(QAction *action){
    auto *button=new CaptionButton("Command",this);
    button->setObjectName(action->objectName()+"Button");
    const auto sync=[button,action]{button->setIcon(action->icon());button->setEnabled(action->isEnabled());button->setToolTip(action->toolTip());button->setAccessibleName(action->toolTip());button->update();};
    connect(action,&QAction::changed,button,sync);connect(button,&QAbstractButton::clicked,action,&QAction::trigger);sync();
    addLeadingCommandWidget(button);return button;
}
void TitleBar::setMaximized(bool max){
    auto *button=static_cast<CaptionButton *>(maximizeButton);
    if(button->restored==max)return;
    button->restored=max;button->setAccessibleName(UiText::text(max?"Restore":"Maximize"));button->update();
}
void TitleBar::setPinned(bool pinned){pinButton->setChecked(pinned);}
