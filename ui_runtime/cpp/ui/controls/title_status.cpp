#include "title_status.h"
#include "../../runtime/resource_monitor.h"
#include "../theme/theme.h"
#include <QEvent>
#include <QPainter>
#include <QShowEvent>
#include <QHideEvent>

namespace {
QString percent(double value,bool memory=false){
    if(value<0)return "--";
    if(memory&&value<1)return QString::number(value,'f',2)+"%";
    return value<10?QString::number(value,'f',1)+"%":QString::number(qRound(value))+"%";
}
}
TitleStatus::TitleStatus(QWidget *parent):QWidget(parent),m_monitor(ResourceMonitor::instance()){
    setObjectName("titleResourceStats");setProperty("scaleManaged",true);
    setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);
    window()->installEventFilter(this);
    connect(m_monitor,&ResourceMonitor::optionsChanged,this,[this]{refresh();updateActivity();});
    connect(m_monitor,&ResourceMonitor::sampleChanged,this,&TitleStatus::refresh);
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this](int){setFixedWidth(sizeHint().width());updateGeometry();update();});
    refresh();setFixedWidth(sizeHint().width());updateActivity();
}
TitleStatus::~TitleStatus(){
    // Releasing the last consumer can synchronously emit sampleChanged.
    disconnect(m_monitor,nullptr,this,nullptr);
    m_monitor->setConsumerActive(this,false);
}
void TitleStatus::updateActivity(){m_monitor->setConsumerActive(this,isVisible()&&!window()->isMinimized());}
void TitleStatus::showEvent(QShowEvent *event){QWidget::showEvent(event);updateActivity();}
void TitleStatus::hideEvent(QHideEvent *event){
    m_monitor->setConsumerActive(this,false);QWidget::hideEvent(event);
}
bool TitleStatus::eventFilter(QObject *owner,QEvent *event){
    if(owner==window()&&event->type()==QEvent::WindowStateChange)updateActivity();
    return QWidget::eventFilter(owner,event);
}
QSize TitleStatus::sizeHint() const{return {QFontMetrics(Theme::font(Theme::bodyFontPixels())).horizontalAdvance(m_text),Theme::chromeHeight()};}
QSize TitleStatus::minimumSizeHint() const{return sizeHint();}
void TitleStatus::refresh(){
    const auto sample=m_monitor->displaySample();QStringList parts;
    if(m_monitor->enabled(ResourceMonitor::Cpu))parts<<"CPU "+percent(sample.value("cpu",-1.).toDouble());
    if(m_monitor->enabled(ResourceMonitor::Memory)){
        const double memory=sample.value("memory",-1.).toDouble();
        QString text=m_monitor->enabled(ResourceMonitor::MemoryPercent)?percent(sample.value("memoryPercent",-1.).toDouble(),true):
            memory<0?"-- MB":QString::number(qRound(memory))+" MB";
        parts<<"RAM "+text;
    }
    if(m_monitor->enabled(ResourceMonitor::Gpu))parts<<"GPU "+percent(sample.value("gpu",-1.).toDouble());
    const auto text=parts.join(" | ");
    if(text==m_text)return;
    m_text=text;setAccessibleName(m_text);
    setToolTip(m_text);
    setFixedWidth(sizeHint().width());
    updateGeometry();update();
}
void TitleStatus::paintEvent(QPaintEvent *){
    QPainter painter(this);painter.setFont(Theme::font(Theme::bodyFontPixels()));painter.setPen(Theme::titleTextColor("caption"));
    painter.drawText(rect(),Qt::AlignLeft|Qt::AlignVCenter,m_text);
}
