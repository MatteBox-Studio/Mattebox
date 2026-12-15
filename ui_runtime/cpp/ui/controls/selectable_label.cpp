#include "selectable_label.h"
#include "elided_label.h"
#include "app_menu.h"
#include "text_drag_selection.h"
#include "../theme/localized_text.h"
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QHideEvent>
#include <QPainter>

ElidedLabel::ElidedLabel(QWidget *parent, Qt::TextElideMode mode)
    :QLabel(parent),m_mode(mode){
    setTextFormat(Qt::PlainText);
    setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    setAlignment(Qt::AlignLeft|Qt::AlignVCenter);
}
void ElidedLabel::setText(const QString &text){
    if(m_text==text)return;
    m_text=text;
    setToolTip(text.isEmpty()?QString():QStringLiteral("<qt>")+text.toHtmlEscaped()+QStringLiteral("</qt>"));
    setAccessibleName(text);
    update();
}
QSize ElidedLabel::sizeHint() const {
    const auto margins=contentsMargins();
    return {margins.left()+margins.right(),fontMetrics().height()+margins.top()+margins.bottom()};
}
QSize ElidedLabel::minimumSizeHint() const {return sizeHint();}
void ElidedLabel::paintEvent(QPaintEvent *){
    QPainter painter(this);
    painter.setPen(palette().color(QPalette::WindowText));
    const auto bounds=contentsRect();
    painter.setClipRect(bounds);
    painter.drawText(bounds,alignment()|Qt::TextSingleLine,
                     fontMetrics().elidedText(m_text,m_mode,bounds.width()));
}

SelectableLabel::SelectableLabel(QWidget *parent):SelectableLabel(QString(),parent){}
SelectableLabel::SelectableLabel(const QString &text,QWidget *parent,bool keyboard,bool selectionOnDemand):
    QLabel(text,parent),m_selectionOnDemand(selectionOnDemand){
    TextDragSelection::install(this,[this](QMouseEvent *event){QLabel::mouseMoveEvent(event);});
    setTextFormat(Qt::PlainText);
    if(!m_selectionOnDemand)
        setTextInteractionFlags(Qt::TextSelectableByMouse|(keyboard?Qt::TextSelectableByKeyboard:Qt::NoTextInteraction));
}
void SelectableLabel::activateSelection(){
    if(!m_selectionOnDemand)return;
    m_selectionOnDemand=false;
    setTextInteractionFlags(Qt::TextSelectableByMouse);
}
void SelectableLabel::mousePressEvent(QMouseEvent *event){activateSelection();QLabel::mousePressEvent(event);}
void SelectableLabel::mouseDoubleClickEvent(QMouseEvent *event){activateSelection();QLabel::mouseDoubleClickEvent(event);}
void SelectableLabel::contextMenuEvent(QContextMenuEvent *event){
    activateSelection();
    if(m_menu){event->accept();return;}
    auto *menu=new AppMenu(this);m_menu=menu;
    menu->setObjectName("selectableTextMenu");
    auto *copy=menu->addAction(UiText::text("Copy"),this,[this]{QApplication::clipboard()->setText(selectedText());});
    copy->setObjectName("textCopy");copy->setShortcut(QKeySequence::Copy);copy->setEnabled(hasSelectedText());
    auto *all=menu->addAction(UiText::text("Select All"),this,[this]{setSelection(0,TextDragSelection::textLength(*this));emit menuSelectionChanged();});
    all->setObjectName("textSelectAll");all->setShortcut(QKeySequence::SelectAll);all->setEnabled(!text().isEmpty());
    connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);
    emit menuOpened(menu);
    menu->popup(event->reason()==QContextMenuEvent::Keyboard?mapToGlobal(rect().center()):event->globalPos());
    event->accept();
}
void SelectableLabel::hideEvent(QHideEvent *event){if(m_menu)m_menu->close();QLabel::hideEvent(event);}
