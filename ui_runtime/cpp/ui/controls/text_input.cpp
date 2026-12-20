#include "text_input.h"
#include "text_drag_selection.h"
#include "../../runtime/file_shell_commands.h"
#include <QDropEvent>
#include <QUrl>
#include <QKeyEvent>
#include <QInputMethodEvent>
#include "app_menu.h"
#include "action_button.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QClipboard>
#include <QMimeData>
#include <QApplication>
#include <QContextMenuEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QHideEvent>
#include <QStyle>
#include <QStyleOption>
#include <QFontMetricsF>
#include <QtMath>
#include "popup_surface.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

QString TextInput::maskedText(const QString &value,const QWidget *owner){
    const auto *style=owner?owner->style():QApplication::style();
    return QString(value.size(),QChar(style->styleHint(QStyle::SH_LineEdit_PasswordCharacter,nullptr,owner)));
}
QFont TextInput::maskedDisplayFont(const QFont &source,qreal cellWidth,const QWidget *owner){
    const auto dot=maskedText("x",owner);
    const qreal advance=QFontMetricsF(source).horizontalAdvance(dot);
    const qreal ratio=advance>0?qMin(.65,qMax(0.,cellWidth)*.7/advance):.65;
    const qreal pixels=source.pixelSize()>0?source.pixelSize():QFontMetricsF(source).height();
    return Theme::fontF(qMax(1.,pixels*ratio)/Theme::scaleFactor(),source.weight());
}
namespace {
class LocalFileDrop final:public QObject {
public:
    LocalFileDrop(QWidget *target,std::function<void(const QStringList &)> receive,bool single)
        :QObject(target),m_target(target),m_receive(std::move(receive)),m_single(single){
        setObjectName("sharedLocalFileDrop");target->installEventFilter(this);target->setAcceptDrops(true);
    }
    ~LocalFileDrop()override{cancel();}
    void configure(std::function<void(const QStringList &)> receive,bool single){cancel();m_receive=std::move(receive);m_single=single;}
private:
    void cancel(){if(m_cancel)m_cancel->store(true);++m_generation;m_pending.clear();}
    void begin(QStringList paths){m_paths=std::move(paths);m_accepted.clear();m_index=0;inspect();}
    void inspect(){
        if(!m_target||m_index>=m_paths.size()){
            const auto accepted=std::move(m_accepted);m_paths.clear();const auto callback=m_receive;
            if(!accepted.isEmpty()&&(!m_single||accepted.size()==1)&&callback)callback(accepted);return;
        }
        m_running=true;const auto generation=m_generation;const auto path=m_paths.at(m_index);QPointer<LocalFileDrop> guard(this);
        m_cancel=FileShellCommands::inspectEntry(path,this,[guard,generation,path](QVariantMap result){
            if(guard&&guard->m_generation==generation&&result.value("exists").toBool()&&result.value("regular").toBool())guard->m_accepted.append(path);
        },[guard,generation]{
            if(!guard)return;guard->m_running=false;guard->m_cancel.reset();
            if(guard->m_generation==generation){++guard->m_index;guard->inspect();}
            else if(!guard->m_pending.isEmpty()){auto paths=std::move(guard->m_pending);guard->m_pending.clear();guard->begin(std::move(paths));}
        });
    }
    bool eventFilter(QObject *,QEvent *event)override{
        if(event->type()==QEvent::Hide||(event->type()==QEvent::EnabledChange&&m_target&&!m_target->isEnabled())||
           (event->type()==QEvent::ReadOnlyChange&&qobject_cast<QLineEdit *>(m_target.data())&&qobject_cast<QLineEdit *>(m_target.data())->isReadOnly())){cancel();return false;}
        if(event->type()!=QEvent::DragEnter&&event->type()!=QEvent::DragMove&&event->type()!=QEvent::Drop)return false;
        auto *drop=static_cast<QDropEvent *>(event);auto *edit=qobject_cast<QLineEdit *>(m_target.data());
        const auto urls=drop->mimeData()->urls();
        if(!m_target||!m_target->isEnabled()||!m_target->isVisible()||(edit&&edit->isReadOnly())||
           !drop->possibleActions().testFlag(Qt::CopyAction)||urls.isEmpty()||urls.size()>32||(m_single&&urls.size()!=1)){
            drop->ignore();return true;
        }
        QStringList paths;for(const auto &url:urls){const auto path=url.toLocalFile();if(url.isLocalFile()&&!path.isEmpty()&&path.size()<=32768)paths.append(path);}
        if(paths.isEmpty()||(m_single&&paths.size()!=1)){drop->ignore();return true;}
        drop->setDropAction(Qt::CopyAction);drop->accept();
        if(event->type()==QEvent::Drop){cancel();if(m_running)m_pending=std::move(paths);else begin(std::move(paths));}
        return true;
    }
    QPointer<QWidget> m_target;std::function<void(const QStringList &)> m_receive;
    std::shared_ptr<std::atomic_bool> m_cancel;QStringList m_paths,m_accepted,m_pending;
    quint64 m_generation=0;int m_index=0;bool m_single=false,m_running=false;
};
}
void TextInput::acceptLocalFileDrops(std::function<void(const QString &)> receive){
    auto callback=[receive=std::move(receive)](const QStringList &paths){if(receive&&!paths.isEmpty())receive(paths.first());};
    if(auto *old=dynamic_cast<LocalFileDrop *>(findChild<QObject *>("sharedLocalFileDrop",Qt::FindDirectChildrenOnly)))old->configure(std::move(callback),true);
    else new LocalFileDrop(this,std::move(callback),true);
}
void TextInput::acceptLocalFileDrops(QWidget *target,std::function<void(const QStringList &)> receive){
    if(!target)return;if(auto *old=dynamic_cast<LocalFileDrop *>(target->findChild<QObject *>("sharedLocalFileDrop",Qt::FindDirectChildrenOnly)))old->configure(std::move(receive),false);
    else new LocalFileDrop(target,std::move(receive),false);
}
TextInput::TextInput(QWidget *parent):QLineEdit(parent){
    PopupSurface::trackInputOutline(this);
    TextDragSelection::install(this,[this](QMouseEvent *event){QLineEdit::mouseMoveEvent(event);});
    setProperty("sharedRoundedInput",true);setAutoFillBackground(false);
    setFrame(false);setPalette(Theme::palette(this));
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    const auto metrics=[this]{
        setFont(Theme::font(Theme::settingsFontPixels()));
        const int extent=m_compactHeight>0?m_compactHeight:Theme::actionHeight();
        if(m_compactHeight>0){setMinimumHeight(extent);setMaximumHeight(extent);}
        else{setMinimumHeight(extent);setMaximumHeight(QWIDGETSIZE_MAX);}
        refreshAccessory();
        updateGeometry();
    };
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics();
    connect(this,&QLineEdit::textChanged,this,[this]{refreshAccessory();});
}
void TextInput::setEchoMode(EchoMode mode){
    QLineEdit::setEchoMode(mode);
    const bool secret=mode==Password||mode==PasswordEchoOnEdit;
    if(secret){
        m_secretMode=mode;
        if(!m_reveal){
            m_revealAction=new QAction(this);
            m_reveal=new ActionButton(m_revealAction,"eye",0,this,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
            m_reveal->setObjectName("passwordVisibilityButton");
            m_reveal->setFocusPolicy(Qt::TabFocus);
            connect(m_revealAction,&QAction::triggered,this,&TextInput::togglePassword);
        }
        m_reveal->show();
    }else{
        retireAccessory(m_reveal);
        if(m_revealAction){auto *action=m_revealAction;m_revealAction=nullptr;disconnect(action,nullptr,this,nullptr);action->deleteLater();}
    }
    refreshAccessory();
}
void TextInput::refreshAccessory(){
    const int pad=Theme::dp(8);
    int leading=pad,trailing=pad;
    const int extent=Theme::dp(28),gap=Theme::dp(4);
    const int inset=qMax(0,(height()-extent)/2);
    int occupied=0;
    const auto place=[&](ActionButton *button,int buttonExtent){
        if(!button)return;
        const int edge=inset+occupied;
        button->setGeometry(layoutDirection()==Qt::RightToLeft?edge:width()-edge-buttonExtent,
                            inset,buttonExtent,extent);
        button->raise();occupied+=buttonExtent+gap;
    };
    place(m_trailing,extent);
    if(m_clear&&!m_clear->isHidden()){if(occupied)occupied-=gap;place(m_clear,extent);}
    if(m_reveal){
        const bool visible=echoMode()==Normal;
        m_revealAction->setToolTip(QString::fromUtf16(visible?u"\u9690\u85cf\u5bc6\u7801":u"\u663e\u793a\u5bc6\u7801"));
        m_reveal->setGlyph(visible?"eye-off":"eye");
        m_reveal->setAccessibleDescription(visible?"Password visible":"Password hidden");
        place(m_reveal,extent);
    }
    if(occupied){
        const int reserve=inset+occupied;
        if(layoutDirection()==Qt::RightToLeft)leading=reserve;else trailing=reserve;
    }
    int offset=0;
    if(echoMode()!=NoEcho){
        const QFontMetrics metrics=fontMetrics();
        QStyleOptionFrame option;initStyleOption(&option);
        const QRect area=style()->subElementRect(QStyle::SE_LineEditContents,&option,this);
        // QLineEdit centers the *source* text's line height and fixes its baseline
        // to fontMetrics().ascent(), even when fallback mask glyphs differ.
        const bool masked=echoMode()==Password&&!text().isEmpty();
        const int lineHeight=qMax(metrics.height(),metrics.boundingRect(text()).height());
        const qreal baseline=area.top()+(area.height()-lineHeight+1)/2+metrics.ascent();
        offset=PixelPaint::centeredGlyphShift(this,masked?displayText().front():QChar('H'),baseline);
    }
    // A fixed cap-height reference keeps plain text stable while typing.
    const int vertical=m_compactVerticalInset>=0
            ?qMax(m_compactVerticalInset,qAbs(offset))
            :qMax(Theme::dp(3),qAbs(offset));
    setTextMargins(leading,vertical-offset,trailing,vertical+offset);
    refreshAdaptiveWidth();
}
void TextInput::setCompactHeight(int pixels){
    const int compact=qMax(0,pixels);
    if(m_compactHeight==compact)return;
    m_compactHeight=compact;
    const int extent=compact>0?compact:Theme::actionHeight();
    if(compact>0){setMinimumHeight(extent);setMaximumHeight(extent);}
    else{setMinimumHeight(extent);setMaximumHeight(QWIDGETSIZE_MAX);}
    refreshAccessory();
    updateGeometry();
}
void TextInput::setCompactVerticalInset(int pixels){
    const int inset=pixels<0?-1:qMax(0,pixels);
    if(m_compactVerticalInset==inset)return;
    m_compactVerticalInset=inset;
    refreshAccessory();
}
void TextInput::setAdaptiveWidth(int minimum,int maximum){
    m_adaptiveMinimum=qMax(1,minimum);m_adaptiveMaximum=qMax(m_adaptiveMinimum,maximum);refreshAdaptiveWidth();
}
void TextInput::setPlaceholderText(const QString &text){QLineEdit::setPlaceholderText(text);refreshAccessory();}
void TextInput::refreshAdaptiveWidth(){
    if(!m_adaptiveMaximum)return;
    const auto margins=textMargins();const qreal textWidth=QFontMetricsF(font()).horizontalAdvance(displayText().isEmpty()?placeholderText():displayText());
    const int desired=qCeil(textWidth)+margins.left()+margins.right()+Theme::dp(12);
    const int width=qBound(Theme::dp(m_adaptiveMinimum),desired,Theme::dp(m_adaptiveMaximum));
    if(minimumWidth()!=width||maximumWidth()!=width)setFixedWidth(width);
}
ActionButton *TextInput::setTrailingAction(QAction *action,const QString &glyph){
    retireAccessory(m_trailing);
    if(action){
        m_trailing=new ActionButton(action,glyph,0,this,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
        m_trailing->setIconOnly(true);
        m_trailing->setGlyphScale(85);
        m_trailing->setFocusPolicy(Qt::TabFocus);m_trailing->show();
    }
    refreshAccessory();return m_trailing;
}
ActionButton *TextInput::setClearAction(QAction *action){
    if(m_clearAction)disconnect(m_clearAction,nullptr,this,nullptr);
    retireAccessory(m_clear);m_clearAction=action;
    if(action){
        m_clear=new ActionButton(action,"close-action",0,this,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
        m_clear->setIconOnly(true);m_clear->setGlyphScale(85);m_clear->setFocusPolicy(Qt::TabFocus);
        const auto changed=[this]{if(m_clear&&m_clearAction)m_clear->setVisible(m_clearAction->isVisible());refreshAccessory();};
        connect(action,&QAction::changed,this,changed);
        connect(action,&QObject::destroyed,this,[this]{m_clearAction=nullptr;retireAccessory(m_clear);refreshAccessory();});changed();
    }
    refreshAccessory();return m_clear;
}
void TextInput::retireAccessory(ActionButton *&button){
    if(!button)return;auto *retired=button;button=nullptr;
    retired->cancelActivation();retired->setEnabled(false);retired->hide();retired->deleteLater();
}
void TextInput::focusInEvent(QFocusEvent *event){
    QLineEdit::focusInEvent(event);
    if(property("fileInitialSelection").isValid()){
        setSelection(0,property("fileInitialSelection").toInt());
        setProperty("fileInitialSelection",QVariant());
    }
    // Keep the native owner active while its popup editor receives IME input.
    PopupSurface::focusEditor(this);
}
bool TextInput::routeVerticalArrow(QKeyEvent *event,bool deliverToEditorDuringComposition){
    const auto modifiers=event->modifiers()&~Qt::KeypadModifier;
    if((modifiers!=Qt::NoModifier&&modifiers!=Qt::ShiftModifier)||
       (event->key()!=Qt::Key_Up&&event->key()!=Qt::Key_Down))return false;
    if(property("sharedInputComposing").toBool()){
        if(deliverToEditorDuringComposition)QLineEdit::keyPressEvent(event);
    }else if(event->key()==Qt::Key_Up)home(modifiers==Qt::ShiftModifier);
    else end(modifiers==Qt::ShiftModifier);
    event->accept();return true;
}
void TextInput::keyPressEvent(QKeyEvent *event){
    const bool consume=m_consumeSubmitKeys&&(event->key()==Qt::Key_Return||event->key()==Qt::Key_Enter);
    if(m_consumeSubmitKeys&&PopupSurface::consumeCompositionKey(this,event))return;
    if(routeVerticalArrow(event))return;
    QLineEdit::keyPressEvent(event);
    if(consume)event->accept();
}
void TextInput::inputMethodEvent(QInputMethodEvent *event){
    PopupSurface::setEditorComposition(this,!event->preeditString().isEmpty());QLineEdit::inputMethodEvent(event);
}
void TextInput::togglePassword(){
    const int cursor=cursorPosition(),start=selectionStart(),length=selectionLength();
    QLineEdit::setEchoMode(echoMode()==Normal?m_secretMode:Normal);
    if(start>=0){
        if(cursor==start)setSelection(start+length,-length);else setSelection(start,length);
    }else setCursorPosition(cursor);
    refreshAccessory();
}
void TextInput::resizeEvent(QResizeEvent *event){QLineEdit::resizeEvent(event);refreshAccessory();}
void TextInput::hideEvent(QHideEvent *event){
    if(m_reveal&&echoMode()==Normal){QLineEdit::setEchoMode(m_secretMode);refreshAccessory();}
    QLineEdit::hideEvent(event);
}
void TextInput::changeEvent(QEvent *event){
    QLineEdit::changeEvent(event);
    if(event->type()==QEvent::LayoutDirectionChange||event->type()==QEvent::FontChange||event->type()==QEvent::StyleChange)refreshAccessory();
}
QSize TextInput::sizeHint() const {auto size=QLineEdit::sizeHint();size.setHeight(m_compactHeight>0?m_compactHeight:Theme::actionHeight());return size;}
QSize TextInput::minimumSizeHint() const {auto size=QLineEdit::minimumSizeHint();size.setHeight(m_compactHeight>0?m_compactHeight:Theme::actionHeight());return size;}
void TextInput::paintEvent(QPaintEvent *event){
    {
        QPainter background(this);
        PixelPaint::roundedSurface(background,QRectF(rect()),Theme::actionRadius(),Theme::inputFillColor());
    }
    QLineEdit::paintEvent(event);
    QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
    PixelPaint::roundedSurface(painter,QRectF(rect()),Theme::actionRadius(),
        Qt::transparent,hasFocus()?Theme::accent:Theme::inputOutlineColor(PopupSurface::inputOutlineProgress(this)));
}
void TextInput::contextMenuEvent(QContextMenuEvent *event){
    const QPointer<TextInput> lifetime=this;
    AppMenu::retireInputPopup(this);
    if(!lifetime)return;
    auto *menu=new AppMenu(this);
    menu->setObjectName("textInputContextMenu");
    const auto add=[&](const char *name,auto slot,bool enabled,QKeySequence sequence){
        auto *action=menu->addAction(QString::fromLatin1(name),this,slot);
        action->setEnabled(enabled);action->setShortcut(sequence);
    };
    add("Undo",&QLineEdit::undo,isUndoAvailable(),QKeySequence::Undo);
    add("Redo",&QLineEdit::redo,isRedoAvailable(),QKeySequence::Redo);menu->addSeparator();
    add("Cut",&QLineEdit::cut,hasSelectedText()&&!isReadOnly(),QKeySequence::Cut);
    add("Copy",&QLineEdit::copy,hasSelectedText(),QKeySequence::Copy);
#ifdef Q_OS_WIN
    const bool clipboardText=IsClipboardFormatAvailable(CF_UNICODETEXT)||IsClipboardFormatAvailable(CF_TEXT)||IsClipboardFormatAvailable(CF_OEMTEXT);
#else
    const auto *clipboard=QApplication::clipboard()->mimeData();const bool clipboardText=clipboard&&clipboard->hasText();
#endif
    add("Paste",&QLineEdit::paste,!isReadOnly()&&clipboardText,QKeySequence::Paste);
    menu->addSeparator();add("Select All",&QLineEdit::selectAll,!text().isEmpty(),QKeySequence::SelectAll);
    if(m_contextMenuExtension)m_contextMenuExtension(menu);
    connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);menu->popup(event->globalPos());
}
