#include "release_notes_view.h"
#include "../theme/theme.h"
#include "../theme/localized_text.h"
#include "changelog_formatter.h"
#include "action_button.h"
#include <QEvent>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QAbstractTextDocumentLayout>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QFontMetricsF>
#include <QTextTable>
#include <memory>

namespace {
const int versionFontPixels=Theme::headingFontPixels(),dateFontPixels=Theme::auxiliaryFontPixels();
}

ReleaseNotesView::ReleaseNotesView(QWidget *parent,Scope scope):MarkdownView(parent),m_scope(scope) {
    connect(verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{syncHeaderButtons();});
    connect(document()->documentLayout(),&QAbstractTextDocumentLayout::documentSizeChanged,this,[this]{syncHeaderButtons();});
    connect(this,&QTextBrowser::anchorClicked,this,[this](const QUrl &url) {
        bool valid=false;const int index=url.path().toInt(&valid);
        if(url.scheme()=="release-note"&&valid)toggleSection(index);
    });
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{
        if(m_renderedScale!=Theme::scaleFactor())renderSections();
    });
    setAutoFillBackground(false);viewport()->setAutoFillBackground(false);
    auto colors=palette();colors.setColor(QPalette::Base,Theme::background);setPalette(colors);
}
void ReleaseNotesView::setMarkdownText(const QString &text) {
    qDeleteAll(m_headerButtons);m_headerButtons.clear();
    m_sections.clear();m_fallback=text;
    if(!text.isEmpty()) {
        ChangelogFormatter formatter;
        for(const auto &item:formatter.sections(text)) {
            const auto section=item.toMap();
            m_sections.append({section.value("title").toString(),section.value("body").toString(),m_scope==Scope::LatestVersion});
            if(m_scope==Scope::LatestVersion)break;
        }
    }
    if(!m_sections.isEmpty())m_fallback.clear();
    renderSections();
}
bool ReleaseNotesView::sectionExpanded(int index) const {
    return index>=0&&index<m_sections.size()&&m_sections[index].expanded;
}
void ReleaseNotesView::toggleSection(int index) {
    if(index<0||index>=m_sections.size())return;
    m_sections[index].expanded=!m_sections[index].expanded;
    renderSections();
}
void ReleaseNotesView::renderSections() {
    if(m_rendering)return;
    QScopedValueRollback<bool> rendering(m_rendering,true);
    m_renderedScale=Theme::scaleFactor();m_renderedDark=Theme::dark;
    const int scroll=verticalScrollBar()->value();
    std::unique_ptr<ChangelogFormatter> formatter;
    const auto bodyHtml=[&](const QString &body){
        if(!formatter)formatter=std::make_unique<ChangelogFormatter>();
        return formatter->html(body,Theme::scaleFactor(),true);
    };
    QString html=QStringLiteral("<html><body style='color:%1;font-size:%2px;'>")
        .arg(Theme::text.name()).arg(Theme::dp(Theme::bodyFontPixels()));
    if(!m_fallback.isEmpty())html+=bodyHtml(m_fallback);
    static const QRegularExpression date(QStringLiteral("^(.*?)\\s*(\\([^)]*\\))\\s*$"));
    for(int index=0;index<m_sections.size();++index) {
        const auto &section=m_sections[index];const auto match=date.match(section.title);
        const QString title=(match.hasMatch()?match.captured(1).trimmed():section.title).toHtmlEscaped();
        const QString dateText=match.hasMatch()?match.captured(2).toHtmlEscaped():QString();
        html+=QStringLiteral("<p style='margin-top:%10px;margin-bottom:%10px;font-size:%1px;margin-left:%5px;line-height:%9px;'>"
            "<a href='release-note:%2' style='color:%3;text-decoration:none;'>"
            "%6 "
            "<span style='font-size:%7px;'>%8</span></a></p>")
            .arg(Theme::dp(versionFontPixels)).arg(index).arg(Theme::text.name())
            .arg(Theme::actionHeight()+Theme::dp(Theme::iconTextSpacing)).arg(title).arg(Theme::dp(dateFontPixels)).arg(dateText)
            .arg(Theme::actionHeight()).arg(Theme::dp(Theme::controlSpacing+4));
        if(section.expanded)html+=bodyHtml(section.body);
    }
    setHtml(html+"</body></html>");fitBodyTables();alignHeaderDates();formatHeaders();fitHeaderInsets();
    verticalScrollBar()->setValue(scroll);
    m_rendering=false;syncHeaderButtons();
}
void ReleaseNotesView::resizeEvent(QResizeEvent *event) {
    {
        QScopedValueRollback<bool> resizing(m_rendering,true);
        MarkdownView::resizeEvent(event);fitBodyTables();fitHeaderInsets();
    }
    syncHeaderButtons();
}
void ReleaseNotesView::fitBodyTables() {
    QList<QTextFrame *> frames{document()->rootFrame()};
    while(!frames.isEmpty()) {
        auto *frame=frames.takeLast();frames.append(frame->childFrames());
        auto *table=qobject_cast<QTextTable *>(frame);if(!table)continue;
        auto format=table->format();
        const qreal available=qMax(1.,viewport()->width()-2*document()->documentMargin()
            -format.leftMargin()-format.rightMargin());
        if(format.width().type()!=QTextLength::FixedLength||format.width().rawValue()!=available) {
            format.setWidth(QTextLength(QTextLength::FixedLength,available));table->setFormat(format);
        }
    }
}
void ReleaseNotesView::alignHeaderDates() {
    struct Edit {int position,length;};
    QVector<Edit> edits;
    const QFontMetricsF version(Theme::font(versionFontPixels),viewport()),dateMetrics(Theme::font(dateFontPixels),viewport());
    // A stable numeric/capital-height center excludes font leading. Qt's
    // baseline percentage is relative to the font's em size, not line spacing.
    const qreal offset=100*((version.capHeight()-dateMetrics.capHeight())/2-Theme::dp(1))/Theme::dp(dateFontPixels);
    for(auto block=document()->begin();block.isValid();block=block.next()) {
        if(block.begin().atEnd())continue;
        const auto title=block.begin().fragment();
        if(QUrl(title.charFormat().anchorHref()).scheme()!="release-note")continue;
        for(auto item=block.begin();!item.atEnd();++item) {
            const auto date=item.fragment();
            if(date.charFormat().font().pixelSize()==Theme::dp(dateFontPixels)&&!date.text().trimmed().isEmpty())
                edits.append({date.position(),date.length()});
        }
    }
    QTextCursor cursor(document());cursor.beginEditBlock();
    for(const auto &edit:edits){
        cursor.setPosition(edit.position);cursor.setPosition(edit.position+edit.length,QTextCursor::KeepAnchor);
        QTextCharFormat format;format.setBaselineOffset(offset);cursor.mergeCharFormat(format);
    }
    cursor.endEditBlock();
}
void ReleaseNotesView::syncHeaderButtons() {
    if(m_rendering)return;
    QScopedValueRollback<bool> syncing(m_rendering,true);
    QSet<int> visible;
    auto first=cursorForPosition(QPoint(0,0)).block();
    if(first.previous().isValid())first=first.previous();
    for(auto block=first;block.isValid();block=block.next()) {
        const auto bounds=document()->documentLayout()->blockBoundingRect(block)
            .translated(0,-verticalScrollBar()->value());
        if(bounds.top()>viewport()->height())break;
        const int index=block.userState()-1;
        if(index<0||index>=m_sections.size())continue;
        const QRect box=headerButtonRect(block).translated(0,-verticalScrollBar()->value());
        if(!box.intersects(viewport()->rect()))continue;
        visible.insert(index);
        auto *button=m_headerButtons.value(index);
        if(!button) {
            auto *action=new QAction(this);
            action->setObjectName(QStringLiteral("releaseSection%1").arg(index));
            action->setToolTip(UiText::text("Expand or collapse %1").arg(m_sections[index].title));
            button=new ActionButton(action,"chevron-right",32,viewport());
            action->setParent(button);
            connect(action,&QAction::triggered,this,[this,index]{toggleSection(index);});
            m_headerButtons.insert(index,button);
        }
        button->setGlyph(m_sections[index].expanded?"chevron-down":"chevron-right");
        button->move(box.topLeft());button->show();button->raise();
    }
    for(auto it=m_headerButtons.begin();it!=m_headerButtons.end();) {
        if(!visible.contains(it.key())){delete it.value();it=m_headerButtons.erase(it);}
        else ++it;
    }
}
QRect ReleaseNotesView::headerButtonRect(const QTextBlock &block,int lineIndex) const {
    const auto bounds=document()->documentLayout()->blockBoundingRect(block);
    const auto line=block.layout()->lineAt(lineIndex);
    const QFontMetricsF metrics(Theme::font(versionFontPixels),viewport());
    const qreal textCenter=bounds.top()+line.y()+line.ascent()-metrics.capHeight()/2;
    return QRect(qRound(document()->documentMargin()),qRound(textCenter-Theme::actionHeight()/2.),
                 Theme::actionHeight(),Theme::actionHeight());
}
void ReleaseNotesView::fitHeaderInsets() {
    auto *root=document()->rootFrame();auto format=root->frameFormat();
    const qreal margin=document()->documentMargin();
    const qreal endInset=margin+(m_scope==Scope::AllVersions?Theme::dp(Theme::controlSpacing):0);
    const auto first=document()->begin(),last=document()->lastBlock();
    qreal top=margin,bottom=endInset;
    if(first.userState()>0){
        const auto bounds=document()->documentLayout()->blockBoundingRect(first);
        top=qMax(0.,margin-headerButtonRect(first).top()+qRound(bounds.top()));
    }
    if(last.userState()>0){
        document()->documentLayout()->blockBoundingRect(last);
        const auto envelope=headerButtonRect(last,last.layout()->lineCount()-1);
        // blockBoundingRect can exclude native fixed-line-height leading.
        // The document flow end includes it on every Qt font backend.
        const qreal flowEnd=qCeil(document()->size().height())-format.bottomMargin();
        bottom=qMax(0.,endInset+envelope.bottom()+1-flowEnd);
    }
    if(format.topMargin()==top&&format.bottomMargin()==bottom)return;
    // Balance the header envelope, not the font's leading. Body edges retain
    // ordinary document padding; resolving layout precedes overlay placement.
    format.setTopMargin(top);format.setBottomMargin(bottom);root->setFrameFormat(format);
    document()->documentLayout()->blockBoundingRect(document()->begin());
}
void ReleaseNotesView::formatHeaders() {
    if(!document())return;
    for(auto block=document()->begin();block.isValid();block=block.next()) {
        block.setUserState(-1);
        for(auto item=block.begin();!item.atEnd();++item) {
            const QUrl anchor(item.fragment().charFormat().anchorHref());
            bool valid=false;const int index=anchor.path().toInt(&valid);
            if(anchor.scheme()=="release-note"&&valid&&index>=0&&index<m_sections.size()){
                block.setUserState(index+1);break;
            }
        }
    }
    viewport()->update();
}
void ReleaseNotesView::mouseReleaseEvent(QMouseEvent *event) {
    const auto block=cursorForPosition(event->position().toPoint()).block();
    const int index=block.userState()-1;
    const auto bounds=document()->documentLayout()->blockBoundingRect(block);
    const qreal y=event->position().y()+verticalScrollBar()->value();
    if(event->button()==Qt::LeftButton&&index>=0&&y>=bounds.top()&&y<=bounds.bottom()&&!textCursor().hasSelection()) {
        {const QSignalBlocker blocker(this);MarkdownView::mouseReleaseEvent(event);}
        toggleSection(index);event->accept();return;
    }
    MarkdownView::mouseReleaseEvent(event);
}
void ReleaseNotesView::changeEvent(QEvent *event) {
    MarkdownView::changeEvent(event);
    if(event->type()==QEvent::PaletteChange||event->type()==QEvent::FontChange){
        if(palette().color(QPalette::Base)!=Theme::background){
            auto colors=palette();colors.setColor(QPalette::Base,Theme::background);setPalette(colors);
        }
        if(m_renderedDark!=Theme::dark||m_renderedScale!=Theme::scaleFactor())renderSections();
    }
}
