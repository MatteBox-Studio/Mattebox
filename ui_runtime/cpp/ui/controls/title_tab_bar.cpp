#include "title_tab_bar.h"
#include <QDragMoveEvent>
#include "file_drop.h"
#include <QMimeData>
#include "action_button.h"
#include "popup_surface.h"
#include "surface.h"
#include "smooth_scroll.h"
#include "pointer_input.h"
#include "file_drag_source.h"
#include "../delegates/file_delegate.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include "../theme/pixel_paint.h"
#include <QAction>
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QCursor>
#include <QtMath>
#include <numeric>
#include <utility>
#include <QVariantAnimation>
#include <QWheelEvent>

namespace {
constexpr int hoverGap=3;
constexpr int activeLabelPadding=6,inactiveLabelPadding=8;
constexpr int tabTopInset=5;
constexpr int compressedLabelGlyphs=3;
constexpr int minimumLabelGlyphs=4;
constexpr int maximumLabelGlyphs=8;
constexpr int footerOverlap=1;
constexpr int reorderDuration=96;
int activeCornerRadius(){return Theme::actionRadius()+Theme::dp(hoverGap);}
class TabConnection final:public QWidget {
    QPointer<TitleTabBar> m_owner;
public:
    TabConnection(QWidget *parent,TitleTabBar *owner):QWidget(parent),m_owner(owner){setObjectName("titleTabSurfaceConnection");setAttribute(Qt::WA_TransparentForMouseEvents);setFocusPolicy(Qt::NoFocus);setAutoFillBackground(false);}
protected:
    void paintEvent(QPaintEvent *)override{
        if(!m_owner)return;QPainter painter(this);
        PixelPaint::clipToPhysicalEdge(painter,QRectF(rect()),Qt::TopEdge);painter.translate(m_owner->mapFromGlobal(mapToGlobal(QPoint()))*-1);m_owner->paintConnection(painter);
    }
};
QPainterPath tabOutline(const QRectF &body,bool active,bool closed=true,qreal fillBottom=-1){
    QPainterPath shape;if(!active){shape.addRoundedRect(body,Theme::actionRadius(),Theme::actionRadius());return shape;}
    const qreal radius=activeCornerRadius(),top=Theme::actionRadius()+Theme::dp(2);shape.moveTo(body.left()-radius,body.bottom());
    shape.arcTo(QRectF(body.left()-2*radius,body.bottom()-2*radius,2*radius,2*radius),-90,90);
    shape.lineTo(body.left(),body.top()+top);shape.arcTo(QRectF(body.left(),body.top(),2*top,2*top),180,-90);
    shape.lineTo(body.right()-top,body.top());
    shape.arcTo(QRectF(body.right()-2*top,body.top(),2*top,2*top),90,-90);
    shape.lineTo(body.right(),body.bottom()-radius);
    shape.arcTo(QRectF(body.right(),body.bottom()-2*radius,2*radius,2*radius),180,90);
    if(closed){
        if(fillBottom>body.bottom()){
            shape.lineTo(body.right()+radius,fillBottom);
            shape.lineTo(body.left()-radius,fillBottom);
        }
        shape.closeSubpath();
    }return shape;
}
}

