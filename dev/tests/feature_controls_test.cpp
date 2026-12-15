#include <QtTest>
#include <algorithm>
#include <QComboBox>
#include <QStandardItemModel>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QPainter>
#include "ui/controls/status_badge.h"
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QGraphicsOpacityEffect>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsProxyWidget>
#include <QTextEdit>
#include <QPushButton>
#include "ui/controls/entry_slide.h"
#include <QCursor>
#include <QTextDocument>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QScreen>
#include <QWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <QTimer>
#include <QLabel>
#include <QLibrary>
#include <QCheckBox>
#include <QSlider>
#include <QScrollArea>
#include <QScrollBar>
#include <QElapsedTimer>
#include <QSemaphore>
#include <QVBoxLayout>
#include <QtCore/qscopeguard.h>
#include "windowing/frameless_window.h"
#include "windowing/title_bar.h"
#include "ui/controls/popup_surface.h"
#include "ui/controls/scale_slider.h"
#include <QStyleOptionSlider>
#include "ui/controls/color_palette_popup.h"
#include <QAbstractTextDocumentLayout>
#include "runtime/runtime_paths.h"
#include "runtime/file_path_request.h"
#include <QThreadPool>
#include "runtime/performance_policy.h"
#include "runtime/resource_monitor.h"
#include "runtime/native_lifecycle_backend.h"
#ifdef Q_OS_LINUX
#include "runtime/linux_allocator_compact.h"
#endif
#include "runtime/imported/hot_memory_trim_policy.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/task_progress.h"
#include "ui/controls/app_toast.h"
#include "ui/controls/text_input.h"
#include "ui/controls/side_navigation.h"
#include "ui/controls/navigation_splitter.h"
#include <QVariantAnimation>
#include "ui/theme/icons.h"
#include "ui/controls/wrapped_text_input.h"
#include <QInputMethodEvent>
#include "ui/controls/number_input.h"
#include "ui/controls/developer_settings.h"
#include "runtime/update/update_controller.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/file_table.h"
#include "ui/controls/file_viewport_fade.h"
#include "ui/controls/file_drop.h"
#include "ui/controls/option_select.h"
#include "ui/delegates/file_delegate.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/selectable_label.h"
#include "ui/windows/template_window.h"
#include "ui/windows/child_window_host.h"
#include "ui/controls/action_button.h"
#include "ui/controls/wrap_layout.h"
#include "ui/controls/smooth_scroll.h"
#include "ui/controls/image_view.h"
#include "ui/controls/release_notes_view.h"
#include "ui/pages/about_page.h"
#include "ui/pages/console_page.h"
#include "helpers/console_disclosure_probe.h"
#include "ui/pages/layout_settings_page.h"
#include "ui/pages/files_page.h"
#include "ui/models/file_model.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"

namespace {
#ifdef Q_OS_LINUX
QSemaphore allocatorEntered,allocatorGate,allocatorExited;
void blockedAllocatorForTest(){allocatorEntered.release();allocatorGate.acquire();allocatorExited.release();}
#endif
QStringList *frameMessages=nullptr;
QtMessageHandler frameForward=nullptr;
void captureFrameMessages(QtMsgType type,const QMessageLogContext &context,const QString &message){
    if(frameMessages&&(message.startsWith("widgets-frame ")||message.startsWith("widgets-content ")))frameMessages->append(message);
    if(frameForward)frameForward(type,context,message);
}
}

class EnabledVisualProbe final:public QWidget {
public:
    using QWidget::QWidget;
protected:
    void paintEvent(QPaintEvent *)override{QPainter painter(this);painter.fillRect(rect(),isEnabled()?Qt::green:Qt::red);}
};

class CopyOnlyDropModel final:public QStandardItemModel {
public:
    Qt::DropAction received=Qt::IgnoreAction;
    Qt::DropActions supportedDropActions()const override{return Qt::CopyAction;}
    QStringList mimeTypes()const override{return {QStringLiteral("text/uri-list")};}
    bool canDropMimeData(const QMimeData *,Qt::DropAction action,int,int,const QModelIndex &)const override{return action==Qt::CopyAction;}
    bool dropMimeData(const QMimeData *,Qt::DropAction action,int,int,const QModelIndex &)override{received=action;return action==Qt::CopyAction;}
};

class FirstFrameProbe final : public QObject {
public:
    QWidget *root=nullptr,*content=nullptr;
    QString key;
    int updates=0,rootPaintUpdate=-1,contentPaintUpdate=-1;
    QSize firstSize;
    bool resizedAfterPaint=false,contentReadyAtShow=false;
    bool eventFilter(QObject *object,QEvent *event) override{
        if(!root&&!key.isEmpty())if(auto *widget=qobject_cast<QWidget *>(object))
            if(widget->property("childWindowKey").toString()==key)root=widget;
        if(object==root){
            if(event->type()==QEvent::UpdateRequest)++updates;
            if(event->type()==QEvent::Show)contentReadyAtShow=content&&content->testAttribute(Qt::WA_WState_Polished)&&!content->geometry().isEmpty();
            if(event->type()==QEvent::Paint&&rootPaintUpdate<0){rootPaintUpdate=updates;firstSize=root->size();}
            if(event->type()==QEvent::Resize&&rootPaintUpdate>=0)resizedAfterPaint=true;
        }
        if(object==content&&event->type()==QEvent::Paint&&contentPaintUpdate<0)contentPaintUpdate=updates;
        return false;
    }
};

