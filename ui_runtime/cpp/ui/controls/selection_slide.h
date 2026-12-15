#pragma once

#include <QVariantAnimation>
#include <QWidget>
#include <functional>

// One moving background in the owner's backing store; children keep their input geometry.
class SelectionSlide final {
public:
  bool active() const { return m_motion != nullptr; }
  QRectF frame() const { return m_frame; }

  void start(QWidget *host,const char *name,const QRectF &from,
             std::function<QRectF()> destination,std::function<void()> finished){
    m_start=active()?m_frame:from;
    if(!m_motion){
      m_motion=new QVariantAnimation(host);
      m_motion->setObjectName(QString::fromLatin1(name));
      m_motion->setDuration(180);
      m_motion->setEasingCurve(QEasingCurve::OutCubic);
      m_motion->setStartValue(0.);
      m_motion->setEndValue(1.);
      QObject::connect(m_motion,&QVariantAnimation::valueChanged,host,[this,host,destination](const QVariant &value){
        const auto target=destination();
        const qreal t=value.toReal();
        const auto previous=m_frame;
        m_frame=QRectF(m_start.topLeft()*(1.-t)+target.topLeft()*t,m_start.size()*(1.-t)+target.size()*t);
        host->update(previous.united(m_frame).toAlignedRect());
      });
      QObject::connect(m_motion,&QVariantAnimation::finished,host,[this,host,finished]{
        stop(host);
        finished();
      });
    }
    m_motion->stop();
    m_frame=m_start;
    m_motion->setCurrentTime(0);
    m_motion->start();
    host->update(m_frame.toAlignedRect());
  }

  void stop(QWidget *host){
    if(!m_motion)return;
    m_motion->stop();
    m_motion->deleteLater();
    m_motion=nullptr;
    host->update(m_frame.toAlignedRect());
    m_frame={};
  }

private:
  QVariantAnimation *m_motion=nullptr;
  QRectF m_start,m_frame;
};
