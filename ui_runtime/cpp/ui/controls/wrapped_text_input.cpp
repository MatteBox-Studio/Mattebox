#include "wrapped_text_input.h"
#include "app_menu.h"
#include "text_drag_selection.h"
#include "popup_surface.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QAbstractTextDocumentLayout>
#include <QClipboard>
#include <QApplication>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QInputMethodEvent>
#include <QPainter>
#include <QTextBlock>
#include <QTextLayout>

#include <QStyle>
#include <QtMath>

namespace {
bool equivalentAnywhereWrap(const QString &text,const QFontMetrics &metrics,int availableWidth){
    bool longToken=false;int measured=0;qsizetype start=0;
    const auto inspect=[&](qsizetype end){
        const auto length=end-start;bool token=true;
        for(qsizetype i=start;i<end;++i){const auto c=text.at(i).unicode();
            if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9'))){token=false;break;}}
        if(token){if(length>=4096)longToken=true;return true;}
        if(length>128||availableWidth<=0||++measured>128)return false;
        for(qsizetype i=start;i<end;++i){const auto c=text.at(i).unicode();if(c<32||c>126)return false;}
        return metrics.horizontalAdvance(QStringView(text).mid(start,length).toString())<=availableWidth;
    };
    for(qsizetype i=0;i<text.size();++i)if(text.at(i)==QChar('\n')){if(!inspect(i))return false;start=i+1;}
    return inspect(text.size())&&longToken;
}
}

WrappedTextInput::WrappedTextInput(QWidget *parent):QPlainTextEdit(parent){
    PopupSurface::trackInputOutline(viewport());
    TextDragSelection::install(this,[this](QMouseEvent *event){QPlainTextEdit::mouseMoveEvent(event);});
    setProperty("sharedRoundedInput",true);setAutoFillBackground(false);viewport()->setAutoFillBackground(false);
    setFrameShape(QFrame::NoFrame);setPalette(Theme::palette(this));
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    document()->setDocumentMargin(Theme::dp(4));
    setFont(Theme::font(Theme::settingsFontPixels()));
    connect(document()->documentLayout(),&QAbstractTextDocumentLayout::documentSizeChanged,this,[this]{fitHeight();});
    connect(this,&QPlainTextEdit::textChanged,this,[this]{fitHeight();});
}
void WrappedTextInput::setReadOnlyText(const QString &text){
    setReadOnly(true);
    const int available=minimumWidth()-2*frameWidth()-style()->pixelMetric(QStyle::PM_ScrollBarExtent,nullptr,this)-qCeil(2*document()->documentMargin())-8;
    setWordWrapMode(equivalentAnywhereWrap(text,fontMetrics(),available)?QTextOption::WrapAnywhere:QTextOption::WrapAtWordBoundaryOrAnywhere);
    setPlainText(text);
}
void WrappedTextInput::setEditBounds(const QRect &bounds){
    m_bounds=bounds;setGeometry(bounds.left(),bounds.top(),bounds.width(),qMin(bounds.height(),fontMetrics().height()+Theme::dp(8)));
    fitHeight();
}
void WrappedTextInput::fitHeight(){
    if(m_bounds.isEmpty())return;
    // QPlainTextDocumentLayout lays out visible blocks lazily. Measure with the
    // final fixed width, not its provisional first-line count before painting.
    qreal content=0;const qreal margin=document()->documentMargin();
    for(auto block=document()->begin();block.isValid()&&content<m_bounds.height();block=block.next()){
        QTextLayout layout(block.text(),font());layout.setTextOption(document()->defaultTextOption());layout.beginLayout();
        while(content<m_bounds.height()){
            auto line=layout.createLine();if(!line.isValid())break;
            line.setLineWidth(qMax(1.,m_bounds.width()-2*margin));content+=line.height();
        }
        layout.endLayout();
    }
    const int height=qBound(1,qCeil(content+2*margin+Theme::dp(2)),m_bounds.height());
    if(this->height()!=height)resize(m_bounds.width(),height);
}
void WrappedTextInput::keyPressEvent(QKeyEvent *event){
    if(PopupSurface::consumeCompositionKey(this,event))return;
    if(event->key()==Qt::Key_Return||event->key()==Qt::Key_Enter){
        if(!m_multiline||event->modifiers().testFlag(Qt::ControlModifier)){event->accept();emit accepted();return;}
    }
    if(event->key()==Qt::Key_Escape){event->accept();emit cancelled();return;}
    const auto modifiers=event->modifiers()&~Qt::KeypadModifier;
    if(!property("sharedInputComposing").toBool()&&(modifiers==Qt::NoModifier||modifiers==Qt::ShiftModifier)
       &&(event->key()==Qt::Key_Up||event->key()==Qt::Key_Down)){
        auto cursor=textCursor();const auto block=cursor.block();const auto *layout=block.layout();
        const auto line=layout?layout->lineForTextPosition(cursor.positionInBlock()):QTextLine();
        const bool first=block==document()->firstBlock()&&line.isValid()&&line.lineNumber()==0;
        const bool last=block==document()->lastBlock()&&line.isValid()&&line.lineNumber()==layout->lineCount()-1;
        if((event->key()==Qt::Key_Up&&first)||(event->key()==Qt::Key_Down&&last)){
            cursor.movePosition(event->key()==Qt::Key_Up?QTextCursor::Start:QTextCursor::End,
                                modifiers==Qt::ShiftModifier?QTextCursor::KeepAnchor:QTextCursor::MoveAnchor);
            setTextCursor(cursor);event->accept();return;
        }
    }
    QPlainTextEdit::keyPressEvent(event);
    if(property("sharedInputComposing").toBool()&&(modifiers==Qt::NoModifier||modifiers==Qt::ShiftModifier)
       &&(event->key()==Qt::Key_Up||event->key()==Qt::Key_Down))event->accept();
}
void WrappedTextInput::focusInEvent(QFocusEvent *event){QPlainTextEdit::focusInEvent(event);PopupSurface::focusEditor(this);}
void WrappedTextInput::inputMethodEvent(QInputMethodEvent *event){
    PopupSurface::setEditorComposition(this,!event->preeditString().isEmpty());QPlainTextEdit::inputMethodEvent(event);
}
void WrappedTextInput::paintEvent(QPaintEvent *event){
    {QPainter painter(viewport());PixelPaint::roundedSurface(painter,viewport()->rect(),Theme::actionRadius(),Theme::inputFillColor());}
    QPlainTextEdit::paintEvent(event);
    QPainter painter(viewport());
    PixelPaint::roundedSurface(painter,viewport()->rect(),Theme::actionRadius(),Qt::transparent,
                              hasFocus()?Theme::accent:Theme::inputOutlineColor(PopupSurface::inputOutlineProgress(viewport())));
}
void WrappedTextInput::contextMenuEvent(QContextMenuEvent *event){
    auto *menu=new AppMenu(this);
    const auto add=[&](const char *label,auto slot,bool enabled){auto *action=menu->addAction(QString::fromLatin1(label),this,slot);action->setEnabled(enabled);};
    add("Undo",&QPlainTextEdit::undo,document()->isUndoAvailable());
    add("Redo",&QPlainTextEdit::redo,document()->isRedoAvailable());menu->addSeparator();
    add("Cut",&QPlainTextEdit::cut,textCursor().hasSelection()&&!isReadOnly());
    add("Copy",&QPlainTextEdit::copy,textCursor().hasSelection());
    add("Paste",&QPlainTextEdit::paste,!isReadOnly()&&!QApplication::clipboard()->text().isEmpty());
    menu->addSeparator();add("Select All",&QPlainTextEdit::selectAll,!toPlainText().isEmpty());
    connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);menu->popup(event->globalPos());
}
