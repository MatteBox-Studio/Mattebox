#pragma once
#include "app_toast.h"
#include "../../runtime/runtime_paths.h"
#include <QAbstractButton>
#include <QComboBox>
#include <QAbstractSlider>
#include <QLineEdit>
#include <QEvent>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <memory>

// User-edit debounce: not a layout or lifecycle repair timer.
class SettingsCommit final : public QObject {
public:
    enum class Result { Unchanged, Saved, Invalid, Failed };
    SettingsCommit(QWidget *host,std::function<Result()> save):QObject(host),m_host(host),m_save(std::move(save)) {
        m_delay.setSingleShot(true);m_delay.setInterval(360);
        connect(&m_delay,&QTimer::timeout,this,[this]{commit(false);});
        host->installEventFilter(this);
    }
    static SettingsCommit *observe(QWidget *host,std::function<QVariant()> snapshot) {
        auto previous=std::make_shared<QVariant>(snapshot());
        return new SettingsCommit(host,[snapshot=std::move(snapshot),previous]{
            const auto current=snapshot();if(current==*previous)return Result::Unchanged;
            auto settings=RuntimePaths::settings();settings.sync();
            if(settings.status()!=QSettings::NoError)return Result::Failed;
            *previous=current;return Result::Saved;
        });
    }
    void bind(QLineEdit *input) {
        connect(input,&QLineEdit::textEdited,this,[this]{schedule();});
        connect(input,&QLineEdit::editingFinished,this,[this]{commit(true);});
    }
    void schedule() { m_delay.start(); }
    void cancel() { m_delay.stop(); }
    void bind(QAbstractButton *button) { connect(button,&QAbstractButton::clicked,this,[this]{commit();}); }
    void bind(QComboBox *select) { connect(select,&QComboBox::activated,this,[this](int){commit();}); }
    void bind(QAbstractSlider *slider) {
        connect(slider,&QAbstractSlider::actionTriggered,this,[this](int){schedule();});
        connect(slider,&QAbstractSlider::sliderReleased,this,[this]{commit();});
    }
    Result commit(bool reportInvalid=true,const QString &successText={}) {
        m_delay.stop();const auto result=m_save();
        if(result==Result::Unchanged || (result==Result::Invalid&&!reportInvalid))return result;
        AppToast::show(m_host->window(),result==Result::Saved&&!successText.isEmpty()?QString::fromUtf16(u"\u4fdd\u5b58\u6210\u529f\uff0c")+successText:QString::fromUtf16(result==Result::Saved?
            u"\u4fdd\u5b58\u6210\u529f":result==Result::Invalid?
            u"\u8bf7\u68c0\u67e5\u586b\u5199\u7684\u5185\u5bb9":u"\u4fdd\u5b58\u5931\u8d25"),
            result==Result::Saved?AppToast::Level::Success:AppToast::Level::Warning);
        return result;
    }
private:
    bool eventFilter(QObject *,QEvent *event) override {
        if(event->type()==QEvent::Hide && m_delay.isActive())commit(false);
        return false;
    }
    QWidget *m_host;
    QTimer m_delay;
    std::function<Result()> m_save;
};
