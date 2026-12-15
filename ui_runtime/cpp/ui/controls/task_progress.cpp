#include "task_progress.h"
#include "../theme/theme.h"
#include <QPainter>
#include <QFontMetrics>
TaskProgress::TaskProgress(QWidget *parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(progressText());
    connect(Theme::notifier(), &Theme::Notifier::scaleChanged, this, [this] { updateGeometry(); update(); });
}
void TaskProgress::setProgress(qint64 completed, qint64 total) {
    completed = qMax<qint64>(0, completed); total = qMax<qint64>(0, total);
    if (m_completed == completed && m_total == total) return;
    m_completed = completed; m_total = total; update();
    setAccessibleName(progressText());
}
QString TaskProgress::progressText() const {
    return m_total>0?QString::number(qRound(100*qBound(0.,double(m_completed)/m_total,1.)))+'%':m_pendingText.isEmpty()?QString(QChar(0x2026)):m_pendingText;
}
QSize TaskProgress::sizeHint() const {
    const QFontMetrics metrics(Theme::font(Theme::bodyFontPixels(),QFont::DemiBold));
    return {qMax(Theme::dp(160),metrics.horizontalAdvance(m_pendingText)+Theme::dp(48)),qMax(Theme::dp(Theme::taskProgressTrackHeight),metrics.height())};
}
void TaskProgress::paintEvent(QPaintEvent *) {
    QPainter painter(this);painter.setFont(Theme::font(Theme::bodyFontPixels(),QFont::DemiBold));
    const int labelWidth=qMin(width(),qMax(QFontMetrics(painter.font()).horizontalAdvance(QStringLiteral("100%")),QFontMetrics(painter.font()).horizontalAdvance(m_pendingText))+Theme::dp(2));
    const QRect label(width()-labelWidth,0,labelWidth,height());
    paint(painter,QRectF(0,0,qMax(0,label.left()-Theme::dp(8)),height()),m_completed,m_total,m_warning,false,m_track);
    painter.setFont(Theme::font(Theme::bodyFontPixels(),QFont::DemiBold));painter.setPen(m_warning?Theme::statusErrorTextColor():Theme::text);painter.drawText(label,Qt::AlignRight|Qt::AlignVCenter,progressText());
}
void TaskProgress::paint(QPainter &painter,const QRectF &bounds,qint64 completed,qint64 total,bool warning,bool selected,Track track){
    painter.save();painter.setRenderHint(QPainter::Antialiasing);painter.setPen(Qt::NoPen);
    const qreal trackHeight=qMin(bounds.height(),qreal(Theme::dp(track==Track::Thin?6:Theme::taskProgressTrackHeight)));
    const QRectF rail(bounds.left(),bounds.center().y()-trackHeight/2,bounds.width(),trackHeight);const qreal radius=rail.height()/2;
    painter.setBrush(selected?Theme::progressTrackColor().darker(Theme::dark?130:110):Theme::progressTrackColor()); painter.drawRoundedRect(rail, radius, radius);
    if(total>0&&completed>0){
      QRectF fill=rail;fill.setWidth(rail.width()*qBound(0.,double(completed)/total,1.));
      painter.setBrush(Theme::progressFillBrush(rail,warning));
      painter.drawRoundedRect(fill,radius,radius);
    }
    painter.restore();
}