class FeatureControlsTest final : public QObject {
    Q_OBJECT
    QTemporaryDir m_root;
private slots:
    void sharedPageFadesFollowOverflowAndRetire(){
        QScrollArea area;area.setFrameShape(QFrame::NoFrame);area.setWidgetResizable(true);
        auto *content=new QWidget;content->setMinimumHeight(700);area.setWidget(content);FileViewportFade::installPageEdges(&area);
        area.resize(360,240);area.show();QVERIFY(QTest::qWaitForWindowExposed(&area));
        const auto band=[&](const char *name){return area.findChild<QWidget *>(name,Qt::FindDirectChildrenOnly);};
        QTRY_VERIFY(band("pageFadeBottom"));QVERIFY(!band("pageFadeTop"));
        QCOMPARE(band("pageFadeBottom")->height(),qMin(Theme::headerHeight(),area.viewport()->height()/2));
        QVERIFY(band("pageFadeBottom")->testAttribute(Qt::WA_TransparentForMouseEvents));
        area.verticalScrollBar()->setValue(area.verticalScrollBar()->maximum()/2);QTRY_VERIFY(band("pageFadeTop"));QVERIFY(band("pageFadeBottom"));
        area.verticalScrollBar()->setValue(area.verticalScrollBar()->maximum());QTRY_VERIFY(!band("pageFadeBottom"));QVERIFY(band("pageFadeTop"));
        content->setMinimumHeight(0);area.resize(360,800);QTRY_VERIFY(!band("pageFadeTop")&&!band("pageFadeBottom"));
    }
    void avatarCropProducesBoundedSquareAndClampsCoverage(){
        ImageView view;view.resize(300,300);view.setAvatarCropEnabled(true);
        QImage source(1024,512,QImage::Format_ARGB32_Premultiplied);source.fill(Qt::green);view.setImage(source);
        const auto result=view.croppedImage();QCOMPARE(result.size(),QSize(256,256));
        QCOMPARE(result.pixelColor(0,0),QColor(Qt::green));QCOMPARE(result.pixelColor(255,255),QColor(Qt::green));
        QVERIFY(view.croppedImage(257).isNull());
    }
    void collapseAtBottomPreservesViewportAndReleasesTail(){
        QScrollArea scroll;scroll.setWidgetResizable(true);QWidget *page=new QWidget;
        auto *layout=new QVBoxLayout(page);auto *before=new QWidget(page);before->setFixedHeight(600);layout->addWidget(before);
        auto *detail=new QWidget(page);detail->setFixedHeight(400);layout->addWidget(detail);scroll.setWidget(page);
        scroll.resize(500,300);scroll.show();QVERIFY(QTest::qWaitForWindowExposed(&scroll));
        scroll.verticalScrollBar()->setValue(scroll.verticalScrollBar()->maximum());const int position=scroll.verticalScrollBar()->value();QVERIFY(position>0);
        SmoothScroll::preserveViewportDuringLayout(page,[detail]{detail->hide();});QCoreApplication::processEvents();
        QCOMPARE(scroll.verticalScrollBar()->value(),position);
        const int height=page->minimumHeight();scroll.verticalScrollBar()->setValue(position-40);QCoreApplication::processEvents();
        QCOMPARE(scroll.verticalScrollBar()->value(),position-40);QVERIFY(page->minimumHeight()<height);
    }
    void collapseAwayFromBottomRetainsFullExtent(){
        QScrollArea scroll;scroll.setWidgetResizable(true);auto *page=new QWidget;auto *layout=new QVBoxLayout(page);
        auto *first=new QWidget(page);first->setFixedHeight(600);layout->addWidget(first);
        auto *second=new QWidget(page);second->setFixedHeight(400);layout->addWidget(second);scroll.setWidget(page);
        scroll.resize(500,300);scroll.show();QVERIFY(QTest::qWaitForWindowExposed(&scroll));
        scroll.verticalScrollBar()->setValue(80);const int maximum=scroll.verticalScrollBar()->maximum();
        SmoothScroll::preserveViewportDuringLayout(page,[second]{second->hide();});QCoreApplication::processEvents();
        QCOMPARE(scroll.verticalScrollBar()->value(),80);QCOMPARE(scroll.verticalScrollBar()->maximum(),maximum);
        const int height=page->minimumHeight();scroll.verticalScrollBar()->setValue(40);QCoreApplication::processEvents();
        QCOMPARE(scroll.verticalScrollBar()->value(),40);QVERIFY(page->minimumHeight()<=height-40);
    }
    void consoleMultipleDisclosuresRetainBottomViewport(){
        for(int firstExpanded:{0,1}){
            QScrollArea scroll;scroll.setWidgetResizable(true);scroll.setFrameShape(QFrame::NoFrame);
            auto *page=new ConsolePage;scroll.setWidget(page);scroll.resize(1000,420);scroll.show();
            QVERIFY(QTest::qWaitForWindowExposed(&scroll));
            for(int group=firstExpanded;group<3;++group){auto *button=page->findChild<QAbstractButton *>(QString("consoleGroup%1").arg(group));QVERIFY(button);button->click();}
            QTRY_VERIFY(!page->findChild<QVariantAnimation *>("surfaceSectionMotion"));
            QCoreApplication::processEvents();scroll.verticalScrollBar()->setValue(scroll.verticalScrollBar()->maximum());
            const int position=scroll.verticalScrollBar()->value(),maximum=scroll.verticalScrollBar()->maximum();QVERIFY(position>0);
            const auto origin=page->mapTo(scroll.viewport(),QPoint());
            auto *button=page->findChild<QAbstractButton *>(QString("consoleGroup%1").arg(firstExpanded));button->click();
            for(int frame=0;frame<5;++frame){QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);QCoreApplication::processEvents();
                 QCOMPARE(scroll.verticalScrollBar()->value(),position);QCOMPARE(scroll.verticalScrollBar()->maximum(),maximum);QCOMPARE(page->mapTo(scroll.viewport(),QPoint()),origin);}
            QTRY_VERIFY(!page->findChild<QVariantAnimation *>("surfaceSectionMotion"));
            scroll.verticalScrollBar()->setValue(position-30);QCoreApplication::processEvents();
            QCOMPARE(scroll.verticalScrollBar()->value(),position-30);QVERIFY(scroll.verticalScrollBar()->maximum()<=maximum-30);
        }
    }
    void consoleSortedDeletePreservesViewport(){
        QScrollArea scroll;scroll.setWidgetResizable(true);auto *page=new ConsolePage;scroll.setWidget(page);scroll.resize(1000,420);scroll.show();QVERIFY(QTest::qWaitForWindowExposed(&scroll));
        for(int i=0;i<3;++i){auto *button=page->findChild<QAbstractButton *>(QString("consoleGroup%1").arg(i));QVERIFY(button);button->click();}
        QTRY_VERIFY(!page->findChild<QVariantAnimation *>("surfaceSectionMotion"));
        QCoreApplication::processEvents();scroll.verticalScrollBar()->setValue(scroll.verticalScrollBar()->maximum());const int position=scroll.verticalScrollBar()->value();QVERIFY(position>0);
        auto *table=page->findChild<FileTable *>("consoleGroupTable2");QVERIFY(table);table->sortByColumn(0,Qt::DescendingOrder);
        QAbstractButton *remove=nullptr;QTRY_VERIFY([&]{for(auto *button:table->findChildren<QAbstractButton *>())if(auto *command=dynamic_cast<ActionButton *>(button);command&&command->glyph()=="trash"&&button->isVisible()){remove=button;return true;}return false;}());
        const int count=table->model()->rowCount();remove->click();remove->click();QTRY_COMPARE(table->model()->rowCount(),count-1);
        QCoreApplication::processEvents();QCOMPARE(scroll.verticalScrollBar()->value(),position);
    }
    void cardListLastRowPreservesSurfaceCorners(){
        const auto oldDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);});
        for(bool dark:{false,true}){
            Theme::setDark(dark);
            QWidget host;host.resize(400,220);
            Surface card(Surface::Kind::Settings,&host);card.setGeometry(20,20,360,160);
            QStandardItemModel model(1,2);model.setData(model.index(0,0),"Example");
            FileTable table(&model,&card);table.setPresentation(FileTable::Presentation::CardList);
            const int height=table.horizontalHeader()->height()+table.verticalHeader()->defaultSectionSize();
            table.setGeometry(0,card.height()-height,card.width(),height);
            host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            table.hide();const auto reference=host.grab().toImage();
            table.show();table.selectRow(0);const auto selected=host.grab().toImage();
            const qreal dpr=selected.devicePixelRatio();
            for(int x:{0,1,card.width()-2,card.width()-1}){
                const int px=qFloor((card.x()+x+.5)*dpr),py=qFloor((card.y()+card.height()-1.5)*dpr);
                QCOMPARE(selected.pixel(px,py),reference.pixel(px,py));
            }
            const auto center=table.viewport()->mapTo(&host,table.visualRect(table.model()->index(0,1)).center());
            QVERIFY(selected.pixel(qRound(center.x()*dpr),qRound(center.y()*dpr))!=reference.pixel(qRound(center.x()*dpr),qRound(center.y()*dpr)));
        }
    }
    void surfaceShadowCrossesNavigationWithoutTakingInput(){
        QWidget host;auto *layout=new QVBoxLayout(&host);layout->setContentsMargins(0,0,0,0);
        auto *navigation=new SideNavigation;navigation->setCollapsed(true);
        auto *scroll=new QScrollArea;scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);auto *page=new QWidget;
        auto *pageLayout=new QVBoxLayout(page);pageLayout->setContentsMargins(0,0,0,0);
        auto *card=new Surface(Surface::Kind::Settings,page);card->setFixedHeight(Theme::dp(80));pageLayout->addWidget(card);pageLayout->addStretch();
        scroll->setWidget(page);auto *splitter=new NavigationSplitter(navigation,scroll,&host);layout->addWidget(splitter);
        host.resize(600,350);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto visibleEdge=[&host,navigation]()->QWidget *{const QRect nav(navigation->mapTo(&host,QPoint()),navigation->size());for(auto *item:host.findChildren<QWidget *>("sharedSurfaceEdgeShadow",Qt::FindDirectChildrenOnly))if(item->isVisible()&&item->geometry().intersects(nav))return item;return nullptr;};
        QTRY_VERIFY(visibleEdge());auto *edge=visibleEdge();
        QVERIFY(edge->testAttribute(Qt::WA_TransparentForMouseEvents));QVERIFY(edge->geometry().intersects(QRect(navigation->mapTo(&host,QPoint()),navigation->size())));
        splitter->setNavigationVisible(false);QTRY_VERIFY(!visibleEdge());
        splitter->setNavigationVisible(true);QTRY_VERIFY(visibleEdge());edge=visibleEdge();
        QPointer<QWidget> lifetime=edge;card->hide();QTRY_VERIFY(lifetime.isNull());
    }
    void inputFillRestoresDaySurfaceWithoutChangingOutlines(){
        const bool previous=Theme::dark;const int scale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);Theme::setScalePercent(scale);});
        const auto mix=[](const QColor &a,const QColor &b,qreal t){return QColor::fromRgbF(a.redF()*(1-t)+b.redF()*t,a.greenF()*(1-t)+b.greenF()*t,a.blueF()*(1-t)+b.blueF()*t);};
        for(bool night:{false,true})for(int value:{85,100,150,200}){
            Theme::setDark(night);Theme::setScalePercent(value);
            const QColor oldFill=mix(Theme::surface,night?QColor(Qt::black):Theme::background,night?.07:.65);
            const QColor base=night?mix(ThemeAppearance::instance()->nightInputBase(),Theme::surface,.35):Theme::surface;
            const QColor inputFill=night?mix(base,Qt::black,.08):base;
            QCOMPARE(Theme::inputFillColor().rgba(),inputFill.rgba());
            const QColor outline=mix(oldFill,Theme::text,night?.13:.11);
            QCOMPARE(Theme::inputOutlineColor().rgba(),outline.rgba());
            for(qreal hover:{0.,.5,1.})QCOMPARE(Theme::inputOutlineColor(hover).rgba(),mix(outline,Theme::buttonOutlineColor(),hover).rgba());
            TextInput input;input.setFocusPolicy(Qt::NoFocus);input.resize(240,Theme::actionHeight());
            OptionSelect choice;choice.addItem("Automatic");choice.setFocusPolicy(Qt::NoFocus);choice.resize(240,Theme::actionHeight());
            for(QWidget *widget:{static_cast<QWidget *>(&input),static_cast<QWidget *>(&choice)}){
                const QImage image=widget->grab().toImage();const qreal dpr=image.devicePixelRatio();
                QCOMPARE(image.pixelColor(qRound(widget->width()*.65*dpr),qRound(widget->height()*.5*dpr)).rgba(),inputFill.rgba());
            }
        }
    }
    void trashSymbolArtworkIsOpticallyCentered(){
        for(bool dark:{false,true}){
            const auto image=QImage(QString(":/ui_runtime/resources/icons/ui/%1/trash.png").arg(dark?"dark":"light"));QVERIFY(!image.isNull());
            int left=image.width(),right=-1;for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)if(qAlpha(image.pixel(x,y))>8){left=qMin(left,x);right=qMax(right,x);}
            QVERIFY(right>=left);QVERIFY(qAbs((left+right)-(image.width()-1))<=2);
        }
    }
    void progressPlaceholderKeepsStableGeometry(){
        TaskProgress progress;progress.setPendingText(QStringLiteral("--"));progress.resize(progress.sizeHint());
        QCOMPARE(progress.progressText(),QStringLiteral("--"));const auto size=progress.sizeHint();
        for(int value:{0,9,59,98,100}){progress.setProgress(value,100);QCOMPARE(progress.sizeHint(),size);QCOMPARE(progress.progressText(),QString::number(value)+'%');}
        progress.setProgress(0,0);QCOMPARE(progress.progressText(),QStringLiteral("--"));QCOMPARE(progress.sizeHint(),size);
    }
    void idleConfirmationGlyphUsesActualButtonCenter(){
        for(bool rtl:{false,true})for(int width:{44,45,52}){
            QAction action;ActionButton button(&action,"trash",0,nullptr,ActionButton::Appearance::Danger);
            button.setConfirmationText("Confirm deletion");button.setLayoutDirection(rtl?Qt::RightToLeft:Qt::LeftToRight);
            button.setMinimumWidth(0);button.setMaximumWidth(QWIDGETSIZE_MAX);button.resize(width,Theme::actionHeight());
            const auto image=button.grab().toImage();const qreal dpr=image.devicePixelRatio();int left=image.width(),right=-1;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){const auto color=image.pixelColor(x,y);if(color.red()>220&&color.green()>220&&color.blue()>220&&color.alpha()>200){left=qMin(left,x);right=qMax(right,x);}}
            QVERIFY(right>=left);QVERIFY(qAbs((left+right)/2.-(width*dpr-1)/2.)<=1.5);
        }
    }
    void browserNightSurfaceOptOutKeepsDescendantBackgroundUnified(){
        const bool old=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(old);});
        for(bool night:{false,true}){
            Theme::setDark(night);Surface surface(Surface::Kind::Table);surface.resize(400,200);
            QWidget child(&surface);child.setGeometry(20,20,100,80);surface.setNightGradientEnabled(false);
            QImage background(child.size(),QImage::Format_ARGB32_Premultiplied);background.fill(Qt::transparent);
            {QPainter p(&background);Surface::paintBackground(p,child.rect(),&child);}
            if(night){const QColor base=Theme::surface,expected(qMax(0,base.red()-2),qMax(0,base.green()-2),qMax(0,base.blue()-2),base.alpha());QCOMPARE(background.pixelColor(1,1).rgba(),expected.rgba());QCOMPARE(background.pixelColor(90,70).rgba(),expected.rgba());}
            else {QImage expected(child.size(),background.format());expected.fill(Qt::transparent);QPainter p(&expected);Theme::paintField(p,child.rect(),&child,surface.bodyRect().translated(-child.pos()));p.end();QCOMPARE(background,expected);}
        }
    }
    void transformedHoverHighlightQuantizesAtTheOutputPixels(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true})for(qreal ratio:{1.,1.25,1.5,2.}){
            Theme::setDark(night);
            QImage image(QSize(320,200)*ratio,QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(ratio);image.fill(Qt::transparent);
            {
                QPainter p(&image);QTransform tilt;tilt.translate(10,8);tilt.rotate(8,Qt::YAxis);
                p.setTransform(tilt);p.setOpacity(.5);
                PixelPaint::perspectiveHighlight(p,QRectF(10,10,290,160),10,QPointF(140,90));
            }
            QCOMPARE(image.pixelColor(0,0).alpha(),0);
            const int y=qRound(98*ratio),x=qRound(150*ratio);
            QVERIFY(image.pixelColor(x,y).alpha()>=(night?7:13));
            int transitions=0;
            for(int row=y-18;row<y+18;++row)for(int col=x+30;col<x+70;++col)
                transitions+=image.pixelColor(col,row)!=image.pixelColor(col+1,row);
            QVERIFY2(transitions>80,"Low-opacity coverage must be quantized spatially, not flattened into radial bands");
        }
    }
    void statusBadgesShareTranslucentFillAndSmallerMetrics(){
        const auto oldDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);});
        for(bool dark:{false,true}){
            Theme::setDark(dark);
            QCOMPARE(Theme::statusDotSize(),Theme::dp(7));
            for(bool compact:{false,true}){
                const auto font=Theme::font(compact?12:10,QFont::DemiBold);
                QCOMPARE(StatusBadge::measure("Status",compact).width(),
                         QFontMetrics(font).horizontalAdvance("Status")+Theme::dp(compact?16:27));
            }
            for(auto state:{StatusBadge::State::Online,StatusBadge::State::Offline}){
                QImage image(100,30,QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QPainter painter(&image);
                StatusBadge::paint(painter,image.rect(),{},state);
                painter.end();
                QCOMPARE(image.pixelColor(50,15).alpha(),30);
            }
        }
    }
    void statusBadgeDotAndTextShareVerticalCenter(){
        for(qreal dpr:{1.,1.25,1.5,2.})for(bool compact:{false,true}){
            const auto text=compact?QStringLiteral("2"):QString::fromUtf16(u"\u5728\u7ebf");
            const auto size=StatusBadge::measure(text,compact);
            QImage image((QSizeF(size)*dpr).toSize(),QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            StatusBadge::paint(painter,QRectF(QPointF(),size),text,StatusBadge::State::Online,compact);
            painter.end();
            const int split=qRound(Theme::dp(compact?12:16)*dpr);
            int top[]{image.height(),image.height()},bottom[]{-1,-1};
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
                if(image.pixelColor(x,y).alpha()<128)continue;
                const int part=x>=split;
                top[part]=qMin(top[part],y);bottom[part]=qMax(bottom[part],y);
            }
            QVERIFY(bottom[0]>=top[0]&&bottom[1]>=top[1]);
            // The circle snaps to the device grid; hinted glyphs can move
            // their two ink edges independently by a physical pixel.
            QVERIFY2(qAbs((top[0]+bottom[0]-top[1]-bottom[1])/2.)<=1.5,
                     qPrintable(QString("DPR %1 compact %2: dot %3..%4, text %5..%6")
                          .arg(dpr).arg(compact).arg(top[0]).arg(bottom[0]).arg(top[1]).arg(bottom[1])));
        }
    }
    void avatarStatusHasSolidUnclippedRing(){
        const int oldScale=Theme::scalePercent();const bool oldDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(oldScale);Theme::setDark(oldDark);});
        QScrollArea scroll;scroll.setWidgetResizable(true);scroll.resize(1000,650);
        auto *page=new ConsolePage;scroll.setWidget(page);page->setAutoFillBackground(false);scroll.show();
        auto *profile=page->findChild<QWidget *>("consoleProfile");
        auto *button=page->findChild<QAbstractButton *>("consoleAvatar");
        auto *action=page->findChild<QAction *>("consoleAvatarAction");
        QVERIFY(profile&&button&&action);QVERIFY(QTest::qWaitForWindowExposed(&scroll));
        action->setIcon(QIcon());
        for(bool night:{false,true})for(int scale:{100,125,150,200}){
            Theme::setDark(night);Theme::setScalePercent(scale);
            QCoreApplication::processEvents();
            QCOMPARE(button->size(),QSize(Theme::dp(68),Theme::dp(68)));
            QCOMPARE(profile->layout()->itemAt(1)->geometry().left()-button->geometry().right()-1,Theme::dp(12));
            const auto pageCenter=button->mapTo(page,QRectF(button->rect()).center());
            // Render only the page underlay, so the samples isolate the actual glow.
            const qreal pageDpr=page->devicePixelRatioF();
            QImage underlay(page->size()*pageDpr,QImage::Format_ARGB32_Premultiplied);
            underlay.setDevicePixelRatio(pageDpr);underlay.fill(Qt::transparent);
            page->render(&underlay,QPoint(),QRegion(),QWidget::RenderFlags());
            const auto alphaAt=[&](int y,int x=0){return underlay.pixelColor(((pageCenter+QPointF(Theme::dp(x),Theme::dp(y)))*pageDpr).toPoint()).alpha();};
            QVERIFY(night?alphaAt(28)>=24:alphaAt(28)==0);
            for(int x:{-32,32})QVERIFY(night?alphaAt(15,x)>=9:alphaAt(15,x)==0);
            QCOMPARE(alphaAt(52),0); // Beyond the full, offset falloff.
            action->setProperty("avatarInitial","H");
            const auto image=button->grab().toImage();const auto dpr=image.devicePixelRatio();
            const qreal disc=Theme::dp(54);
            const auto discCenter=QRectF(button->rect()).center();
            const QRectF bounds(discCenter-QPointF(disc/2.,disc/2.),QSizeF(disc,disc));
            // Compare with the same painted disc without the initial.
            action->setProperty("avatarInitial",QString());
            const auto withoutInitial=button->grab().toImage();
            QRect initialInk;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
                if(qAbs(qGray(image.pixel(x,y))-qGray(withoutInitial.pixel(x,y)))>16)
                    initialInk=initialInk.united(QRect(x,y,1,1));
            }
            QVERIFY(!initialInk.isEmpty());
            const auto inkCenter=QRectF(initialInk).center();
            QVERIFY(qAbs(inkCenter.x()-discCenter.x()*dpr)<=1.5);
            QVERIFY(qAbs(inkCenter.y()-discCenter.y()*dpr)<=1.5);
            const QPointF center=bounds.center()+QPointF(bounds.width()*.353553390593,bounds.width()*.353553390593);
            const auto sample=[&](QPointF point){return image.pixelColor(qRound(point.x()*dpr),qRound(point.y()*dpr));};
            if(!night)QCOMPARE(sample(discCenter-QPointF(disc/4,0)).rgba(),Theme::accent.rgba());
            QCOMPARE(sample(center),Theme::statusSuccessMarkerColor());
             const QPointF ringPoint=center+QPointF(0,-(Theme::dp(10)+Theme::dp(2))/2.);
            const auto ring=sample(ringPoint),expected=Theme::avatarStatusRingColor();
            QVERIFY(qAbs(ring.red()-expected.red())<=2&&qAbs(ring.green()-expected.green())<=2&&qAbs(ring.blue()-expected.blue())<=2);
             const qreal markerRadius=Theme::dp(10)/2.+Theme::dp(2);
             QVERIFY(QRectF(button->rect()).contains(QRectF(center,center).adjusted(-markerRadius,-markerRadius,markerRadius,markerRadius)));
        }
    }
    void reducedRasterSymbolsStayOnPhysicalPixels(){
        for(const auto &name:{QStringLiteral("plus"),QStringLiteral("close-action"),QStringLiteral("settings")})
        for(qreal dpr:{1.,1.25,1.5,1.75,2.})for(int side:{13,15,17}){
            QImage first(100,100,QImage::Format_ARGB32_Premultiplied);first.fill(Qt::transparent);first.setDevicePixelRatio(dpr);
            auto second=first.copy();second.setDevicePixelRatio(dpr);
            {QPainter painter(&first);Icons::paint(painter,QRectF(10,10,side,side),name,Qt::white);}
            {QPainter painter(&second);Icons::paint(painter,QRectF(10+1/dpr,10,side,side),name,Qt::white);}
            bool ink=false;for(int y=0;y<100;++y)for(int x=0;x<99;++x){
                ink|=qAlpha(first.pixel(x,y))>0;QCOMPARE(first.pixel(x,y),second.pixel(x+1,y));
            }
            QVERIFY(ink);
        }
    }
    void perspectiveProxyInteractionProbe(){
        QGraphicsScene scene;
        QGraphicsView view(&scene);view.setSceneRect(0,0,400,300);view.resize(420,320);
        auto *card=new QWidget;card->resize(300,200);
        auto *layout=new QVBoxLayout(card);auto *edit=new QTextEdit(card);auto *button=new QPushButton("Apply",card);
        layout->addWidget(edit);layout->addWidget(button);
        auto *proxy=scene.addWidget(card);proxy->setPos(50,50);
        QTransform transform;transform.translate(150,100);transform.rotate(12,Qt::YAxis);transform.rotate(-8,Qt::XAxis);transform.translate(-150,-100);
        proxy->setTransform(transform);
        view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));QCoreApplication::processEvents();
        QSignalSpy clicked(button,&QPushButton::clicked);
        const auto viewportPosition=[&](QWidget *child,QPoint point){return view.mapFromScene(proxy->mapToScene(child->mapTo(card,point)));};
        QTest::mouseClick(view.viewport(),Qt::LeftButton,Qt::NoModifier,viewportPosition(button,button->rect().center()));
        QCOMPARE(clicked.count(),1);
        QTest::mouseClick(view.viewport(),Qt::LeftButton,Qt::NoModifier,viewportPosition(edit->viewport(),edit->viewport()->rect().center()));
        QTest::keyClicks(&view,"editable text");QCOMPARE(edit->toPlainText(),QStringLiteral("editable text"));
        QTest::keyClick(&view,Qt::Key_A,Qt::ControlModifier);QCOMPARE(edit->textCursor().selectedText(),QStringLiteral("editable text"));
        QInputMethodEvent ime;ime.setCommitString(QStringLiteral("IME"));QCoreApplication::sendEvent(edit,&ime);
        QCOMPARE(edit->toPlainText(),QStringLiteral("IME"));
    }
    void surfacePerspectiveOptInLifecycle(){
        Surface surface(Surface::Kind::Settings);auto *edit=new QTextEdit(&surface);surface.contentLayout()->addWidget(edit);
        QVERIFY(!surface.graphicsEffect());surface.setPerspectiveEnabled(true);QVERIFY(surface.graphicsEffect());
        QCOMPARE(surface.graphicsEffect()->objectName(),QStringLiteral("sharedSurfacePerspective"));
        surface.resize(300,200);surface.show();QVERIFY(QTest::qWaitForWindowExposed(&surface));
        QTest::mouseMove(edit->viewport(),QPoint(20,20));QTest::mouseClick(edit->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(20,20));
        QTest::keyClicks(edit,"text");QCOMPARE(edit->toPlainText(),QStringLiteral("text"));
        QVERIFY(!surface.grab().isNull());
        QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(&surface,&leave);
        surface.hide();surface.setPerspectiveEnabled(false);QVERIFY(!surface.graphicsEffect());
        surface.setPerspectiveEnabled(true);QVERIFY(surface.graphicsEffect());surface.setPerspectiveEnabled(false);
    }
    void consolePageReleasesSamplingAndExpandsExamples(){
        ResourceMonitor monitor(nullptr,[](bool,bool,bool){return QVariantMap{};});
        QObject first,second;QSignalSpy completed(&monitor,&ResourceMonitor::sampleCompleted);
        monitor.setSystemConsumerActive(&first,true);monitor.setSystemConsumerActive(&second,true);
        QTRY_VERIFY_WITH_TIMEOUT(!completed.isEmpty(),5000);
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX)
        QTRY_VERIFY_WITH_TIMEOUT(monitor.sample().value("systemMemoryTotal").toULongLong()>0,5000);
