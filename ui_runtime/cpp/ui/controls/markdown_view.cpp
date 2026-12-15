#include "markdown_view.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include "../theme/localized_text.h"
#include "app_menu.h"
#include "surface.h"
#include "text_drag_selection.h"
#include "pointer_input.h"
#include <QDesktopServices>
#include <QEvent>
#include <QKeyEvent>
#include <QFile>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextFragment>
#include <QTextCursor>
#include <QUrl>
#include <QStringConverter>
#include <QContextMenuEvent>
#include <QPainter>
#include <QClipboard>
#include <QApplication>
#include <memory>
#include <QAbstractTextDocumentLayout>
#include <QtMath>

namespace {
class TextOnlyDocument final : public QTextDocument {
public:
    using QTextDocument::QTextDocument;
protected:
    QVariant loadResource(int,const QUrl &) override { return {}; }
};
}
MarkdownView::MarkdownView(QWidget *parent,SurfaceMode mode):QTextBrowser(parent),m_surfaceMode(mode) {
    TextDragSelection::install(this,[this](QMouseEvent *event){QTextBrowser::mouseMoveEvent(event);});
    if(m_surfaceMode==SurfaceMode::Card)Surface::installElevation(this);
    setDocument(new TextOnlyDocument(this));
    connect(document()->documentLayout(),&QAbstractTextDocumentLayout::documentSizeChanged,this,[this]{
        if(m_fitToContent)updateGeometry();
    });
    setFrameShape(QFrame::NoFrame);
    setReadOnly(true);setUndoRedoEnabled(false);
    setAutoFillBackground(false);viewport()->setAutoFillBackground(false);
    setOpenLinks(false);setOpenExternalLinks(false);
    setTextInteractionFlags(Qt::TextBrowserInteraction);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    connect(this,&QTextBrowser::anchorClicked,this,[](const QUrl &url) {
        if(url.scheme()=="https"||url.scheme()=="http")QDesktopServices::openUrl(url);
    });
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{refreshDocumentStyle();});
    connect(ThemeAppearance::instance(),&ThemeAppearance::changed,this,[this]{if(m_previewRich)applyPreviewFormatting();});
    refreshDocumentStyle();
}
void MarkdownView::setFitToContent(bool enabled){
    m_fitToContent=enabled;
    setSizePolicy(QSizePolicy::Expanding,enabled?QSizePolicy::Maximum:QSizePolicy::Expanding);
    updateGeometry();
}
QSize MarkdownView::sizeHint() const{
    QSize hint=QTextBrowser::sizeHint();
    if(m_fitToContent)hint.setHeight(qCeil(document()->size().height())+2*frameWidth());
    return hint;
}
QSize MarkdownView::minimumSizeHint() const{
    QSize hint=QTextBrowser::minimumSizeHint();
    if(m_fitToContent)hint.setHeight(qMin(hint.height(),sizeHint().height()));
    return hint;
}
void MarkdownView::refreshDocumentStyle() {
    if(m_refreshing)return;m_refreshing=true;
    if(m_zoomSteps)QTextBrowser::zoomOut(m_zoomSteps);
    const auto body=Theme::fontF(Theme::bodyFontPixels());document()->setDefaultFont(body);
    document()->setDocumentMargin(Theme::dp(8));
    document()->setDefaultStyleSheet(QStringLiteral(
        "a { color: %1; } code, pre { font-family: monospace; } "
        "p { margin-top: 6px; margin-bottom: 8px; } "
        "h1, h2, h3 { margin-top: 14px; margin-bottom: 8px; }").arg(Theme::linkTextColor().name()));
    if(m_zoomSteps)QTextBrowser::zoomIn(m_zoomSteps);
    setFont(body);m_refreshing=false;viewport()->update();
}
void MarkdownView::setWheelZoomEnabled(bool enabled){
    m_wheelZoom=enabled;if(enabled)PointerInput::bindWheelZoom(this,[this](qreal steps){return applyWheelZoom(steps);});
}
bool MarkdownView::applyWheelZoom(qreal steps){
    if(!m_wheelZoom)return false;m_zoomRemainder+=steps;int whole=0;
    while(m_zoomRemainder>=1){++whole;--m_zoomRemainder;}while(m_zoomRemainder<=-1){--whole;++m_zoomRemainder;}
    const int next=qBound(-5,m_zoomSteps+whole,12),change=next-m_zoomSteps;
    if(change){
        m_refreshing=true;QTextBrowser::zoomIn(change);m_zoomSteps=next;if(m_previewRich)applyPreviewFormatting();m_refreshing=false;
        document()->markContentsDirty(0,document()->characterCount());
        document()->documentLayout()->documentSize();viewport()->update();
    }
    return true;
}
void MarkdownView::setMarkdownText(const QString &text) {
    m_previewRich=false;
    document()->setMarkdown(text,QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub)
                                 |QTextDocument::MarkdownNoHTML);
}
void MarkdownView::setPreviewHtml(const QString &text){
    m_previewRich=false;
    document()->setHtml(text);
    m_previewRich=true;
    applyPreviewFormatting();
}
void MarkdownView::setPreviewPlainText(const QString &text){
    m_previewRich=false;
    // QWidgetTextControl's plain-text setter reapplies the old cursor format.
    document()->setPlainText(text);
}
void MarkdownView::applyPreviewFormatting(){
    constexpr int savedForeground=QTextFormat::UserProperty+301,savedPointSize=QTextFormat::UserProperty+302;
    struct Run{int start,length;QTextCharFormat format;};int position=0;
    const bool layoutEnabled=document()->isLayoutEnabled();document()->setLayoutEnabled(false);
    QTextCursor transaction(document());transaction.beginEditBlock();
    const auto brightness=[](const QColor &color){return (color.red()*299+color.green()*587+color.blue()*114)/1000;};
    while(position<document()->characterCount()-1){
        QVector<Run> runs;runs.reserve(256);
        for(auto block=document()->findBlock(position);block.isValid()&&runs.size()<256;block=block.next()){
            for(auto it=block.begin();!it.atEnd()&&runs.size()<256;++it){const auto fragment=it.fragment();if(!fragment.isValid()||fragment.position()+fragment.length()<=position)continue;
                runs.append({fragment.position(),fragment.length(),fragment.charFormat()});}
        }
        if(runs.isEmpty())break;
        for(auto &run:runs){auto &format=run.format;
            if(!format.hasProperty(QTextFormat::ForegroundBrush)&&!format.hasProperty(savedForeground)&&
               format.fontPointSize()<=0&&!format.hasProperty(savedPointSize))continue;
            if(format.hasProperty(QTextFormat::ForegroundBrush)){
                if(!format.hasProperty(savedForeground))format.setProperty(savedForeground,format.foreground());
                const auto original=format.property(savedForeground).value<QBrush>();const auto foreground=original.color();
                const auto background=format.hasProperty(QTextFormat::BackgroundBrush)?format.background().color():Theme::surface;
                if(foreground.isValid()&&background.isValid()&&qAbs(brightness(foreground)-brightness(background))<90){
                    auto replacement=foreground;const bool lighten=brightness(background)<128;
                    for(int i=0;i<8&&qAbs(brightness(replacement)-brightness(background))<90;++i)replacement=lighten?replacement.lighter(135):replacement.darker(135);
                    if(qAbs(brightness(replacement)-brightness(background))<90)replacement=lighten?QColor(Qt::white):QColor(Qt::black);
                    format.setForeground(replacement);
                }else format.setForeground(original);
            }
            if(format.fontPointSize()>0||format.hasProperty(savedPointSize)){
                if(!format.hasProperty(savedPointSize))format.setProperty(savedPointSize,format.fontPointSize());
                format.setFontPointSize(qMax(1.,format.property(savedPointSize).toDouble()+m_zoomSteps));
            }
            QTextCursor cursor(document());cursor.setPosition(run.start);cursor.setPosition(run.start+run.length,QTextCursor::KeepAnchor);cursor.setCharFormat(format);
        }
        position=runs.last().start+runs.last().length;
    }
    transaction.endEditBlock();document()->setLayoutEnabled(layoutEnabled);
}
bool MarkdownView::loadMarkdownFile(const QString &path) {
    QFile file(path);
    if(path.isEmpty()||!file.open(QIODevice::ReadOnly)||file.size()>4*1024*1024) {
        setMarkdownText({});return false;
    }
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text=decoder.decode(file.readAll());
    if(decoder.hasError()){setMarkdownText({});return false;}
    setMarkdownText(text);return true;
}
bool MarkdownView::event(QEvent *event){
    if(event->type()==QEvent::ShortcutOverride){auto *key=static_cast<QKeyEvent *>(event);
        if(key->matches(QKeySequence::Copy)||key->matches(QKeySequence::SelectAll)){event->accept();return true;}}
    return QTextBrowser::event(event);
}
void MarkdownView::changeEvent(QEvent *event) {
    QTextBrowser::changeEvent(event);
    if(event->type()==QEvent::FontChange||event->type()==QEvent::PaletteChange)refreshDocumentStyle();
}
void MarkdownView::contextMenuEvent(QContextMenuEvent *event) {
    AppMenu menu(this);
    auto *copyAction=menu.addAction(UiText::text("Copy"),this,&QTextBrowser::copy);
    copyAction->setObjectName("textCopy");copyAction->setShortcut(QKeySequence::Copy);
    copyAction->setEnabled(textCursor().hasSelection());
    const auto link=anchorAt(event->pos());const QUrl url(link);
    if(url.scheme()=="https"||url.scheme()=="http"){
        auto *copyLink=menu.addAction(UiText::text("Copy link"),this,[link]{QApplication::clipboard()->setText(link);});
        copyLink->setObjectName("textCopyLink");
    }
    auto *allAction=menu.addAction(UiText::text("Select All"),this,&QTextBrowser::selectAll);
    allAction->setObjectName("textSelectAll");allAction->setShortcut(QKeySequence::SelectAll);
    allAction->setEnabled(!document()->isEmpty());
    menu.exec(event->globalPos());event->accept();
}
void MarkdownView::paintEvent(QPaintEvent *event) {
    if(m_surfaceMode==SurfaceMode::Card){QPainter painter(viewport());const QRectF bounds(viewport()->rect());
        Surface::paintBody(painter,bounds,viewport());}
    QTextBrowser::paintEvent(event);
}
