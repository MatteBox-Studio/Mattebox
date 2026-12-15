#pragma once
#include <QWidget>
#include <QImage>
#include <QVector>
#include <functional>
#include "pointer_input.h"

class ImageView final:public QWidget {
public:
    explicit ImageView(QWidget *parent=nullptr);
    void setImage(QImage image,const QString &source={},QSize sourceSize={},quint64 sourceBytes=0,bool preserveViewport=false);
    void setDetailRequest(std::function<void(int)> request){m_detailRequest=std::move(request);}
    void setRegionRequest(std::function<void(QRect,int,QPoint)> request){m_regionRequest=std::move(request);}
    void setRegionImage(QImage image,const QRect &sourceRegion,bool focusTile=false);
    void rejectRegionImage(const QRect &sourceRegion);
    const QImage &image()const{return m_image;}
    const QImage &regionImage()const{return m_regionImage;}
    QRect regionSource()const{return m_regionSource;}
    QSize sourceSize()const{return m_sourceSize;}
    quint64 sourceBytes()const{return m_sourceBytes;}
    QRectF imageRect()const;
    QPointF imagePosition(QPointF point)const;
    void setAvatarCropEnabled(bool enabled);
    QImage croppedImage(int side=256) const;
protected:
    bool event(QEvent *)override;
    void paintEvent(QPaintEvent *)override;
    void wheelEvent(QWheelEvent *)override;
    void mousePressEvent(QMouseEvent *)override;
    void mouseMoveEvent(QMouseEvent *)override;
    void mouseReleaseEvent(QMouseEvent *)override;
    void contextMenuEvent(QContextMenuEvent *)override;
private:
    struct Region { QImage image;QRect source; };
    void requestVisibleDetail();
    void cancelDrag();
    QRectF cropRect()const;
    void constrainCrop();
    QImage m_image;
    QImage m_regionImage,m_focusImage;
    QRect m_regionSource,m_focusSource,m_requestedRegion;
    QVector<Region> m_retainedRegions;
    qint64 m_retainedRegionBytes=0;
    QPoint m_lastRequiredCenter;
    int m_requestedSide=0;
    QPointF m_focus;
    QString m_source;
    QPointF m_origin,m_dragOrigin;
    qreal m_scale=1;
    bool m_fit=true;
    bool m_avatarCrop=false;
    QSize m_sourceSize;
    quint64 m_sourceBytes=0;
    QString m_metadataLabel;
    std::function<void(int)> m_detailRequest;
    std::function<void(QRect,int,QPoint)> m_regionRequest;
    PointerInput::DragGesture m_drag;
};
