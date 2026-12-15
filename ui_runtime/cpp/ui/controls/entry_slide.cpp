#include "entry_slide.h"
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QPainter>
#include <QPointer>
#include <QVariantAnimation>
#include <QWidget>
#include <QtMath>

namespace {
constexpr qint64 FrameBytes=16*1024*1024;
bool admitted(const QSize &size){
    return size.width()>0&&size.height()>0&&qint64(size.width())*size.height()*4<=FrameBytes;
}
QSize physicalSize(const QWidget *widget){
    return (QSizeF(widget->size())*widget->devicePixelRatioF()).toSize();
}
class SlideOverlay final:public QWidget {
public:
    SlideOverlay(QWidget *panel,QWidget *content,const QPixmap &previous,QPoint oldContent,
                 QPoint oldPanel,bool forward,std::function<void()> finished,std::function<void(qreal)> progress)
        :QWidget(panel->parentWidget()?panel->parentWidget():panel->window()),m_panel(panel),m_content(content),
         m_previous(previous),m_oldPanel(oldPanel),m_newPanel(panel->pos()),
         m_managed(panel->property("entryPositionManagedByHost").toBool()),m_direction(forward?1:-1),
         m_wasEnabled(content->isEnabled()),m_wasTransparent(panel->testAttribute(Qt::WA_TransparentForMouseEvents)),
         m_finished(std::move(finished)),m_progressCallback(std::move(progress)){
        setObjectName("sharedEntrySlide");setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(parentWidget()->rect());parentWidget()->installEventFilter(this);panel->installEventFilter(this);
        m_oldContent=parentWidget()->mapFrom(panel->window(),oldContent);
        m_opacity=new QGraphicsOpacityEffect(content);m_opacity->setOpacity(0);content->setGraphicsEffect(m_opacity);
        panel->setProperty("entryTransitionActive",true);panel->setProperty("entryTransitionPreparing",true);
        panel->setProperty("entryTransitionTargetPosition",panel->pos());panel->setAttribute(Qt::WA_TransparentForMouseEvents);
        content->setEnabled(false);if(!m_managed)panel->move(m_oldPanel);
        connect(panel,&QObject::destroyed,this,&QObject::deleteLater);
        m_motion.setDuration(260);m_motion.setStartValue(0.);m_motion.setEndValue(1.);m_motion.setEasingCurve(QEasingCurve::InOutCubic);
        connect(&m_motion,&QVariantAnimation::valueChanged,this,[this](const QVariant &value){
            m_progress=value.toReal();QPointer<SlideOverlay> guard(this);if(m_progressCallback)m_progressCallback(m_progress);
            if(!guard||m_restored)return;if(m_panel&&!m_managed)m_panel->move(m_oldPanel+(m_newPanel-m_oldPanel)*m_progress);update();
        });
        connect(&m_motion,&QVariantAnimation::finished,this,[this]{finish(true);});
        show();raise();
        QMetaObject::invokeMethod(this,[this]{
            if(!m_panel||!m_content||!m_opacity){finish(false);return;}
            m_newPanel=m_panel->property("entryTransitionTargetPosition").toPoint();
            m_newContent=m_content->mapTo(parentWidget(),QPoint());if(!m_managed)m_newContent+=m_newPanel-m_panel->pos();
            QPointer<SlideOverlay> guard(this);m_content->setEnabled(m_wasEnabled);if(!guard||m_restored)return;if(!m_content||!m_opacity){finish(false);return;}
            m_opacity->setOpacity(1);m_next=EntrySlide::capture(m_content);if(!guard||m_restored)return;if(!m_content||!m_opacity){finish(false);return;}
            m_opacity->setOpacity(0);m_content->setEnabled(false);if(!guard||m_restored)return;if(!m_panel){finish(false);return;}
            m_panel->setProperty("entryTransitionPreparing",false);m_panel->setProperty("entryTransitionTargetPosition",QVariant());
            if(m_next.isNull()){finish(true);return;}m_motion.start();
        },Qt::QueuedConnection);
    }
    ~SlideOverlay() override{restore();}
protected:
    bool eventFilter(QObject *object,QEvent *event)override{
        if(object==parentWidget()&&event->type()==QEvent::Resize)setGeometry(parentWidget()->rect());
        if((object==parentWidget()||object==m_panel)&&event->type()==QEvent::Hide)finish(false);
        return QWidget::eventFilter(object,event);
    }
    void paintEvent(QPaintEvent *)override{
        if(!m_panel)return;QPainter painter(this);painter.setClipRect(QRect(m_panel==parentWidget()?0:m_panel->x(),0,m_panel->width(),height()));
        const int distance=m_panel->width(),displacement=m_managed?0:m_newPanel.y()-m_oldPanel.y();
        const QPoint vertical(0,qRound(displacement*m_progress));
        const QPoint target=m_managed&&m_content?m_content->mapTo(parentWidget(),QPoint()):m_newContent;
        painter.setOpacity(1-m_progress);painter.drawPixmap(m_oldContent+vertical-QPoint(qRound(m_direction*distance*m_progress),0),m_previous);
        painter.setOpacity(m_progress);painter.drawPixmap(target-QPoint(0,displacement)+vertical+QPoint(qRound(m_direction*distance*(1-m_progress)),0),m_next);
    }
private:
    void restore(){
        if(m_restored)return;m_restored=true;m_motion.stop();
        if(m_content){if(m_content->graphicsEffect()==m_opacity)m_content->setGraphicsEffect(nullptr);m_content->setEnabled(m_wasEnabled);}
        if(m_panel){if(!m_managed)m_panel->move(m_newPanel);m_panel->setAttribute(Qt::WA_TransparentForMouseEvents,m_wasTransparent);
            m_panel->setProperty("entryTransitionActive",false);m_panel->setProperty("entryTransitionPreparing",false);m_panel->setProperty("entryTransitionTargetPosition",QVariant());}
    }
    void finish(bool notify){
        if(m_restored)return;restore();const auto callback=std::move(m_finished);QPointer<SlideOverlay> guard(this);
        if(notify&&callback)callback();if(guard)deleteLater();
    }
    QPointer<QWidget> m_panel,m_content;
    QPointer<QGraphicsOpacityEffect> m_opacity;
    QPixmap m_previous,m_next;QPoint m_oldContent,m_newContent,m_oldPanel,m_newPanel;
    bool m_managed=false;int m_direction=1;bool m_wasEnabled=false,m_wasTransparent=false,m_restored=false;
    qreal m_progress=0;std::function<void()> m_finished;std::function<void(qreal)> m_progressCallback;QVariantAnimation m_motion;
};
}
QPixmap EntrySlide::capture(QWidget *widget){
    if(!widget)return {};
    const QSize size=physicalSize(widget);if(!admitted(size))return {};
    QPixmap image(size);image.setDevicePixelRatio(widget->devicePixelRatioF());image.fill(Qt::transparent);
    widget->render(&image,QPoint(),QRegion(),QWidget::DrawChildren);return image;
}
void EntrySlide::start(QWidget *panel,QWidget *content,const QPixmap &previous,const QPoint &oldContent,const QPoint &oldPanel,
                       bool forward,std::function<void()> finished,std::function<void(qreal)> progress){
    if(!panel||!content||!panel->isAncestorOf(content)||content->graphicsEffect()||panel->property("entryTransitionActive").toBool()||
       previous.isNull()||!admitted(previous.size())||!admitted(physicalSize(content))){if(finished)finished();return;}
    new SlideOverlay(panel,content,previous,oldContent,oldPanel,forward,std::move(finished),std::move(progress));
}
