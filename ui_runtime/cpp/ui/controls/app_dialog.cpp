#include "app_dialog.h"
#include "action_button.h"
#include "text_input.h"
#include "wrapped_text_input.h"
#include "task_progress.h"
#include "surface.h"
#include "wrap_layout.h"
#include "popup_surface.h"
#include "../theme/theme.h"
#include "../theme/localized_text.h"
#include "../../windowing/window_shadow_paint.h"
#include <QApplication>
#include <QLabel>
#include <QVBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QCloseEvent>
#include <QScrollArea>
#include <QVariantAnimation>
#include <QScopedValueRollback>
#include <QFileDialog>
#include <QWindow>
#include "../../runtime/file_shell_commands.h"
#include "app_toast.h"
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QFileInfo>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
QPointer<AppDialog> completingDialog;
class FileSelectionLease final:public QObject {
    QPointer<QWidget> m_window;
    bool m_active=true;
public:
    FileSelectionLease(QWidget *host,QWidget *window):QObject(host),m_window(window){qApp->installEventFilter(this);}
    void retire(){if(m_active){m_active=false;if(qApp)qApp->removeEventFilter(this);}}
    ~FileSelectionLease()override{retire();}
protected:
    bool eventFilter(QObject *object,QEvent *event)override{
        if(!m_active)return false;
        switch(event->type()){
        case QEvent::MouseButtonPress:case QEvent::MouseButtonRelease:case QEvent::MouseButtonDblClick:
        case QEvent::MouseMove:case QEvent::Wheel:case QEvent::KeyPress:case QEvent::KeyRelease:
        case QEvent::ShortcutOverride:case QEvent::Shortcut:case QEvent::InputMethod:case QEvent::ContextMenu:
        case QEvent::TouchBegin:case QEvent::TouchUpdate:case QEvent::TouchEnd:case QEvent::TabletPress:
        case QEvent::TabletMove:case QEvent::TabletRelease:case QEvent::DragEnter:case QEvent::DragMove:case QEvent::Drop:break;
        default:return false;
        }
        if(!m_window)return false;
        if(object==m_window->windowHandle()){event->accept();return true;}
        for(auto *ancestor=object;ancestor;ancestor=ancestor->parent())if(auto *widget=qobject_cast<QWidget *>(ancestor)){
            if(widget->window()==m_window){event->accept();return true;}break;
        }
        return false;
    }
};
}
QVBoxLayout *AppDialog::optionGroup(){
    auto *layout=new QVBoxLayout;layout->setObjectName("sharedDialogOptionGroup");
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);return layout;
}