TitleTabBar::TitleTabBar(QWidget *parent):QWidget(parent),m_fileDragDwell(this,[this]{
        const int target=m_fileDragTab;
        clearFileDragHover();
        if(isVisible()&&target>=0&&target!=m_current&&target==tabAt(m_fileDragPosition))
            emit currentChanged(target);
    }){
    setAcceptDrops(true);
    setObjectName("titleFolderTabs");setMouseTracking(true);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    setFocusPolicy(Qt::StrongFocus);setAccessibleName(QString::fromUtf16(u"\u76ee\u5f55\u9875\u7b7e"));
    const auto button=[this](const char *name,const char *glyph){
        auto *action=new QAction(this);action->setObjectName(name);
        auto *control=new ActionButton(action,glyph,0,this,ActionButton::Appearance::Plain,ActionButton::Density::Caption);
        control->setObjectName(name);control->setIconOnly(true);control->installEventFilter(this);return control;
    };
    m_close=button("folderTabClose","close-action");m_close->setGlyphScale(75);m_close->setEmphasizedHover(true);m_close->setToolTip(QString::fromUtf16(u"\u5173\u95ed\u9875\u7b7e"));m_close->hide();
    connect(m_close,&QAbstractButton::clicked,this,[this]{if(m_hover>=0)emit closeRequested(m_hover);});
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{clearGeometry();arrange(true);updateGeometry();});
    connect(ThemeAppearance::instance(),&ThemeAppearance::changed,this,[this]{update();});
    PopupSurface::trackHover(this);arrange();
}
TitleTabBar::~TitleTabBar(){
    for(const auto &ancestor:m_connectionAncestors)if(ancestor)ancestor->removeEventFilter(this);
    delete m_dragPreview.data();delete m_connection.data();
}
void TitleTabBar::setConnectionTarget(QWidget *target){
    if(m_connectionTarget!=target){
        for(const auto &ancestor:m_connectionAncestors)if(ancestor)ancestor->removeEventFilter(this);
        m_connectionAncestors.clear();delete m_connection.data();m_connection.clear();m_connectionTarget=target;
        for(auto *ancestor=target;ancestor&&ancestor->window()==window()&&m_connectionAncestors.size()<32;ancestor=ancestor->parentWidget()){
            m_connectionAncestors.append(ancestor);ancestor->installEventFilter(this);
            if(ancestor==window())break;
        }
    }
    synchronizeConnection();
}
QRect TitleTabBar::connectionGeometry()const{return m_connection?m_connection->geometry():QRect();}
void TitleTabBar::synchronizeConnection(){
    if(m_area.left()!=alignedAreaLeft()){clearGeometry(false);arrange(true);}
    if(!m_connectionTarget||!m_connectionTarget->isVisible()||!isVisible()||m_labels.size()<2||m_current<0){delete m_connection.data();m_connection.clear();return;}
    const auto tab=tabRect(m_current);const int radius=activeCornerRadius();
    const QRect span=tab.adjusted(-radius,0,radius,0).intersected(visibleArea());
    if(span.isEmpty()){delete m_connection.data();m_connection.clear();return;}
    const auto position=m_connectionTarget->mapFromGlobal(mapToGlobal(QPoint(span.left(),height())));
    if(qAbs(position.y())>Theme::dp(3)){delete m_connection.data();m_connection.clear();return;}
    if(!m_connection)m_connection=new TabConnection(m_connectionTarget,this);
    m_connection->setGeometry(position.x(),0,span.width(),Theme::dp(footerOverlap));m_connection->show();m_connection->raise();
    // This is a background seam, never an overlay. Keep it over the Surface's
    // own field but under whichever direct child owns the card contents.
    const auto seam=m_connection->geometry();
    for(auto *child:m_connectionTarget->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly)){
        if(child!=m_connection&&child->isVisible()&&child->geometry().intersects(seam)){m_connection->stackUnder(child);break;}
    }
    m_connection->update();
}
void TitleTabBar::paintConnection(QPainter &painter)const{
    if(m_current<0)return;const auto body=tabBodyRect(m_current);
    const int cardTop=m_connectionTarget?mapFromGlobal(m_connectionTarget->mapToGlobal(QPoint())).y():height();
    paintOverflow(painter,[&](QPainter &p){
        const auto transform=p.deviceTransform();
        const qreal edge=qRound(transform.map(QPointF(0,cardTop)).y())+1;
        const qreal bottom=transform.map(QPointF(0,body.bottom())).y();
        p.save();p.translate(0,(edge-bottom)/transform.m22());
        paintActiveSurface(p,tabOutline(body,true),tabOutline(body,true,false));
        p.restore();
    });
}
void TitleTabBar::paintOverflow(QPainter &painter,const std::function<void(QPainter &)> &content)const{
    const auto area=visibleArea();
    const QRectF bounds(area.left(),0,area.width(),height()+Theme::dp(footerOverlap));
    const qreal fade=qMin(qreal(Theme::dp(18)),bounds.width()/2);
    const bool left=m_offset>0,right=m_offset<qMax(0,m_total-m_area.width());
    QRectF center=bounds;if(left)center.adjust(fade,0,0,0);if(right)center.adjust(0,0,-fade,0);
    const auto draw=[&](QPainter &p,const QRectF &){content(p);};
    painter.save();painter.setClipRect(center,Qt::IntersectClip);content(painter);painter.restore();
    if(left)PixelPaint::edgeFade(painter,QRectF(bounds.left(),bounds.top(),fade,bounds.height()),Qt::Horizontal,true,draw,true);
    if(right)PixelPaint::edgeFade(painter,QRectF(bounds.right()-fade,bounds.top(),fade,bounds.height()),Qt::Horizontal,false,draw,true);
}
void TitleTabBar::paintActiveSurface(QPainter &painter,const QPainterPath &shape,const QPainterPath &edge)const{
    if(!Theme::dark||!m_connectionTarget){PixelPaint::outlinedPath(painter,shape,edge,Theme::surface,Theme::surfaceOutlineColor());return;}
    const auto *surface=dynamic_cast<const Surface *>(m_connectionTarget.data());
    const QPoint offset=mapFromGlobal(m_connectionTarget->mapToGlobal(QPoint()));
    const QRectF field=(surface?surface->bodyRect():QRectF(m_connectionTarget->rect())).translated(offset);
    painter.save();painter.setClipPath(shape,Qt::IntersectClip);
    // The tab extends above the card. Extend its topmost color vertically,
    // never wrap/extrapolate the card texture into negative source rows.
    const QRectF bounds=shape.boundingRect();
    const qreal ratio=devicePixelRatioF()*1.;
    QImage strip(qCeil(m_connectionTarget->width()*ratio),1,QImage::Format_ARGB32_Premultiplied);strip.setDevicePixelRatio(ratio);strip.fill(Qt::transparent);
    {QPainter sample(&strip);Theme::paintField(sample,QRectF(0,0,m_connectionTarget->width(),1./ratio),m_connectionTarget,surface?surface->bodyRect():QRectF(m_connectionTarget->rect()));}
    const QRectF source((bounds.left()-field.left())*ratio,0,bounds.width()*ratio,1);
    painter.drawImage(bounds,strip,source);painter.restore();
    PixelPaint::outlinedPath(painter,shape,edge,Qt::transparent,Theme::surfaceOutlineColor());
}
void TitleTabBar::setLocked(bool locked){if(m_locked==locked)return;clearGeometry();m_locked=locked;arrange();update();emit lockChanged(locked);}
void TitleTabBar::setCloseByMiddle(bool enabled){if(m_closeByMiddle==enabled)return;m_closeByMiddle=enabled;m_middlePressed=-1;placeClose();update();}
void TitleTabBar::setTabs(const QStringList &labels,int current,const QStringList &toolTips){
    // A label/geometry refresh may arrive between press and release. Preserve
    // that click only when its stable path still identifies exactly one tab.
    const QString pressedIdentity=m_pointerHeld&&!m_dragging&&m_pressed>=0&&m_pressed<m_toolTips.size()?m_toolTips.at(m_pressed):QString();
    const int heldIndex=!pressedIdentity.isEmpty()&&m_toolTips.count(pressedIdentity)==1&&toolTips.count(pressedIdentity)==1?toolTips.indexOf(pressedIdentity):-1;
    const bool identitiesChanged=toolTips!=m_toolTips;
    if(labels!=m_labels||identitiesChanged||current!=m_current){clearFileDragHover();m_middlePressed=-1;}
    m_toolTips=toolTips;
    const int selected=qBound(-1,current,int(labels.size())-1);
    if(labels==m_labels){if(identitiesChanged&&m_pointerHeld){if(heldIndex>=0)m_pressed=heldIndex;else clearGeometry();}const bool changed=m_current!=selected;m_current=selected;if(changed){const int offset=m_offset;revealCurrent();if(offset!=m_offset)updateHover(mapFromGlobal(PopupSurface::pointerPosition()));}AppToolTip::targetGeometryChanged(this);update();emit layoutChanged();return;}
    clearGeometry();m_labels=labels;m_current=selected;m_hover=-1;m_close->hide();arrange(true);updateGeometry();
    if(heldIndex>=0&&heldIndex<m_labels.size()){m_pressed=heldIndex;m_pointerHeld=true;}
}
QSize TitleTabBar::sizeHint()const{return {Theme::dp(300),Theme::chromeHeight()};}
QSize TitleTabBar::minimumSizeHint()const{return {QFontMetrics(Theme::font(Theme::captionTabFontPixels()),this).horizontalAdvance(QString(compressedLabelGlyphs,QChar(0x5b57)))+2*Theme::dp(inactiveLabelPadding)+2*activeCornerRadius(),Theme::chromeHeight()};}
QRect TitleTabBar::layoutTabRect(int index)const{
    if(index<0||index>=m_widths.size())return {};
    int x=m_area.left()+activeCornerRadius()-m_offset;for(int i=0;i<index;++i)x+=m_widths[i];
    return {x,m_area.top(),m_widths[index],m_area.height()};
}
QRect TitleTabBar::tabRect(int index)const{return layoutTabRect(index).translated(m_dragging&&!m_locked&&index==m_pressed?m_dragOffset:qRound(m_offsets.value(index)),0);}
QPainterPath TitleTabBar::surfacePath(int index,bool active)const{
    if(index<0||index>=m_labels.size())return {};auto body=tabBodyRect(index);
    if(!active){const int gap=Theme::dp(hoverGap);body.adjust(gap,0,-gap,-gap);}return tabOutline(body,active);
}
int TitleTabBar::alignedAreaLeft()const{
    if(!m_connectionTarget||!m_connectionTarget->isVisible()||m_labels.size()<2)return 0;
    const auto origin=mapFromGlobal(m_connectionTarget->mapToGlobal(QPoint()));
    if(qAbs(origin.y()-height())>Theme::dp(3))return 0;
    const auto *surface=dynamic_cast<const Surface *>(m_connectionTarget.data());
    const int tangent=origin.x()+(surface?surface->cornerRadius():0);
    return qBound(0,tangent,qMax(0,width()-minimumSizeHint().width()));
}
QRect TitleTabBar::visibleArea()const{
    if(m_offset<=0)return m_area;
    const int left=qMin(m_area.right()+1,qMax(m_area.left(),activeCornerRadius()));
    return m_area.adjusted(left-m_area.left(),0,0,0);
}
void TitleTabBar::arrange(bool reveal){
    const int areaLeft=alignedAreaLeft();m_area=QRect(areaLeft,0,qMax(0,width()-areaLeft),height());
    const QFontMetrics metrics(Theme::font(Theme::captionTabFontPixels()),this);const int minimumText=metrics.horizontalAdvance(QString(minimumLabelGlyphs,QChar(0x5b57))),maximumText=metrics.horizontalAdvance(QString(maximumLabelGlyphs,QChar(0x5b57)));
    const int extra=2*Theme::dp(inactiveLabelPadding);m_minimumWidth=metrics.horizontalAdvance(QString(compressedLabelGlyphs,QChar(0x5b57)))+extra;
    const QFontMetricsF preciseMetrics(Theme::font(Theme::captionTabFontPixels()),this);
    m_preferredWidths.clear();for(const auto &label:m_labels)m_preferredWidths.append(qBound(minimumText,qCeil(preciseMetrics.horizontalAdvance(label)),maximumText)+extra);
    allocateWidths();
    if(reveal&&!m_nativeInteractionActive)revealCurrent();
    if(m_pointerInside&&!m_nativeInteractionActive&&!m_pointerNeedsMotion)updateHover(mapFromGlobal(PopupSurface::pointerPosition()));
    update();emit layoutChanged();
}
void TitleTabBar::revealCurrent(){
    if(m_current<0)return;const int radius=activeCornerRadius();const auto rect=tabRect(m_current).adjusted(-radius,0,radius,0);
    if(rect.left()<visibleArea().left())m_offset=qMax(0,m_offset+rect.left()-visibleArea().left());
    else if(rect.right()>m_area.right())m_offset=qMin(qMax(0,m_total-m_area.width()),m_offset+rect.right()-m_area.right());
}
void TitleTabBar::allocateWidths(){
    const int feet=2*activeCornerRadius();
    const int desired=std::accumulate(m_preferredWidths.cbegin(),m_preferredWidths.cend(),feet),minimum=m_minimumWidth*m_preferredWidths.size()+feet,allocation=m_area.width();
    const qreal fraction=desired>allocation&&desired>minimum?qBound(0.,qreal(allocation-minimum)/(desired-minimum),1.):1.;
    m_widths.resize(m_preferredWidths.size());int total=feet;
    for(int index=0;index<m_widths.size();++index){m_widths[index]=m_minimumWidth+qFloor((m_preferredWidths[index]-m_minimumWidth)*fraction);total+=m_widths[index];}
    int remainder=desired>allocation&&minimum<=allocation?allocation-total:0;
    for(int index=0;index<m_widths.size()&&remainder>0;++index)if(m_widths[index]<m_preferredWidths[index]){++m_widths[index];--remainder;++total;}
    m_total=total;m_offset=qBound(0,m_offset,qMax(0,m_total-m_area.width()));
}
int TitleTabBar::tabAt(QPoint point)const{if(!visibleArea().contains(point))return -1;for(int i=0;i<m_labels.size();++i)if(tabRect(i).contains(point))return i;return -1;}
void TitleTabBar::clearFileDragHover(){m_fileDragDwell.cancel();m_fileDragTab=-1;}
void TitleTabBar::dragEnterEvent(QDragEnterEvent *event){
    const auto *mime=event->mimeData();
    if(!(mime->hasUrls()||mime->hasFormat("application/x-frame-file-identities"))||
       !(event->possibleActions()&(Qt::CopyAction|Qt::MoveAction)))return;
    PointerInput::setExternalDragWheelRoute(this,this,true);dragMoveEvent(event);
}
void TitleTabBar::dragMoveEvent(QDragMoveEvent *event){
    m_fileDragPosition=event->position().toPoint();
    const int tab=tabAt(m_fileDragPosition);
    const auto action=event->modifiers().testFlag(Qt::ControlModifier)?Qt::CopyAction:event->proposedAction();
    const bool targetAccepted=tab>=0&&m_fileDropHandler&&m_fileDropHandler(tab,event->mimeData(),action,false);
    if(!m_fileDropHandler)event->acceptProposedAction();
    else if(targetAccepted){event->setDropAction(action);event->accept();}
    else {
        event->ignore();
        for(int index=0;index<m_labels.size();++index){
            if(m_fileDropHandler(index,event->mimeData(),action,false)){event->setDropAction(Qt::IgnoreAction);event->accept();break;}
        }
    }
    if(m_fileDropHandler&&tab>=0){
        if(!m_fileDropPreview)m_fileDropPreview=new FileDrop(this,nullptr,{});
        const int count=event->mimeData()->hasUrls()?event->mimeData()->urls().size():1;
        m_fileDropPreview->showExternalPreview(mapToGlobal(m_fileDragPosition),m_labels.value(tab),action==Qt::CopyAction,targetAccepted,count);
    }else if(m_fileDropPreview)m_fileDropPreview->clear();
    if(tab==m_fileDragTab)return;
    clearFileDragHover();
    if(tab>=0&&tab!=m_current){m_fileDragTab=tab;m_fileDragDwell.arm();}
}
void TitleTabBar::dragLeaveEvent(QDragLeaveEvent *event){PointerInput::setExternalDragWheelRoute(this,this,false);clearFileDragHover();if(m_fileDropPreview)m_fileDropPreview->clear();event->accept();}
void TitleTabBar::dropEvent(QDropEvent *event){
    const int tab=tabAt(event->position().toPoint());const auto action=event->modifiers().testFlag(Qt::ControlModifier)?Qt::CopyAction:event->proposedAction();
    PointerInput::setExternalDragWheelRoute(this,this,false);clearFileDragHover();if(m_fileDropPreview)m_fileDropPreview->clear();if(tab>=0&&m_fileDropHandler&&m_fileDropHandler(tab,event->mimeData(),action,true)){event->setDropAction(FileDrop::completedAction(action));event->accept();}else event->ignore();
}
QRect TitleTabBar::tabContentRect(int index)const{return tabRect(index).adjusted(0,Theme::dp(tabTopInset),0,0);}
QRect TitleTabBar::labelContentRect(int index)const{return tabContentRect(index).adjusted(0,0,0,-Theme::dp(hoverGap));}
QRectF TitleTabBar::tabBodyRect(int index)const{return QRectF(tabContentRect(index));}
QRect TitleTabBar::closeRect(int index)const{
    const auto rect=tabRect(index),content=labelContentRect(index);const int side=qMin(Theme::dp(20),qMax(0,height()-Theme::dp(8)));
    const int fillEnd=rect.right()+1-(index==m_current?0:Theme::dp(hoverGap));
    const int rightmost=fillEnd-side-Theme::dp(3);
    return {rightmost,content.top()+(content.height()-side)/2,side,side};
}
bool TitleTabBar::toolTipTarget(QPoint position,QString &text,QRect &anchor)const{
    if(m_dragging||m_nativeInteractionActive||m_pointerNeedsMotion)return false;
    const int index=tabAt(position);if(index<0)return false;text=m_toolTips.value(index,m_labels[index]);anchor=tabRect(index).intersected(visibleArea());return !anchor.isEmpty();
}
void TitleTabBar::updateHover(QPoint point){
    if(!m_close)return;if(m_nativeInteractionActive||m_pointerNeedsMotion||(m_dragging&&!m_locked)){if(m_hover!=-1){m_hover=-1;update();}m_close->hide();return;}
    const int before=m_hover;m_hover=isVisible()?tabAt(point):-1;
    if(before!=m_hover){setToolTip(m_hover>=0?m_labels[m_hover]:QString());update();}
    placeClose();
}
void TitleTabBar::placeClose(){
    if(!m_close)return;if(m_closeByMiddle){m_close->hide();return;}
    if(m_hover>=0){const auto rect=tabRect(m_hover),close=closeRect(m_hover);
        m_close->setFixedSize(close.size());m_close->setGeometry(close);m_close->setVisible(!close.isEmpty()&&visibleArea().contains(close)&&rect.contains(close));m_close->raise();}
    else m_close->hide();
}
void TitleTabBar::clearGeometry(bool notify){
    delete m_dragPreview.data();m_dragPreview.clear();
    if(m_geometryAnimation)m_geometryAnimation->stop();
    for(auto *values:{&m_offsets,&m_fromOffsets,&m_toOffsets}){values->clear();values->squeeze();}
    m_dragTarget=-1;m_dragOffset=0;m_dragging=false;m_pointerHeld=false;m_pressed=-1;m_hover=-1;allocateWidths();
    if(m_close)m_close->hide();update();if(notify)emit layoutChanged();
}
void TitleTabBar::animateGeometry(const QVector<qreal> &offsets){
    if(!m_geometryAnimation){
        m_geometryAnimation=new QVariantAnimation(this);m_geometryAnimation->setObjectName("titleTabGeometryAnimation");m_geometryAnimation->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_geometryAnimation,&QVariantAnimation::valueChanged,this,[this](const QVariant &value){
            const qreal progress=value.toReal();for(int index=0;index<m_labels.size();++index)m_offsets[index]=m_fromOffsets[index]+(m_toOffsets[index]-m_fromOffsets[index])*progress;
            AppToolTip::targetGeometryChanged(this);update();emit layoutChanged();
        });
        connect(m_geometryAnimation,&QVariantAnimation::finished,this,[this]{if(m_hover<0&&!m_pointerHeld)clearGeometry();});
    }
    m_geometryAnimation->stop();m_offsets.resize(m_labels.size());m_fromOffsets=m_offsets;m_toOffsets=offsets;
    m_geometryAnimation->setDuration(reorderDuration);m_geometryAnimation->setStartValue(0.);m_geometryAnimation->setEndValue(1.);m_geometryAnimation->start();
}
void TitleTabBar::updateReorder(QPoint globalPosition){
    const auto origin=layoutTabRect(m_pressed);const int requested=qRound(globalPosition.x()-m_pressGlobal.x());m_dragOffset=requested;
    const int minimum=m_area.left()+activeCornerRadius()-origin.left(),maximum=m_area.right()-activeCornerRadius()-origin.right();
    if(maximum>=minimum)m_dragOffset=qBound(minimum,m_dragOffset,maximum);
    int target=m_pressed;
    for(int index=m_pressed+1;index<m_labels.size()&&origin.right()+requested>=layoutTabRect(index).center().x();++index)target=index;
    for(int index=m_pressed-1;index>=0&&origin.left()+requested<=layoutTabRect(index).center().x();--index)target=index;
    if(target!=m_dragTarget){m_dragTarget=target;QVector<qreal> offsets(m_labels.size(),0);
        for(int index=0;index<m_labels.size();++index){if(target>m_pressed&&index>m_pressed&&index<=target)offsets[index]=-origin.width();else if(target<m_pressed&&index>=target&&index<m_pressed)offsets[index]=origin.width();}
        animateGeometry(offsets);
    }update();emit layoutChanged();
}
void TitleTabBar::paintEvent(QPaintEvent *){
    QPainter painter(this);painter.setClipRect(m_area);paintOverflow(painter,[this](QPainter &p){paintContents(p);});
}
void TitleTabBar::paintContents(QPainter &painter)const{
    painter.setFont(Theme::font(Theme::captionTabFontPixels(),Theme::commandTextWeight));const auto visibleBounds=painter.clipBoundingRect();
    if(m_hover>=0&&m_hover!=m_current&&QRectF(tabRect(m_hover)).intersects(visibleBounds)){
        PixelPaint::outlinedPath(painter,surfacePath(m_hover,false),Theme::captionTabHoverColor(),Qt::transparent);
    }
    if(m_current>=0){
        const auto body=tabBodyRect(m_current);if(body.adjusted(-activeCornerRadius(),0,activeCornerRadius(),0).intersects(visibleBounds)){
            painter.save();
            paintActiveSurface(painter,tabOutline(body,true,true,PixelPaint::alignedWidgetBounds(this,body).bottom()),tabOutline(body,true,false));
            painter.restore();
        }
    }
    const auto paintLabel=[&](int i,const QRect &rect){if(!QRectF(rect).intersects(visibleBounds))return;
        if(m_dragging&&!m_locked&&i==m_pressed){const auto body=tabBodyRect(i);paintActiveSurface(painter,tabOutline(body,true,true,PixelPaint::alignedWidgetBounds(this,body).bottom()),tabOutline(body,true,false));}
        const int padding=Theme::dp(i==m_current?activeLabelPadding:inactiveLabelPadding);
        painter.setPen(Theme::titleTextColor("caption"));auto text=labelContentRect(i).adjusted(padding,0,-padding,0);
        const bool close=i==m_hover&&m_close->isVisible();if(close)text.setRight(qMin(text.right(),m_close->geometry().left()-Theme::dp(1)));
        if(!text.isEmpty()){
            const QFontMetrics metrics(painter.font(),this);const QChar ellipsis(0x2026);QString visible;
            // The pooled close glyph replaces the ellipsis at the label tail.
            if(close&&metrics.horizontalAdvance(m_labels[i])>text.width()){
                visible=metrics.elidedText(m_labels[i]+ellipsis,Qt::ElideRight,text.width()+metrics.horizontalAdvance(ellipsis));
                if(visible.endsWith(ellipsis))visible.chop(1);
            }else visible=metrics.elidedText(m_labels[i],Qt::ElideRight,text.width());
            // Elision and the close glyph only change horizontal space, never the baseline.
            const auto ink=QFontMetricsF(painter.font(),this).tightBoundingRect(m_labels[i]);
            auto baseline=QPointF(text.left(),QRectF(text).center().y()-ink.center().y());
            const auto transform=painter.deviceTransform();const auto physical=transform.map(baseline).y();
            baseline.ry()+=(qRound(physical)-physical)/transform.m22();painter.drawText(baseline,visible);
        }
        if(i==m_current&&hasFocus()&&window()->testAttribute(Qt::WA_KeyboardFocusChange))PixelPaint::roundedSurface(painter,QRectF(rect).adjusted(1,1,-1,-1),Theme::dp(6),Qt::transparent,Theme::accent);
    };
    const int raised=m_dragging&&!m_locked?m_pressed:-1;int x=m_area.left()+activeCornerRadius()-m_offset;
    for(int index=0;index<m_labels.size();++index){
        const int width=m_widths[index];const QRect rect(x+qRound(m_offsets.value(index)),m_area.top(),width,m_area.height());
        if(index!=raised)paintLabel(index,rect);
        if(!m_dragging&&index+1<m_labels.size()&&index!=m_current&&index+1!=m_current&&visibleBounds.contains(QPointF(rect.right()+1,rect.center().y()))){const int half=Theme::dp(7),edge=rect.right()+1,center=rect.adjusted(0,Theme::dp(tabTopInset),0,0).center().y();PixelPaint::separator(painter,QPointF(edge,center-half),QPointF(edge,center+half),Theme::captionTabSeparatorColor());}
        x+=width;
    }
    if(raised>=0)paintLabel(raised,tabRect(raised));
}
void TitleTabBar::resizeEvent(QResizeEvent *event){
    if(!m_nativeInteractionActive){
        // A layout resize is not a pointer cancellation. Keep a pending click
        // while discarding transient animation geometry; release still has to
        // hit the same tab, so an actual move out does not activate it.
        const int pressed=m_pointerHeld&&!m_dragging?m_pressed:-1;
        clearGeometry();
        if(pressed>=0&&pressed<m_labels.size()){m_pressed=pressed;m_pointerHeld=true;}
    }
    QWidget::resizeEvent(event);
    arrange(!m_nativeInteractionActive&&!m_pointerNeedsMotion);
}
void TitleTabBar::mousePressEvent(QMouseEvent *event){if(event->button()==Qt::MiddleButton&&m_closeByMiddle){m_middlePressed=tabAt(event->position().toPoint());event->accept();return;}if(event->button()==Qt::LeftButton){m_pressed=tabAt(event->position().toPoint());m_pressGlobal=event->globalPosition();m_dragging=false;m_pointerHeld=true;event->accept();return;}QWidget::mousePressEvent(event);}
void TitleTabBar::mouseMoveEvent(QMouseEvent *event){
    m_pointerInside=true;
    updateHover(event->position().toPoint());
    if(m_pointerHeld&&(event->buttons()&Qt::LeftButton)){
        if(!m_dragging&&Theme::titleDragThresholdExceeded(m_pressGlobal,event->globalPosition())){m_dragging=true;if(m_locked||m_pressed<0){m_pressed=-1;m_pointerHeld=false;emit windowMoveRequested(m_pressGlobal.toPoint());return;}}
        if(m_dragging&&!m_locked&&m_pressed>=0){
            m_hover=-1;m_close->hide();const auto position=event->globalPosition().toPoint();
            if(event->position().y()<-Theme::dp(16)||event->position().y()>height()+Theme::dp(16)){
                const auto previewPosition=position+QPoint(Theme::dp(12),Theme::dp(12));
                if(!m_dragPreview)m_dragPreview=FileDragSource::createPointerPreview(this,FileDelegate::dragPreview({m_labels[m_pressed]},{true}),previewPosition);
                else m_dragPreview->move(previewPosition);
                update();event->accept();return;
            }
            delete m_dragPreview.data();m_dragPreview.clear();updateReorder(position);event->accept();return;
        }
    }
    QWidget::mouseMoveEvent(event);
}
void TitleTabBar::mouseReleaseEvent(QMouseEvent *event){
    if(event->button()==Qt::MiddleButton&&m_closeByMiddle){const int pressed=std::exchange(m_middlePressed,-1);if(pressed>=0&&pressed==tabAt(event->position().toPoint()))emit closeRequested(pressed);event->accept();return;}
    if(event->button()==Qt::LeftButton&&m_dragPreview){const int index=m_pressed;clearGeometry();emit detachRequested(index);event->accept();return;}
    if(event->button()==Qt::LeftButton){const int pressed=m_pressed,target=m_dragTarget;const bool reorder=m_dragging&&!m_locked&&pressed>=0;const bool activate=!m_dragging&&pressed>=0&&pressed==tabAt(event->position().toPoint());
        if(reorder){clearGeometry();if(target>=0&&target!=pressed)emit tabMoved(pressed,target);}
        else {m_pressed=-1;m_pointerHeld=false;m_dragging=false;m_dragTarget=-1;if(activate){const QPointer<TitleTabBar> guard=this;m_pointerActivation=true;emit currentChanged(pressed);if(!guard)return;m_pointerActivation=false;}updateHover(event->position().toPoint());}
        event->accept();return;
    }QWidget::mouseReleaseEvent(event);
}
void TitleTabBar::mouseDoubleClickEvent(QMouseEvent *event){if(event->button()==Qt::LeftButton&&m_locked){m_pressed=-1;m_pointerHeld=false;m_dragging=true;emit windowMaximizeRequested();event->accept();return;}QWidget::mouseDoubleClickEvent(event);}
void TitleTabBar::contextMenuEvent(QContextMenuEvent *event){if(m_locked){emit windowSystemMenuRequested(event->globalPos());event->accept();return;}QWidget::contextMenuEvent(event);}
void TitleTabBar::wheelEvent(QWheelEvent *event){
    const qreal delta=SmoothScroll::horizontalWheelDelta(*event,Theme::dp(72));
    if(qFuzzyIsNull(delta)||m_total<=m_area.width()){QWidget::wheelEvent(event);return;}
    clearGeometry();m_offset=qBound(0,m_offset+qRound(delta),qMax(0,m_total-m_area.width()));AppToolTip::hide();update();emit layoutChanged();event->accept();
}
void TitleTabBar::keyPressEvent(QKeyEvent *event){
    if(event->key()==Qt::Key_Escape&&m_pointerHeld){clearGeometry();event->accept();return;}
    const int count=m_labels.size();if(count){int target=-1;
        if(event->key()==Qt::Key_Left)target=(m_current+count-1)%count;else if(event->key()==Qt::Key_Right)target=(m_current+1)%count;
        else if(event->key()==Qt::Key_Home)target=0;else if(event->key()==Qt::Key_End)target=count-1;
        if(target>=0){emit currentChanged(target);event->accept();return;}
        if(event->key()==Qt::Key_Delete||(event->key()==Qt::Key_W&&event->modifiers().testFlag(Qt::ControlModifier))){emit closeRequested(m_current);event->accept();return;}
    }QWidget::keyPressEvent(event);
}
bool TitleTabBar::event(QEvent *event){
    if(event->type()==QEvent::Hide||event->type()==QEvent::WindowDeactivate||event->type()==QEvent::WindowStateChange||event->type()==QEvent::UngrabMouse){
        PointerInput::setExternalDragWheelRoute(this,this,false);
        m_pointerInside=false;updateHover(QPoint(-1,-1));clearFileDragHover();
        clearGeometry();m_pressedButton.clear();
    }else if(event->type()==QEvent::Enter){m_pointerInside=true;updateHover(mapFromGlobal(PopupSurface::pointerPositionForEvent(event)));}
    return QWidget::event(event);
}
void TitleTabBar::reconcilePointer(QPoint globalPosition,bool insideWindow){
    if(m_nativeInteractionActive)return;
    m_pointerNeedsMotion=false;
    updateHover(m_pointerInside&&isVisible()&&insideWindow&&PopupSurface::acceptsPointer(this,globalPosition)?mapFromGlobal(globalPosition):QPoint(-1,-1));
}
void TitleTabBar::setNativeInteractionActive(bool active){
    if(m_nativeInteractionActive==active)return;
    m_nativeInteractionActive=active;
    if(active){m_pointerNeedsMotion=true;clearGeometry();AppToolTip::hide();}
}
void TitleTabBar::leaveEvent(QEvent *event){m_pointerInside=false;updateHover(QPoint(-1,-1));QWidget::leaveEvent(event);}
bool TitleTabBar::eventFilter(QObject *object,QEvent *event){
    if(m_connectionAncestors.contains(qobject_cast<QWidget *>(object))){
        switch(event->type()){
        case QEvent::Move:case QEvent::Resize:case QEvent::Show:case QEvent::Hide:case QEvent::LayoutRequest:
            synchronizeConnection();break;
        default:break;
        }
    }
    auto *button=dynamic_cast<ActionButton *>(object);if(!button)return QWidget::eventFilter(object,event);
    if(event->type()==QEvent::MouseButtonPress){auto *mouse=static_cast<QMouseEvent *>(event);if(mouse->button()==Qt::LeftButton){m_pressedButton=button;m_pressGlobal=mouse->globalPosition();}}
    else if(event->type()==QEvent::MouseMove){auto *mouse=static_cast<QMouseEvent *>(event);if(m_pressedButton==button&&(mouse->buttons()&Qt::LeftButton)&&Theme::titleDragThresholdExceeded(m_pressGlobal,mouse->globalPosition())){button->cancelActivation();m_pressedButton.clear();emit windowMoveRequested(m_pressGlobal.toPoint());return true;}}
    else if(event->type()==QEvent::MouseButtonRelease||event->type()==QEvent::UngrabMouse)m_pressedButton.clear();
    return QWidget::eventFilter(object,event);
}
