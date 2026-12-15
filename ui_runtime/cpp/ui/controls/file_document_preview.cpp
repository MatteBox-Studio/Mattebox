#include "file_document_preview.h"
#include <utility>
#include "file_browser.h"
#include "action_button.h"
#include "markdown_view.h"
#include "image_view.h"
#include "surface.h"
#include "app_toast.h"
#include "notice_tip.h"
#include "../models/local_files.h"
#include "../theme/theme.h"
#include "../../runtime/document_preview.h"
#include "../../runtime/file_image_preview.h"
#include "../../runtime/file_types.h"
#include "../../runtime/file_locations.h"
#include "../../runtime/runtime_paths.h"
#include "../../runtime/browser_hints.h"
#include <QAction>
#include <QEvent>
#include <QMouseEvent>
#include <QVariantAnimation>
#include <QTextDocument>
#include <QVBoxLayout>
#include <QAbstractItemView>
#include <QScrollBar>
#include <QShortcut>
#include <QAbstractTextDocumentLayout>
#include <QtMath>

namespace {
QString text(const char16_t *value){return QString::fromUtf16(value);}
ActionButton *command(QWidget *parent,const QString &glyph,const QString &tip,const char *name){
    auto *action=new QAction(parent);action->setToolTip(tip);
    auto *button=new ActionButton(action,glyph,28,parent,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
    // This is a private command, not a borrowed application action. Its lifetime
    // follows the button when floating controls move between content widgets.
    action->setParent(button);
    button->setIconOnly(true);button->setObjectName(QLatin1String(name));return button;
}
}
FileDocumentPreview::FileDocumentPreview(FileBrowser *browser,QWidget *footer,ArchiveRequest archiveRequest)
    :QObject(browser),m_browser(browser),m_archiveRequest(std::move(archiveRequest)),m_footer(footer){
    setObjectName("fileDocumentPreview");
    m_footerSlot=new QWidget(footer);m_footerSlot->setObjectName("documentPreviewFooterSlot");m_footerSlot->setProperty("wrapCentered",true);m_footerSlot->installEventFilter(this);
    auto *commandHost=overlayHost();
    m_toggle=command(commandHost,"chevron-up",text(u"\u5c55\u5f00\u6587\u6863\u9884\u89c8"),"documentPreviewToggle");
    m_relocate=command(commandHost,"chevron-right",text(u"\u5207\u6362\u9884\u89c8\u4f4d\u7f6e"),"documentPreviewPlacement");m_relocate->hide();
    auto *hints=BrowserHints::instance();
    if(!hints->completed(BrowserHints::Kind::Preview)){
        auto *hint=new NoticeTip(m_toggle);hint->setObjectName("documentPreviewHint");
        hint->setPlacement(AppToolTip::Placement::Left);hint->setDismissible(false);hint->setInformational(true);
        const auto refresh=[this,hints,hint]{hint->setRequested(hints->shouldShow(BrowserHints::Kind::Preview)&&!m_expanded,"document-preview",text(u"\u53ef\u5c55\u5f00\u9884\u89c8"));};
        connect(hints,&BrowserHints::changed,hint,refresh);connect(this,&FileDocumentPreview::stateChanged,hint,refresh);refresh();
    }
    connect(m_toggle,&QAbstractButton::clicked,this,[this,hints]{
        const bool opening=!m_expanded;setExpanded(opening);
        if(opening&&m_expanded&&!hints->complete(BrowserHints::Kind::Preview))qWarning("Cannot persist preview hint completion");
    });
    connect(m_relocate,&QAbstractButton::clicked,this,[this]{setRightDocked(!m_right);});
    connect(browser,&FileBrowser::selectionCountChanged,this,[this]{updateSelection();});
    connect(browser,&FileBrowser::directoryChanged,this,[this]{updateSelection();});
    connect(browser,&FileBrowser::viewChanged,this,[this]{updateGeometry();if(m_surface)m_surface->raise();refreshImageNavigation();placeCommands();});
    browser->installEventFilter(this);footer->installEventFilter(this);
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{updateGeometry();});
    placeCommands();
}
FileDocumentPreview::~FileDocumentPreview(){
    retireContent();
    // These commands may be reparented from FileBrowser to its outer Surface.
    // Retire them with their controller instead of leaving sibling widgets whose
    // callbacks and interaction state outlive the browser that owns the feature.
    delete m_toggle.data();m_toggle.clear();
    delete m_relocate.data();m_relocate.clear();
}
bool FileDocumentPreview::independentWindow()const{return m_browser->window()->property("independentWindowHost").isValid();}
QRect FileDocumentPreview::visibleBoundsFor(const QWidget *target)const{
    if(!target||!m_expanded||!m_surface||!m_surface->isVisible())return {};
    return QRect(target->mapFromGlobal(m_surface->mapToGlobal(QPoint())),m_surface->size());
}
void FileDocumentPreview::restorePlacement(){
    if(m_placementRestored)return;m_placementRestored=true;
    if(!independentWindow()){bool okay=false;const auto saved=RuntimePaths::userData("fileBrowser/documentPreviewPlacement",&okay).toMap();if(okay&&saved.contains("right"))m_right=saved.value("right").toBool();}
    placeCommands();
}
QRect FileDocumentPreview::contentBounds()const{
    int top=0;if(auto *view=m_browser->activeView())top=view->geometry().top();
    else if(auto *fields=m_browser->findChild<QWidget *>("browserSearch"))top=fields->mapTo(m_browser,QPoint(0,fields->height())).y();
    return QRect(0,top,m_browser->width(),qMax(0,m_footer->y()-top));
}
QWidget *FileDocumentPreview::overlayHost()const{
    for(auto *host=m_browser->parentWidget();host;host=host->parentWidget())if(dynamic_cast<Surface *>(host))return host;
    return m_browser;
}
QRect FileDocumentPreview::expandedGeometry()const{
    const auto browserBounds=contentBounds();auto *host=overlayHost();const QPoint origin=m_browser->mapTo(host,QPoint(0,browserBounds.top()));
    const QRect bounds(0,origin.y(),host->width(),browserBounds.height());
    const int extent=m_right?qMin(Theme::dp(m_rightExtent),bounds.width()):qMin(Theme::dp(m_bottomExtent),bounds.height());
    return m_right?QRect(bounds.right()+1-extent,bounds.top(),extent,bounds.height()):QRect(bounds.left(),bounds.bottom()+1-extent,bounds.width(),extent);
}
void FileDocumentPreview::placeCommands(){
    if(!m_toggle||!m_relocate)return;
    const auto bounds=contentBounds();auto *host=overlayHost();const auto size=m_toggle->sizeHint();
    if(m_toggle->parentWidget()!=host){
        m_toggle->setParent(host);m_relocate->setParent(host);
        m_toggle->show();m_relocate->setVisible(m_expanded);
    }
    m_footerSlot->setFixedSize(size.width()*3,size.height());m_footerSlot->setVisible(!m_right);
    const bool avoidImageNext=m_right&&m_next&&m_next->isVisible();
    const QPoint contentOrigin=m_browser->mapTo(host,QPoint(0,bounds.top()));
    const QPoint anchor=m_right?QPoint(host->width()-size.width(),contentOrigin.y()+bounds.height()/2-size.height()/2+(avoidImageNext?size.height()+Theme::dp(8):0)):
        m_footerSlot->mapTo(host,QPoint(size.width(),0));
    m_toggle->setGeometry(QRect(anchor,size));m_toggle->setGlyph(m_right?(m_expanded?"chevron-right":"chevron-left"):(m_expanded?"chevron-down":"chevron-up"));
    m_toggle->raise();
    m_relocate->setGeometry(QRect(anchor+QPoint(m_right?0:size.width(),m_right?size.height():0),size));
    m_relocate->setGlyph(m_right?"chevron-down":"chevron-right");m_relocate->setVisible(m_expanded);m_relocate->raise();
    if(m_surface){
        const int grip=Theme::dp(6);m_boundary->setGeometry(m_right?QRect(0,0,grip,m_surface->height()):QRect(0,0,m_surface->width(),grip));
        m_boundary->setCursor(m_right?Qt::SplitHCursor:Qt::SplitVCursor);m_boundary->raise();
        const QRect viewport(contentViewport()->mapTo(m_surface,QPoint()),contentViewport()->size());
        const auto lockSize=m_lock->sizeHint();m_lock->setGeometry(QRect(viewport.right()+1-lockSize.width()-Theme::dp(8),viewport.top()+Theme::dp(8),lockSize.width(),lockSize.height()));m_lock->raise();
        const auto closeSize=m_close->sizeHint();m_close->setGeometry(QRect(m_lock->pos()-QPoint(closeSize.width()+Theme::dp(4),0),closeSize));m_close->show();m_close->raise();
        if(m_image&&m_previous&&m_next){
            const auto size=m_previous->sizeHint();const int y=(m_image->height()-size.height())/2;
            m_previous->setGeometry(QRect(QPoint(Theme::dp(8),y),size));m_next->setGeometry(QRect(QPoint(m_image->width()-Theme::dp(8)-size.width(),y),size));m_previous->raise();m_next->raise();
        }
    }
}
void FileDocumentPreview::createContent(){
    if(m_surface||m_retiringSurface)return;
    auto *surface=new Surface(Surface::Kind::Settings,overlayHost());surface->setObjectName("documentPreviewSurface");m_surface=surface;
    surface->setNightSurfaceLift(Theme::nightPreviewSurfaceLift);
    Surface::setNightElevationStrength(surface,2.2);
    surface->setContentInset(0);
    auto *layout=surface->ensureContentLayout();layout->setSizeConstraint(QLayout::SetNoConstraint);layout->setEnabled(false);
    ensureText();
    m_text->setPlaceholderText(text(u"\u9009\u4e2d\u6587\u6863\u540e\u663e\u793a\u5185\u5bb9"));
    m_lock=command(surface,m_locked?"lock":"unlock",text(u"\u9501\u5b9a\u9884\u89c8\u6587\u6863"),"documentPreviewLock");
    connect(m_lock,&QAbstractButton::clicked,this,[this]{setLocked(!m_locked);});
    m_close=command(surface,"close-action",text(u"\u6536\u8d77\u6587\u6863\u9884\u89c8"),"documentPreviewClose");
    m_close->setGlyphScale(75);
    connect(m_close,&QAbstractButton::clicked,this,[this]{setExpanded(false);});
    m_boundary=new QWidget(surface);m_boundary->setObjectName("documentPreviewResizeBoundary");m_boundary->installEventFilter(this);
    PointerInput::bindCancellation(m_boundary,[this]{endResize(false);});
    layoutContent();surface->show();surface->raise();
}
void FileDocumentPreview::retireContent(bool deferSurface){
    delete m_navigationQuery.data();m_navigationQuery.clear();
    DocumentPreview::cancel(this);if(m_imageSession){delete m_imageSession;m_imageSession=nullptr;}endResize(false,false);
    if(m_motion){m_motion->stop();delete m_motion;}
    auto surface=m_surface;m_surface.clear();m_text.clear();m_image.clear();m_content.clear();m_boundary.clear();m_lock.clear();m_close.clear();m_previous.clear();m_next.clear();m_imageDetailSide=0;
    if(surface&&deferSurface){m_retiringSurface=surface;surface->hide();connect(surface,&QObject::destroyed,this,[this]{m_retiringSurface.clear();if(m_browser->isVisible()&&m_expanded){createContent();loadSelection();updateGeometry();}});surface->deleteLater();}
    else delete surface.data();
}
QWidget *FileDocumentPreview::contentViewport()const{return m_text?m_text->viewport():m_content.data();}
void FileDocumentPreview::installContent(QWidget *content){
    if(m_content){m_surface->layout()->removeWidget(m_content);delete m_content.data();}
    m_content=content;m_text=dynamic_cast<MarkdownView *>(content);m_image=dynamic_cast<ImageView *>(content);
    m_surface->layout()->addWidget(content);content->show();
    if(m_image){
        m_previous=command(m_image,"chevron-left",text(u"\u4e0a\u4e00\u5f20"),"documentPreviewPrevious");m_next=command(m_image,"chevron-right",text(u"\u4e0b\u4e00\u5f20"),"documentPreviewNext");
        connect(m_previous,&QAbstractButton::clicked,this,[this]{navigateImage(-1);});connect(m_next,&QAbstractButton::clicked,this,[this]{navigateImage(1);});
        for(const auto pair:{qMakePair(Qt::Key_Left,-1),qMakePair(Qt::Key_Right,1)}){
            auto *shortcut=new QShortcut(QKeySequence(pair.first),m_image);shortcut->setContext(Qt::WidgetWithChildrenShortcut);
            connect(shortcut,&QShortcut::activated,this,[this,direction=pair.second]{navigateImage(direction);});
        }
    }
}
void FileDocumentPreview::ensureText(){
    if(m_text)return;
    auto *view=new MarkdownView(m_surface,MarkdownView::SurfaceMode::Embedded);view->setObjectName("documentPreviewText");view->setMinimumSize(0,0);view->setWheelZoomEnabled(true);installContent(view);
}
void FileDocumentPreview::refreshImageNavigation(){
    if(!m_image||!m_previous||!m_next)return;
    delete m_navigationQuery.data();auto *query=new QObject(this);m_navigationQuery=query;const auto current=m_path;
    m_browser->requestAdjacentImage(current,1,query,[this,current,query](bool okay,QString path){
        if(m_navigationQuery!=query||m_path!=current)return;m_navigationQuery.clear();query->deleteLater();
        if(!okay||!m_image||!m_previous||!m_next)return;
        const bool available=!path.isEmpty();m_previous->setVisible(available);m_next->setVisible(available);placeCommands();
    });
}
void FileDocumentPreview::navigateImage(int direction){
    delete m_navigationQuery.data();auto *query=new QObject(this);m_navigationQuery=query;const auto current=m_path;
    m_browser->requestAdjacentImage(current,direction,query,[this,current,query](bool okay,QString path){
        if(m_navigationQuery!=query||m_path!=current)return;m_navigationQuery.clear();query->deleteLater();
        if(!okay)return;if(path.isEmpty()){refreshImageNavigation();return;}
        m_path=path;m_browser->selectIds({path},true);loadSelection();emit stateChanged();
    });
}
void FileDocumentPreview::setExpanded(bool expanded){
    if(m_expanded==expanded)return;endResize(false,false);m_expanded=expanded;
    if(expanded&&m_browser->isVisible()){createContent();if(m_surface){const auto end=expandedGeometry();auto start=end;if(m_right){start.setLeft(end.right()+1);}else start.setTop(end.bottom()+1);m_surface->setGeometry(start);loadSelection();}}
    else DocumentPreview::cancel(this);
    updateGeometry(true);
    emit stateChanged();
}
void FileDocumentPreview::togglePath(const QString &path){
    if(path.isEmpty())return;
    if(m_expanded&&LocalFiles::pathIdentity(m_path)==LocalFiles::pathIdentity(path)){setExpanded(false);return;}
    if(m_locked)m_path=path;
    m_browser->selectIds({path},true);
    if(!m_expanded)setExpanded(true);
    else if(m_locked){loadSelection();emit stateChanged();}
    else updateSelection();
}
void FileDocumentPreview::setRightDocked(bool right){if(m_right==right)return;endResize(false,false);m_right=right;updateGeometry(m_expanded);if(m_placementRestored&&!independentWindow()&&!RuntimePaths::setUserData("fileBrowser/documentPreviewPlacement",QVariantMap{{"right",right}}))qWarning("Document preview placement could not be saved");}
void FileDocumentPreview::setLocked(bool locked){if(m_locked==locked)return;m_locked=locked;if(m_lock)m_lock->setGlyph(locked?"lock":"unlock");if(!locked)updateSelection();}
void FileDocumentPreview::updateSelection(){if(!m_expanded||m_locked||!m_browser->isVisible())return;const auto ids=m_browser->selectedIds();const QString path=ids.size()==1?ids.first():QString();if(path==m_path)return;m_path=path;loadSelection();emit stateChanged();}
void FileDocumentPreview::loadSelection(){
    if(!m_surface||!m_expanded||!m_browser->isVisible())return;
    if(!m_locked){const auto ids=m_browser->selectedIds();m_path=ids.size()==1?ids.first():QString();}
    DocumentPreview::cancel(this);if(m_imageSession)m_imageSession->cancel();
    if(!m_content)ensureText();
    if(m_path.isEmpty())return;
    if(m_text&&m_text->document()->isEmpty())m_text->setPlaceholderText(text(u"\u6b63\u5728\u8bfb\u53d6\u6587\u6863\u2026"));
    const auto target=expandedGeometry();const auto metrics=m_content->fontMetrics();
    const int columns=qBound(1,target.width()/qMax(1,metrics.averageCharWidth()),256),rows=qBound(1,target.height()/qMax(1,metrics.lineSpacing()),64);
    const auto receive=[this,path=m_path](DocumentPreview::Result result){
        if(!m_surface||!m_expanded||m_path!=path)return;
        if(!result.error.isEmpty()){
            const auto message=result.sourceUnavailable?m_browser->fileReadFailureMessage(m_path):result.error;
            const bool presented=(m_image&&!m_image->image().isNull())||
                (m_text&&!m_text->document()->isEmpty());
            if(presented)AppToast::show(m_browser,message,AppToast::Level::Error);
            else {ensureText();m_text->setPlaceholderText({});m_text->setPreviewPlainText(message);}
            return;
        }
        if(!result.image.isNull()){
            if(!m_image){auto *view=new ImageView(m_surface);view->setObjectName("documentPreviewImage");installContent(view);}
            layoutContent();
            m_imageDetailSide=qMax(result.image.width(),result.image.height());m_image->setDetailRequest([this](int side){requestImageDetail(side);});
            m_image->setRegionRequest([this](QRect region,int side,QPoint focus){requestImageRegion(region,side,focus);});
            m_image->setImage(std::move(result.image),m_path,result.sourceSize,result.sourceBytes);refreshImageNavigation();layoutContent();resumeContentLayout();placeCommands();return;
        }
        const bool replaced=!m_text;ensureText();
        const bool sameDocument=!replaced&&!m_textPath.isEmpty()&&LocalFiles::pathIdentity(m_textPath)==LocalFiles::pathIdentity(path);
        const int scroll=m_text->verticalScrollBar()->value(),position=m_text->textCursor().position(),anchor=m_text->textCursor().anchor();
        m_text->setPlaceholderText({});
        if(result.markdown)m_text->setMarkdownText(result.text);
        else if(result.html)m_text->setPreviewHtml(result.text);
        else m_text->setPreviewPlainText(result.text);
        if(sameDocument&&(scroll||position||anchor)){
            QTextCursor cursor(m_text->document());const int last=qMax(0,m_text->document()->characterCount()-1);
            cursor.setPosition(qMin(anchor,last));cursor.setPosition(qMin(position,last),QTextCursor::KeepAnchor);m_text->setTextCursor(cursor);
            m_text->document()->documentLayout()->documentSize();m_text->verticalScrollBar()->setValue(scroll);
        }
        else if(!sameDocument){QTextCursor cursor(m_text->document());cursor.movePosition(QTextCursor::Start);m_text->setTextCursor(cursor);m_text->verticalScrollBar()->setValue(0);}
        m_textPath=path;
        if(result.truncated)AppToast::show(m_browser,text(u"\u6b64\u6587\u6863\u8d85\u8fc7\u4e00\u4e07\u5b57\u672a\u663e\u793a\u5168"),AppToast::Level::Warning);
        if(replaced){layoutContent();resumeContentLayout();placeCommands();}
    };
    if(m_archiveRequest){
        FileArchive::Request archive;if(m_archiveRequest(m_path,&archive))DocumentPreview::requestArchiveMember(this,std::move(archive),m_path,receive,qBound(256,columns*rows,4096));
        else {m_text->setPlaceholderText(text(u"\u9009\u4e2d\u538b\u7f29\u5305\u5185\u7684\u6587\u4ef6\u540e\u663e\u793a\u5185\u5bb9"));m_text->setPreviewPlainText({});}
        return;
    }
    DocumentPreview::request(this,m_path,receive,qBound(256,columns*rows,4096),qBound(256,qCeil(qMin(target.width(),target.height())*m_browser->devicePixelRatioF()),16384));
}
void FileDocumentPreview::requestImageRegion(const QRect &region,int side,const QPoint &focus){
    Q_UNUSED(focus);
    if(region.isEmpty()){if(m_imageSession)m_imageSession->cancel();return;}
    if(!m_surface||!m_expanded||!m_image||m_path.isEmpty()||region.isEmpty())return;
    const auto path=m_path;const QPointer<ImageView> view=m_image;
    // Native HDR sources can require a sequential scan even for a crop. Keep
    // the in-flight crop useful and coalesce movement to one latest demand;
    // restarting a small focus crop followed by the full crop doubles I/O and
    // can starve forever while the pointer keeps moving.
    if(!m_imageSession)m_imageSession=new FileImagePreviewSession(this);
    m_imageSession->request(path,side,region,[this,path,view](QImage image,QSize,QRect completedRegion){
        // A newer viewport may be queued while this overlapping crop is in
        // flight. Present completed pixels immediately; path/view identity and
        // session cancellation still reject replaced or retired content.
        if(!m_surface||!m_expanded||!view||m_image!=view||m_path!=path)return;
        if(image.isNull())view->rejectRegionImage(completedRegion);
        else view->setRegionImage(std::move(image),completedRegion);
    });
}
void FileDocumentPreview::requestImageDetail(int side){
    if(!m_surface||!m_expanded||!m_image||m_path.isEmpty()||side<=m_imageDetailSide)return;m_imageDetailSide=side;
    const auto path=m_path;
    DocumentPreview::request(this,path,[this,path](DocumentPreview::Result result){
        if(!m_surface||!m_expanded||!m_image||m_path!=path)return;
        if(!result.error.isEmpty()){m_imageDetailSide=qMax(m_image->image().width(),m_image->image().height());if(result.sourceUnavailable)AppToast::show(m_browser,m_browser->fileReadFailureMessage(path),AppToast::Level::Error);return;}
        if(!result.image.isNull()){m_imageDetailSide=qMax(m_imageDetailSide,qMax(result.image.width(),result.image.height()));m_image->setImage(std::move(result.image),path,result.sourceSize,result.sourceBytes,true);}
    },256,side);
}
void FileDocumentPreview::layoutContent(){
    if(!m_surface)return;
    m_surface->layout()->setEnabled(false);
    // The surface reveals a stable native layout. Narrow animated widths must
    // never cause repeated document reflow; actual geometry changes still do.
    auto size=expandedGeometry().size();const auto minimum=m_content->minimumSizeHint().expandedTo(QSize(1,1));
    if(size.width()<minimum.width())size.setWidth(qMax(minimum.width(),m_content->width()));
    if(size.height()<minimum.height())size.setHeight(qMax(minimum.height(),m_content->height()));
    m_surface->layout()->setGeometry(QRect(QPoint(),size));
}
void FileDocumentPreview::resumeContentLayout(){
    if(m_surface->layout()->geometry().size()!=m_surface->size())return;
    m_surface->layout()->setEnabled(true);m_surface->layout()->activate();
}
void FileDocumentPreview::endResize(bool commit,bool settle){
    if(!m_resize.target())return;
    const bool fold=commit&&m_resize.active()&&m_surface&&(m_right?m_surface->width():m_surface->height())==0;
    if(!commit||fold){if(m_right)m_rightExtent=m_resizeStart;else m_bottomExtent=m_resizeStart;}
    m_resize.clear();
    if(!settle)return;
    if(fold)setExpanded(false);else if(!commit&&m_surface&&m_browser->isVisible())updateGeometry();
}
void FileDocumentPreview::updateGeometry(bool animate){
    if(m_motion){m_motion->stop();delete m_motion;}
    if(!m_surface){placeCommands();return;}
    if(!animate&&!m_expanded){retireContent();placeCommands();return;}
    layoutContent();
    auto target=expandedGeometry();if(!m_expanded){if(m_right)target.setLeft(target.right()+1);else target.setTop(target.bottom()+1);}
    if(!animate){Surface::setElevationOpacity(m_surface,1);m_surface->setGeometry(target);resumeContentLayout();placeCommands();return;}
    auto *motion=new QVariantAnimation(this);m_motion=motion;motion->setDuration(160);motion->setEasingCurve(QEasingCurve::OutCubic);
    motion->setStartValue(m_surface->geometry());motion->setEndValue(target);
    connect(motion,&QVariantAnimation::valueChanged,this,[this](const QVariant &value){
        if(m_surface){
            const auto geometry=value.toRect();const auto expanded=expandedGeometry();const int extent=m_right?geometry.width():geometry.height(),total=m_right?expanded.width():expanded.height();
            Surface::setElevationOpacity(m_surface,total>0?qreal(extent)/total:0);m_surface->setGeometry(geometry);
        }
        placeCommands();
    });
    connect(motion,&QVariantAnimation::finished,this,[this,motion]{m_motion.clear();motion->deleteLater();if(!m_expanded)retireContent();else resumeContentLayout();placeCommands();emit stateChanged();});motion->start();
}
bool FileDocumentPreview::eventFilter(QObject *owner,QEvent *event){
    if(owner==m_boundary){
        if(event->type()==QEvent::MouseButtonPress){auto *mouse=static_cast<QMouseEvent *>(event);if(mouse->button()==Qt::LeftButton){m_resize.press(m_boundary,mouse->globalPosition().toPoint());m_resizeStart=(m_right?m_surface->width():m_surface->height())/Theme::scaleFactor();return true;}}
        if(event->type()==QEvent::MouseMove&&m_resize.target()){
            auto *mouse=static_cast<QMouseEvent *>(event);const auto point=mouse->globalPosition().toPoint();
            if(!m_resize.active()&&m_resize.thresholdReached(point))m_resize.begin();
            if(!mouse->buttons().testFlag(Qt::LeftButton)){endResize(true);return false;}
            if(m_resize.active()){const auto delta=point-m_resize.origin();const auto bounds=contentBounds();const auto maximum=qMax(qreal(0),(m_right?bounds.width():bounds.height())/Theme::scaleFactor());
                const auto extent=qBound(qreal(0),m_resizeStart-(m_right?delta.x():delta.y())/Theme::scaleFactor(),maximum);if(m_right)m_rightExtent=extent;else m_bottomExtent=extent;updateGeometry();}return true;
        }
        if(event->type()==QEvent::MouseButtonRelease&&static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton){endResize(true);return true;}
    }
    if(owner==m_browser&&event->type()==QEvent::Hide){if(m_surface&&!m_browser->isAncestorOf(m_surface))retireContent(true);else retireContent();}
    if(owner==m_browser&&event->type()==QEvent::Show){restorePlacement();if(m_expanded){createContent();loadSelection();}}
    if(owner==m_footerSlot&&(event->type()==QEvent::Resize||event->type()==QEvent::Move)){placeCommands();return false;}
    if((owner==m_browser||owner==m_footer)&&(event->type()==QEvent::Resize||event->type()==QEvent::Move||event->type()==QEvent::Show))updateGeometry();
    return QObject::eventFilter(owner,event);
}