AppDialog::AppDialog(QWidget *host,const QString &title,const QString &text,bool editing,bool cancel,QWidget *content,bool progress,QWidget *retainedPopup)
    :QWidget(host->window(),retainedPopup?Qt::Popup:Qt::Widget),m_panel(new Surface(Surface::Kind::Settings,this)),
      m_title(new QLabel(title,m_panel)),m_message(new QLabel(text,m_panel)),m_previousFocus(QApplication::focusWidget()),m_retainedPopup(retainedPopup){
    m_panel->setContentInset(12);
    // A child popup temporarily owns Qt's popup stack without hiding the menu
    // underneath. Closing it returns input to that same live menu automatically.
    if(m_retainedPopup)PopupSurface::prepare(this);
    else PopupSurface::trackPointerOcclusion(this);
    QList<QPointer<AppDialog>> predecessors;
    for(auto *old:parentWidget()->findChildren<AppDialog *>(QString(),Qt::FindDirectChildrenOnly)){
        if(!old->isVisible())continue;
        if(old->m_handoff){old->m_handoff=false;old->close();continue;}
        m_previousFocus=old->m_previousFocus;
        old->m_previousFocus.clear();
        if(!isWindow()&&!old->isWindow())predecessors.append(old);
        else old->close();
    }
    setObjectName("sharedDialogOverlay");setAttribute(Qt::WA_DeleteOnClose);setFocusPolicy(Qt::StrongFocus);
    m_panel->setObjectName("sharedDialogPanel");
    // The dialog paints its own broad shadow below the panel.
    Surface::setElevationOpacity(m_panel,0);
    m_title->setWordWrap(true);m_message->setWordWrap(true);
    m_title->setTextFormat(Qt::PlainText);m_message->setTextFormat(Qt::PlainText);
    auto *layout=m_panel->contentLayout();layout->setSizeConstraint(QLayout::SetNoConstraint);
    m_scroll=new QScrollArea(m_panel);m_scroll->setObjectName("dialogContentScroll");
    m_scroll->setFrameShape(QFrame::NoFrame);m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);m_scroll->setMinimumSize(0,0);
    m_content=new QWidget;auto *body=new QVBoxLayout(m_content);body->setContentsMargins(0,0,0,0);
    body->addWidget(m_title);body->addWidget(m_message);
    if(content){
        m_message->hide();body->addWidget(content);content->installEventFilter(this);
    }
    if(editing){m_input=new TextInput(m_content);m_input->setFont(Theme::font(Theme::settingsFontPixels()));m_input->setObjectName("dialogInput");body->addWidget(m_input);}
    m_scroll->setWidget(m_content);m_content->setAutoFillBackground(false);m_scroll->viewport()->setAutoFillBackground(false);
    layout->addWidget(m_scroll,1);
    m_footer=new QWidget(m_panel);auto *buttons=new WrapLayout(m_footer,WrapLayout::Purpose::Commands);buttons->setAlignment(Qt::AlignRight);
    if(cancel){
        auto *action=new QAction(UiText::text("Cancel"),this);
        auto *button=new ActionButton(action,{},0,m_footer,ActionButton::Appearance::Outline);button->setObjectName("dialogCancelButton");buttons->addWidget(button);
        m_cancel=button;if(progress)button->setActivityRunning(true);
        connect(action,&QAction::triggered,this,[this]{m_explicitCancel=true;close();});
    }
    auto *action=new QAction(UiText::text("OK"),this);
    m_accept=new ActionButton(action,{},0,m_footer,ActionButton::Appearance::Primary);
    m_accept->setObjectName("dialogAcceptButton");buttons->addWidget(m_accept);layout->addWidget(m_footer);
    if(progress){m_pending=true;m_accept->hide();m_accept->setEnabled(false);}
    connect(action,&QAction::triggered,this,&AppDialog::accept);
    if(m_input)connect(m_input,&QLineEdit::textChanged,this,[this](const QString &value){
        m_accept->setEnabled(!m_pending&&!(m_passwordMode?value:value.trimmed()).isEmpty());
    });
    parentWidget()->installEventFilter(this);qApp->installEventFilter(this);
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{reposition();});
    reposition();show();raise();
    // Replace embedded overlays in one dispatch, with no uncovered host frame.
    for(const auto &old:predecessors)if(old)old->close();
    if(m_input)m_input->setFocus(Qt::OtherFocusReason);else if(progress)m_cancel->setFocus(Qt::OtherFocusReason);else m_accept->setFocus(Qt::OtherFocusReason);
}
AppDialog *AppDialog::input(QWidget *host,const QString &title,const QString &label,
                            std::function<void(QString)> accepted,const QString &initial){
    if(!host)return nullptr;
    auto *dialog=new AppDialog(host,title,label,true,true);dialog->m_accepted=std::move(accepted);
    dialog->m_input->setText(initial);dialog->m_accept->setEnabled(!initial.trimmed().isEmpty());
    dialog->m_input->selectAll();return dialog;
}
AppDialog *AppDialog::message(QWidget *host,const QString &title,const QString &text){
    return host?new AppDialog(host,title,text,false,false):nullptr;
}
QObject *AppDialog::selectPaths(QWidget *host,FileSelection mode,const QString &title,const QString &initial,
                            const QString &filter,std::function<void(QStringList)> selected,bool confirmOverwrite,
                            bool reportCancellation){
    if(!host)return nullptr;
    auto *window=host->window();
    if(auto *active=window->property("nativePathSelection").value<QObject *>())return active;
    if(!window->isEnabled())return nullptr;
#ifdef Q_OS_WIN
    if(!IsWindowEnabled(reinterpret_cast<HWND>(window->winId())))return nullptr;
#endif
    auto *lease=new FileSelectionLease(host,window);
    window->setProperty("nativePathSelection",QVariant::fromValue(static_cast<QObject *>(lease)));
    const auto restore=[owner=QPointer<QWidget>(window),lease]{
        if(owner&&owner->property("nativePathSelection").value<QObject *>()==lease){
            owner->setProperty("nativePathSelection",{});
#ifdef Q_OS_WIN
            EnableWindow(reinterpret_cast<HWND>(owner->winId()),TRUE);
#endif
        }
    };
    connect(lease,&QObject::destroyed,window,restore);
    if(host!=window)connect(window,&QObject::destroyed,lease,&QObject::deleteLater);
#ifdef Q_OS_WIN
    EnableWindow(reinterpret_cast<HWND>(window->winId()),FALSE);
#endif
    const auto finish=[guard=QPointer<FileSelectionLease>(lease),caller=QPointer<QWidget>(host),restore,selected=std::move(selected),reportCancellation](QStringList paths){
        if(guard){guard->retire();guard->deleteLater();}restore();if(caller&&(reportCancellation||!paths.isEmpty())&&selected)selected(std::move(paths));
    };
#ifdef Q_OS_WIN
    if(!QApplication::testAttribute(Qt::AA_DontUseNativeDialogs)){
        QVariantMap request{{"mode",int(mode)},{"title",title},{"initial",initial},{"filter",filter},
                            {"owner",qulonglong(window->winId())},{"confirmOverwrite",confirmOverwrite}};
        FileShellCommands::selectPaths(std::move(request),lease,[finish,caller=QPointer<QWidget>(host)](const QVariantMap &receipt){
            finish(receipt.value("ok").toBool()?receipt.value("paths").toStringList():QStringList{});
            if(caller&&!receipt.value("ok").toBool()&&!receipt.value("cancelled").toBool())
                AppToast::show(caller,QString::fromUtf16(u"\u65e0\u6cd5\u6253\u5f00\u7cfb\u7edf\u9009\u62e9\u7a97\u53e3\uff0c\u8bf7\u91cd\u8bd5"),AppToast::Level::Error);
        });return lease;
    }
#endif
    auto *dialog=new QFileDialog(nullptr,title,initial,filter);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowModality(Qt::NonModal);
    dialog->winId();dialog->windowHandle()->setTransientParent(window->windowHandle());
    dialog->setAcceptMode(mode==FileSelection::SaveFile?QFileDialog::AcceptSave:QFileDialog::AcceptOpen);
    dialog->setFileMode(mode==FileSelection::Directory?QFileDialog::Directory:
                        mode==FileSelection::OpenFiles?QFileDialog::ExistingFiles:
                        mode==FileSelection::SaveFile?QFileDialog::AnyFile:QFileDialog::ExistingFile);
    if(mode==FileSelection::Directory)dialog->setOption(QFileDialog::ShowDirsOnly);
    dialog->setOption(QFileDialog::DontConfirmOverwrite,!confirmOverwrite);
    connect(lease,&QObject::destroyed,dialog,&QFileDialog::reject);
    connect(dialog,&QFileDialog::destroyed,lease,&QObject::deleteLater);
    connect(dialog,&QFileDialog::finished,lease,[dialog,finish](int result){
        finish(result==QFileDialog::Accepted?dialog->selectedFiles():QStringList{});
    });
    dialog->show();return lease;
}
AppDialog *AppDialog::fileImport(QWidget *host,const QString &title,const QString &text,const QStringList &suffixes,std::function<void(QString)> selected){
    if(!host)return nullptr;
    auto *dialog=new AppDialog(host,title,text,false,true);dialog->setObjectName("fileImportDialog");
    dialog->m_accept->hide();dialog->setAcceptDrops(true);dialog->m_fileSuffixes=suffixes;dialog->m_fileSelected=std::move(selected);
    auto *action=new QAction(QString::fromUtf16(u"\u9009\u62e9\u6587\u4ef6"),dialog);
    auto *choose=new ActionButton(action,{},0,dialog->m_footer,ActionButton::Appearance::Primary);
    choose->setObjectName("fileImportBrowse");dialog->m_footer->layout()->addWidget(choose);choose->show();
    connect(action,&QAction::triggered,dialog,[dialog,title,suffixes]{
        QStringList patterns;for(const auto &suffix:suffixes)patterns.append("*."+suffix);
        selectPaths(dialog,FileSelection::OpenFile,title,{},patterns.join(' '),[owner=QPointer<AppDialog>(dialog)](const QStringList &paths){
            if(owner&&!paths.isEmpty())owner->finish([callback=owner->m_fileSelected,path=paths.first()]{callback(path);});
        });
    });
    dialog->reposition();return dialog;
}
void AppDialog::dragEnterEvent(QDragEnterEvent *event){
    const auto urls=event->mimeData()->urls();
    if(m_fileSelected&&event->possibleActions().testFlag(Qt::CopyAction)&&urls.size()==1&&urls.first().isLocalFile()
       &&m_fileSuffixes.contains(QFileInfo(urls.first().toLocalFile()).suffix(),Qt::CaseInsensitive)){event->setDropAction(Qt::CopyAction);event->accept();}
}
void AppDialog::dropEvent(QDropEvent *event){
    const auto urls=event->mimeData()->urls();
    if(!m_fileSelected||!event->possibleActions().testFlag(Qt::CopyAction)||urls.size()!=1||!urls.first().isLocalFile())return;
    const auto path=urls.first().toLocalFile();if(!m_fileSuffixes.contains(QFileInfo(path).suffix(),Qt::CaseInsensitive))return;
    event->setDropAction(Qt::CopyAction);event->accept();finish([callback=m_fileSelected,path]{callback(path);});
}
AppDialog *AppDialog::progress(QWidget *host,const QString &title,const QString &text,std::function<void()> cancelled,TaskDismissal dismissal){
    if(!host)return nullptr;
    auto *dialog=new AppDialog(host,title,text,false,true,nullptr,true);
    dialog->m_dismissed=std::move(cancelled);dialog->m_taskDismissal=dismissal;return dialog;
}
AppDialog *AppDialog::content(QWidget *host,const QString &title,QWidget *content,std::function<void()> accepted){
    if(!host||!content)return nullptr;
    auto *dialog=new AppDialog(host,title,{},false,bool(accepted),content);
    if(accepted)dialog->m_accepted=[callback=std::move(accepted)](QString){callback();};
    return dialog;
}
AppDialog *AppDialog::form(QWidget *host,const QString &title,QWidget *content,const QString &primary,std::function<bool()> submitted){
    if(!host||!content||!submitted)return nullptr;
    auto *popup=host->window();QWidget *owner=host;QWidget *retained=nullptr;
    if(popup->windowType()==Qt::Popup&&popup->isVisible()&&popup->parentWidget()){
        retained=popup;owner=popup->parentWidget();while(owner->window()->windowType()==Qt::Popup&&owner->window()->parentWidget())owner=owner->window()->parentWidget();
    }
    auto *dialog=new AppDialog(owner,title,{},false,true,content,false,retained);
    dialog->m_accept->setLabel(primary);dialog->m_submitted=std::move(submitted);
    for(auto *editor:content->findChildren<WrappedTextInput *>()){
        editor->setMultiline(true);QObject::connect(editor,&WrappedTextInput::accepted,dialog,&AppDialog::accept);
    }
    dialog->reposition();return dialog;
}
AppDialog *AppDialog::password(QWidget *host,const QString &title,const QString &label,std::function<void(QString)> submitted,std::function<void()> cancelled){
    if(!host)return nullptr;
    auto *dialog=new AppDialog(host,title,label,true,true);dialog->m_passwordMode=true;dialog->m_accepted=std::move(submitted);
    dialog->m_dismissed=std::move(cancelled);
    dialog->m_input->setEchoMode(QLineEdit::Password);dialog->m_input->setMaxLength(1024);
    dialog->m_input->setInputMethodHints(Qt::ImhSensitiveData|Qt::ImhNoPredictiveText|Qt::ImhNoAutoUppercase);
    dialog->m_accept->setEnabled(false);return dialog;
}
void AppDialog::setPending(bool pending){
    m_pending=pending;if(m_input)m_input->setEnabled(!pending);
    m_accept->setEnabled(!pending&&(!m_input||!(m_passwordMode?m_input->text():m_input->text().trimmed()).isEmpty()));
}
void AppDialog::insertFooterWidget(QWidget *widget){
    if(!widget)return;auto *buttons=static_cast<WrapLayout *>(m_footer->layout());
    const int index=buttons->indexOf(m_accept);auto *primary=index>=0?buttons->takeAt(index):nullptr;
    widget->setParent(m_footer);if(m_footer->property("leadingFooter").toBool())widget->setProperty("wrapRightAligned",true);buttons->addWidget(widget);if(primary)buttons->addItem(primary);
    QWidget::setTabOrder(widget,m_accept);widget->show();reposition();
}
void AppDialog::insertFooterLeadingWidget(QWidget *widget){
    if(!widget)return;auto *buttons=static_cast<WrapLayout *>(m_footer->layout());QList<QLayoutItem *> existing;
    while(buttons->count())existing.append(buttons->takeAt(0));
    m_footer->setProperty("leadingFooter",true);buttons->setAlignment(Qt::AlignLeft);widget->setParent(m_footer);buttons->addWidget(widget);
    for(auto *item:existing){if(auto *trailing=item->widget())trailing->setProperty("wrapRightAligned",true);buttons->addItem(item);}
    widget->show();reposition();
}
void AppDialog::setMessage(const QString &message){m_message->setText(message);reposition();}
void AppDialog::setProgress(qint64 completed,qint64 total){
    if(!m_progress){m_progress=new TaskProgress(m_content);m_progress->setObjectName("dialogTaskProgress");m_content->layout()->addWidget(m_progress);m_progress->show();}
    m_progress->setProgress(completed,total);reposition();
}
AppDialog *AppDialog::confirm(QWidget *host,const QString &title,const QString &text,std::function<void()> accepted,QWidget *retainedPopup){
    if(!host)return nullptr;
    auto *dialog=new AppDialog(host,title,text,false,true,nullptr,false,retainedPopup);
    dialog->m_accepted=[accepted=std::move(accepted)](QString){accepted();};return dialog;
}
void AppDialog::accept(){
    if(!m_accept->isEnabled())return;
    if(m_asyncCommit){
        setPending(true);const QPointer<AppDialog> guard(this);
        m_committing=true;
        m_asyncCommit([guard](bool okay){if(!guard)return;guard->m_committing=false;guard->setPending(false);if(okay){guard->m_asyncCommit={};guard->close();}});return;
    }
    if(m_submitted){
        const QPointer<AppDialog> guard(this);const auto submit=m_submitted;
        if(!submit()||!guard)return;
        m_submitted={};
        if(isVisible())close();
        return;
    }
    if(m_passwordMode){
        const auto value=m_input->text();m_input->clear();setPending(true);
        if(m_accepted)m_accepted(value);return;
    }
    const QString value=m_input?m_input->text().trimmed():QString();
    const auto callback=std::move(m_accepted);
    if(m_childWindowHandoff){finish([callback,value]{if(callback)callback(value);});return;}
    close();if(callback)callback(value);
}
void AppDialog::finish(std::function<void()> completed){
    if(!isVisible()||m_finishing||m_handoff)return;
    m_finishing=true;m_dismissed={};const QPointer<AppDialog> guard(this);
    QScopedValueRollback<QPointer<AppDialog>> scope(completingDialog,this);
    if(completed)completed();if(guard)guard->close();
}
ActionButton *AppDialog::addFooterCommand(const QString &label,std::function<void()> command,const QString &glyph){
    auto *action=new QAction(label,this);
    auto *button=new ActionButton(action,glyph,0,m_footer,ActionButton::Appearance::OutlineOnly);
    insertFooterWidget(button);
    connect(action,&QAction::triggered,this,std::move(command));reposition();return button;
}
AppDialog *AppDialog::choice(QWidget *host, const QString &title, const QString &text,
                            const QString &primary, std::function<void()> accepted,
                            const QString &alternate, std::function<void()> alternated,bool cancellable){
    if(!host)return nullptr;
    auto *dialog=new AppDialog(host,title,text,false,cancellable);
    dialog->m_accept->setLabel(primary);
    dialog->m_accepted=[accepted=std::move(accepted)](QString){if(accepted)accepted();};
    auto *action=new QAction(alternate,dialog);
    auto *button=new ActionButton(action,{},0,dialog->m_footer,ActionButton::Appearance::Outline);
    button->setObjectName("dialogAlternateButton");
    auto *buttons=static_cast<WrapLayout *>(dialog->m_footer->layout());
    auto *primaryItem=buttons->takeAt(buttons->count()-1);
    buttons->addWidget(button);buttons->addItem(primaryItem);
    QWidget::setTabOrder(button,dialog->m_accept);
    connect(action,&QAction::triggered,dialog,[dialog,callback=std::move(alternated)]{
        auto operation=callback;
        if(dialog->m_childWindowHandoff)dialog->finish(std::move(operation));
        else {dialog->close();if(operation)operation();}
    });
    dialog->reposition();return dialog;
}
void AppDialog::reposition(){
    setGeometry(isWindow()?QRect(parentWidget()->mapToGlobal(QPoint()),parentWidget()->size()):parentWidget()->rect());
    m_content->setFont(Theme::font(Theme::dialogBodyFontPixels()));
    m_title->setFont(Theme::font(Theme::headingFontPixels(),QFont::DemiBold));m_message->setFont(Theme::font(Theme::dialogBodyFontPixels()));
    m_panel->setPalette(Theme::palette(m_panel));
    const int width=qMax(1,qMin(Theme::dp(430),this->width()-Theme::dp(56)));
    auto *layout=m_panel->layout();
    const auto margins=layout->contentsMargins();
    const int contentWidth=qMax(1,width-margins.left()-margins.right());
    auto *body=m_content->layout();body->setSpacing(Theme::dp(Theme::controlSpacing));
    const int bodyHeight=body->hasHeightForWidth()?body->heightForWidth(contentWidth):body->sizeHint().height();
    const int footerHeight=m_footer->layout()->heightForWidth(contentWidth);
    const int naturalHeight=bodyHeight+footerHeight+layout->spacing()+margins.top()+margins.bottom();
    const int height=qMin(naturalHeight,qMax(1,this->height()-Theme::dp(56)));
    m_panel->setGeometry((this->width()-width)/2,(this->height()-height)/2,width,height);
    layout->activate();
}
bool AppDialog::eventFilter(QObject *object,QEvent *event){
    if(m_retainedPopup&&((object==m_retainedPopup&&event->type()==QEvent::Hide)||(object==parentWidget()&&event->type()==QEvent::Hide))){close();return false;}
    if(object!=this&&object!=parentWidget()&&event->type()==QEvent::LayoutRequest){
        auto *widget=qobject_cast<QWidget *>(object);
        if(widget&&widget->parentWidget()==m_content)reposition();
    }
    if(object==parentWidget()&&(event->type()==QEvent::Resize||event->type()==QEvent::Move||event->type()==QEvent::PaletteChange))reposition();
    if(isVisible()&&event->type()==QEvent::ShortcutOverride){
        auto *widget=qobject_cast<QWidget *>(object);
        if(widget&&widget->window()==window()){event->accept();return true;}
    }
    if(isVisible()&&event->type()==QEvent::KeyPress){
        auto *widget=qobject_cast<QWidget *>(object);
        if(widget&&widget->window()==window()){
            auto *key=static_cast<QKeyEvent *>(event);
            if(key->key()==Qt::Key_Escape){close();return true;}
            if((key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter)&&key->modifiers()==Qt::NoModifier){
                for(auto *owner=widget;owner&&owner!=this;owner=owner->parentWidget())if(auto *editor=qobject_cast<WrappedTextInput *>(owner);editor&&editor->isMultiline())return false;
                accept();return true;
            }
            if(!isAncestorOf(widget)&&widget!=this)return true;
        }
    }
    return QWidget::eventFilter(object,event);
}
bool AppDialog::focusNextPrevChild(bool next){
    QWidget *current=QApplication::focusWidget();if(!current)current=this;
    QWidget *candidate=current;
    do{
        candidate=next?candidate->nextInFocusChain():candidate->previousInFocusChain();
        if(isAncestorOf(candidate)&&candidate->isVisible()&&candidate->isEnabled()&&(candidate->focusPolicy()&Qt::TabFocus)){
            candidate->setFocus(next?Qt::TabFocusReason:Qt::BacktabFocusReason);return true;
        }
    }while(candidate!=current);
    return true;
}
void AppDialog::retireForChildWindow(QWidget *host){
    if(!host||!completingDialog||completingDialog->parentWidget()!=host->window())return;
    auto *dialog=completingDialog.data();
    if(!dialog->isVisible()||dialog->m_handoff)return;
    dialog->m_handoff=true;dialog->setObjectName("retiringDialogBackdrop");dialog->m_previousFocus.clear();dialog->m_dismissed={};
    dialog->m_panel->hide();dialog->setAttribute(Qt::WA_TransparentForMouseEvents);
    qApp->removeEventFilter(dialog);dialog->setProperty("dialogHandoffOpacity",1.);
    auto *fade=new QVariantAnimation(dialog);fade->setStartValue(1.);fade->setEndValue(0.);
    fade->setDuration(240);fade->setEasingCurve(QEasingCurve::OutCubic);
    connect(fade,&QVariantAnimation::valueChanged,dialog,[dialog](const QVariant &value){
        dialog->m_scrimOpacity=value.toReal();dialog->setProperty("dialogHandoffOpacity",value);dialog->update();
    });
    connect(fade,&QVariantAnimation::finished,dialog,[dialog]{dialog->m_handoff=false;dialog->close();});fade->start();
}
void AppDialog::paintEvent(QPaintEvent *){
    QPainter painter(this);const QColor scrim(0,0,0,qRound((Theme::dark?105:55)*m_scrimOpacity));
    if(m_retainedPopup){
        // This popup owns an alpha backing store. Replace the damaged backdrop
        // instead of blending the new scrim into pixels from a previous paint.
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect(),Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        QRectF body=rect();if(parentWidget()->layout())body=rect().marginsRemoved(parentWidget()->layout()->contentsMargins());
        const qreal radius=parentWidget()->windowFlags().testFlag(Qt::FramelessWindowHint)&&!parentWidget()->isMaximized()&&!parentWidget()->isFullScreen()?Theme::dp(Theme::windowCornerRadius):0;
        QPainterPath clip;clip.addRoundedRect(body,radius,radius);
        PopupSurface::clipOutlineWithoutCompositor(this,clip);
        // 没合成器时半透明黑 scrim 会渲成纯黑一整片；改成不透明的
        // 主题底色压暗，视觉上还是“后面变暗”，不露黑底。
        QColor fill=scrim;
        if(!PopupSurface::compositorAvailable()){
            const QColor base=Theme::background;const qreal keep=1.-scrim.alphaF();
            fill=QColor(qRound(base.red()*keep),qRound(base.green()*keep),qRound(base.blue()*keep));
        }
        painter.fillPath(clip,fill);
    }else painter.fillRect(rect(),scrim);
    if(!m_panel->isHidden()){
        const int spread=Theme::dp(120);
        if(PopupSurface::compositorAvailable())
        WindowShadowPaint::paint(painter,QRectF(m_panel->geometry()).adjusted(-spread,-spread,spread,spread).translated(0,Theme::dp(12)),
            spread,m_panel->cornerRadius(),WindowShadowPaint::Profile::Soft,.7);
    }
}
void AppDialog::mousePressEvent(QMouseEvent *event){if(!m_panel->geometry().contains(event->position().toPoint()))close();event->accept();}
void AppDialog::closeEvent(QCloseEvent *event){
    if(m_handoff||m_committing){event->ignore();return;}
    setObjectName("retiredDialogOverlay");
    QWidget::closeEvent(event);qApp->removeEventFilter(this);
    if(m_previousFocus&&m_previousFocus->isVisible()&&m_previousFocus->isEnabled())m_previousFocus->setFocus(Qt::OtherFocusReason);
    const auto dismissed=std::move(m_dismissed);if(dismissed&&(m_taskDismissal==TaskDismissal::Cancel||m_explicitCancel))dismissed();
    else if(m_taskDismissal==TaskDismissal::Transfer&&m_taskTransfer){auto transfer=std::move(m_taskTransfer);transfer();}
}
