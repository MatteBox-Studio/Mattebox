#include "image_view.h"
#include "app_menu.h"
#include "app_toast.h"
#include "../theme/localized_text.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include "../../runtime/file_shell_commands.h"
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QUrl>
#include <QWheelEvent>
#include <QLocale>
#include <cmath>
#include <QtMath>

ImageView::ImageView(QWidget *parent):QWidget(parent){
    setMinimumSize(0,0);setFocusPolicy(Qt::StrongFocus);setCursor(Qt::OpenHandCursor);setProperty("sharedWheelZoom",true);
    PointerInput::bindCancellation(this,[this]{cancelDrag();});
}
void ImageView::setImage(QImage image,const QString &source,QSize sourceSize,quint64 sourceBytes,bool preserveViewport){
    cancelDrag();const auto oldRect=imageRect();const auto oldSize=m_image.size();m_image=std::move(image);m_source=source;
    if(!preserveViewport){m_regionImage={};m_focusImage={};m_regionSource={};m_focusSource={};m_retainedRegions.clear();m_retainedRegionBytes=0;m_requestedRegion={};m_requestedSide=0;m_lastRequiredCenter={};m_focus=rect().center();}
    m_sourceSize=sourceSize.isValid()?sourceSize:m_image.size();m_sourceBytes=sourceBytes;
    m_metadataLabel=QString("%1 x %2   %3").arg(m_sourceSize.width()).arg(m_sourceSize.height()).arg(QLocale().formattedDataSize(qint64(m_sourceBytes)));
    if(preserveViewport&&!m_fit&&!oldRect.isEmpty()&&oldSize.isValid()){
        m_fit=false;m_scale=oldRect.width()/m_image.width();m_origin=oldRect.topLeft();
    }else {m_fit=true;m_scale=1;m_origin={};}
    update();requestVisibleDetail();
}
bool ImageView::event(QEvent *event){
    const bool result=QWidget::event(event);
    if(event->type()==QEvent::Resize||event->type()==QEvent::DevicePixelRatioChange){constrainCrop();requestVisibleDetail();}
    return result;
}
void ImageView::requestVisibleDetail(){
    if(m_image.isNull())return;
    const int desired=qCeil(qMax(imageRect().width(),imageRect().height())*devicePixelRatioF());
    const int available=qMax(m_image.width(),m_image.height());
    const int limit=qMin(16384,qMax(m_sourceSize.width(),m_sourceSize.height()));
    if(m_regionRequest){
        if(desired<=available||available>=limit){
            if(!m_requestedRegion.isEmpty()||!m_regionImage.isNull()){m_requestedRegion={};m_requestedSide=0;m_lastRequiredCenter={};m_regionImage={};m_focusImage={};m_regionSource={};m_focusSource={};m_retainedRegions.clear();m_retainedRegionBytes=0;m_regionRequest({},0,{});update();}
            return;
        }
        const auto bounds=imageRect();const auto visible=bounds.intersected(QRectF(rect()));if(visible.isEmpty())return;
        const qreal sx=m_sourceSize.width()/bounds.width(),sy=m_sourceSize.height()/bounds.height();
        const QRect required=QRectF((visible.x()-bounds.x())*sx,(visible.y()-bounds.y())*sy,visible.width()*sx,visible.height()*sy).toAlignedRect().intersected(QRect(QPoint(),m_sourceSize));
        if(required.isEmpty())return;
        int left=qCeil(required.width()*.25),right=left,top=qCeil(required.height()*.25),bottom=top;
        if(!m_lastRequiredCenter.isNull()){
            const auto movement=required.center()-m_lastRequiredCenter;
            left=right=qCeil(required.width()*.1);top=bottom=qCeil(required.height()*.1);
            if(qAbs(movement.x())>=qAbs(movement.y())&&movement.x()){
                if(movement.x()>0)right=qCeil(required.width()*.8);else left=qCeil(required.width()*.8);
            }else if(movement.y()){
                if(movement.y()>0)bottom=qCeil(required.height()*.8);else top=qCeil(required.height()*.8);
            }
        }
        const QRect region=required.adjusted(-left,-top,right,bottom).intersected(QRect(QPoint(),m_sourceSize));
        const int side=qBound(1,qCeil(qMax(region.width()/sx,region.height()/sy)*devicePixelRatioF()),16384);
        const QPoint focus(qBound(region.left(),qRound((m_focus.x()-bounds.x())*sx),region.right()),qBound(region.top(),qRound((m_focus.y()-bounds.y())*sy),region.bottom()));
        const int oldExtent=qMax(m_requestedRegion.width(),m_requestedRegion.height());
        const int newExtent=qMax(region.width(),region.height());
        const bool finer=qint64(side)*oldExtent>qint64(m_requestedSide)*newExtent;
        if(!m_requestedRegion.contains(required)||finer){m_lastRequiredCenter=required.center();m_requestedRegion=region;m_requestedSide=side;m_regionRequest(region,side,focus);}
        return;
    }
    if(!m_detailRequest)return;
    if(desired>available&&available<limit){
        int side=available;while(side<desired&&side<limit)side=qMin(limit,side*2);
        m_detailRequest(side);
    }
}
void ImageView::setRegionImage(QImage image,const QRect &sourceRegion,bool focusTile){
    if(focusTile){m_focusImage=std::move(image);m_focusSource=sourceRegion;}
    else {
        if(!m_regionImage.isNull()){
            m_retainedRegionBytes+=m_regionImage.sizeInBytes();
            m_retainedRegions.append({std::move(m_regionImage),m_regionSource});
        }
        m_regionImage=std::move(image);m_regionSource=sourceRegion;m_focusImage={};m_focusSource={};
        constexpr qint64 budget=8*1024*1024;
        while(!m_retainedRegions.isEmpty()&&m_retainedRegionBytes+m_regionImage.sizeInBytes()>budget)
            m_retainedRegionBytes-=m_retainedRegions.takeFirst().image.sizeInBytes();
    }
    update();
}
void ImageView::rejectRegionImage(const QRect &sourceRegion){
    if(sourceRegion!=m_requestedRegion)return;
    m_requestedRegion={};m_requestedSide=0;
}
QRectF ImageView::imageRect()const{
    if(m_image.isNull())return {};
    const auto crop=cropRect();
    const qreal scale=m_fit?(m_avatarCrop?qMax(crop.width()/m_image.width(),crop.height()/m_image.height()):qMin(qreal(width())/m_image.width(),qreal(height())/m_image.height())):m_scale;
    const QSizeF size=m_image.width()*scale>0?QSizeF(m_image.size())*scale:QSizeF();
    return QRectF(m_fit?QPointF((width()-size.width())/2,(height()-size.height())/2):m_origin,size);
}
QRectF ImageView::cropRect()const{const qreal side=qMax(1,qMin(width(),height())-Theme::dp(24));return {(width()-side)/2.,(height()-side)/2.,side,side};}
void ImageView::setAvatarCropEnabled(bool enabled){m_avatarCrop=enabled;m_fit=true;update();}
void ImageView::constrainCrop(){
    if(!m_avatarCrop||m_image.isNull()||m_fit)return;
    const auto crop=cropRect();m_scale=qMax(m_scale,qMax(crop.width()/m_image.width(),crop.height()/m_image.height()));
    m_origin.setX(qBound(crop.right()-m_image.width()*m_scale,m_origin.x(),crop.left()));
    m_origin.setY(qBound(crop.bottom()-m_image.height()*m_scale,m_origin.y(),crop.top()));
}
QImage ImageView::croppedImage(int side)const{
    if(!m_avatarCrop||m_image.isNull()||side<1||side>256)return {};
    const auto bounds=imageRect(),crop=cropRect();const qreal scale=bounds.width()/m_image.width();
    const QRectF source((crop.left()-bounds.left())/scale,(crop.top()-bounds.top())/scale,crop.width()/scale,crop.height()/scale);
    QImage output(side,side,QImage::Format_ARGB32_Premultiplied);output.fill(Qt::transparent);QPainter painter(&output);painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.drawImage(QRectF(0,0,side,side),m_image,source);return output;
}
QPointF ImageView::imagePosition(QPointF point)const{
    const auto bounds=imageRect();if(bounds.isEmpty())return {};
    return (point-bounds.topLeft())/(bounds.width()/m_image.width());
}
void ImageView::paintEvent(QPaintEvent *){
    if(m_image.isNull())return;QPainter painter(this);painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if(m_avatarCrop){painter.save();PixelPaint::clipCircle(painter,cropRect());painter.drawImage(imageRect(),m_image);painter.restore();return;}
    painter.drawImage(imageRect(),m_image);const auto bounds=imageRect();
    if(m_sourceSize.isValid()){
        const qreal sx=bounds.width()/m_sourceSize.width(),sy=bounds.height()/m_sourceSize.height();
        const auto draw=[&](const QImage &image,const QRect &source){if(!image.isNull())painter.drawImage(QRectF(bounds.x()+source.x()*sx,bounds.y()+source.y()*sy,source.width()*sx,source.height()*sy),image);};
        for(const auto &region:m_retainedRegions)draw(region.image,region.source);
        draw(m_regionImage,m_regionSource);draw(m_focusImage,m_focusSource);
    }
    painter.setRenderHint(QPainter::TextAntialiasing);painter.setFont(Theme::font(Theme::auxiliaryFontPixels()));
    const QFontMetrics metrics(painter.font());const QPoint baseline(Theme::dp(8),Theme::dp(8)+metrics.ascent());
    QColor shadow(Qt::black);shadow.setAlpha(190);painter.setPen(shadow);painter.drawText(baseline+QPoint(Theme::dp(1),Theme::dp(1)),m_metadataLabel);
    painter.setPen(Qt::white);painter.drawText(baseline,m_metadataLabel);
}
void ImageView::wheelEvent(QWheelEvent *event){
    const auto bounds=imageRect();if(bounds.isEmpty()){event->ignore();return;}
    const auto source=imagePosition(event->position());
    const qreal delta=PointerInput::wheelSteps(*event);
    const qreal scale=qBound(qreal(0.01),bounds.width()/m_image.width()*std::pow(1.2,delta),qreal(64));
    m_fit=false;m_scale=scale;m_origin=event->position()-source*scale;m_focus=event->position();constrainCrop();update();event->accept();
    requestVisibleDetail();
}
void ImageView::cancelDrag(){m_drag.clear();setCursor(Qt::OpenHandCursor);}
void ImageView::mousePressEvent(QMouseEvent *event){
    if(event->button()!=Qt::LeftButton||m_image.isNull()){QWidget::mousePressEvent(event);return;}
    setFocus(Qt::MouseFocusReason);m_drag.press(this,event->globalPosition().toPoint());m_dragOrigin=imageRect().topLeft();event->accept();
}
void ImageView::mouseMoveEvent(QMouseEvent *event){
    if(!m_drag.target()){QWidget::mouseMoveEvent(event);return;}
    if(!event->buttons().testFlag(Qt::LeftButton)){cancelDrag();event->accept();return;}
    if(!m_drag.active()&&m_drag.thresholdReached(event->globalPosition().toPoint())){
        m_scale=imageRect().width()/m_image.width();m_fit=false;m_drag.begin();setCursor(Qt::ClosedHandCursor);
    }
    if(m_drag.active()){m_origin=m_dragOrigin+event->globalPosition().toPoint()-m_drag.origin();m_focus=rect().center();constrainCrop();update();requestVisibleDetail();}
    event->accept();
}
void ImageView::mouseReleaseEvent(QMouseEvent *event){
    if(event->button()==Qt::LeftButton&&m_drag.target()){cancelDrag();event->accept();return;}QWidget::mouseReleaseEvent(event);
}
void ImageView::contextMenuEvent(QContextMenuEvent *event){
    if(m_avatarCrop){event->accept();return;}
    if(m_image.isNull()){event->ignore();return;}
    auto *menu=new AppMenu(this);menu->setAttribute(Qt::WA_DeleteOnClose);menu->setObjectName("imageViewMenu");
    auto *copy=menu->addAction(UiText::text("Copy"),this,[this]{
        auto *data=new QMimeData;data->setImageData(m_image);if(!m_source.isEmpty())data->setUrls({QUrl::fromLocalFile(m_source)});
        auto *clipboard=QApplication::clipboard();clipboard->setMimeData(data);
        if(clipboard->mimeData()&&clipboard->mimeData()->hasImage())AppToast::show(this,QString::fromUtf16(u"\u590d\u5236\u6210\u529f"),AppToast::Level::Success);
    });
    copy->setObjectName("imageViewCopy");
    auto *external=menu->addAction(QString::fromUtf16(u"\u5728\u5916\u90e8\u6253\u5f00"),this,[this]{
        FileShellCommands::openDefault(m_source,this,[this](bool ok){if(!ok)AppToast::show(this,QString::fromUtf16(u"\u65e0\u6cd5\u6253\u5f00\u6587\u4ef6"),AppToast::Level::Error);});
    });
    external->setObjectName("imageViewOpenExternal");external->setEnabled(!m_source.isEmpty());
    menu->popup(event->globalPos());event->accept();
}
