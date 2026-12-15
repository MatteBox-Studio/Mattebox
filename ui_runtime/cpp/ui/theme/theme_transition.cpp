#include "theme_transition.h"
#include "theme.h"
#include "theme_appearance.h"
#include <QEvent>
#include <QPainter>
#include <QPixmap>
#include <QVariantAnimation>
#include <QWidget>

namespace {
class ThemeFade final : public QWidget {
public:
    explicit ThemeFade(QWidget *window):QWidget(window),m_animation(this) {
        setObjectName("themeFadeOverlay");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(window->rect());
        m_previous=window->grab();
        window->installEventFilter(this);
        m_animation.setStartValue(1.0);m_animation.setEndValue(0.0);
        m_animation.setDuration(180);
        m_animation.setEasingCurve(QEasingCurve::InOutSine);
        connect(&m_animation,&QVariantAnimation::valueChanged,this,[this](const QVariant &value){
            m_opacity=value.toReal();ThemeAppearance::instance()->setTransitionProgress(1-m_opacity);update();
        });
        connect(&m_animation,&QVariantAnimation::finished,this,[this]{finish();});
    }
    ~ThemeFade()override{ThemeAppearance::instance()->endTransition();}
    void start(){show();raise();m_animation.start();}
protected:
    bool eventFilter(QObject *owner,QEvent *event) override {
        if(owner==parentWidget()&&(event->type()==QEvent::Resize||event->type()==QEvent::Hide)){
            m_animation.stop();finish();
        }
        return false;
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setOpacity(m_opacity);p.drawPixmap(QPoint(0,0),m_previous);
    }
private:
    void finish(){if(m_finished)return;m_finished=true;ThemeAppearance::instance()->endTransition();hide();m_previous=QPixmap();deleteLater();}
    QVariantAnimation m_animation;
    QPixmap m_previous;
    qreal m_opacity=1;
    bool m_finished=false;
};
}
void Theme::toggleWithFade(QWidget *window){
    if(!window)return;
    if(auto *previous=window->findChild<QWidget *>("themeFadeOverlay",Qt::FindDirectChildrenOnly))
        delete previous;
    auto *fade=new ThemeFade(window);ThemeAppearance::instance()->beginTransition();
    setDark(!dark);ThemeAppearance::instance()->commit();fade->start();
}
