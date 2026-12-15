#include "app_toast.h"
#include "surface.h"
#include "../theme/theme.h"
#include "../theme/localized_text.h"
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QHash>
#include <QSet>
#include <QPointer>
#include <QTimer>
#include <QApplication>
#include <QClipboard>
#include <QScreen>
#include <QWindow>
#include <functional>
#include "app_menu.h"
#include "selectable_label.h"
#include "popup_surface.h"
#include "action_button.h"
#include <QAction>
#include "../../windowing/frameless_window.h"

namespace {
class Toast final : public QObject {
    QPointer<QWidget> m_host;
    QPointer<QWidget> m_popup;
    QPointer<Surface> m_surface;
    SelectableLabel *m_text;
    QString m_message;
    AppToast::Level m_level;
    QSet<QString> m_keys;
    quint64 m_anonymousCount = 0;
    QLabel *m_repeat = nullptr;
    ActionButton *m_close=nullptr;
    QTimer m_expiry;
    QPointer<AppMenu> m_menu;
    std::function<void()> m_relayout;
    QPointer<QScreen> m_screen;
    QMetaObject::Connection m_screenGeometry;
    void updateExpiry(){
        if(!m_surface)return;
        if(m_surface->underMouse()||!m_text->selectedText().isEmpty()||m_menu)m_expiry.stop();
        else if(!m_expiry.isActive())m_expiry.start(Theme::toastDurationMs);
    }
    void position(){if(m_relayout)m_relayout();else positionAt(0);}
    void dismiss(){
        m_expiry.stop();if(m_menu)m_menu->close();if(m_surface)m_surface->hide();QObject::deleteLater();
    }
public:
    quint64 count()const{return quint64(m_keys.size())+m_anonymousCount;}
    void updateCounter(){
        const auto total=count();
        if(total<=1){if(m_repeat){delete m_repeat;m_repeat=nullptr;}return;}
        if(!m_repeat){
            m_repeat=new QLabel(m_surface);m_repeat->setObjectName("sharedToastRepeat");
            m_repeat->setTextFormat(Qt::PlainText);m_repeat->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);
            auto *row=static_cast<QHBoxLayout *>(m_surface->layout());row->insertWidget(row->count()-1,m_repeat);
        }
        m_repeat->setText(QStringLiteral("x %1").arg(total));m_repeat->show();
    }
public:
    int positionAt(int offset){
        if(!m_host||!m_surface)return 0;
        auto *screen=m_popup?m_popup->screen():m_host->screen();
        if(m_screen!=screen){
            disconnect(m_screenGeometry);m_screen=screen;
            if(screen)m_screenGeometry=connect(screen,&QScreen::availableGeometryChanged,this,[this]{position();});
        }
        const bool floating=m_surface->isWindow();
        QRect visible=floating?(screen?screen->availableGeometry():QRect(m_host->mapToGlobal(QPoint()),m_host->size())):m_host->rect();
        if(!floating)if(auto *window=qobject_cast<FramelessWindow *>(m_host.data())){
            const int inset=window->shadowInset();visible.adjust(inset,inset,-inset,-inset);
        }
        for(auto *parent=floating?nullptr:m_host->parentWidget();parent;parent=parent->parentWidget())
            visible=visible.intersected(QRect(m_host->mapFromGlobal(parent->mapToGlobal(QPoint())),parent->size()));
        if(screen&&!floating)visible=visible.intersected(QRect(m_host->mapFromGlobal(screen->availableGeometry().topLeft()),screen->availableGeometry().size()));
        if(visible.isEmpty()){m_surface->hide();return 0;}
        const int margin=Theme::dp(16);
        const int inset=qMin(margin,qMin(visible.width(),visible.height())/4);
        visible.adjust(inset,inset,-inset,-inset);
        if(!floating)visible.setBottom(visible.bottom()-offset);
        if(visible.isEmpty()){m_surface->hide();return 0;}
        const int available=qMax(1,qMin(visible.width(),Theme::dp(560)));
        const int shadow=floating?Surface::elevationShadowInset():0;
        auto *row=m_surface->layout();
        row->setSpacing(Theme::dp(8));
        row->setContentsMargins(Theme::dp(14)+shadow,Theme::dp(10)+shadow,Theme::dp(10)+shadow,Theme::dp(10)+(floating?shadow+Surface::elevationShadowOffset():m_surface->shadowInset()));
        m_surface->setPalette(Theme::palette(m_surface));m_text->setFont(Theme::font(Theme::bodyFontPixels()));
        m_close->setFixedSize(Theme::dp(20),Theme::dp(20));
        if(m_repeat)m_repeat->setFont(Theme::font(Theme::bodyFontPixels()));
        const int repeatWidth=m_repeat?m_repeat->sizeHint().width()+row->spacing():0;
        const int commandWidth=m_close->width()+row->spacing();
        m_text->setMinimumWidth(0);m_text->setMaximumWidth(QWIDGETSIZE_MAX);
        // Ask the actual selectable QLabel for its unwrapped native extent;
        // font-ink bounds alone do not describe its text-control layout.
        m_text->setWordWrap(false);const int natural=m_text->sizeHint().width();m_text->setWordWrap(true);
        const auto margins=row->contentsMargins();
        const int horizontalMargins=margins.left()+margins.right();
        const int textAvailable=qMax(1,available-horizontalMargins-repeatWidth-commandWidth);
        m_text->setMaximumWidth(textAvailable);
        if(!m_message.contains('\n')&&natural<=textAvailable)m_text->setMinimumWidth(natural);
        row->setSizeConstraint(QLayout::SetNoConstraint);
        row->invalidate();
        row->activate();
        // Wrapped QLabel::sizeHint intentionally prefers a narrow paragraph.
        // Toasts instead use their natural single-line width until the cap.
        const int width=qMin(available,natural+horizontalMargins+repeatWidth+commandWidth);
        const bool wrapped=m_message.contains('\n')||natural>width-horizontalMargins-repeatWidth-commandWidth;
        row->setAlignment(m_close,wrapped?Qt::AlignTop:Qt::AlignVCenter);
        const int height=qMin(visible.height(),row->hasHeightForWidth()?row->heightForWidth(width):m_surface->sizeHint().height());
        m_surface->setMinimumSize(0,0);
        QRect geometry(visible.left()+(visible.width()-width)/2,visible.bottom()+1-height,width,height);
        if(m_popup){
            QRect body=m_popup->rect();if(auto *menu=dynamic_cast<AppMenu *>(m_popup.data()))body=menu->bodyRect();
            body.translate(m_popup->mapToGlobal(QPoint()));const int gap=Theme::dp(8);
            const QList<QPoint> positions{{body.center().x()-width/2,body.bottom()+1+gap+offset},
                {body.right()+1+gap,body.bottom()+1-height-offset},{body.left()-gap-width,body.bottom()+1-height-offset},
                {body.center().x()-width/2,body.top()-gap-height-offset}};
            const auto hostOrigin=m_host->mapToGlobal(QPoint());
            const auto area=floating?visible:visible.translated(hostOrigin);bool placed=false;
            for(const auto &position:positions){const QRect candidate(position,QSize(width,height));if(area.contains(candidate)&&!candidate.intersects(body)){geometry=floating?candidate:candidate.translated(-hostOrigin);placed=true;break;}}
            if(!placed&&!floating){
                m_surface->setWindowFlags(Qt::ToolTip);PopupSurface::prepare(m_surface);
                m_surface->setWindowFlag(Qt::WindowDoesNotAcceptFocus);m_surface->setAttribute(Qt::WA_ShowWithoutActivating);
                return positionAt(offset);
            }
        }
        m_surface->setGeometry(geometry);
        row->setGeometry(m_surface->rect());
        m_surface->show();
        m_surface->raise();
        return height;
    }
private:
    bool eventFilter(QObject *object,QEvent *event) override{
        if(object!=m_surface&&object!=m_text&&(event->type()==QEvent::Resize||event->type()==QEvent::Move||event->type()==QEvent::PaletteChange||event->type()==QEvent::ScreenChangeInternal))position();
        if(object==m_host&&event->type()==QEvent::Hide){if(m_surface)m_surface->hide();deleteLater();}
        if(object==m_surface&&(event->type()==QEvent::Enter||event->type()==QEvent::Leave))
            QMetaObject::invokeMethod(this,[this]{updateExpiry();},Qt::QueuedConnection);
        if(object==m_text&&(event->type()==QEvent::MouseButtonRelease||event->type()==QEvent::KeyRelease))
            QMetaObject::invokeMethod(this,[this]{updateExpiry();},Qt::QueuedConnection);
        return QObject::eventFilter(object,event);
    }
public:
    void setRelayout(std::function<void()> callback){m_relayout=std::move(callback);}
    Toast(QWidget *host,const QString &text,AppToast::Level level,QWidget *popup):QObject(host),m_host(host),m_popup(popup),
        m_surface(new Surface(Surface::Kind::Toolbar,host)),m_text(new SelectableLabel(text,m_surface,true)),m_message(text),m_level(level){
        setObjectName("sharedCommandToast");m_surface->setObjectName("sharedToastSurface");
        Surface::setNotificationElevation(m_surface);
        if(popup)popup->installEventFilter(this);
        m_text->setObjectName("sharedToastText");m_text->setTextFormat(Qt::PlainText);m_text->setWordWrap(true);
        m_surface->setTone(static_cast<Surface::Tone>(level));
        m_surface->setProperty("toastLevel",int(level));m_surface->setFocusPolicy(Qt::NoFocus);
        connect(m_text,&SelectableLabel::menuOpened,this,[this](AppMenu *menu){
            m_menu=menu;m_expiry.stop();
            connect(menu,&QMenu::aboutToHide,this,[this,menu]{
                if(m_menu==menu){m_menu.clear();updateExpiry();}
            });
        });
        connect(m_text,&SelectableLabel::menuSelectionChanged,this,[this]{updateExpiry();});
        auto *row=new QHBoxLayout(m_surface);row->setSpacing(Theme::dp(8));row->addWidget(m_text);
        auto *close=new QAction(QString::fromUtf16(u"\u5173\u95ed\u63d0\u793a"),m_surface);
        m_close=new ActionButton(close,"close-action",20,m_surface,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
        m_close->setObjectName("sharedToastClose");m_close->setIconOnly(true);m_close->setGlyphScale(60);m_close->setFocusPolicy(Qt::NoFocus);row->addWidget(m_close);
        connect(close,&QAction::triggered,this,[this]{dismiss();});
        for(auto *ancestor=host;ancestor;ancestor=ancestor->parentWidget())ancestor->installEventFilter(this);
        if(auto *window=host->window()->windowHandle())connect(window,&QWindow::screenChanged,this,[this]{position();});
        m_surface->installEventFilter(this);m_text->installEventFilter(this);
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this](int){position();});
        m_expiry.setSingleShot(true);
        connect(&m_expiry,&QTimer::timeout,this,[this]{dismiss();});
        position();m_expiry.start(Theme::toastDurationMs);
    }
    ~Toast()override{
        if(m_menu)m_menu->disconnect(this);
        delete m_surface.data();
    }
    bool matches(const QString &message,AppToast::Level level)const{return m_surface&&!m_surface->isHidden()&&message==m_message&&level==m_level;}
    bool hasKey(const QString &key)const{return !key.isEmpty()&&m_keys.contains(key);}
    bool replaceOnlyKey(const QString &key,const QString &message,AppToast::Level level){
        if(!hasKey(key)||count()!=1||!m_surface||m_surface->isHidden())return false;
        m_message=message;m_level=level;m_text->setText(message);updateCounter();
        m_surface->setTone(static_cast<Surface::Tone>(level));m_surface->setProperty("toastLevel",int(level));
        position();m_expiry.stop();updateExpiry();return true;
    }
    bool addKey(const QString &key,const QString &message,AppToast::Level level){
        if(key.isEmpty()||!matches(message,level))return false;
        if(!m_keys.contains(key)){m_keys.insert(key);updateCounter();position();}
        m_expiry.stop();updateExpiry();return true;
    }
    bool repeat(const QString &message,AppToast::Level level,quint64 increment=1){
        if(!m_surface||m_surface->isHidden()||message!=m_message||level!=m_level)return false;
        m_anonymousCount+=increment;updateCounter();
        position();m_expiry.stop();updateExpiry();return true;
    }
    bool removeKey(const QString &key){
        if(!m_keys.remove(key))return false;
        if(!count()){dismiss();return true;}
        updateCounter();position();return true;
    }
    void cancel(){dismiss();}
};
class ToastStack final : public QObject {
    struct Pending {QSet<QString> keys;QString text;AppToast::Level level;quint64 anonymousCount=0;QPointer<QWidget> popup;
        quint64 count()const{return quint64(keys.size())+anonymousCount;}};
    QPointer<QWidget> m_host;
    QList<QPointer<Toast>> m_active;
    QList<Pending> m_pending;
    QHash<QString,QPointer<QTimer>> m_delayed;
    bool m_layingOut=false;
    void pruneRetired(){m_active.removeIf([](const auto &toast){return !toast||!toast->count();});}
    void counts(){pruneRetired();setProperty("visibleCount",m_active.size());setProperty("pendingCount",m_pending.size());}
    void admit(Pending message){
        auto *toast=new Toast(m_host,message.text,message.level,message.popup);m_active.append(toast);
        QPointer<ToastStack> guard=this;
        toast->setRelayout([guard]{if(guard)guard->reflow();});
        connect(toast,&QObject::destroyed,this,[this]{
            m_active.removeIf([](const auto &item){return item.isNull();});
            if(m_host&&m_host->isVisible()&&!m_pending.isEmpty())admit(m_pending.takeFirst());
            counts();reflow();
        });
        for(const auto &key:message.keys)toast->addKey(key,message.text,message.level);
        if(message.anonymousCount)toast->repeat(message.text,message.level,message.anonymousCount);
        counts();reflow();
    }
    bool eventFilter(QObject *,QEvent *event) override{
        if(event->type()==QEvent::Hide)m_pending.clear();
        return false;
    }
public:
    explicit ToastStack(QWidget *host):QObject(host),m_host(host){setObjectName("sharedToastStack");host->installEventFilter(this);}
    void reflow(){
        if(m_layingOut||!m_host)return;
        m_layingOut=true;int offset=0;
        for(const auto &item:std::as_const(m_active))if(item)offset+=item->positionAt(offset)+Theme::dp(8);
        m_layingOut=false;
    }
    void push(const QString &key,const QString &text,AppToast::Level level,QWidget *popup){
        pruneRetired();
        if(!key.isEmpty()){
            if(auto delayed=m_delayed.take(key)){delayed->stop();delayed->deleteLater();}
            for(const auto &toast:std::as_const(m_active))if(toast&&toast->hasKey(key)){
                if(toast->matches(text,level)){toast->addKey(key,text,level);return;}
                if(toast->replaceOnlyKey(key,text,level))return;toast->removeKey(key);break;
            }
            for(auto it=m_pending.begin();it!=m_pending.end();++it)if(it->keys.remove(key)){
                if(!it->count())m_pending.erase(it);break;
            }
        }
        for(const auto &toast:std::as_const(m_active))if(toast&&(key.isEmpty()?toast->repeat(text,level):toast->addKey(key,text,level)))return;
        for(auto &message:m_pending)if(message.text==text&&message.level==level){if(key.isEmpty())++message.anonymousCount;else message.keys.insert(key);return;}
        Pending message{{},text,level,key.isEmpty()?1u:0u,popup};if(!key.isEmpty())message.keys.insert(key);
        if(m_active.size()<3)admit(std::move(message));
        else {
            if(m_pending.size()==32)m_pending.removeFirst();
            m_pending.append(std::move(message));counts();
        }
    }
    void delay(const QString &key,const QString &text,AppToast::Level level,QWidget *popup,int delayMs){
        if(key.isEmpty()||delayMs<1)return;
        // One physical directory operation owns one deadline. Repeated user
        // requests join that operation and must not keep postponing its receipt.
        if(m_delayed.contains(key))return;
        auto *deadline=new QTimer(this);deadline->setSingleShot(true);m_delayed.insert(key,deadline);
        connect(deadline,&QTimer::timeout,this,[this,key,text,level,popup,deadline]{
            if(m_delayed.value(key)==deadline)m_delayed.remove(key);deadline->deleteLater();push(key,text,level,popup);
        });deadline->start(delayMs);
    }
    void cancel(const QString &key){
        if(key.isEmpty())return;
        if(auto delayed=m_delayed.take(key)){delayed->stop();delayed->deleteLater();}
        for(auto it=m_pending.begin();it!=m_pending.end();)if(it->keys.remove(key)&&!it->count())it=m_pending.erase(it);else ++it;
        const auto active=m_active;for(const auto &toast:active)if(toast)toast->removeKey(key);
        counts();reflow();
    }
    bool replaceVisible(const QString &key,const QString &text,AppToast::Level level){
        if(key.isEmpty())return false;
        if(auto delayed=m_delayed.take(key)){delayed->stop();delayed->deleteLater();}
        bool visible=false;const auto active=m_active;for(const auto &toast:active)if(toast&&toast->hasKey(key)){
            if(toast->replaceOnlyKey(key,text,level))return true;toast->removeKey(key);visible=true;break;
        }
        for(auto it=m_pending.begin();it!=m_pending.end();++it)if(it->keys.remove(key)){visible=true;if(!it->count())m_pending.erase(it);break;}
        if(visible){pruneRetired();push(key,text,level,nullptr);}return visible;
    }
};
}
void AppToast::show(QWidget *host,const QString &text,Level level){
    showOrReplace(host,{},text,level);
}
void AppToast::showOrReplace(QWidget *host,const QString &key,const QString &text,Level level){
    if(!host||text.isEmpty())return;
    host=host->window();QWidget *popup=nullptr;
    if(host->windowType()==Qt::Popup){
        popup=host;auto *owner=host->parentWidget();
        while(owner&&owner->window()->windowType()==Qt::Popup)owner=owner->window()->parentWidget();
        if(owner)host=owner->window();
    }
    auto *stack=dynamic_cast<ToastStack *>(host->findChild<QObject *>("sharedToastStack",Qt::FindDirectChildrenOnly));
    if(!stack)stack=new ToastStack(host);
    const auto fallback=level==Level::Success?QString::fromUtf16(u"\u64cd\u4f5c\u5df2\u5b8c\u6210"):level==Level::Error?QString::fromUtf16(u"\u64cd\u4f5c\u672a\u5b8c\u6210\uff0c\u8be6\u7ec6\u539f\u56e0\u5df2\u8bb0\u5165\u65e5\u5fd7"):QString::fromUtf16(u"\u64cd\u4f5c\u63d0\u793a\u5df2\u8bb0\u5165\u65e5\u5fd7");
    stack->push(key,UiText::notification(text,fallback),level,popup);
}
void AppToast::showAfter(QWidget *host,const QString &key,const QString &text,Level level,int delayMs){
    if(!host||key.isEmpty()||text.isEmpty()||delayMs<1)return;
    host=host->window();QWidget *popup=nullptr;
    if(host->windowType()==Qt::Popup){
        popup=host;auto *owner=host->parentWidget();
        while(owner&&owner->window()->windowType()==Qt::Popup)owner=owner->window()->parentWidget();
        if(owner)host=owner->window();
    }
    auto *stack=dynamic_cast<ToastStack *>(host->findChild<QObject *>("sharedToastStack",Qt::FindDirectChildrenOnly));
    if(!stack)stack=new ToastStack(host);
    const auto fallback=level==Level::Success?QString::fromUtf16(u"\u64cd\u4f5c\u5df2\u5b8c\u6210"):level==Level::Error?QString::fromUtf16(u"\u64cd\u4f5c\u672a\u5b8c\u6210\uff0c\u8be6\u7ec6\u539f\u56e0\u5df2\u8bb0\u5165\u65e5\u5fd7"):QString::fromUtf16(u"\u64cd\u4f5c\u63d0\u793a\u5df2\u8bb0\u5165\u65e5\u5fd7");
    stack->delay(key,UiText::notification(text,fallback),level,popup,delayMs);
}
bool AppToast::replaceVisible(QWidget *host,const QString &key,const QString &text,Level level){
    if(!host||key.isEmpty()||text.isEmpty())return false;host=host->window();
    if(host->windowType()==Qt::Popup){auto *owner=host->parentWidget();while(owner&&owner->window()->windowType()==Qt::Popup)owner=owner->window()->parentWidget();if(owner)host=owner->window();}
    auto *stack=dynamic_cast<ToastStack *>(host->findChild<QObject *>("sharedToastStack",Qt::FindDirectChildrenOnly));
    if(!stack)return false;
    const auto fallback=level==Level::Success?QString::fromUtf16(u"\u64cd\u4f5c\u5df2\u5b8c\u6210"):level==Level::Error?QString::fromUtf16(u"\u64cd\u4f5c\u672a\u5b8c\u6210\uff0c\u8be6\u7ec6\u539f\u56e0\u5df2\u8bb0\u5165\u65e5\u5fd7"):QString::fromUtf16(u"\u64cd\u4f5c\u63d0\u793a\u5df2\u8bb0\u5165\u65e5\u5fd7");
    return stack->replaceVisible(key,UiText::notification(text,fallback),level);
}
void AppToast::dismiss(QWidget *host,const QString &key){
    if(!host||key.isEmpty())return;host=host->window();
    if(host->windowType()==Qt::Popup){auto *owner=host->parentWidget();while(owner&&owner->window()->windowType()==Qt::Popup)owner=owner->window()->parentWidget();if(owner)host=owner->window();}
    if(auto *stack=dynamic_cast<ToastStack *>(host->findChild<QObject *>("sharedToastStack",Qt::FindDirectChildrenOnly)))stack->cancel(key);
}