#endif
        monitor.setSystemConsumerActive(&first,false);QVERIFY(monitor.samplingActive());
        monitor.setSystemConsumerActive(&second,false);QVERIFY(!monitor.samplingActive());
        ConsolePage page;page.show();auto *button=page.findChild<QAbstractButton *>("consoleGroup0");QVERIFY(button);
        QVERIFY(button->isVisible());auto *overview=page.findChild<QWidget *>("consoleOverviewCards");QVERIFY(overview);
        auto *caption=button->findChild<QLabel *>();QVERIFY(caption);QCoreApplication::processEvents();
        QCOMPARE(overview->layout()->spacing(),Theme::dp(Theme::controlSpacing+2));
        int cards=0;
        for(auto *widget:page.findChildren<QWidget *>())if(auto *card=dynamic_cast<Surface *>(widget)){
            const auto margins=card->contentLayout()->contentsMargins();
             const bool disclosure=card->objectName().startsWith("consoleGroupSurface");
             QCOMPARE(margins.top(),disclosure?0:Theme::dp(Surface::SettingsVerticalInset+2));
            QCOMPARE(margins.bottom(),margins.top());
             QCOMPARE(card->contentLayout()->spacing(),disclosure?0:Theme::dp(Theme::controlSpacing+2));
            ++cards;
        }
         QCOMPARE(cards,6);
         QCOMPARE(button->layout()->contentsMargins().top(),Theme::dp(Surface::SettingsVerticalInset+2));
         QCOMPARE(button->layout()->contentsMargins().bottom(),button->layout()->contentsMargins().top());
        QCOMPARE(button->text(),QString());
        auto *groupAction=button->parentWidget()->findChild<QAction *>();QVERIFY(groupAction);groupAction->setText("Changed caption");QCOMPARE(button->text(),QString());
        QCoreApplication::processEvents();const auto original=overview->geometry();
        const auto clickHeader=[button](QPoint point){
            QCOMPARE(button->parentWidget()->childAt(button->mapToParent(point)),button);
            QTest::mouseClick(button,Qt::LeftButton,Qt::NoModifier,point);
        };
        clickHeader(QPoint(8,2));QVERIFY(button->isChecked());QCoreApplication::processEvents();QCOMPARE(overview->geometry(),original);
         auto *table=page.findChild<FileTable *>("consoleGroupTable0");QVERIFY(table);QVERIFY(table->isSortingEnabled());
         QTRY_VERIFY(!table->parentWidget()->findChild<QVariantAnimation *>("surfaceSectionMotion"));
        QVERIFY(table->horizontalHeader()->isHidden());
        QCOMPARE(table->mapTo(button->parentWidget(),QPoint()).y()-button->geometry().bottom()-1,Theme::dp(3));
        QSet<QString> sizes,states;
        for(int row=0;row<table->model()->rowCount();++row){
            const auto name=table->model()->index(row,0),size=table->model()->index(row,1),state=table->model()->index(row,2);
            QVERIFY(size.data().toString().endsWith(" GB"));
            sizes.insert(size.data().toString());
            states.insert(state.data().toString());
            const auto color=state.data(Qt::UserRole).toBool()?Theme::statusErrorTextColor():Theme::statusSuccessTextColor();
            QCOMPARE(name.data(FileDelegate::StatusColorRole).value<QColor>(),color);
            QCOMPARE(state.data(Qt::ForegroundRole).value<QBrush>().color(),color);
            QCOMPARE(state.data(Qt::FontRole).value<QFont>(),Theme::compactLabelFont(12,QFont::DemiBold));
            QVERIFY(!state.data(FileDelegate::StatusStateRole).isValid()&&!state.data(FileDelegate::StatusColorRole).isValid());
        }
        QCOMPARE(sizes.size(),3);QCOMPARE(states,(QSet<QString>{QString::fromUtf16(u"\u8fd0\u884c\u4e2d"),QString::fromUtf16(u"\u5df2\u505c\u6b62")}));
        QCOMPARE(table->rowHeight(table->model()->rowCount()-1),table->verticalHeader()->defaultSectionSize()+table->cardListBottomInset());
        const auto commandsCentered=[table]{
            QSet<int> rows;
            for(auto *host:table->viewport()->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly)){
                if(!host->property("fileCellCommands").toBool()||!host->isVisible())continue;
                const auto *action=host->findChild<QAbstractButton *>();if(!action)return false;
                const auto center=action->mapTo(table->viewport(),action->rect().center());
                const int row=table->rowAt(center.y());if(row<0)return false;
                const int expected=table->rowViewportPosition(row)+(table->verticalHeader()->defaultSectionSize()-1)/2;
                if(qAbs(center.y()-expected)>1)return false;
                rows.insert(row);
            }
            return rows.size()==table->model()->rowCount();
        };
        QTRY_VERIFY(commandsCentered());
        table->sortByColumn(0,Qt::DescendingOrder);QCoreApplication::processEvents();
        QTRY_VERIFY(commandsCentered());
        const auto firstSortedName=table->model()->index(0,0).data().toString();table->sortByColumn(0,Qt::AscendingOrder);QCoreApplication::processEvents();
        QVERIFY(table->model()->index(0,0).data().toString()!=firstSortedName);
        table->selectRow(0);QVERIFY(!table->selectionModel()->selectedIndexes().isEmpty());
        clickHeader(QPoint(button->width()-8,button->height()-3));QVERIFY(!button->isChecked());QCoreApplication::processEvents();QCOMPARE(overview->geometry(),original);
        QVERIFY(table->selectionModel()->selectedIndexes().isEmpty());QVERIFY(!table->currentIndex().isValid());
        auto *avatar=page.findChild<QAbstractButton *>("consoleAvatar");auto *avatarAction=page.findChild<QAction *>("consoleAvatarAction");
        QVERIFY(avatar);QVERIFY(avatarAction);
        QVERIFY(!avatarAction->property("avatarInitial").toString().isEmpty());
        avatarAction->setIcon(Icons::glyph("account"));QCOMPARE(avatar->size(),QSize(Theme::dp(68),Theme::dp(68)));
    }
    void consoleDisclosureKeepsOverviewStableInScrollHost(){
        verifyCardHoverElevationInBothThemes();
        if(QTest::currentTestFailed())return;
        verifyConsoleDisclosureInScrollHost();
    }
    void sliderThumbRespondsOnlyToItsPointer(){
        for(bool night:{false,true})for(auto purpose:{ScaleSlider::Purpose::UiScale,ScaleSlider::Purpose::Palette,ScaleSlider::Purpose::ViewZoom}){
            Theme::setDark(night);ScaleSlider slider(nullptr,purpose);slider.resize(400,slider.sizeHint().height());slider.show();QVERIFY(QTest::qWaitForWindowExposed(&slider));
            QStyleOptionSlider option;option.initFrom(&slider);option.orientation=Qt::Horizontal;option.minimum=slider.minimum();option.maximum=slider.maximum();option.sliderPosition=slider.sliderPosition();option.sliderValue=slider.value();
            const auto handle=slider.style()->subControlRect(QStyle::CC_Slider,&option,QStyle::SC_SliderHandle,&slider);const auto sample=[&]{const auto image=slider.grab().toImage();const auto dpr=image.devicePixelRatio();return image.pixelColor(qRound(handle.center().x()*dpr),qRound(handle.center().y()*dpr));};
            PopupSurface::reconcileContentHover(&slider,slider.mapToGlobal(QPoint(0,slider.height()-1)));const auto idle=sample();
            slider.setAttribute(Qt::WA_UnderMouse,true);PopupSurface::reconcileContentHover(&slider,slider.mapToGlobal(handle.center()));const auto hover=sample();QVERIFY(hover.lightness()>idle.lightness());
            QTest::mousePress(&slider,Qt::LeftButton,Qt::NoModifier,handle.center());const auto pressed=sample();QVERIFY(pressed.lightness()<hover.lightness());QTest::mouseRelease(&slider,Qt::LeftButton,Qt::NoModifier,handle.center());
        }
    }
    void recordColumnsAndChoiceEditorStayInsideViewport(){
        QStandardItemModel model(1,2);model.setHorizontalHeaderLabels({"Name","Type"});model.setData(model.index(0,0),"record");model.setData(model.index(0,1),"A");model.setData(model.index(0,1),QStringList{"A","AAAA","CNAME"},FileDelegate::EditorOptionsRole);
        FileTable table(&model);table.resize(500,220);table.show();QVERIFY(QTest::qWaitForWindowExposed(&table));auto *header=table.horizontalHeader();QVERIFY(!header->stretchLastSection());
        QTest::mouseClick(header->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(header->sectionSize(0)/2,header->height()/2));QCOMPARE(header->sortIndicatorSection(),0);
        const auto stored=FileTable::saveColumns(header);QVERIFY(!stored.isEmpty());

        for(int column:{0,1})for(int width:{40,400,900,120}){
            header->resizeSection(column,width);QCoreApplication::processEvents();
            QVERIFY(header->length()<=table.viewport()->width());
            table.edit(table.model()->index(0,1));auto *choice=dynamic_cast<OptionSelect *>(table.findChild<QComboBox *>("tableCellChoice"));QVERIFY(choice);QVERIFY(table.viewport()->rect().contains(choice->geometry()));
            choice->clearFocus();table.setFocus();
        }
    }
    void formFromPopupRetainsItsOwnerUntilClose(){
        QWidget host;host.resize(500,350);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));AppMenu menu(&host);menu.addAction("Command");menu.popup(host.mapToGlobal(QPoint(20,20)));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto *content=new QWidget;auto *layout=new QVBoxLayout(content);layout->addWidget(new WrappedTextInput(content));
        QPointer<AppDialog> dialog=AppDialog::form(&menu,"Form",content,"Save",[]{return true;});QVERIFY(dialog);QVERIFY(menu.isVisible());QCOMPARE(dialog->parentWidget(),&host);
        dialog->close();QTRY_VERIFY(dialog.isNull());QVERIFY(menu.isVisible());menu.close();
    }
    void multilineFormsKeepEnterForEditingAndSubmitOnlyOnce(){
        QWidget host;host.resize(700,600);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *content=new QWidget;auto *layout=new QVBoxLayout(content);auto *editor=new WrappedTextInput(content);layout->addWidget(editor);
        int submissions=0;QString saved;
        QPointer<AppDialog> dialog=AppDialog::form(&host,"JSON",content,"Save",[&]{++submissions;saved=editor->toPlainText();return true;});
        QVERIFY(editor->isMultiline());editor->setFocus();QTest::keyClicks(editor,"first");QTest::keyClick(editor,Qt::Key_Return);QTest::keyClicks(editor,"second");
        QCOMPARE(submissions,0);QCOMPARE(editor->toPlainText(),QString("first\nsecond"));QVERIFY(dialog);
        QTest::keyClick(editor,Qt::Key_Return,Qt::ControlModifier);QCOMPARE(submissions,1);QCOMPARE(saved,QString("first\nsecond"));QTRY_VERIFY(dialog.isNull());
        WrappedTextInput inlineEditor;QSignalSpy accepted(&inlineEditor,&WrappedTextInput::accepted);QTest::keyClick(&inlineEditor,Qt::Key_Return);QCOMPARE(accepted.size(),1);
    }
    void cancelledPathRequestPublishesRetirementOnce(){
        QThreadPool pool;pool.setMaxThreadCount(1);QObject owner;QSemaphore entered,release;int receipts=0,retired=0;
        const auto unblock=qScopeGuard([&]{release.release();pool.waitForDone();});
        auto cancel=FilePathRequest::start(&pool,&owner,[&](const auto &){entered.release();release.acquire();return QVariantMap{{"ok",true}};},[&](QVariantMap){++receipts;},[&]{++retired;});
        QVERIFY(entered.tryAcquire(1,5000));cancel->store(true);release.release();QTRY_COMPARE(retired,1);QCOMPARE(receipts,0);
    }
    void fileDropHonorsDisabledAndCopyOnlyModels(){
        CopyOnlyDropModel model;QTableView view;view.setModel(&model);view.setAcceptDrops(true);view.resize(300,200);
        FileDrop owner(view.viewport(),&model,[](QPoint){return QModelIndex();},&view);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile("/tmp/example.txt")});
        QDragEnterEvent enter(QPoint(5,5),Qt::CopyAction|Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&enter);QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(5,5),Qt::CopyAction|Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&drop);QVERIFY(drop.isAccepted());QCOMPARE(model.received,Qt::CopyAction);
        view.setAcceptDrops(false);QDragEnterEvent disabled(QPoint(5,5),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&disabled);QVERIFY(!disabled.isAccepted());
    }
    void localFileDropsUseCancellablePathInspection(){
        QTemporaryDir files;QVERIFY(files.isValid());const auto first=files.filePath("first.txt"),second=files.filePath("second.txt");
        for(const auto &path:{first,second}){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("x");}
        TextInput input;input.resize(300,40);QStringList received;input.acceptLocalFileDrops([&](const QString &path){received.append(path);});input.show();QVERIFY(QTest::qWaitForWindowExposed(&input));
        const auto drop=[&](const QString &path){QMimeData mime;mime.setUrls({QUrl::fromLocalFile(path)});QDragEnterEvent enter(QPoint(5,5),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&input,&enter);QVERIFY(enter.isAccepted());
            QDropEvent event(QPointF(5,5),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&input,&event);QVERIFY(event.isAccepted());};
        drop(first);drop(second);QTRY_COMPARE_WITH_TIMEOUT(received.size(),1,15000);QCOMPARE(received.first(),second);
        auto *owner=input.findChild<QObject *>("sharedLocalFileDrop",Qt::FindDirectChildrenOnly);QVERIFY(owner);
        drop(first);input.acceptLocalFileDrops([&](const QString &path){received.append("replacement:"+path);});
        QCOMPARE(input.findChild<QObject *>("sharedLocalFileDrop",Qt::FindDirectChildrenOnly),owner);
        drop(second);QTRY_COMPARE_WITH_TIMEOUT(received.size(),2,15000);QCOMPARE(received.last(),"replacement:"+second);
        input.setReadOnly(true);QMimeData mime;mime.setUrls({QUrl::fromLocalFile(first)});QDragEnterEvent rejected(QPoint(5,5),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&input,&rejected);QVERIFY(!rejected.isAccepted());
        QWidget multi;multi.resize(300,50);QStringList selected;TextInput::acceptLocalFileDrops(&multi,[&](const QStringList &paths){selected=paths;});multi.show();QVERIFY(QTest::qWaitForWindowExposed(&multi));
        QMimeData mixed;mixed.setUrls({QUrl::fromLocalFile(first),QUrl::fromLocalFile(files.path())});QDragEnterEvent mixedEnter(QPoint(5,5),Qt::CopyAction,&mixed,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&multi,&mixedEnter);QVERIFY(mixedEnter.isAccepted());
        QDropEvent mixedDrop(QPointF(5,5),Qt::CopyAction,&mixed,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&multi,&mixedDrop);QVERIFY(mixedDrop.isAccepted());QTRY_COMPARE_WITH_TIMEOUT(selected,QStringList{first},15000);
    }
    void entrySlideRetiresSnapshotsAndRestoresInput(){
        QWidget host;host.resize(500,350);auto *panel=new QWidget(&host);panel->setGeometry(10,10,300,200);auto *content=new EnabledVisualProbe(panel);content->setGeometry(0,0,300,200);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));const auto previous=EntrySlide::capture(content);QVERIFY(!previous.isNull());
        int finished=0;EntrySlide::start(panel,content,previous,content->mapTo(&host,QPoint()),panel->pos(),true,[&]{++finished;});
        auto *overlay=host.findChild<QWidget *>("sharedEntrySlide");QVERIFY(overlay);QVERIFY(!content->isEnabled());QTest::qWait(120);
        const auto frame=overlay->grab().toImage();const qreal dpr=frame.devicePixelRatio();const auto pixel=frame.pixelColor(qFloor((panel->x()+panel->width()-20)*dpr),qFloor((panel->y()+80)*dpr));
        QVERIFY2(pixel.green()>pixel.red(),"The transition must capture enabled content before disabling input");QTRY_VERIFY(!host.findChild<QWidget *>("sharedEntrySlide"));
        QCOMPARE(finished,1);QVERIFY(content->isEnabled());QVERIFY(!panel->property("entryTransitionActive").toBool());
        content->setEnabled(false);EntrySlide::start(panel,content,previous,content->mapTo(&host,QPoint()),panel->pos(),false,[&]{++finished;});
        panel->hide();QTRY_VERIFY(!host.findChild<QWidget *>("sharedEntrySlide"));QVERIFY(!content->isEnabled());QCOMPARE(finished,1);panel->show();
        QWidget oversized;oversized.resize(5000,5000);QVERIFY(EntrySlide::capture(&oversized).isNull());
        EntrySlide::start(panel,content,{},QPoint(),panel->pos(),true,[&]{++finished;});QCOMPARE(finished,2);QVERIFY(!host.findChild<QWidget *>("sharedEntrySlide"));
        auto *effect=new QGraphicsOpacityEffect(content);content->setGraphicsEffect(effect);EntrySlide::start(panel,content,previous,QPoint(),panel->pos(),true,[&]{++finished;});
        QCOMPARE(finished,3);QCOMPARE(content->graphicsEffect(),effect);
        QWidget top;top.resize(260,160);QWidget topContent(&top);topContent.setGeometry(top.rect());top.show();QVERIFY(QTest::qWaitForWindowExposed(&top));
        const auto topFrame=EntrySlide::capture(&topContent);QVERIFY(!topFrame.isNull());int cancelledFinish=0;
        EntrySlide::start(&top,&topContent,topFrame,topContent.mapTo(&top,QPoint()),top.pos(),true,[&]{++cancelledFinish;},[&](qreal){top.hide();});
        QTRY_VERIFY(!top.findChild<QWidget *>("sharedEntrySlide"));QCOMPARE(cancelledFinish,0);QVERIFY(topContent.isEnabled());
    }
    void revealNavigationUsesCompactSharedTransition(){
        auto *navigation=new SideNavigation;auto *content=new QWidget;NavigationSplitter splitter(navigation,content);splitter.resize(800,400);splitter.show();QVERIFY(QTest::qWaitForWindowExposed(&splitter));
        splitter.setNavigationVisible(false);QTRY_VERIFY(!splitter.navigationTransitioning());QVERIFY(navigation->isHidden());
        splitter.revealNavigation();QVERIFY(splitter.navigationVisible());QVERIFY(navigation->isCollapsed());QTRY_VERIFY(!splitter.navigationTransitioning());
        QVERIFY(!navigation->isHidden());QCOMPARE(navigation->width(),Theme::dp(SideNavigation::CompactDesignWidth));
        splitter.revealNavigation();QVERIFY(!splitter.navigationTransitioning());
    }
    void textDragTracksHorizontalMovementOutsideVerticalBounds(){
        QWidget host;host.resize(420,220);auto *layout=new QVBoxLayout(&host);
        auto *line=new TextInput(&host);line->setText("01234567890123456789");layout->addWidget(line);
        auto *multi=new WrappedTextInput(&host);multi->setPlainText("01234567890123456789");layout->addWidget(multi);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto drag=[](QWidget *target,QPoint point){
            QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(target->mapToGlobal(point)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(target,&move);
        };
        const int first=line->fontMetrics().horizontalAdvance("012"),second=line->fontMetrics().horizontalAdvance("0123456789");
        QTest::mousePress(line,Qt::LeftButton,Qt::NoModifier,QPoint(8,line->height()/2));
        drag(line,QPoint(first,line->height()+30));const int lineFirst=line->selectedText().size();
        drag(line,QPoint(second,line->height()+30));QVERIFY(line->selectedText().size()>lineFirst);
        QTest::mouseRelease(line,Qt::LeftButton,Qt::NoModifier,QPoint(second,line->height()+30));
        auto *viewport=multi->viewport();
        QTest::mousePress(viewport,Qt::LeftButton,Qt::NoModifier,QPoint(6,multi->fontMetrics().height()/2+4));
        drag(viewport,QPoint(first,viewport->height()+30));const int multiFirst=multi->textCursor().selectedText().size();
        drag(viewport,QPoint(second,viewport->height()+30));QVERIFY(multi->textCursor().selectedText().size()>multiFirst);
        QTest::mouseRelease(viewport,Qt::LeftButton,Qt::NoModifier,QPoint(second,viewport->height()+30));
    }
    void nativeTextDragTracksOutsideOnIsolatedDesktop(){
#ifndef Q_OS_LINUX
        QSKIP("Native pointer injection requires the owned isolated Linux desktop");
#else
        if(QGuiApplication::platformName()!="xcb"||qEnvironmentVariable("WIDGETS_OWNED_XEPHYR_PID").isEmpty())
            QSKIP("Requires the owned input-isolated X11 desktop");
        QLibrary x11("libX11.so.6"),xtst("libXtst.so.6");
        auto open=reinterpret_cast<void *(*)(const char *)>(x11.resolve("XOpenDisplay"));
        auto close=reinterpret_cast<int (*)(void *)>(x11.resolve("XCloseDisplay"));
        auto sync=reinterpret_cast<int (*)(void *,int)>(x11.resolve("XSync"));
        auto motion=reinterpret_cast<int (*)(void *,int,int,int,unsigned long)>(xtst.resolve("XTestFakeMotionEvent"));
        auto button=reinterpret_cast<int (*)(void *,unsigned int,int,unsigned long)>(xtst.resolve("XTestFakeButtonEvent"));
        QVERIFY(open&&close&&sync&&motion&&button);void *display=open(nullptr);QVERIFY(display);
        const auto cleanup=qScopeGuard([&]{button(display,1,0,0);sync(display,0);close(display);});
        QWidget host;host.resize(500,240);host.move(80,80);auto *layout=new QVBoxLayout(&host);
        auto *line=new TextInput(&host);line->setText("01234567890123456789");layout->addWidget(line);
        auto *multi=new WrappedTextInput(&host);multi->setPlainText("01234567890123456789");layout->addWidget(multi);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto move=[&](QWidget *target,QPoint point){const auto global=target->mapToGlobal(point);motion(display,-1,global.x(),global.y(),0);sync(display,0);QTest::qWait(40);};
        const auto press=[&](bool down){button(display,1,int(down),0);sync(display,0);QTest::qWait(40);};
        for(int kind=0;kind<2;++kind){
            QWidget *target=kind?multi->viewport():static_cast<QWidget *>(line);
            const int y=kind?multi->fontMetrics().height()/2+4:line->height()/2;
            const int first=target->fontMetrics().horizontalAdvance("0123"),second=target->fontMetrics().horizontalAdvance("012345678901");
            move(target,QPoint(8,y));press(true);move(target,QPoint(first,target->height()+25));
            const int initial=kind?multi->textCursor().selectedText().size():line->selectedText().size();
            move(target,QPoint(second,target->height()+25));
            QTRY_VERIFY((kind?multi->textCursor().selectedText().size():line->selectedText().size())>initial);
            move(target,QPoint(first,target->height()+25));
            QTRY_VERIFY((kind?multi->textCursor().selectedText().size():line->selectedText().size())<=initial);
            press(false);
        }
#endif
    }
    void navigationAvailabilityPushesFollowingSlotsAndRetiresMotion(){
        SideNavigation navigation;navigation.resize(180,400);navigation.setPageAvailable(SideNavigation::FilesPage,false);
        auto *following=navigation.findChild<QAbstractButton *>("navigationPage2");QVERIFY(following);
        auto *files=navigation.findChild<QAbstractButton *>("navigationPage0");QVERIFY(files);
        auto *items=navigation.findChild<QAbstractButton *>("navigationPage4");QVERIFY(items);
        navigation.show();QVERIFY(QTest::qWaitForWindowExposed(&navigation));
        const int initial=following->mapTo(&navigation,QPoint()).y();
        navigation.setPageAvailable(SideNavigation::FilesPage,true);
        QCOMPARE(following->mapTo(&navigation,QPoint()).y(),initial);
        QVERIFY(navigation.pageAvailable(SideNavigation::FilesPage));QVERIFY(files->isEnabled());
        int previous=initial;bool intermediate=false;QElapsedTimer elapsed;elapsed.start();
        while(elapsed.elapsed()<350){QTest::qWait(15);const int current=following->mapTo(&navigation,QPoint()).y();QVERIFY(current>=previous);intermediate|=current>initial&&current<initial+Theme::dp(40);previous=current;}
        QVERIFY(intermediate);QCOMPARE(previous,initial+Theme::dp(40));QTRY_VERIFY(navigation.findChildren<QVariantAnimation *>().isEmpty());
        QVERIFY(files->mapTo(&navigation,QPoint()).y()<items->mapTo(&navigation,QPoint()).y());
        navigation.setPageAvailable(SideNavigation::FilesPage,false);QTest::qWait(60);navigation.setPageAvailable(SideNavigation::FilesPage,true);
        navigation.hide();QTRY_VERIFY(navigation.findChildren<QVariantAnimation *>().isEmpty());
        navigation.show();QTRY_COMPARE(following->mapTo(&navigation,QPoint()).y(),initial+Theme::dp(40));
        navigation.hide();navigation.setPageAvailable(SideNavigation::FilesPage,false);navigation.setCurrentPage(SideNavigation::ItemsPage);files->click();
        QCOMPARE(navigation.currentPage(),int(SideNavigation::ItemsPage));QVERIFY(!files->isEnabled());
    }
    void tableRowCommandsStayBoundToVisibleCellsAndRetireAfterRemoval(){
        QTest::failOnWarning("QAbstractItemView::commitData called with an editor that does not belong to this view");
        QStandardItemModel model(2000,3);model.setHorizontalHeaderLabels({"Name","Status","Commands"});
        for(int row=0;row<2000;++row)model.setData(model.index(row,2),row,Qt::UserRole);
        int alive=0,peak=0,removed=-1;
        FileTable table(&model);table.resize(820,460);
        table.setRowCommands(2,[&](const QModelIndex &index,QWidget *parent){
            auto *row=new QWidget(parent);row->setObjectName("rowCommandFixture");row->setProperty("record",index.data(Qt::UserRole));
            ++alive;peak=qMax(peak,alive);connect(row,&QObject::destroyed,&table,[&]{--alive;});
            auto *layout=new WrapLayout(row,WrapLayout::Purpose::Commands);
            auto *action=new QAction("Delete",row);auto *button=new ActionButton(action,"trash",0,row,ActionButton::Appearance::Danger);
            button->setObjectName("rowDeleteFixture");button->setConfirmationText("Confirm deletion");layout->addWidget(button);
            const QPersistentModelIndex record(index);
            connect(action,&QAction::triggered,&table,[&,record]{if(record.isValid()){removed=record.data(Qt::UserRole).toInt();model.removeRow(removed);}});
            return row;
        });
        table.show();QVERIFY(QTest::qWaitForWindowExposed(&table));QTRY_VERIFY(alive>0);
        const int visibleLimit=table.viewport()->height()/table.verticalHeader()->defaultSectionSize()+2;
        QVERIFY(alive<=visibleLimit);
        table.hide();QTRY_COMPARE(alive,0);table.show();QTRY_VERIFY(alive>0);
        table.scrollToBottom();
        const auto last=[&]()->QWidget *{for(auto *row:table.findChildren<QWidget *>("rowCommandFixture"))if(row->property("record").toInt()==1999)return row;return nullptr;};
        QTRY_VERIFY(last());table.setColumnWidth(2,Theme::dp(46));table.scrollToBottom();
        QTRY_VERIFY(last()&&last()->width()<=table.columnWidth(2));
        table.setColumnWidth(2,Theme::dp(260));table.scrollToBottom();
        QTRY_VERIFY(last()&&qAbs(last()->geometry().center().y()-table.visualRect(table.model()->index(1999,2)).center().y())<=1);
        QVERIFY(last()->height()<=table.visualRect(table.model()->index(1999,2)).height());
        auto *remove=last()->findChild<QAbstractButton *>("rowDeleteFixture");QVERIFY(remove);
        const auto cell=table.visualRect(table.model()->index(1999,2));
        const QPoint buttonCenter=remove->mapTo(table.viewport(),remove->rect().center());QVERIFY(qAbs(buttonCenter.y()-cell.center().y())<=1);
        remove->click();QCOMPARE(model.rowCount(),2000);remove->click();QTRY_COMPARE(model.rowCount(),1999);QCOMPARE(removed,1999);
        model.removeRows(0,model.rowCount());QTRY_COMPARE(alive,0);
        QStandardItemModel replacement(3,3);qobject_cast<QSortFilterProxyModel *>(table.model())->setSourceModel(&replacement);
        QCoreApplication::processEvents();QCOMPARE(alive,0);
        QVERIFY(peak<=2*visibleLimit);
    }
    void secondarySecretsUseNativePasswordDotsAndCenteredInk(){
        const int oldScale=Theme::scalePercent();const bool oldDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(oldScale);Theme::setDark(oldDark);});
        for(bool dark:{false,true})for(int scale:{100,150,200}){
            Theme::setDark(dark);Theme::setScalePercent(scale);
            const QString address="2001:db8::192:0:2:19";
            TextInput native;native.setText(address);native.setEchoMode(QLineEdit::Password);
            const auto masked=TextInput::maskedText(address,&native);
            QCOMPARE(masked,native.displayText());QCOMPARE(masked.size(),address.size());QVERIFY(!masked.contains('*'));
            QAction action("Server");ActionButton row(&action,{},0);
            row.setFlexibleWidth(true);
            row.setSecondarySecretText({},address,true);row.resize(Theme::dp(340),row.sizeHint().height());row.show();
            QVERIFY(QTest::qWaitForWindowExposed(&row));QCOMPARE(row.accessibleDescription(),masked);
            const auto rowSize=row.size();row.setSecondaryLabel(" ");row.resize(rowSize);const auto background=row.grab().toImage();
            row.setSecondarySecretText({},address,true);row.resize(rowSize);
            const auto image=row.grab().toImage();const auto foreground=Theme::text;const qreal dpr=row.devicePixelRatioF();QRect ink;QVector<bool> occupied(image.width());
            for(int y=qCeil(row.height()/2.*dpr);y<image.height();++y)for(int x=0;x<image.width();++x){
                const auto color=image.pixelColor(x,y),base=background.pixelColor(x,y);
                const auto distance=[](const QColor &a,const QColor &b){return qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());};
                // Detect actual glyph coverage, including small antialiased
                // native Linux dots that have no fully opaque centre pixel.
                if(distance(color,base)*255>distance(foreground,base)*16){ink|=QRect(x,y,1,1);occupied[x]=true;}
            }
            QVERIFY(!ink.isEmpty());
            int dots=0;bool previous=false;for(bool value:occupied){if(value&&!previous)++dots;previous=value;}QCOMPARE(dots,masked.size());
            const auto reference=QFontMetricsF(Theme::font(Theme::actionFontPixels())).horizontalAdvance(address)*dpr;
            QVERIFY2(ink.width()<=qCeil(reference)+2,"Mask ink must not extend beyond the original address advance");
            QVERIFY(ink.height()<QFontMetrics(Theme::font(Theme::actionFontPixels())).height()*dpr*.6);
            const int lineHeight=QFontMetrics(Theme::font(Theme::actionFontPixels())).height();
            const qreal expected=(row.height()/2.+lineHeight/2.-.5)*dpr;
            QVERIFY2(qAbs(ink.center().y()-expected)<=qMax(1.,dpr),"Masked secondary text must share the public password glyph centering");
            const auto maskedSize=row.sizeHint();row.setSecondarySecretText({},address,false);QCOMPARE(row.sizeHint(),maskedSize);
            row.setSecondarySecretText("root@",address,false);QCOMPARE(row.accessibleDescription(),"root@"+address);
        }
    }
    void transferGlyphsKeepTheirLowerTrayAndTerminalDoesNotUseFallback(){
        const auto render=[](const QString &name){QImage image(40,40,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);QPainter p(&image);Icons::paint(p,QRectF(0,0,40,40),name,Qt::white);p.end();return image;};
        const auto incoming=render("import"),outgoing=render("export");
        QVERIFY(Icons::names().contains("import"));QVERIFY(Icons::names().contains("export"));QVERIFY(Icons::names().contains("terminal"));
        QCOMPARE(incoming.copy(0,27,40,13),outgoing.copy(0,27,40,13));
        QVERIFY(incoming!=outgoing);QVERIFY(outgoing!=incoming.mirrored(false,true));
        QVERIFY(render("terminal")!=render("more"));
    }
    void hidingParentDoesNotDestroyAShadowDuringChildHideTraversal(){
        QWidget host;host.resize(500,320);Surface surface(Surface::Kind::Settings,&host);surface.setGeometry(30,30,400,240);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));QPointer<QWidget> shadow=host.findChild<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly);QVERIFY(shadow);
        host.hide();QVERIFY(shadow);QVERIFY(!shadow->isVisible());host.show();
        QCOMPARE(host.findChildren<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly).size(),1);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(shadow.isNull());
        QTRY_VERIFY(host.findChild<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly));
    }
    void hidingBrowserDefersItsSiblingFooterBackdrop(){
        FileBrowser browser;browser.resize(800,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        auto *view=browser.activeView();QVERIFY(view);QPointer<QWidget> mask=view->findChild<QWidget *>("fileViewportFadeBottom");QVERIFY(mask);
        browser.hide();QVERIFY(mask);QVERIFY(!mask->isVisible());browser.show();
        QCOMPARE(view->findChildren<QWidget *>("fileViewportFadeBottom",Qt::FindDirectChildrenOnly).size(),1);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(mask);
    }
    void tileStatusUsesSelectedFileSizes(){
        FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));
        FileEntry first;first.name="first.txt";first.id="first";first.bytes=1024;model.append(first);
        FileEntry second;second.name="second.txt";second.id="second";second.bytes=2048;model.append(second);
        FileEntry folder;folder.name="folder";folder.id="folder";folder.folder=true;model.append(folder);
        FileBrowser browser(&model);browser.resize(1000,650);browser.setMode(FileBrowser::Mode::Tiles);browser.show();
        QVERIFY(QTest::qWaitForWindowExposed(&browser));auto *status=browser.findChild<SelectableLabel *>("browserStatus");QVERIFY(status);
        browser.selectIds({"first"});QTRY_VERIFY(status->text().endsWith(FileModel::formatSize(1024)));
        browser.selectIds({"first","second"});QTRY_VERIFY(status->text().endsWith(FileModel::formatSize(3072)));
        browser.selectIds({"first","folder"});QTRY_VERIFY(!status->text().contains(FileModel::formatSize(1024)));
        browser.clearSelection();QTRY_VERIFY(!status->text().contains(FileModel::formatSize(1024)));
        browser.selectIds({"first"});QTRY_VERIFY(status->text().endsWith(FileModel::formatSize(1024)));
        browser.setMode(FileBrowser::Mode::Details);QTRY_VERIFY(status->text().endsWith(FileModel::formatSize(1024)));
        browser.setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(status->text().endsWith(FileModel::formatSize(1024)));
        browser.setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(status->text().endsWith(FileModel::formatSize(1024)));
    }
    void tileStatusReadsLocalFileMetadata(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto path=directory.filePath("actual.bin");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(QByteArray(12345,'x')),qint64(12345));file.close();
        FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(directory.path()));QTRY_VERIFY(browser.settleRestoration());
        browser.setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(browser.settleRestoration());
        browser.selectIds({path});auto *status=browser.findChild<SelectableLabel *>("browserStatus");QVERIFY(status);
        QTRY_VERIFY(status->text().endsWith(FileModel::formatSize(12345)));
    }
    void sharedFileSizesUseAdaptiveUnits(){
        QCOMPARE(FileModel::formatSize(0),QLocale().formattedDataSize(0));
        QCOMPARE(FileModel::formatSize(208923),QLocale().formattedDataSize(208923));
        QCOMPARE(FileModel::formatSize(1024),QLocale().formattedDataSize(1024));
        QCOMPARE(FileModel::formatSize(1024LL*1024*1024),QLocale().formattedDataSize(1024LL*1024*1024));
        QCOMPARE(FileModel::formatSize(-1),QLocale().formattedDataSize(0));
    }

    void dialogProgressUsesTheSharedBarOnlyOnDemand(){
        QWidget host;host.resize(700,500);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        bool cancelled=false;QPointer<AppDialog> dialog=AppDialog::progress(&host,"Transfer","file.bin",[&]{cancelled=true;});
        QVERIFY(dialog);QVERIFY(!dialog->findChild<QWidget *>("dialogTaskProgress"));
        dialog->setProgress(45,100);
        auto *bar=dynamic_cast<TaskProgress *>(dialog->findChild<QWidget *>("dialogTaskProgress"));QVERIFY(bar);
        QCOMPARE(bar->accessibleName(),QString("45%"));QVERIFY(bar->isVisible());
        dialog->setProgress(90,100);QCOMPARE(bar->accessibleName(),QString("90%"));
        QCOMPARE(dialog->findChildren<QWidget *>("dialogTaskProgress").size(),1);
        dialog->finish({});QTRY_VERIFY(!dialog);QVERIFY(!cancelled);
    }
    void wrappedInlineInputKeepsNativeCompositionBeforeSubmitOrCancel(){
        WrappedTextInput input;input.resize(300,80);input.show();QVERIFY(QTest::qWaitForWindowExposed(&input));input.setFocus();
        QSignalSpy accepted(&input,&WrappedTextInput::accepted),cancelled(&input,&WrappedTextInput::cancelled);
        QInputMethodEvent preedit(QString::fromUtf16(u"\u4e2d"),{});QApplication::sendEvent(&input,&preedit);
        QTest::keyClick(&input,Qt::Key_Return);QTest::keyClick(&input,Qt::Key_Escape);QCOMPARE(accepted.size(),0);QCOMPARE(cancelled.size(),0);
        QInputMethodEvent commit;commit.setCommitString(QString::fromUtf16(u"\u4e2d\u6587"));QApplication::sendEvent(&input,&commit);QCOMPARE(input.toPlainText(),QString::fromUtf16(u"\u4e2d\u6587"));
        QTest::keyClick(&input,Qt::Key_Return);QCOMPARE(accepted.size(),1);QTest::keyClick(&input,Qt::Key_Escape);QCOMPARE(cancelled.size(),1);
    }
    void inputVerticalArrowsUseTextBoundaries(){
        TextInput input;input.setText("alpha beta");input.show();QVERIFY(QTest::qWaitForWindowExposed(&input));input.setFocus();
        input.setCursorPosition(5);QTest::keyClick(&input,Qt::Key_Up);QCOMPARE(input.cursorPosition(),0);
        input.setCursorPosition(3);QTest::keyClick(&input,Qt::Key_Down);QCOMPARE(input.cursorPosition(),input.text().size());
        input.setCursorPosition(3);QTest::keyClick(&input,Qt::Key_Up,Qt::ShiftModifier);QCOMPARE(input.selectedText(),QString("alp"));
        NumberInput number;number.setRange(0,9999);number.setValue(1234);number.show();QVERIFY(QTest::qWaitForWindowExposed(&number));
        auto *numeric=dynamic_cast<TextInput *>(number.findChild<QLineEdit *>());QVERIFY(numeric);numeric->setFocus();numeric->setCursorPosition(2);
        QTest::keyClick(numeric,Qt::Key_Up);QCOMPARE(number.value(),1234);QCOMPARE(numeric->cursorPosition(),0);
        number.activateWindow();number.setFocus();QTRY_VERIFY(number.hasFocus());
        auto *actualFocus=QApplication::focusWidget();QVERIFY(actualFocus);QVERIFY(actualFocus==numeric||actualFocus==&number);
        numeric->setCursorPosition(2);QTest::keyClick(actualFocus,Qt::Key_Down);QCOMPARE(number.value(),1234);QCOMPARE(numeric->cursorPosition(),numeric->text().size());
        numeric->setCursorPosition(2);QTest::keyClick(actualFocus,Qt::Key_Up,Qt::ShiftModifier);QCOMPARE(number.value(),1234);QCOMPARE(numeric->selectedText(),QString("12"));
        numeric->setCursorPosition(2);QInputMethodEvent preedit(QString::fromUtf16(u"\u4e2d"),{});QApplication::sendEvent(numeric,&preedit);
        QVERIFY(numeric->property("sharedInputComposing").toBool());QTest::keyClick(actualFocus,Qt::Key_Up);QTest::keyClick(actualFocus,Qt::Key_Down);
        QCOMPARE(number.value(),1234);QVERIFY(numeric->property("sharedInputComposing").toBool());QInputMethodEvent endComposition;QApplication::sendEvent(numeric,&endComposition);
    }
    void wrappedInputVerticalArrowsRespectVisualLines(){
        WrappedTextInput input;input.resize(90,180);input.setPlainText("abcdefghij klmnopqrst uvwxyz\nlast line");input.show();
        QVERIFY(QTest::qWaitForWindowExposed(&input));input.setFocus();
        auto cursor=input.textCursor();cursor.setPosition(3);input.setTextCursor(cursor);
        QTest::keyClick(&input,Qt::Key_Up);QCOMPARE(input.textCursor().position(),0);
        cursor=input.textCursor();cursor.setPosition(input.toPlainText().size()-3);input.setTextCursor(cursor);
        QTest::keyClick(&input,Qt::Key_Down);QCOMPARE(input.textCursor().position(),input.toPlainText().size());
        cursor=input.textCursor();cursor.setPosition(3);input.setTextCursor(cursor);
        QTest::keyClick(&input,Qt::Key_Down);QVERIFY(input.textCursor().position()>3);QVERIFY(input.textCursor().position()<input.toPlainText().size());
        cursor=input.textCursor();cursor.setPosition(2);input.setTextCursor(cursor);
        QTest::keyClick(&input,Qt::Key_Up,Qt::ShiftModifier);QCOMPARE(input.textCursor().selectedText(),QString("ab"));
    }
    void plainInputUsesStableVisualBaseline(){
        const int before=Theme::scalePercent();const bool night=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(before);Theme::setDark(night);});
        for(bool dark:{false,true})for(int scale:{85,100,125,150,200}){
            Theme::setDark(dark);Theme::setScalePercent(scale);
            TextInput plain;NumberInput number;number.setRange(0,9999);number.setValue(1080);
            auto *numeric=dynamic_cast<TextInput *>(number.findChild<QLineEdit *>());QVERIFY(numeric);
            number.resize(Theme::dp(240),Theme::actionHeight());number.show();
            for(auto *field:{&plain,numeric}){
                field->setText(field==&plain?"H1080SS":"1080");field->setReadOnly(true);
                field->resize(Theme::dp(240),Theme::actionHeight());field->show();
                QVERIFY(QTest::qWaitForWindowExposed(field));field->clearFocus();
                const auto image=field->grab().toImage();const qreal dpr=field->devicePixelRatioF();QRect ink;
                for(int y=qCeil(3*dpr);y<image.height()-qCeil(3*dpr);++y)
                  for(int x=qCeil(Theme::dp(12)*dpr);x<qRound(Theme::dp(90)*dpr);++x){
                    const auto pixel=image.pixelColor(x,y),background=image.pixelColor(x,qCeil(3*dpr));
                    if(qAbs(pixel.red()-background.red())+qAbs(pixel.green()-background.green())+qAbs(pixel.blue()-background.blue())>20)
                        ink=ink.united(QRect(x,y,1,1));
                  }
                QVERIFY(!ink.isEmpty());
                QVERIFY2(qAbs((ink.top()+ink.bottom())/2.-(image.height()-1)/2.)<=qMax(1.,dpr),"Plain input cap height must be visually centered");
                const auto margins=field->textMargins();field->setText(field==&plain?"gyp":"1234");
                QCOMPARE(field->textMargins(),margins);
            }
        }
    }
    void passwordDotsUseVisualVerticalCenter_data(){
        QTest::addColumn<bool>("dark");QTest::addColumn<int>("scale");
        for(bool dark:{false,true})for(int scale:{85,100,125,150,200})
            QTest::newRow(qPrintable(QString("%1-%2").arg(dark?"night":"day").arg(scale)))<<dark<<scale;
    }
    void passwordDotsUseVisualVerticalCenter(){
        QFETCH(bool,dark);QFETCH(int,scale);
        const int before=Theme::scalePercent();const bool night=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(before);Theme::setDark(night);});
        {
            Theme::setDark(dark);Theme::setScalePercent(scale);
            TextInput field;field.setEchoMode(QLineEdit::Password);field.setText("password");field.setReadOnly(true);
            field.resize(Theme::dp(240),Theme::actionHeight());field.show();QVERIFY(QTest::qWaitForWindowExposed(&field));field.clearFocus();
            const auto image=field.grab().toImage();const qreal dpr=field.devicePixelRatioF();QRect ink;
            for(int y=qCeil(3*dpr);y<image.height()-qCeil(3*dpr);++y)
              for(int x=qCeil(Theme::dp(12)*dpr);x<qRound(Theme::dp(100)*dpr);++x){
                const auto pixel=image.pixelColor(x,y),background=image.pixelColor(x,qCeil(3*dpr));
                if(qAbs(pixel.red()-background.red())+qAbs(pixel.green()-background.green())+qAbs(pixel.blue()-background.blue())>20)
                    ink=ink.united(QRect(x,y,1,1));
              }
            QVERIFY(!ink.isEmpty());
            const auto glyph=field.fontMetrics().tightBoundingRect(field.displayText().left(1));
            qInfo()<<"password-ink"<<scale<<dark<<ink<<image.height()<<field.fontMetrics().ascent()<<field.fontMetrics().height()<<glyph
                   <<field.fontMetrics().boundingRect(field.text()).height()<<field.textMargins();
            QVERIFY2(qAbs((ink.top()+ink.bottom())/2.-(image.height()-1)/2.)<=qMax(1.,dpr),"Password dots must be visually centered");
        }
    }
    void passwordVisibilityUsesSharedButtonAndPreservesEditing(){
        const int oldScale=Theme::scalePercent();const bool oldDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(oldScale);Theme::setDark(oldDark);});
        for(bool dark:{false,true})for(int scale:{100,150})for(auto direction:{Qt::LeftToRight,Qt::RightToLeft}){
            Theme::setDark(dark);Theme::setScalePercent(scale);
            TextInput field;field.setLayoutDirection(direction);field.setEchoMode(QLineEdit::Password);
            field.setMaxLength(128);field.setText("sample secret");field.resize(Theme::dp(240),Theme::actionHeight());field.show();
            QVERIFY(QTest::qWaitForWindowExposed(&field));QTest::mouseClick(&field,Qt::LeftButton);field.setSelection(8,-5);
            const int cursor=field.cursorPosition(),start=field.selectionStart();const auto selection=field.selectedText();
            auto *button=dynamic_cast<ActionButton *>(field.findChild<QAbstractButton *>("passwordVisibilityButton"));QVERIFY(button);
            QVERIFY(field.rect().contains(button->geometry()));
            const auto margins=field.textMargins();
            QVERIFY((direction==Qt::LeftToRight?margins.right():margins.left())>button->width());
            QSignalSpy changed(&field,&QLineEdit::textChanged),edited(&field,&QLineEdit::textEdited),finished(&field,&QLineEdit::editingFinished);
            QTest::mouseClick(button,Qt::LeftButton);QCOMPARE(field.echoMode(),QLineEdit::Normal);
            QCOMPARE(finished.count(),0);
            QCOMPARE(field.text(),QString("sample secret"));QCOMPARE(field.cursorPosition(),cursor);
            QCOMPARE(field.selectionStart(),start);QCOMPARE(field.selectedText(),selection);
            QTest::keyClick(button,Qt::Key_Space);QCOMPARE(field.echoMode(),QLineEdit::Password);
            QCOMPARE(changed.count(),0);QCOMPARE(edited.count(),0);QCOMPARE(field.maxLength(),128);
            QTest::mouseClick(button,Qt::LeftButton);field.hide();QCOMPARE(field.echoMode(),QLineEdit::Password);
            field.setEchoMode(QLineEdit::Normal);QTRY_VERIFY(!field.findChild<QAbstractButton *>("passwordVisibilityButton"));
            QCOMPARE(field.textMargins().left(),field.textMargins().right());
        }
    }
    void initTestCase(){QVERIFY(m_root.isValid());QVERIFY(RuntimePaths::initialize(m_root.path(),false));}
    void cleanup(){
        RuntimePaths::settings().remove("performance");
        QFile::remove(RuntimePaths::developerKeyFile());
    }
    void developerSystemShadowPreferencePersists(){
#ifndef Q_OS_WIN
        QSKIP("Windows system-shadow developer option");
#else
        auto *policy=PerformancePolicy::instance();QVERIFY(policy->unlock("code"));
        const bool original=policy->systemNativeShadow();
        const auto restore=qScopeGuard([&]{policy->setSystemNativeShadow(original);policy->lock();});
        DeveloperSettings panel;auto *choice=panel.findChild<QCheckBox *>("systemNativeShadowCheckBox");
        if(!choice)QSKIP("Automatic policy already selects system shadow");
        QCOMPARE(choice->isChecked(),original);choice->click();
        QCOMPARE(policy->systemNativeShadow(),!original);
        QCOMPARE(RuntimePaths::settings().value("developer/systemNativeShadow").toBool(),!original);
#endif
    }
    void developerUnlockSharesPasswordRow(){
        const bool dark=Theme::dark;const int scaleBefore=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(scaleBefore);Theme::setDark(dark);});
        QVERIFY(PerformancePolicy::instance()->lock());
        Theme::setDark(false);
        for(int scale:{85,100,150,200}){
            Theme::setScalePercent(scale);
            QWidget host;QVBoxLayout layout(&host);layout.setContentsMargins(40,40,40,40);
            DeveloperSettings panel(&host);layout.addWidget(&panel);
            const auto labels=panel.findChildren<QLabel *>();
            QCOMPARE(labels.size(),2);
            QCOMPARE(labels.last()->objectName(),QString("internalUpdateCodeLabel"));
            QVERIFY(dynamic_cast<Surface *>(&panel));
            for(auto *child:panel.findChildren<QWidget *>())QVERIFY(!dynamic_cast<Surface *>(child));
            for(int width:{360,720}){
                host.resize(width+80,580);host.show();
                auto *input=dynamic_cast<TextInput *>(panel.findChild<QLineEdit *>("developerPasswordInput"));
                auto *button=dynamic_cast<ActionButton *>(panel.findChild<QAbstractButton *>("unlockDeveloperButton"));
                QVERIFY(input);QVERIFY(button);
                QCOMPARE(input->placeholderText(),QString::fromUtf16(u"\u9ed8\u8ba4\u7ef4\u62a4\u53e3\u4ee4\uff1acode"));
                auto *code=panel.findChild<QLineEdit *>("internalUpdateCodeInput");QVERIFY(code);
                QVERIFY(code->mapTo(&panel,QPoint()).y()<input->mapTo(&panel,QPoint()).y());
                QTRY_VERIFY(input->width()>0);
                QVERIFY(qAbs(input->geometry().center().y()-button->geometry().center().y())<=1);
                QVERIFY(button->geometry().left()>input->geometry().right());
                QVERIFY(button->geometry().right()<panel.width());
                auto *shadow=host.findChild<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly);
                QTRY_VERIFY(shadow&&shadow->isVisible());
                QVERIFY(shadow->geometry().contains(panel.geometry()));
            }
        }
    }
    void developerUnlockLockCyclesReleaseRetiredControls(){
        auto *policy=PerformancePolicy::instance();
        const bool dark=Theme::dark;const int scaleBefore=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{policy->lock();Theme::setScalePercent(scaleBefore);Theme::setDark(dark);});
        QVERIFY(policy->lock());Theme::setDark(false);Theme::setScalePercent(100);
        QWidget host;QVBoxLayout layout(&host);layout.setContentsMargins(40,40,40,40);
        auto *panel=new DeveloperSettings(&host);layout.addWidget(panel);
        host.resize(720,580);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QTRY_COMPARE(host.findChildren<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly).size(),1);
        QPointer<QWidget> initialShadow=host.findChild<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly);
        const auto stableObjects=[panel]{qsizetype count=0;for(auto *object:panel->findChildren<QObject *>())if(object->objectName()!="sharedInputOutlineMotion"&&!qobject_cast<QVariantAnimation *>(object))++count;return count;};
        const auto lockedObjects=stableObjects();
        qsizetype unlockedObjects=-1,settledHostObjects=-1;
        QSignalSpy changed(policy,&PerformancePolicy::changed);
        for(int cycle=0;cycle<8;++cycle){
            QPointer<QLineEdit> input=panel->findChild<QLineEdit *>("developerPasswordInput");
            QPointer<QAbstractButton> unlockButton=panel->findChild<QAbstractButton *>("unlockDeveloperButton");
            QPointer<QAction> unlockAction=panel->findChild<QAction *>("unlockDeveloper");
            QVERIFY(input);QVERIFY(dynamic_cast<TextInput *>(input.data()));
            QVERIFY(unlockButton);QVERIFY(dynamic_cast<ActionButton *>(unlockButton.data()));QVERIFY(unlockAction);
            QCOMPARE(unlockAction->parent(),unlockButton.data());
            input->setText("code");
            if(cycle%2)QTest::keyClick(input.data(),Qt::Key_Return);
            else unlockButton->click();
            QVERIFY(policy->unlocked());QCOMPARE(changed.count(),cycle*2+1);
            QTRY_VERIFY(input.isNull()&&unlockButton.isNull()&&unlockAction.isNull());
            if(unlockedObjects<0)unlockedObjects=stableObjects();
            QCOMPARE(stableObjects(),unlockedObjects);
            QPointer<QAbstractButton> lockButton=panel->findChild<QAbstractButton *>("lockDeveloperButton");
            QPointer<QAction> lockAction=panel->findChild<QAction *>("lockDeveloper");
            QPointer<QWidget> profile=panel->findChild<QWidget *>("resourceProfileSelect");
            QVERIFY(lockButton);QVERIFY(dynamic_cast<ActionButton *>(lockButton.data()));QVERIFY(lockAction);QVERIFY(profile);
            auto *title=panel->findChild<QLabel *>("developerSettingsTitle");
            auto *summary=panel->findChild<QLabel *>("effectiveMemoryProfile");
            QVERIFY(title);QVERIFY(summary);
            QVERIFY(!summary->text().contains(QString::fromUtf16(u"\u5f53\u524d\u751f\u6548")));
            QCOMPARE(panel->findChildren<QLabel *>().size(),4);
            auto *updateCode=panel->findChild<QLineEdit *>("internalUpdateCodeInput");
            QVERIFY(updateCode);QVERIFY(dynamic_cast<TextInput *>(updateCode));QCOMPARE(updateCode->maxLength(),6);
            auto *memoryLabel=panel->findChild<QLabel *>("memoryProfileLabel");QVERIFY(memoryLabel);
            auto *codeLabel=panel->findChild<QLabel *>("internalUpdateCodeLabel");QVERIFY(codeLabel);
            const auto margins=panel->contentLayout()->contentsMargins();
            QTRY_COMPARE(lockButton->geometry().right(),panel->width()-margins.right()-1);
            QCOMPARE(memoryLabel->text(),QString::fromUtf16(u"\u5185\u5b58\u6863\u4f4d"));
            QCOMPARE(codeLabel->x(),memoryLabel->x());QCOMPARE(updateCode->x(),profile->x());
            QCOMPARE(updateCode->width(),profile->width());
            QVERIFY(qAbs(codeLabel->geometry().center().y()-updateCode->geometry().center().y())<=1);
            QVERIFY(qAbs(memoryLabel->geometry().center().y()-profile->geometry().center().y())<=1);
            QVERIFY(qAbs(lockButton->geometry().center().y()-title->geometry().center().y())<=1);
            QVERIFY(summary->x()>profile->geometry().right());
            QVERIFY(qAbs(summary->geometry().center().y()-profile->geometry().center().y())<=1);
            auto *automatic=panel->findChild<QCheckBox *>("autoTrimMemoryCheckBox");
            auto *diagnostics=panel->findChild<QCheckBox *>("uiPerformanceDiagnosticsCheckBox");
            QVERIFY(automatic);QVERIFY(diagnostics);
            QCOMPARE(diagnostics->y()-automatic->geometry().bottom()-1,0);
            if(cycle==0){
                const QString directory=qEnvironmentVariable("FRAME_POLISH_CAPTURE_DIR");
                if(!directory.isEmpty()){
                    QVERIFY(QDir().mkpath(directory));
                    QVERIFY(host.grab().save(directory+"/developer-unlocked-day.png"));
                }
            }
            QCOMPARE(lockAction->parent(),lockButton.data());lockButton->click();
            QVERIFY(!policy->unlocked());QCOMPARE(changed.count(),cycle*2+2);
            QTRY_VERIFY(lockButton.isNull()&&lockAction.isNull()&&profile.isNull());
            QCOMPARE(stableObjects(),lockedObjects);
            QCOMPARE(panel->findChildren<QAction *>().size(),2);
            QCOMPARE(panel->findChildren<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly).size(),1);
            QVERIFY(initialShadow);QVERIFY(initialShadow->isVisible());
            // One panel shadow and the two independently aggregated notices.
            QCOMPARE(host.findChildren<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly).size(),3);
            QCOMPARE(host.findChildren<QObject *>("sharedCommandToast",Qt::FindDirectChildrenOnly).size(),2);
            if(cycle>0){
                QCOMPARE(host.findChildren<QLabel *>("sharedToastRepeat").size(),2);
                if(settledHostObjects<0)settledHostObjects=host.findChildren<QObject *>().size();
                QCOMPARE(host.findChildren<QObject *>().size(),settledHostObjects);
            }
        }
        host.hide();QTRY_VERIFY(initialShadow.isNull());
        QTRY_COMPARE(host.findChildren<QObject *>("sharedCommandToast",Qt::FindDirectChildrenOnly).size(),0);
        QTRY_COMPARE(host.findChildren<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly).size(),0);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QTRY_COMPARE(host.findChildren<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly).size(),1);
        QPointer<QWidget> finalShadow=host.findChild<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly);
        QPointer<QLineEdit> finalInput=panel->findChild<QLineEdit *>("developerPasswordInput");
        QPointer<QAbstractButton> finalButton=panel->findChild<QAbstractButton *>("unlockDeveloperButton");
        QPointer<QAction> finalAction=panel->findChild<QAction *>("unlockDeveloper");
        QVERIFY(finalShadow);QVERIFY(finalInput);QVERIFY(finalButton);QVERIFY(finalAction);
        delete panel;
        QVERIFY(finalShadow.isNull());QVERIFY(finalInput.isNull());QVERIFY(finalButton.isNull());QVERIFY(finalAction.isNull());
        QCOMPARE(host.findChildren<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly).size(),0);
    }
    void nativePolicyBoundariesAndAuthorizationPersistence(){
        QCOMPARE(hotMemoryTrimMaximumRearmMb(30),60.);
        QCOMPARE(hotMemoryTrimMaximumRearmMb(50),80.);
        QCOMPARE(hotMemoryTrimNextRearmMb(100,30),60.);
        QCOMPARE(hotMemoryTrimDecision(60,30,59,100001,100000,false),HotMemoryTrimDecision::Trim);
        QCOMPARE(hotMemoryTrimDecision(35,30,38,100001,100000,false),HotMemoryTrimDecision::Cooldown);
        QCOMPARE(hotMemoryTrimDecision(35,30,38,161000,100000,false),HotMemoryTrimDecision::GrowthHysteresis);
        PerformancePolicy owner;QVERIFY(!owner.unlocked());QVERIFY(!owner.setProfile("low-memory"));
        QVERIFY(!owner.unlock("incorrect"));QVERIFY(owner.unlock("code"));
        QVERIFY(owner.setProfile("low-memory"));QCOMPARE(owner.thresholdMb(),30);
        QVERIFY(owner.setAutoTrim(false));
        {PerformancePolicy restored;QVERIFY(restored.unlocked());QCOMPARE(restored.profile(),QString("low-memory"));QVERIFY(!restored.autoTrim());}
        QVERIFY(owner.lock());QVERIFY(!NativeLifecycle::developerKeyPresent(RuntimePaths::developerKeyFile()));
        PerformancePolicy locked;QVERIFY(!locked.unlocked());QCOMPARE(locked.profile(),QString("low-memory"));QVERIFY(!locked.autoTrim());
    }
    void cleanupHonorsTheAutomaticSwitchAndDefersEnabledWorkUntilIdle(){
        int compacted=0,released=0;QObject interaction;
        PerformancePolicy::Backend backend;
        backend.sample=[] {return QVariantMap{{"ws_private",40},{"private",40},{"uss",40},{"private_clean",0}};};
        backend.system=[] {return QVariantMap{};};
        backend.compact=[&]{++compacted;};
        backend.release=[&](bool,bool){++released;return QVariantMap{{"released",true}};};
        PerformancePolicy owner(nullptr,backend);QVERIFY(owner.unlock("code"));QVERIFY(owner.setAutoTrim(false));
        owner.setBusy(&interaction,true);owner.request("page-settled");QCoreApplication::processEvents();
        QCOMPARE(compacted,0);owner.setBusy(&interaction,false);QCoreApplication::processEvents();QCOMPARE(compacted,1);QCOMPARE(released,0);
        QVERIFY(owner.setAutoTrim(true));owner.setBusy(&interaction,true);owner.request("page-settled");QCoreApplication::processEvents();QCOMPARE(compacted,1);
        owner.setBusy(&interaction,false);QTRY_COMPARE(compacted,2);QCOMPARE(released,0);
    }
    void developerDiagnosticsControlsRealFrameRecords(){
        if(qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES"))QSKIP("Explicit frame trace overrides the preference");
        const bool before=Theme::uiDiagnosticsEnabled;
        PerformancePolicy policy;QVERIFY(policy.unlock("code"));QVERIFY(policy.setDiagnostics(false));
        FramelessWindow window;window.resize(500,350);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QStringList records;frameMessages=&records;frameForward=qInstallMessageHandler(captureFrameMessages);
        const auto restore=qScopeGuard([&]{qInstallMessageHandler(frameForward);frameForward=nullptr;frameMessages=nullptr;Theme::uiDiagnosticsEnabled=before;});
        window.update();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QVERIFY(records.isEmpty());
        QVERIFY(policy.setDiagnostics(true));window.update();
        QTRY_VERIFY(!records.filter("widgets-frame ").isEmpty());
        QVERIFY(records.join('\n').contains("content_ms="));QVERIFY(records.join('\n').contains("resize_latency_ms="));
        QVERIFY(policy.setDiagnostics(false));records.clear();
        window.update();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QVERIFY(records.isEmpty());
    }
    void pageSettlementAt15MbOnlyCompactsUnusedAllocations(){
        int compacted=0,released=0;PerformancePolicy::Backend backend;
        backend.sample=[] {return QVariantMap{{"ws_private",15},{"private",15},{"uss",15},{"private_clean",0}};};
        backend.system=[] {return QVariantMap{};};backend.compact=[&]{++compacted;};
        backend.release=[&](bool,bool){++released;return QVariantMap{{"released",true}};};
        PerformancePolicy owner(nullptr,backend);owner.request("page-settled");
        QTRY_COMPARE(compacted,1);
        QCOMPARE(released,0);QCOMPARE(owner.lastCheck().value("outcome").toString(),QString("below-threshold"));
    }
    void linuxIdleHeartbeatEvaluatesAndCleanReclaimHasCooldown(){
#ifndef Q_OS_LINUX
        QSKIP("Linux private-clean reclaim");
#else
        int privateReleases=0,cleanReleases=0;
        const QVariantMap memory{{"private",10.0},{"uss",68.0},{"private_clean",32.0}};
        PerformancePolicy::Backend backend;
        backend.sample=[&]{return memory;};backend.system=[] {return QVariantMap{};};
        backend.totalMemory=[] {return 8192;};backend.compact=[]{};
        backend.release=[&](bool dirty,bool clean){privateReleases+=dirty;cleanReleases+=clean;return QVariantMap{{"released",false},{"completed",true}};};
        ResourceMonitor monitor(nullptr,[&](bool,bool,bool){return QVariantMap{{"memoryDetails",memory}};});
        PerformancePolicy owner(nullptr,backend);owner.start(&monitor);
        QTRY_COMPARE(cleanReleases,1);QCOMPARE(privateReleases,0);
        QCOMPARE(owner.lastCheck().value("reason").toString(),QString("idle-monitor"));
        owner.evaluate(memory,{},"page-settled",1000);QCOMPARE(cleanReleases,1);
        const QVariantMap below{{"private",10.0},{"uss",20.0},{"private_clean",10.0}};
        owner.evaluate(below,{},"page-settled",1001);
        owner.evaluate(memory,{},"page-settled",1002);QCOMPARE(cleanReleases,1);
        owner.evaluate(memory,{},"idle-monitor",65000);QCOMPARE(cleanReleases,1);
        owner.evaluate(memory,{},"system-memory-pressure",1001);QCOMPARE(cleanReleases,2);
        owner.stop();QVERIFY(!monitor.samplingActive());
#endif
    }
    void linuxAllocatorWorkerDoesNotHoldGuiOrDestroyedOwner(){
#ifndef Q_OS_LINUX
        QSKIP("Linux eventfd allocator worker");
#else
        while(allocatorGate.tryAcquire()){}while(allocatorEntered.tryAcquire()){}while(allocatorExited.tryAcquire()){}
        bool mayBlock=false;const auto release=qScopeGuard([&]{if(mayBlock)allocatorGate.release();});
        int completed=0,ticks=0;QTimer heartbeat;heartbeat.setInterval(1);
        connect(&heartbeat,&QTimer::timeout,this,[&]{++ticks;});heartbeat.start();
        auto worker=std::make_unique<LinuxAllocatorCompact>(nullptr,blockedAllocatorForTest);
        mayBlock=true;QVERIFY(worker->start([&](LinuxAllocatorCompact::Receipt){++completed;}));
        QTRY_VERIFY_WITH_TIMEOUT(allocatorEntered.available()>0,5000);QVERIFY(allocatorEntered.tryAcquire());
        QVERIFY(!worker->start([&](LinuxAllocatorCompact::Receipt){++completed;}));
        QTRY_VERIFY_WITH_TIMEOUT(ticks>=3,5000);QCOMPARE(completed,0);
        allocatorGate.release();QTRY_COMPARE_WITH_TIMEOUT(completed,1,5000);QVERIFY(!worker->running());
        QTRY_VERIFY_WITH_TIMEOUT(allocatorExited.available()>0,5000);QVERIFY(allocatorExited.tryAcquire());mayBlock=false;
        mayBlock=true;QVERIFY(worker->start([&](LinuxAllocatorCompact::Receipt){++completed;}));
        QTRY_VERIFY_WITH_TIMEOUT(allocatorEntered.available()>0,5000);QVERIFY(allocatorEntered.tryAcquire());
        QElapsedTimer closeTime;closeTime.start();worker.reset();QVERIFY(closeTime.elapsed()<1000);
        allocatorGate.release();QTRY_VERIFY_WITH_TIMEOUT(allocatorExited.available()>0,5000);QVERIFY(allocatorExited.tryAcquire());mayBlock=false;
        QTest::qWait(20);QCOMPARE(completed,1);
#endif
    }
    void linuxIdleAllocatorWorkerHonorsDisable(){
#ifndef Q_OS_LINUX
        QSKIP("Linux eventfd allocator worker");
#else
        while(allocatorGate.tryAcquire()){}while(allocatorEntered.tryAcquire()){}while(allocatorExited.tryAcquire()){}
        bool mayBlock=false;const auto release=qScopeGuard([&]{if(mayBlock)allocatorGate.release();});
        const QVariantMap memory{{"private",10.0},{"uss",68.0},{"private_clean",0.0},{"allocator_releasable",3.0}};
        int releases=0;PerformancePolicy::Backend backend;backend.sample=[memory]{return memory;};
        backend.system=[] {return QVariantMap{};};backend.totalMemory=[] {return 8192;};
        backend.release=[&](bool,bool){++releases;return QVariantMap{{"completed",true}};};
        backend.nativeCompactOperation=blockedAllocatorForTest;
        ResourceMonitor monitor(nullptr,[memory](bool,bool,bool){return QVariantMap{{"memoryDetails",memory}};});
        PerformancePolicy owner(nullptr,backend);QVERIFY(owner.unlock("code"));QVERIFY(owner.setAutoTrim(true));
        mayBlock=true;owner.start(&monitor);QTRY_VERIFY_WITH_TIMEOUT(allocatorEntered.available()>0,5000);QVERIFY(allocatorEntered.tryAcquire());
        QVERIFY(owner.setAutoTrim(false));allocatorGate.release();QTRY_VERIFY_WITH_TIMEOUT(allocatorExited.available()>0,5000);QVERIFY(allocatorExited.tryAcquire());mayBlock=false;
        QTRY_VERIFY_WITH_TIMEOUT(!monitor.samplingActive(),5000);QTest::qWait(20);QCOMPARE(releases,0);
        owner.stop();
#endif
    }
    void thresholdCleanupPreservesCooldownAndPressureOverride(){
        int released=0;
        const QVariantMap memory{{"ws_private",40},{"private",40},{"uss",40},{"private_clean",0}};
        PerformancePolicy::Backend backend;
        backend.sample=[&]{return memory;};backend.system=[] {return QVariantMap{};};backend.compact=[]{};
        backend.release=[&](bool,bool){++released;return QVariantMap{{"released",true}};};
        PerformancePolicy owner(nullptr,backend);QVERIFY(owner.unlock("code"));QVERIFY(owner.setProfile("low-memory"));
        owner.evaluate(memory,{},"page-settled",100000);QCOMPARE(released,1);
#ifdef Q_OS_WIN
        owner.evaluate(memory,{},"idle-monitor",100001);QCOMPARE(released,1);
        QCOMPARE(owner.lastCheck().value("outcome").toString(),QString("post-trim-rearm"));
#endif
        owner.evaluate(memory,{},"page-settled",115000);QCOMPARE(released,1);
        QCOMPARE(owner.lastCheck().value("outcome").toString(),QString("cooldown"));
        owner.evaluate(memory,{},"system-memory-pressure",115001);QCOMPARE(released,2);
    }
    void publicDialogValidatesInputAndReleasesOverlay(){
        QWidget host;host.resize(650,450);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QString accepted;int calls=0;
        QPointer<AppDialog> dialog=AppDialog::input(&host,"New folder","Name",[&](QString text){accepted=text;++calls;});
        QVERIFY(dialog);QVERIFY(dialog->isVisible());dialog->accept();QCOMPARE(calls,0);
        dialog->editor()->setText("  Folder  ");QTest::keyClick(dialog->editor(),Qt::Key_Return);
        QCOMPARE(accepted,QString("Folder"));QCOMPARE(calls,1);QTRY_VERIFY(dialog.isNull());
        QPointer<AppDialog> cancelled=AppDialog::input(&host,"Cancel","Name",[&](QString){++calls;});
        QTest::keyClick(cancelled->editor(),Qt::Key_Escape);QTRY_VERIFY(cancelled.isNull());QCOMPARE(calls,1);
        QVERIFY(host.findChildren<AppDialog *>().isEmpty());
    }
    void filesCommandsUseSharedDialogAndSuccessToast(){
        FilesPage page;page.resize(950,650);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *table=page.findChild<FileTable *>();QVERIFY(table);
        auto *proxy=qobject_cast<QSortFilterProxyModel *>(table->model());QVERIFY(proxy);
        auto *model=dynamic_cast<FileModel *>(proxy->sourceModel());QVERIFY(model);
        const int count=model->rowCount();
        auto *create=page.findChild<QAction *>("createAction");QVERIFY(create);
        bool chosen=false;
        QTimer::singleShot(0,&page,[&]{
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if(!menu||menu->actions().size()!=2)return;
            auto *folder=menu->actions().last();menu->close();folder->trigger();chosen=true;
        });
        create->trigger();QVERIFY(chosen);
        QPointer<AppDialog> dialog=page.findChild<AppDialog *>();QVERIFY(dialog);
        dialog->editor()->setText("Folder from command");QTest::keyClick(dialog->editor(),Qt::Key_Return);
        QTRY_VERIFY(dialog.isNull());QCOMPARE(model->rowCount(),count+1);
        QCOMPARE(model->entry(count).name,QString("Folder from command"));
        table->selectSourceRow(count);auto *remove=page.findChild<QAction *>("deleteAction");QVERIFY(remove);remove->trigger();
        QCOMPARE(model->rowCount(),count);
        auto *toast=page.findChild<QWidget *>("sharedToastSurface");QVERIFY(toast);
        QCOMPARE(toast->property("toastLevel").toInt(),int(AppToast::Level::Success));
        const auto labels=page.findChildren<QLabel *>("sharedToastText");QCOMPARE(labels.size(),2);
        QVERIFY(std::any_of(labels.cbegin(),labels.cend(),[](const auto *label){return label->text()==QString::fromUtf16(u"\u5df2\u5220\u9664 1 \u9879");}));
    }
    void independentSettingsReusePageAndReleaseOnClose(){
        TemplateWindow host;host.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&host));
        host.showPage(SideNavigation::LayoutPage);
        auto *action=host.findChild<QAction *>("openSettingsWindow");QVERIFY(action);
        QElapsedTimer opening;opening.start();action->trigger();
        const auto constructionNs=opening.nsecsElapsed();
        QPointer<QWidget> child;
        for(auto *window:QApplication::topLevelWidgets())if(window->property("childWindowKey")=="settings")child=window;
        QVERIFY(child);QVERIFY(child->isWindow());QVERIFY(QTest::qWaitForWindowExposed(child));
        auto *caption=dynamic_cast<FramelessWindow *>(child.data())->titleBar();
        QVERIFY(caption->paletteButton->isHidden());QVERIFY(caption->themeButton->isVisible());
        QVERIFY(caption->pinButton->isVisible());QVERIFY(caption->minimizeButton->isVisible());
        QVERIFY(caption->maximizeButton->isVisible());QVERIFY(caption->closeButton->isVisible());
        const auto captions=caption->findChildren<QLabel *>();QCOMPARE(captions.size(),1);
        QVERIFY(captions.first()->isVisible());QCOMPARE(captions.first()->text(),child->windowTitle());
        QVERIFY(!child->findChild<QWidget *>("colorPalettePanel"));
        for(auto *object:child->findChildren<QObject *>())QVERIFY(!dynamic_cast<ColorPalettePopup *>(object));
        qInfo()<<"settings child construction ns"<<constructionNs<<"exposed ns"<<opening.nsecsElapsed();
        QVERIFY(child->findChild<QWidget *>("layoutSettingsPage"));
        action->trigger();int count=0;
        for(auto *window:QApplication::topLevelWidgets())count+=window->property("childWindowKey")=="settings";
        QCOMPARE(count,1);
        auto *slider=child->findChild<QSlider *>("fontScaleSlider");QVERIFY(slider);
        const int scale=Theme::scalePercent();slider->setValue(125);QCOMPARE(Theme::scalePercent(),125);
        auto *mainSlider=host.findChild<QSlider *>("fontScaleSlider");QVERIFY(mainSlider);QCOMPARE(mainSlider->value(),125);
        Theme::setScalePercent(scale);
        const QString captures=qEnvironmentVariable("FRAME_POLISH_CAPTURE_DIR");
        if(!captures.isEmpty()){
            QVERIFY(QDir().mkpath(captures));const bool original=Theme::dark;
            for(bool night:{false,true}){
                Theme::setDark(night);QCoreApplication::processEvents();
                QVERIFY(child->grab().save(QDir(captures).filePath(night?"child-settings-night.png":"child-settings-day.png")));
            }
            Theme::setDark(original);
        }
        child->close();QTRY_VERIFY(child.isNull());
        if(!captures.isEmpty()){
            const bool original=Theme::dark;host.activateWindow();
            for(bool night:{false,true}){
                Theme::setDark(night);host.showPage(SideNavigation::LayoutPage);QCoreApplication::processEvents();
                QVERIFY(host.grab().save(QDir(captures).filePath(night?"settings-night.png":"settings-day.png")));
                QPointer<AppDialog> dialog=AppDialog::input(&host,QString::fromUtf16(u"\u65b0\u5efa\u6587\u4ef6\u5939"),QString::fromUtf16(u"\u540d\u79f0"),[](QString){});
                QCoreApplication::processEvents();
                QVERIFY(host.grab().save(QDir(captures).filePath(night?"dialog-night.png":"dialog-day.png")));
                dialog->close();QTRY_VERIFY(dialog.isNull());host.showPage(SideNavigation::AboutPage);QCoreApplication::processEvents();
                QVERIFY(host.grab().save(QDir(captures).filePath(night?"about-night.png":"about-day.png")));
            }
            Theme::setDark(original);
        }
    }
    void genericChildHostCreatesOnlyRequestedLayoutAndReleasesIt(){
        QWidget owner;owner.resize(650,450);owner.show();QVERIFY(QTest::qWaitForWindowExposed(&owner));
        auto *host=ChildWindowHost::forOwner(&owner);
        QCOMPARE(ChildWindowHost::forOwner(&owner),host);
        int constructions=0;QPointer<QLabel> layout;
        auto factory=[&]() -> QWidget * {++constructions;layout=new QLabel("Independent content");return layout;};
        QElapsedTimer timer;timer.start();
        QPointer<FramelessWindow> first=host->open("generic-example","Example",factory);
        const auto constructionNs=timer.nsecsElapsed();
        QSignalSpy initialFrame(first,&FramelessWindow::resourceSettlementReady);
        QVERIFY(first);QVERIFY(QTest::qWaitForWindowExposed(first));
        QTRY_COMPARE(initialFrame.count(),1);
        qInfo()<<"child host construction ns"<<constructionNs<<"exposed ns"<<timer.nsecsElapsed();
        QCOMPARE(constructions,1);QVERIFY(layout);QVERIFY(layout->isVisible());
        timer.restart();QCOMPARE(host->open("generic-example","Example",factory),first.data());
        qInfo()<<"child host reactivation ns"<<timer.nsecsElapsed();QCOMPARE(constructions,1);
        QCoreApplication::processEvents();QCOMPARE(initialFrame.count(),1);
        auto *nested=ChildWindowHost::forOwner(first);
        QCOMPARE(nested,host);
        RuntimePaths::windowSettings().setValue("child/other-layout/normalGeometry",QRect(50,50,420,320));
        QPointer<FramelessWindow> other=nested->open("other-layout","Other",[]{return new QWidget;},QSize(820,640),QSize(420,320),true);
        QVERIFY(other&&other->width()>420&&other->height()>320);
        QVERIFY(other);QVERIFY(other!=first);QVERIFY(layout);
        first->close();QTRY_VERIFY(first.isNull());QVERIFY(layout.isNull());
        QCOMPARE(host->windowCount(),1);
        for(int i=0;i<8;++i){
            QPointer<FramelessWindow> cycle=host->open(QString("generic-%1").arg(i),"Example",factory);
            QVERIFY(cycle);cycle->close();QTRY_VERIFY(cycle.isNull());QVERIFY(layout.isNull());
            QCOMPARE(host->windowCount(),1);
        }
        QCOMPARE(constructions,9);
        QPointer<FramelessWindow> retiring=host->open("replace-before-delete","Example",factory);retiring->close();
        QPointer<FramelessWindow> replacement=host->open("replace-before-delete","Example",factory);
        QVERIFY(replacement);QVERIFY(replacement!=retiring);QTRY_VERIFY(retiring.isNull());
        QCOMPARE(host->open("replace-before-delete","Example",factory),replacement.data());
        QCOMPARE(constructions,11);QCOMPARE(host->windowCount(),2);
        owner.close();QTRY_VERIFY(other.isNull());QTRY_VERIFY(replacement.isNull());QCOMPARE(host->windowCount(),0);
    }
    void independentChildDoesNotJoinOwnerActivationGroup(){
        QWidget owner;owner.resize(650,450);owner.show();QVERIFY(QTest::qWaitForWindowExposed(&owner));auto *host=ChildWindowHost::forOwner(&owner);
        QPointer<FramelessWindow> child=host->open("activation-independent","Independent",[]{return new QWidget;});QVERIFY(child);QVERIFY(QTest::qWaitForWindowExposed(child));
        QVERIFY(child->windowHandle());QVERIFY(!child->windowHandle()->transientParent());
        QVERIFY(!child->windowHandle()->property("parentWindow").value<QObject *>());
#ifdef Q_OS_WIN
        const auto hwnd=reinterpret_cast<HWND>(child->winId());QCOMPARE(GetWindow(hwnd,GW_OWNER),HWND(nullptr));
        QWidget intervening;intervening.resize(250,200);intervening.show();QVERIFY(QTest::qWaitForWindowExposed(&intervening));
        const auto other=reinterpret_cast<HWND>(intervening.winId()),parent=reinterpret_cast<HWND>(owner.winId());
        const UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE;
        QVERIFY(SetWindowPos(hwnd,HWND_BOTTOM,0,0,0,0,flags));QVERIFY(SetWindowPos(other,HWND_TOP,0,0,0,0,flags));
        owner.raise();owner.activateWindow();QCoreApplication::processEvents();
        bool sawParent=false,sawOther=false,sawChild=false;for(auto current=GetTopWindow(nullptr);current;current=GetWindow(current,GW_HWNDNEXT)){
            if(current==parent)sawParent=true;if(current==other){QVERIFY(sawParent);sawOther=true;}if(current==hwnd){sawChild=true;break;}}
        QVERIFY(sawParent&&sawChild&&sawOther);QVERIFY(GetWindow(parent,GW_OWNER)==nullptr);
#endif
        owner.close();QTRY_VERIFY(child.isNull());
    }
    void childContentAndShellShareFirstPaintWithoutSizeJump_data(){
        QTest::addColumn<bool>("settings");QTest::addColumn<int>("scale");
        QTest::newRow("generic-100")<<false<<100;
        QTest::newRow("settings-100")<<true<<100;
        QTest::newRow("settings-200")<<true<<200;
    }
    void unmappedUpdateIsNotASettledFrame(){
        FramelessWindow window;QSignalSpy ready(&window,&FramelessWindow::resourceSettlementReady);
        window.requestResourceSettlement();QEvent update(QEvent::UpdateRequest);
        QCoreApplication::sendEvent(&window,&update);QCoreApplication::processEvents();
        QCOMPARE(ready.count(),0);
        window.resize(600,400);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_COMPARE(ready.count(),1);
    }
    void childContentAndShellShareFirstPaintWithoutSizeJump(){
        QFETCH(bool,settings);QFETCH(int,scale);
        const int previous=Theme::scalePercent();Theme::setScalePercent(scale);
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        QWidget owner;owner.resize(650,450);owner.show();QVERIFY(QTest::qWaitForWindowExposed(&owner));
        auto *host=ChildWindowHost::forOwner(&owner);FirstFrameProbe probe;
        probe.key="atomic-first-frame";qApp->installEventFilter(&probe);
        QPointer<FramelessWindow> child=host->open("atomic-first-frame","First frame",[&]{
            if(settings){auto *content=new LayoutSettingsPage;probe.content=content;return static_cast<QWidget *>(content);}
            auto *content=new QWidget;auto *layout=new QVBoxLayout(content);
            auto *label=new QLabel(QString("Wrapped content ").repeated(30),content);label->setWordWrap(true);layout->addWidget(label);
            probe.content=content;
            return content;
        });
        QVERIFY(child);QCOMPARE(probe.root,child.data());QVERIFY(probe.contentReadyAtShow);
        // open() is synchronous: content exists before any event-loop paint is allowed.
        QVERIFY(probe.content->isVisible());QVERIFY(probe.content->testAttribute(Qt::WA_WState_Polished));
        const QSize requested=child->size();
        QVERIFY(QTest::qWaitForWindowExposed(child));
        QTRY_VERIFY(probe.rootPaintUpdate>=0);QTRY_VERIFY(probe.contentPaintUpdate>=0);
        QCOMPARE(probe.contentPaintUpdate,probe.rootPaintUpdate);
        QCOMPARE(probe.firstSize,requested);
        QTest::qWait(100);QVERIFY(!probe.resizedAfterPaint);QCOMPARE(child->size(),requested);
        child->close();QTRY_VERIFY(child.isNull());qApp->removeEventFilter(&probe);
    }
    void firstWindowIsCenteredWithoutMovingRestoredGeometry(){
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QRect available=window.screen()->availableGeometry();
        QTRY_VERIFY((window.geometry().center()-available.center()).manhattanLength()<=2);
        const QRect saved(50,60,800,500);
        RuntimePaths::windowSettings().setValue("center-test/normalGeometry",saved);
        TemplateWindow restored;restored.setStateKey("center-test");restored.showSavedState();
        QTRY_COMPARE(restored.geometry(),saved);
    }
    void notificationsAreLeveledSelectableAndBounded(){
        QWidget host;host.resize(500,300);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        int count=0;
        for(auto level:{AppToast::Level::Normal,AppToast::Level::Success,AppToast::Level::Warning,AppToast::Level::Error}){
            AppToast::show(&host,"\u901a\u77e5",level);
            ++count;QCOMPARE(host.findChildren<QObject *>("sharedCommandToast").size(),qMin(count,3));
            const auto surfaces=host.findChildren<QWidget *>("sharedToastSurface");
            if(count<=3)QCOMPARE(surfaces.last()->property("toastLevel").toInt(),int(level));
            for(auto *label:host.findChildren<QLabel *>("sharedToastText"))QVERIFY(label->textInteractionFlags()&Qt::TextSelectableByMouse);
        }
        auto *stack=host.findChild<QObject *>("sharedToastStack");QVERIFY(stack);QCOMPARE(stack->property("pendingCount").toInt(),1);
        delete host.findChild<QObject *>("sharedCommandToast");
        QCOMPARE(stack->property("pendingCount").toInt(),0);
        QCOMPARE(host.findChildren<QWidget *>("sharedToastSurface").last()->property("toastLevel").toInt(),int(AppToast::Level::Error));
    }
    void developerInternalCodePersistsAndClearsThroughSharedOwner(){
        auto *policy=PerformancePolicy::instance();QVERIFY(policy->lock());
        auto *updates=UpdateProtocol::UpdateController::instance();QVERIFY(updates->setInternalCode(""));
        DeveloperSettings panel;panel.resize(650,350);panel.show();
        auto *input=panel.findChild<QLineEdit *>("internalUpdateCodeInput");QVERIFY(input);
        input->setText("012345");QVERIFY(QMetaObject::invokeMethod(input,"editingFinished"));
        QCOMPARE(updates->internalCode(),QString("012345"));
        QCOMPARE(RuntimePaths::settings().value("update/internalCode").toString(),QString("012345"));
        QVERIFY(!updates->setInternalCode("123"));QCOMPARE(updates->internalCode(),QString("012345"));
        input->clear();QVERIFY(QMetaObject::invokeMethod(input,"editingFinished"));QVERIFY(updates->internalCode().isEmpty());
        QVERIFY(RuntimePaths::settings().value("update/internalCode").toString().isEmpty());
        QVERIFY(policy->lock());
    }
    void developerFieldsKeepEqualCompactWidthsAcrossScaleChanges(){
        const int previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        auto *policy=PerformancePolicy::instance();QVERIFY(policy->unlock("code"));
        DeveloperSettings panel;panel.resize(1100,650);panel.show();
        auto *code=panel.findChild<QLineEdit *>("internalUpdateCodeInput");
        auto *choice=panel.findChild<QComboBox *>("resourceProfileSelect");QVERIFY(code);QVERIFY(choice);
        for(int scale:{85,100,150,200}){
            Theme::setScalePercent(scale);QCOMPARE(code->width(),choice->width());
            int longest=0;for(int i=0;i<choice->count();++i)longest=qMax(longest,choice->fontMetrics().horizontalAdvance(choice->itemText(i)));
            const int extra=choice->width()-longest;
            QVERIFY(extra>=Theme::dp(40));QVERIFY(extra<=Theme::dp(48));
            QVERIFY(code->width()>code->fontMetrics().horizontalAdvance(code->placeholderText())+code->textMargins().left()+code->textMargins().right());
        }
        QVERIFY(choice->itemData(0,Qt::ToolTipRole).toString().contains("4 GB"));
        QVERIFY(choice->itemData(1,Qt::ToolTipRole).toString().contains("50 MB"));
        QVERIFY(choice->itemData(2,Qt::ToolTipRole).toString().contains("30 MB"));
        QVERIFY(policy->lock());
    }
    void pendingCommandsKeepTheirFirstFrameWithoutBecomingExecutable(){
        QAction action("Command");ActionButton::setCommandPending(&action,true);action.setEnabled(false);
        ActionButton button(&action,"more",180);button.show();QVERIFY(QTest::qWaitForWindowExposed(&button));
        QSignalSpy invoked(&action,&QAction::triggered);
        const auto pending=button.dragPreview().toImage();
        QTest::mouseClick(&button,Qt::LeftButton);QCOMPARE(invoked.size(),0);
        QVERIFY(button.commandPending());ActionButton::setCommandPending(&action,false);action.setEnabled(true);QVERIFY(!button.commandPending());
        const auto available=button.dragPreview().toImage();
        QCOMPARE(pending,available);
        QVERIFY(!button.labelRevealOnHover());QVERIFY(!button.findChild<QObject *>("hoverLabelReveal"));
        action.setEnabled(false);QVERIFY(button.dragPreview().toImage()!=available);
    }
    void popupDismissalKeepsPointerHighlight(){
        QWidget host;host.resize(400,200);
        QAction action("Command",&host);ActionButton button(&action,{},0,&host);
        button.move(20,20);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QTest::mouseMove(host.windowHandle(),button.mapTo(&host,button.rect().center()));
        QTRY_VERIFY(PopupSurface::pointerOver(&button));
        button.setAttribute(Qt::WA_UnderMouse,false);
        button.setPopupActive(true);
        const QImage active=button.grab().toImage();
        button.setPopupActive(false);
        QVERIFY2(button.underMouse(),"Closing a popup must reconcile hover before repaint, not wait for replay/Enter");
        QCOMPARE(button.grab().toImage(),active);
    }
    void aboutCardFitsCollapsedAndExpandedText(){
        AboutPage page;page.resize(900,700);page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *notes=dynamic_cast<ReleaseNotesView *>(page.findChild<QWidget *>("aboutChangelog"));QVERIFY(notes);
        notes->setMarkdownText("## v1 (2026-10-20)\n\nA short update.\n\n## v0 (2026-10-19)\n\nEarlier update.");
        QCoreApplication::processEvents();
        QVERIFY(notes->height()<250);
        const int collapsed=notes->height();notes->toggleSection(0);
        QTRY_VERIFY(notes->height()>collapsed);
        notes->toggleSection(0);QTRY_COMPARE(notes->height(),collapsed);
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FeatureControlsTest)
#include "feature_controls_test.moc"
