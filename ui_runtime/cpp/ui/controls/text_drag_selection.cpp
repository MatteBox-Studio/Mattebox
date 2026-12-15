#include "text_drag_selection.h"
#include <QAbstractTextDocumentLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextLayout>
#include <memory>

namespace {
bool isRich(const QLabel &label){return label.textFormat()==Qt::RichText||(label.textFormat()==Qt::AutoText&&Qt::mightBeRichText(label.text()));}
class Drag final:public QObject {
public:
    Drag(QWidget *owner,std::function<void(QMouseEvent *)> nativeMove):QObject(owner),m_owner(owner),m_nativeMove(std::move(nativeMove)){
        setObjectName("sharedTextDragSelection");
        if(auto *area=qobject_cast<QAbstractScrollArea *>(owner))m_target=area->viewport();else m_target=owner;
        m_target->installEventFilter(this);owner->installEventFilter(this);
    }
private:
    template<class Edit> QPointF position(Edit *edit,QPointF point){
        if(point.y()<0&&edit->verticalScrollBar()->value()==edit->verticalScrollBar()->minimum()){
            QTextCursor start(edit->document());start.movePosition(QTextCursor::Start);
            point.setY(edit->cursorRect(start).center().y());return point;
        }
        if(point.y()>=m_target->height()&&edit->verticalScrollBar()->value()==edit->verticalScrollBar()->maximum()){
            QTextCursor end(edit->document());end.movePosition(QTextCursor::End);
            point.setY(edit->cursorRect(end).center().y());return point;
        }
        if(edit->verticalScrollBar()->value()!=edit->verticalScrollBar()->maximum())return point;
        QTextCursor end(edit->document());end.movePosition(QTextCursor::End);
        const auto rect=edit->cursorRect(end);auto anchor=edit->textCursor();const auto index=anchor.anchor();anchor.setPosition(index);
        if(point.y()<=rect.bottom()||!rect.contains(QPoint(rect.center().x(),edit->cursorRect(anchor).center().y())))return point;
        const auto hit=edit->cursorForPosition(QPoint(qRound(point.x()),rect.center().y()));
        if(hit.position()!=index)point.setY(rect.center().y());
        return point;
    }
    void beginLabel(QLabel *label,QPointF point){
        if(!label->textInteractionFlags().testFlag(Qt::TextSelectableByMouse))return;
        m_labelDocument=std::make_unique<QTextDocument>(this);m_labelDocument->setObjectName("selectionHitDocument");
        m_labelDocument->setDocumentMargin(0);m_labelDocument->setDefaultFont(label->font());
        auto option=m_labelDocument->defaultTextOption();option.setWrapMode(label->wordWrap()?QTextOption::WrapAtWordBoundaryOrAnywhere:QTextOption::NoWrap);
        option.setAlignment(label->alignment()&Qt::AlignHorizontal_Mask);m_labelDocument->setDefaultTextOption(option);
        QRectF area=label->contentsRect();const int margin=label->margin();area.adjust(margin,margin,-margin,-margin);
        int indent=label->indent();if(indent<0)indent=label->frameWidth()?label->fontMetrics().horizontalAdvance('x')/2:0;
        if(label->alignment()&Qt::AlignLeft)area.adjust(indent,0,0,0);else if(label->alignment()&Qt::AlignRight)area.adjust(0,0,-indent,0);
        if(isRich(*label))m_labelDocument->setHtml(label->text());else m_labelDocument->setPlainText(label->text());
        m_labelDocument->setTextWidth(area.width());
        const qreal height=m_labelDocument->size().height();m_origin=area.topLeft();
        if(label->alignment()&Qt::AlignVCenter)m_origin.ry()+=qMax(0.,(area.height()-height)/2);
        else if(label->alignment()&Qt::AlignBottom)m_origin.ry()+=qMax(0.,area.height()-height);
        m_anchor=m_labelDocument->documentLayout()->hitTest(point-m_origin,Qt::FuzzyHit);
    }
    QPointF labelPosition(QPointF point){
        if(!m_labelDocument)return point;
        if(point.y()<0){
            const auto block=m_labelDocument->firstBlock();auto *layout=block.layout();
            if(layout&&layout->lineCount()){
                const auto bounds=layout->lineAt(0).rect().translated(m_labelDocument->documentLayout()->blockBoundingRect(block).topLeft());
                point.setY(m_origin.y()+bounds.center().y());
            }
            return point;
        }
        const auto block=m_labelDocument->lastBlock();auto *layout=block.layout();if(!layout||!layout->lineCount())return point;
        const auto line=layout->lineAt(layout->lineCount()-1);const auto local=point-m_origin;
        const auto bounds=line.rect().translated(m_labelDocument->documentLayout()->blockBoundingRect(block).topLeft());
        if(point.y()>=m_target->height()){point.setY(m_origin.y()+bounds.center().y());return point;}
        if(local.y()<=bounds.bottom()||m_anchor<block.position()+line.textStart())return point;
        const auto hit=m_labelDocument->documentLayout()->hitTest(QPointF(local.x(),bounds.center().y()),Qt::FuzzyHit);
        if(hit!=m_anchor)point.setY(m_origin.y()+bounds.center().y());
        return point;
    }
    bool eventFilter(QObject *object,QEvent *event) override{
        if(event->type()==QEvent::Hide||event->type()==QEvent::FocusOut){m_active=false;m_labelDocument.reset();}
        if(object!=m_target)return false;
        auto *mouse=dynamic_cast<QMouseEvent *>(event);if(!mouse)return false;
        if(event->type()==QEvent::MouseButtonPress&&mouse->button()==Qt::LeftButton){
            m_active=true;m_pressPosition=mouse->position();if(auto *label=qobject_cast<QLabel *>(m_owner))beginLabel(label,m_pressPosition);
        }else if(event->type()==QEvent::MouseButtonRelease||event->type()==QEvent::MouseButtonDblClick){m_active=false;m_labelDocument.reset();}
        else if(event->type()==QEvent::MouseMove&&m_active&&mouse->buttons().testFlag(Qt::LeftButton)){
            if(!m_labelDocument)if(auto *label=qobject_cast<QLabel *>(m_owner))beginLabel(label,m_pressPosition);
            auto point=mouse->position();
            if(qobject_cast<QLineEdit *>(m_owner)){if(point.y()<0||point.y()>=m_target->height())point.setY(m_target->rect().center().y());}
            else if(auto *edit=qobject_cast<QPlainTextEdit *>(m_owner))point=position(edit,point);
            else if(auto *edit=qobject_cast<QTextEdit *>(m_owner))point=position(edit,point);
            else point=labelPosition(point);
            if(point!=mouse->position()){
                QMouseEvent normalized(mouse->type(),point,mouse->globalPosition(),mouse->button(),mouse->buttons(),mouse->modifiers(),mouse->pointingDevice());
                normalized.setTimestamp(mouse->timestamp());m_nativeMove(&normalized);mouse->setAccepted(normalized.isAccepted());return true;
            }
        }
        return false;
    }
    QPointer<QWidget> m_owner,m_target;
    std::function<void(QMouseEvent *)> m_nativeMove;
    std::unique_ptr<QTextDocument> m_labelDocument;
    QPointF m_origin;
    QPointF m_pressPosition;
    int m_anchor=0;
    bool m_active=false;
};
}
void TextDragSelection::install(QWidget *widget,std::function<void(QMouseEvent *)> nativeMove){
    if(!widget->findChild<QObject *>("sharedTextDragSelection",Qt::FindDirectChildrenOnly))new Drag(widget,std::move(nativeMove));
}

int TextDragSelection::textLength(const QLabel &label){
    if(!isRich(label))return int(label.text().size());
    QTextDocument document;document.setHtml(label.text());return document.characterCount()-1;
}
