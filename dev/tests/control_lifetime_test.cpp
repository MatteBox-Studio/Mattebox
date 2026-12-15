#include <QtTest>
#include <QContextMenuEvent>
#include <QClipboard>
#include <QLabel>
#include <QLayout>
#include <QHeaderView>
#include <QStyledItemDelegate>
#include "helpers/disclosure_row_marker.h"
#include "helpers/fade_composition_probe.h"
#include "helpers/adjustment_wheel_probe.h"
#include <QTreeView>
#include <QtWidgets/private/qtreeview_p.h>
#include <QtCore/private/qobject_p.h>
#include "ui/controls/file_browser.h"
#include "ui/models/file_model.h"
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTimer>
#include <QEnterEvent>
#include <QHelpEvent>
#include <cmath>
#include <algorithm>
#include "runtime/runtime_paths.h"
#include "windowing/frameless_window.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/action_button.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/menu_list.h"
#include "ui/controls/app_toast.h"
#include "ui/controls/option_select.h"
#include "ui/controls/scale_slider.h"
#include "ui/controls/number_input.h"
#include "ui/controls/proxy_settings.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/file_viewport_fade.h"
#include "ui/controls/settings_commit.h"
#include "runtime/proxy_settings.h"
#include "ui/controls/app_tool_tip.h"
#include "ui/controls/text_input.h"
#include "helpers/text_drag_boundary_probe.h"
#include "ui/controls/check_box.h"
#include "ui/controls/popup_surface.h"
#include "ui/controls/pointer_input.h"
#include "ui/controls/smooth_scroll.h"
#include "ui/controls/side_navigation.h"
#include "ui/theme/theme.h"
#include "ui/theme/localized_text.h"
#include "ui/theme/icons.h"
#include "ui/controls/icon_gallery.h"
#include "ui/controls/color_wheel.h"
#include "ui/theme/raster_icons.h"
#include "ui/controls/wrap_layout.h"
#include "ui/controls/wrapped_text_input.h"
#include "ui/controls/markdown_view.h"
#include "ui/controls/release_notes_view.h"
#include "ui/controls/selectable_label.h"
#include "ui/pages/component_library_page.h"
#include "ui/pages/layout_settings_page.h"
#include "helpers/interactive_geometry.h"
#include <memory>
#include <QDir>
#include <QPainter>
#include <QVBoxLayout>
#include <QMouseEvent>
#include <QWindow>
#include <QElapsedTimer>
#include "ui/controls/color_palette_popup.h"
#include "ui/theme/theme_appearance.h"

class ControlLifetimeTest final : public QObject {
    Q_OBJECT
    QTemporaryDir m_root;
    static QMenu *menuOf(QWidget *owner){
        for(auto *menu:owner->findChildren<QMenu *>())
            if(dynamic_cast<AppMenu *>(menu))return menu;
        return nullptr;
    }
private slots:
    void menuShadowPressDismissesWithoutInvokingCommands(){
        QWidget host;host.resize(400,300);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        for(const auto button:{Qt::LeftButton,Qt::RightButton}){
            AppMenu menu(&host);auto *action=menu.addAction("Command");QSignalSpy invoked(action,&QAction::triggered);
            menu.popup(host.mapToGlobal(QPoint(40,40)));QVERIFY(QTest::qWaitForWindowExposed(&menu));
            const QPoint shadow(menu.bodyRect().left()-1,menu.bodyRect().center().y());
            QVERIFY(menu.rect().contains(shadow));QVERIFY(!menu.bodyRect().contains(shadow));
            QTest::mousePress(&menu,button,Qt::NoModifier,shadow);QVERIFY(!menu.isVisible());QCOMPARE(invoked.size(),0);
        }
    }
    void fileTreeEnablesNativeDisclosureAnimation(){
        QStandardItemModel model;auto *parent=new QStandardItem("Parent");parent->appendRow(new QStandardItem("Child"));model.appendRow(parent);
        FileTree tree(&model);tree.resize(500,300);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
        QVERIFY(tree.isAnimated());QCOMPARE(tree.disclosureAnimationDuration(),60);
        const auto index=model.index(0,0);tree.setExpanded(index,true);QVERIFY(tree.isExpanded(index));
        tree.setExpanded(index,false);QVERIFY(!tree.isExpanded(index));
    }
    void stationaryFadeMasksKeepGeometryAndNeverProjectRows(){
        QStandardItemModel model;model.setProperty("fileNameColumn",0);for(int i=0;i<100;++i)model.appendRow(new QStandardItem(QString::number(i)));
        FileTree tree(&model);tree.resize(500,400);QWidget footer;footer.resize(500,48);
        FileViewportFade::bindFooter(&footer,&tree);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
        auto *top=tree.findChild<QWidget *>("fileViewportFadeTop",Qt::FindDirectChildrenOnly);
        auto *bottom=tree.findChild<QWidget *>("fileViewportFadeBottom",Qt::FindDirectChildrenOnly);QVERIFY(top&&bottom);
        QVERIFY(top->testAttribute(Qt::WA_TransparentForMouseEvents));QVERIFY(bottom->testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(top->parentWidget(),&tree);QCOMPARE(bottom->parentWidget(),&tree);QVERIFY(!tree.findChild<QWidget *>("fileFooterBackdrop"));
        const auto a=top->geometry(),b=bottom->geometry();auto *bar=tree.verticalScrollBar();QTRY_VERIFY(bar->maximum()>0);
        bar->setValue(bar->maximum()/2);QCoreApplication::processEvents();QVERIFY(top->isVisible()&&bottom->isVisible());
        QCOMPARE(top->geometry(),a);QCOMPARE(bottom->geometry(),b);QCOMPARE(bottom->height(),footer.height());
        bar->setValue(bar->minimum());QVERIFY(!top->isVisible());bar->setValue(bar->maximum());QVERIFY(!bottom->isVisible());
    }
    void fileFadeCompositesItsBackgroundBeforeOpacity(){verifyFileFadeBackgroundComposition();}
    void scrollingDoesNotFadeTheInteriorOfTheOriginalList(){
        // At the old viewport boundary the row was fully visible. Only the
        // part continuing behind the header/footer was gradually attenuated.
        QStandardItemModel model;model.setProperty("fileNameColumn",0);
        for(int i=0;i<100;++i)model.appendRow(new QStandardItem(QString::number(i)));
        FileTree tree(&model);tree.resize(500,400);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
        auto *bar=tree.verticalScrollBar();QTRY_VERIFY(bar->maximum()>2);
        bar->setValue(1);QCoreApplication::processEvents();
        auto *mask=tree.findChild<QWidget *>("fileViewportFadeTop",Qt::FindDirectChildrenOnly);QVERIFY(mask);
        const auto *header=tree.header();
        QCOMPARE(mask->mapToGlobal(QPoint(0,mask->height())).y(),header->mapToGlobal(QPoint(0,header->height())).y());
        const auto edge=header->mapToGlobal(QPoint(0,header->height())).y();
        QCOMPARE(tree.viewport()->mapToGlobal(QPoint()).y(),edge-1);
        const int bottom=tree.mapToGlobal(tree.contentsRect().bottomLeft()).y();
        QCOMPARE(tree.viewport()->mapToGlobal(tree.viewport()->rect().bottomLeft()).y(),bottom);
        bar->setValue(header->height());QCoreApplication::processEvents();
        QCOMPARE(tree.viewport()->mapToGlobal(QPoint()).y(),edge-header->height());
        QCOMPARE(header->mapToGlobal(QPoint(0,header->height())).y(),edge);
        QCOMPARE(tree.viewport()->mapToGlobal(tree.viewport()->rect().bottomLeft()).y(),bottom);
    }
    void realRowsFadeContinuouslyAcrossFooter(){
        class SolidRows final:public QStyledItemDelegate {
        public:
            using QStyledItemDelegate::QStyledItemDelegate;
            void paint(QPainter *p,const QStyleOptionViewItem &option,const QModelIndex &)const override{p->fillRect(option.rect,Qt::magenta);}
        };
        FileModel model;for(int i=0;i<100;++i)model.addFolder(QString::number(i));
        FileBrowser browser(&model);browser.resize(900,500);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        for(auto mode:{FileBrowser::Mode::Tree,FileBrowser::Mode::Details}){
            browser.setMode(mode);auto *view=browser.activeView();view->setItemDelegate(new SolidRows(view));
            auto *bar=view->verticalScrollBar();QTRY_VERIFY(bar->maximum()>100);bar->setValue(bar->maximum()/2);
            auto *band=view->findChild<QWidget *>("fileViewportFadeBottom");QVERIFY(band);
            QTRY_VERIFY((bar->setValue(bar->maximum()/2),band->isVisible()));
            const QPoint origin=band->mapTo(&browser,QPoint());const int height=band->height();QVERIFY(height>=browser.footer()->height());
            QTRY_COMPARE(bar->mapTo(&browser,bar->rect().bottomLeft()).y(),origin.y()-1);
            const auto frame=browser.grab().toImage();const auto dpr=frame.devicePixelRatio();
            if(qEnvironmentVariableIsSet("FRAME_CHROME_EVIDENCE_DIR")){auto pos=band->mapToGlobal(QPoint(300,height/2));qInfo()<<"fade-probe"<<int(mode)<<view->viewport()->geometry()<<view->viewport()->mapFromGlobal(pos)<<view->indexAt(view->viewport()->mapFromGlobal(pos))<<browser.childAt(browser.mapFromGlobal(pos));}
            if(qEnvironmentVariableIsSet("FRAME_CHROME_EVIDENCE_DIR"))frame.save(QDir(qEnvironmentVariable("FRAME_CHROME_EVIDENCE_DIR")).filePath(QString("footer-%1.png").arg(int(mode))));
            const auto ink=[&](int y){const auto c=frame.pixelColor(qRound((origin.x()+300)*dpr),qRound((origin.y()+y)*dpr));return c.red()-c.green();};
            QVERIFY2(ink(1)>180,"Real row pixels must reach the transparent start of the footer");
            QVERIFY2(ink(height/2)>15&&ink(height/2)<150,qPrintable(QString("mode %1 band %2 y %3 viewport %4 scroll %5/%6 ink %7/%8/%9").arg(int(mode)).arg(height).arg(origin.y()).arg(view->viewport()->height()).arg(bar->value()).arg(bar->maximum()).arg(ink(1)).arg(ink(height/2)).arg(ink(height-2))));
            QVERIFY2(ink(height-2)<15,"Row must dissolve into card at the far edge");
            const auto last=view->model()->index(view->model()->rowCount(view->rootIndex())-1,view->property("fileNameColumn").toInt(),view->rootIndex());
            // Finish the jump to the end (including any posted table layout)
            // before exercising two adjacent values of the settled range.
            bar->setValue(bar->maximum());QCoreApplication::processEvents();
            int penultimate=0;
            for(const int remaining:{1,0}){
                bar->setValue(bar->maximum()-remaining);
                QCoreApplication::processEvents();
                const int lastPixel=view->viewport()->mapTo(&browser,view->visualRect(last).bottomLeft()).y();
                QCOMPARE(bar->mapTo(&browser,bar->rect().bottomLeft()).y(),origin.y()-1);
                qInfo()<<"footer-endpoint"<<int(mode)<<remaining<<bar->value()<<bar->maximum()<<lastPixel<<origin.y();
                if(remaining)penultimate=lastPixel;
                else {
                    QCOMPARE(penultimate-lastPixel,1);
                    // A table's native grid may own the single pixel below its cell.
                    QVERIFY(lastPixel<origin.y()&&origin.y()-lastPixel<=2);
                }
            }
        }
    }
    void realRowsFadeContinuouslyAcrossHeader(){
        class SolidRows final:public QStyledItemDelegate {public:using QStyledItemDelegate::QStyledItemDelegate;
            void paint(QPainter *p,const QStyleOptionViewItem &o,const QModelIndex &)const override{p->fillRect(o.rect,Qt::magenta);}};
        FileModel model;for(int i=0;i<100;++i)model.addFolder(QString::number(i));
        FileBrowser browser(&model);browser.resize(900,500);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        for(auto mode:{FileBrowser::Mode::Tree,FileBrowser::Mode::Details}){
            browser.setMode(mode);auto *view=browser.activeView();view->setItemDelegate(new SolidRows(view));auto *bar=view->verticalScrollBar();QTRY_VERIFY(bar->maximum()>100);
            bar->setValue(bar->maximum()/2);QCoreApplication::processEvents();auto *band=view->findChild<QWidget *>("fileViewportFadeTop");QVERIFY(band&&band->isVisible());
            const auto origin=band->mapTo(&browser,QPoint());const auto frame=browser.grab().toImage();const qreal dpr=frame.devicePixelRatio();
            const auto ink=[&](int y){const auto c=frame.pixelColor(qRound((origin.x()+300)*dpr),qRound((origin.y()+y)*dpr));return c.red()-c.green();};
            const int h=band->height();QVERIFY(h>8);qInfo()<<"header-fade"<<int(mode)<<h<<ink(1)<<ink(h/4)<<ink(h/2)<<ink(3*h/4)<<ink(h-2);
            QVERIFY2(ink(h/2)>15&&ink(h/2)<150,"Header must contain attenuated real row pixels");
            QVERIFY2(ink(h-2)>180,"The list edge must reach the transparent fade boundary");
        }
    }
    void headerFadeNearStartTracksRealRows(){
        class SolidRows final:public QStyledItemDelegate {public:using QStyledItemDelegate::QStyledItemDelegate;
            void paint(QPainter *p,const QStyleOptionViewItem &o,const QModelIndex &)const override{p->fillRect(o.rect,Qt::magenta);}};
        FileModel model;for(int i=0;i<100;++i)model.addFolder(QString::number(i));
        FileBrowser browser(&model);browser.resize(900,500);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        for(auto mode:{FileBrowser::Mode::Tree,FileBrowser::Mode::Details}){
            browser.setMode(mode);auto *view=browser.activeView();view->setItemDelegate(new SolidRows(view));auto *bar=view->verticalScrollBar();QTRY_VERIFY(bar->maximum()>100);
            auto *band=view->findChild<QWidget *>("fileViewportFadeTop");QVERIFY(band);const int height=band->height();QVERIFY(height>8);
            for(int scroll:{1,2,4,8,12,height/2,height-2,height,height+2}){
                bar->setValue(scroll);QCoreApplication::processEvents();const auto origin=band->mapTo(&browser,QPoint());const auto frame=browser.grab().toImage();const auto dpr=frame.devicePixelRatio();
                const auto ink=[&](int y){const auto c=frame.pixelColor(qRound((origin.x()+300)*dpr),qRound((origin.y()+y)*dpr));return c.red()-c.green();};
                const int boundary=height-qMin(height,scroll);const int above=qMax(0,boundary-1);const int below=qMin(height-1,boundary+1);
                qInfo()<<"header-start"<<int(mode)<<scroll<<height<<boundary<<ink(above)<<ink(below);
                if(scroll>=4&&boundary>2&&below<height-1)QVERIFY2(qAbs(ink(above)-ink(below))<35,"Near-start fade must not expose a hard viewport edge");
            }
        }
    }
    void treeDisclosureSnapshotUsesViewportPixelScale(){
        QStandardItemModel model;model.setProperty("fileNameColumn",0);
        auto *parent=new QStandardItem("Parent");parent->appendRow(new QStandardItem("Child"));
        model.appendRow(parent);model.appendRow(new QStandardItem("Sibling"));
        FileTree tree(&model);tree.resize(501,351);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
        auto *state=static_cast<QTreeViewPrivate *>(QObjectPrivate::get(&tree));
        tree.setExpanded(model.index(0,0),true);
        QVERIFY(tree.disclosureAnimationRunning());
        const auto &motion=state->animatedOperation;
        QVERIFY(!motion.before.isNull());QVERIFY(!motion.after.isNull());
        QCOMPARE(motion.before.devicePixelRatio(),tree.viewport()->devicePixelRatioF());
        QCOMPARE(motion.after.devicePixelRatio(),tree.viewport()->devicePixelRatioF());
        QCOMPARE(motion.before.width(),qRound(tree.viewport()->width()*tree.viewport()->devicePixelRatioF()));
        QCOMPARE(motion.after.width(),motion.before.width());
    }
    void treeDisclosureSiblingPixelsRemainStable(){
        QStandardItemModel model;model.setProperty("fileNameColumn",0);
        auto *parent=new QStandardItem("Parent");parent->appendRow(new QStandardItem("Child"));
        model.appendRow(parent);model.appendRow(new QStandardItem("Sibling pixel stability"));
        FileTree tree(&model);tree.resize(501,351);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
        const auto sibling=model.index(1,0);const auto beforeRect=tree.visualRect(sibling);
        const auto before=tree.viewport()->grab().toImage();
        auto *state=static_cast<QTreeViewPrivate *>(QObjectPrivate::get(&tree));
        tree.setExpanded(model.index(0,0),true);QVERIFY(tree.disclosureAnimationRunning());
        auto &motion=state->animatedOperation;motion.pause();motion.setCurrentTime(0);motion.resume();
        const auto image=tree.viewport()->grab().toImage();
        const qreal dpr=tree.viewport()->devicePixelRatioF();
        const int start=state->animatedOperation.startValue().toInt();
        const int y=qRound(beforeRect.center().y()*dpr),referenceY=y;
        QVERIFY(y>=0&&y<image.height());
        int best=INT_MAX,bestOffset=0,bestY=0;
        for(int dy=-3;dy<=3;++dy)for(int dx=-3;dx<=3;++dx){
            if(y+dy<0||y+dy>=image.height())continue;int different=0;
            for(int x=4;x<qMin(image.width(),before.width())-4;++x){
                const QColor a=image.pixelColor(x+dx,y+dy),b=before.pixelColor(x,referenceY);
                different+=qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());
            }
            if(different<best){best=different;bestOffset=dx;bestY=dy;}
        }
        QCOMPARE(bestOffset,0);QCOMPARE(bestY,0);
    }
    void treeDisclosureKeepsFollowingRowsVisible(){
        DisclosureRowMarker marker;
        QStandardItemModel model;model.setProperty("fileNameColumn",0);
        auto *parent=new QStandardItem("A");parent->appendRow(new QStandardItem(""));model.appendRow(parent);
        for(const auto &label:{"B","C","D"})model.appendRow(new QStandardItem(label));
        FileTree tree(&model);tree.setItemDelegate(&marker);tree.resize(500,350);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
        auto &motion=static_cast<QTreeViewPrivate *>(QObjectPrivate::get(&tree))->animatedOperation;
        for(bool expand:{true,false}){
            tree.setExpanded(parent->index(),expand);QVERIFY(tree.disclosureAnimationRunning());
            const auto verifyRows=[&]{
                const auto frame=tree.viewport()->grab().toImage();int runs=0;bool marked=false;
                const int x=qRound(tree.visualRect(model.index(1,0)).center().x()*frame.devicePixelRatio());
                for(int y=0;y<frame.height();++y){const bool now=frame.pixelColor(x,y)==DisclosureRowMarker::color();if(now&&!marked)++runs;marked=now;}
                QCOMPARE(runs,3);
            };
            for(int t:{1,15,30,45,59}){motion.setCurrentTime(expand?t:60-t);verifyRows();}
            // A missing capture and a zero-height disclosure must both keep
            // ordinary siblings visible while the animation clock is running.
            motion.before=QPixmap();verifyRows();motion.setEndValue(motion.startValue());verifyRows();
            QTest::qWait(80);
        }
    }
    void treeDisclosureProjectionMatchesNativeAnimationFrame(){
        QStandardItemModel model;model.setProperty("fileNameColumn",0);auto *parent=new QStandardItem("Parent");
        for(int i=0;i<25;++i)parent->appendRow(new QStandardItem(QString("Child %1").arg(i)));
        model.appendRow(parent);model.appendRow(new QStandardItem("Sibling"));
        FileTree tree(&model);tree.resize(500,350);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
        const auto parentIndex=model.index(0,0);const int start=tree.visualRect(parentIndex).bottom()+1;
        const int viewHeight=tree.viewport()->height(),width=tree.viewport()->width();
        const QList<QRect> bands{QRect(0,start,width,qMin(35,viewHeight-start)),QRect(0,viewHeight-35,width,35)};
        const qreal dpr=tree.viewport()->devicePixelRatioF();
        for(bool expand:{true,false}){
            tree.setExpanded(parentIndex,expand);QCOMPARE(tree.isExpanded(parentIndex),expand);
            for(int frame=0;frame<3;++frame){
                if(frame)QTest::qWait(8);
                QImage projected((QSizeF(tree.viewport()->size())*dpr).toSize(),QImage::Format_ARGB32_Premultiplied);
                projected.setDevicePixelRatio(dpr);projected.fill(Qt::transparent);
                {QPainter painter(&projected);Surface::paintBackground(painter,tree.viewport()->rect(),tree.viewport());for(const auto &band:bands)QVERIFY(tree.paintDisclosureAnimation(&painter,band));}
                const auto actual=tree.viewport()->grab().toImage();int checked=0,mismatched=0;
                for(const auto &band:bands)for(int y=qCeil(band.top()*dpr);y<qFloor((band.bottom()+1)*dpr);++y)
                    for(int x=0;x<qMin(projected.width(),actual.width());++x){
                        const auto pixel=projected.pixelColor(x,y);if(pixel.alpha()<250)continue;++checked;
                        const auto reference=actual.pixelColor(x,y);
                        if(qAbs(pixel.red()-reference.red())+qAbs(pixel.green()-reference.green())+qAbs(pixel.blue()-reference.blue())>3)++mismatched;
                    }
                QVERIFY(checked>100);QVERIFY2(mismatched<checked/100,qPrintable(QString("Animated projection differs at %1/%2 pixels").arg(mismatched).arg(checked)));
            }
            QTest::qWait(100);QImage blank(10,10,QImage::Format_ARGB32_Premultiplied);QPainter painter(&blank);QVERIFY(!tree.paintDisclosureAnimation(&painter,bands.first()));
        }
    }
    void treeDisclosureUsesTransparentSnapshotBase(){
        QStandardItemModel model;model.setProperty("fileNameColumn",0);auto *parent=new QStandardItem("Parent");parent->appendRow(new QStandardItem("Child"));model.appendRow(parent);
        FileTree tree(&model);QCOMPARE(tree.palette().color(QPalette::Base).alpha(),0);
        Theme::setDark(true);QCOMPARE(Theme::palette(&tree).color(QPalette::Base).alpha(),0);
        Theme::setDark(false);QCOMPARE(Theme::palette(&tree).color(QPalette::Base).alpha(),0);
    }
    void nativeResizeHoverWaitsForPhysicalClientMotion(){
        QWidget host;host.resize(320,180);
        QAction firstAction("First",&host),secondAction("Second",&host);
        ActionButton first(&firstAction,{},100,&host),second(&secondAction,{},100,&host);
        first.setToolTip("First hover tooltip");
        first.setGeometry(20,30,100,40);second.setGeometry(170,30,100,40);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const QPoint firstGlobal=first.mapToGlobal(first.rect().center());
        const QPoint secondGlobal=second.mapToGlobal(second.rect().center());
        PopupSurface::reconcileContentHover(&host,firstGlobal);
        QVERIFY(PopupSurface::pointerOver(&first,firstGlobal));
        AppToolTip::show(&first,"Resize tooltip");
        QPointer<QWidget> tooltip;
        for(auto *top:QApplication::topLevelWidgets())if(top->objectName()=="sharedHoverTip")tooltip=top;
        QVERIFY(tooltip);
        PopupSurface::setNativePointerOwner(&host,true);
        QVERIFY(tooltip.isNull());
        QVERIFY(!PopupSurface::pointerOver(&first,firstGlobal));
        PopupSurface::setNativePointerOwner(&host,false);
        QVERIFY(!PopupSurface::pointerOver(&first,firstGlobal));
        QVERIFY(!PopupSurface::pointerOver(&second,secondGlobal));
        const QPoint blankGlobal=host.mapToGlobal(QPoint(1,1));
        QMouseEvent blank(QEvent::MouseMove,QPoint(1,1),blankGlobal,Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&host,&blank);
        QVERIFY(!PopupSurface::acceptsPointer(&second,secondGlobal));
        QEnterEvent stale(first.rect().center(),first.rect().center(),firstGlobal);
        QApplication::sendEvent(&first,&stale);
        QVERIFY(!PopupSurface::pointerOver(&first,firstGlobal));
        QMouseEvent delegated(QEvent::MouseMove,first.mapFromGlobal(secondGlobal),secondGlobal,
                              Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        PointerInput::forwardEvent(&first,&delegated);
        QVERIFY(!PopupSurface::pointerOver(&second,secondGlobal));
        QMouseEvent held(QEvent::MouseMove,first.mapFromGlobal(secondGlobal),secondGlobal,
                         Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(&first,&held);
        QVERIFY(!PopupSurface::pointerOver(&second,secondGlobal));
        QMouseEvent motion(QEvent::MouseMove,first.mapFromGlobal(secondGlobal),secondGlobal,
                           Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&first,&motion);
        QVERIFY(!PopupSurface::pointerOver(&first,secondGlobal));
        QVERIFY(PopupSurface::pointerOver(&second,secondGlobal));
        QTest::qWait(Theme::hoverTipDelayMs+50);
        for(auto *top:QApplication::topLevelWidgets())QVERIFY(top->objectName()!="sharedHoverTip");
        const QPoint outside=host.mapToGlobal(QPoint(-30,-30));
        QMouseEvent leave(QEvent::MouseMove,first.mapFromGlobal(outside),outside,
                          Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&first,&leave);
        QVERIFY(!PopupSurface::pointerOver(&second,outside));
        // Exercise Qt's QWindow dispatch as well as direct QWidget delivery.
        QTest::mouseMove(host.windowHandle(),first.mapTo(&host,first.rect().center()));
        PopupSurface::setNativePointerOwner(&host,true);
        PopupSurface::setNativePointerOwner(&host,false);
        QTest::mouseMove(host.windowHandle(),second.mapTo(&host,second.rect().center()));
        QVERIFY(PopupSurface::pointerOver(&second,secondGlobal));
        QVERIFY(!PopupSurface::pointerOver(&first,secondGlobal));
        QTest::mouseMove(host.windowHandle(),first.mapTo(&host,first.rect().center()));
        QVERIFY(PopupSurface::pointerOver(&first,firstGlobal));
        QVERIFY(!PopupSurface::pointerOver(&second,firstGlobal));
        AppToolTip::hide();PopupSurface::reconcileContentHover(&host,firstGlobal);
        QHelpEvent help(QEvent::ToolTip,first.rect().center(),firstGlobal);
        QApplication::sendEvent(&first,&help);
        auto *controller=qApp->findChild<QObject *>("sharedToolTipController");QVERIFY(controller);
        auto *deadline=controller->findChild<QTimer *>();QVERIFY(deadline);QVERIFY(deadline->isActive());
        PopupSurface::setNativePointerOwner(&host,true);
        QVERIFY(!deadline->isActive());
        PopupSurface::setNativePointerOwner(&host,false);
    }
    void sidebarTransitionPreservesButtonGeometryAndPixels(){
        const int saved=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(saved);});
        for(int scale:{85,100,125,150})for(bool compact:{false,true}){
            Theme::setScalePercent(scale);SideNavigation navigation;navigation.setCollapsed(compact);
            navigation.resize(Theme::dp(compact?44:180),Theme::dp(400));navigation.show();QVERIFY(QTest::qWaitForWindowExposed(&navigation));
            QList<QAbstractButton *> buttons;QList<QRect> geometry;
            for(int page=0;page<SideNavigation::PageCount;++page){auto *button=navigation.findChild<QAbstractButton *>(QString("navigationPage%1").arg(page));QVERIFY(button);buttons.append(button);geometry.append(button->geometry());}
            const auto pixels=navigation.grab().toImage();
            for(bool active:{true,false}){
                navigation.setWidthTransitionActive(active);QCoreApplication::processEvents();
                QCOMPARE(navigation.grab().toImage(),pixels);
                for(int page=0;page<buttons.size();++page)QCOMPARE(buttons[page]->geometry(),geometry[page]);
            }
            QSignalSpy selected(&navigation,&SideNavigation::pageRequested);
            for(int page=0;page<buttons.size();++page){QTest::mouseClick(buttons[page],Qt::LeftButton);QCOMPARE(selected.size(),page+1);QCOMPARE(selected.last().first().toInt(),page);}
        }
    }
    void compactSidebarButtonsRemainSquareAtEveryScale(){
        const int saved=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(saved);});
        for(int scale:{85,100,105,107,114,125,150,200}){
            Theme::setScalePercent(scale);SideNavigation navigation;navigation.setCollapsed(true);
            navigation.resize(Theme::dp(44),Theme::dp(400));navigation.show();QVERIFY(QTest::qWaitForWindowExposed(&navigation));
            for(int page=0;page<SideNavigation::PageCount;++page){
                auto *button=navigation.findChild<QAbstractButton *>(QString("navigationPage%1").arg(page));QVERIFY(button);
                QCOMPARE(button->width(),button->height());
                QCOMPARE(button->width(),Theme::dp(44)-Theme::dp(9));
            }
        }
    }
    void toastCloseUsesSingleLineCenterMultilineCornerAndQueueRetirement(){
        const int saved=Theme::scalePercent();const bool dark=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setScalePercent(saved);Theme::setDark(dark);});
        for(bool night:{false,true})for(int scale:{85,100,105,107,125,150,200})for(bool multiline:{false,true}){
            Theme::setDark(night);Theme::setScalePercent(scale);QWidget host;host.resize(Theme::dp(800),Theme::dp(600));host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            const auto message=QString::fromUtf16(multiline?u"\u7b2c\u4e00\u884c\n\u7b2c\u4e8c\u884c\n\u7b2c\u4e09\u884c":u"\u77ed\u63d0\u793a");AppToast::show(&host,message);QCoreApplication::processEvents();
            QPointer<QWidget> surface=host.findChild<QWidget *>("sharedToastSurface");QVERIFY(surface);auto *close=surface->findChild<QAbstractButton *>("sharedToastClose");auto *label=surface->findChild<QLabel *>("sharedToastText");QVERIFY(close);QVERIFY(label);
            QCOMPARE(surface->width()-close->geometry().right()-1,Theme::dp(10));
            if(multiline)QCOMPARE(close->y(),Theme::dp(10));else QVERIFY(qAbs(close->geometry().center().y()-label->geometry().center().y())<=1);
            QVERIFY(!label->geometry().intersects(close->geometry()));QTest::mouseClick(close,Qt::LeftButton);QTRY_VERIFY(!surface);
        }
        QWidget host;host.resize(700,500);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));for(int i=0;i<5;++i)AppToast::show(&host,QString::fromUtf16(u"\u901a\u77e5 %1").arg(i));
        auto *stack=host.findChild<QObject *>("sharedToastStack");QVERIFY(stack);QCOMPARE(stack->property("pendingCount").toInt(),2);
        QPointer<QWidget> first=host.findChild<QWidget *>("sharedToastSurface");QTest::mouseClick(first->findChild<QAbstractButton *>("sharedToastClose"),Qt::LeftButton);QTRY_VERIFY(!first);QCOMPARE(stack->property("visibleCount").toInt(),3);QCOMPARE(stack->property("pendingCount").toInt(),1);
    }
    void toastNativeMeasurementDoesNotOrphanChineseLastCharacter(){
        const int saved=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(saved);});
        for(int scale:{85,100,105,107,114,125,150,200})for(bool shortMessage:{false,true}){
            Theme::setScalePercent(scale);QWidget host;host.resize(Theme::dp(900),Theme::dp(500));host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            const auto message=QString::fromUtf16(shortMessage?u"\u5df2\u52a0\u5165\u6536\u85cf":u"\u6b64\u6587\u6863\u8d85\u8fc7\u4e00\u4e07\u5b57\u672a\u663e\u793a\u5168");AppToast::show(&host,message);
            auto *label=host.findChild<QLabel *>("sharedToastText");QVERIFY(label);QLabel reference(message);reference.setFont(label->font());reference.setTextInteractionFlags(label->textInteractionFlags());reference.setTextFormat(Qt::PlainText);reference.setWordWrap(false);
            QCOMPARE(label->heightForWidth(label->width()),reference.sizeHint().height());
        }
    }
    void ordinarySiblingOverlaysRespectNativeStackingWithoutRegistration(){
        QWidget host;host.resize(640,460);QWidget underlay(&host);underlay.setGeometry(120,100,300,240);
        QWidget overlay(&host);overlay.setGeometry(200,140,240,200);QWidget editor(&overlay);editor.setGeometry(0,0,240,200);
        host.show();underlay.show();overlay.show();editor.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto point=editor.mapToGlobal(QPoint(40,40));
        QVERIFY(!PopupSurface::acceptsPointer(&underlay,point));
        QVERIFY(PopupSurface::acceptsPointer(&overlay,point));QVERIFY(PopupSurface::acceptsPointer(&editor,point));
        underlay.raise();QVERIFY(PopupSurface::acceptsPointer(&underlay,point));QVERIFY(!PopupSurface::acceptsPointer(&editor,point));
        overlay.raise();overlay.setAttribute(Qt::WA_TransparentForMouseEvents);QVERIFY(PopupSurface::acceptsPointer(&underlay,point));
        overlay.setAttribute(Qt::WA_TransparentForMouseEvents,false);QVERIFY(!PopupSurface::acceptsPointer(&underlay,point));
        overlay.hide();QVERIFY(PopupSurface::acceptsPointer(&underlay,point));
    }
    void embeddedAndFloatingSurfacesDoNotHoverTheirUnderlay(){
        QWidget host;host.resize(640,460);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QWidget underlay(&host);underlay.setGeometry(240,170,160,100);underlay.show();
        PopupSurface::trackHover(&underlay);
        const auto point=underlay.mapToGlobal(underlay.rect().center());
        PopupSurface::reconcileContentHover(&host,point);
        QVERIFY(PopupSurface::pointerOver(&underlay,point));
        QPointer<AppDialog> dialog=AppDialog::message(&host,"Test","Visible overlay");QVERIFY(dialog);
        QVERIFY(dialog->isVisible());QVERIFY(!PopupSurface::acceptsPointer(&underlay,point));
        QVERIFY(!PopupSurface::pointerOver(&underlay,point));
        QVERIFY(PopupSurface::acceptsPointer(dialog,point));
        dialog->close();QTRY_VERIFY(!dialog);
        QVERIFY(PopupSurface::acceptsPointer(&underlay,point));
        QWidget floating(&host,Qt::ToolTip);PopupSurface::prepare(&floating);
        floating.setGeometry(QRect(point-QPoint(40,30),QSize(80,60)));floating.show();
        QVERIFY(!PopupSurface::acceptsPointer(&underlay,point));
        QVERIFY(PopupSurface::acceptsPointer(&floating,point));
        floating.hide();QVERIFY(PopupSurface::acceptsPointer(&underlay,point));
        QWidget passive(&host,Qt::ToolTip);PopupSurface::prepare(&passive,PopupSurface::Input::Passive);
        passive.setGeometry(QRect(point-QPoint(40,30),QSize(80,60)));passive.show();
        QVERIFY(PopupSurface::acceptsPointer(&underlay,point));
    }
    void menuClearRetiresOwnedCommandsAndPreservesBorrowedActions(){
        AppMenu menu;menu.menuAction();const auto baseline=menu.findChildren<QAction *>().size();
        QObject applicationOwner;QAction borrowed("Borrowed",&applicationOwner);
        for(int cycle=0;cycle<12;++cycle){
            QPointer<QAction> single=menu.addAction("Owned single");menu.presentCommand(single);
            QPointer<QAction> first=menu.addAction("Owned first"),second=menu.addAction("Owned second");menu.addActionPair(first,second);
            menu.addAction(&borrowed);menu.presentCommand(&borrowed);QVERIFY(borrowed.property("sharedCommandRow").toBool());
            menu.clear();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            QVERIFY(single.isNull());QVERIFY(first.isNull());QVERIFY(second.isNull());
            QCOMPARE(borrowed.parent(),&applicationOwner);QVERIFY(!borrowed.property("sharedCommandRow").toBool());
            QCOMPARE(menu.findChildren<QAction *>().size(),baseline);
            QCOMPARE(menu.findChildren<QAbstractButton *>().size(),0);
        }
    }
    void programmaticScrollDoesNotReplayOldAnimationEndpoints(){
        QAbstractScrollArea area;area.resize(400,300);area.show();QVERIFY(QTest::qWaitForWindowExposed(&area));
        auto *bar=area.verticalScrollBar();bar->setRange(0,10000);QObject lifetime;
        SmoothScroll::scrollTo(&area,Qt::Vertical,9000,&lifetime,[](bool){});
        auto *owner=area.findChild<QObject *>("sharedWheelScroll");QVERIFY(owner);
        QVariantAnimation *motion=nullptr;for(auto *animation:owner->findChildren<QVariantAnimation *>())if(animation->state()==QAbstractAnimation::Running)motion=animation;
        QVERIFY(motion);motion->setDuration(120);motion->setCurrentTime(80);QVERIFY(bar->value()>5000);
        bar->setValue(60);QSignalSpy changes(bar,&QScrollBar::valueChanged);
        SmoothScroll::scrollTo(&area,Qt::Vertical,0,&lifetime,[](bool){});
        QCOMPARE(bar->value(),60);
        for(const auto &change:changes)QVERIFY(change.first().toInt()<=60);
        motion->setCurrentTime(motion->duration()/2);QVERIFY(bar->value()<=60);
        motion->setCurrentTime(motion->duration());QCOMPARE(bar->value(),0);
    }
    void growingResultsAndAnchorCorrectionPreserveWheelMotion(){
        QAbstractScrollArea area;area.resize(400,300);area.show();QVERIFY(QTest::qWaitForWindowExposed(&area));
        auto *bar=area.verticalScrollBar();bar->setRange(0,10000);SmoothScroll::install(&area);
        const QPoint point(80,80);QWheelEvent wheel(point,area.viewport()->mapToGlobal(point),{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(area.viewport(),&wheel);
        auto *owner=area.findChild<QObject *>("sharedWheelScroll");QVERIFY(owner);QVariantAnimation *motion=nullptr;
        for(auto *animation:owner->findChildren<QVariantAnimation *>())if(animation->state()==QAbstractAnimation::Running)motion=animation;
        QVERIFY(motion);motion->setCurrentTime(motion->duration()/3);const auto endpoint=motion->endValue().toReal();
        bar->setRange(0,20000);QCOMPARE(motion->state(),QAbstractAnimation::Running);
        const int phase=motion->currentTime(),before=bar->value();
        SmoothScroll::preserveMotionDuring(&area,[&]{bar->setValue(before+40);});
        QCOMPARE(motion->state(),QAbstractAnimation::Running);QCOMPARE(motion->currentTime(),phase);QCOMPARE(motion->endValue().toReal(),endpoint+40);
        motion->setCurrentTime(motion->duration());QCOMPARE(bar->value(),qRound(endpoint+40));
        SmoothScroll::scrollTo(&area,Qt::Vertical,9000,this,[](bool){});bar->setValue(20);QCOMPARE(motion->state(),QAbstractAnimation::Stopped);
        QPointer<QAbstractScrollArea> retiring=new QAbstractScrollArea;SmoothScroll::install(retiring);
        SmoothScroll::preserveMotionDuring(retiring,[&]{delete retiring.data();});QVERIFY(retiring.isNull());
    }
    void immutablePaletteArtworkIsSharedAndLastConsumerReleasesPixels(){
        const auto baseline=RasterIcons::sharedImageBytes();const QString path=":/ui_runtime/resources/color_wheel.png";
        std::weak_ptr<const QImage> source,scaled;
        {
            auto first=std::make_unique<ColorWheel>(),second=std::make_unique<ColorWheel>();
            first->show();second->show();QVERIFY(QTest::qWaitForWindowExposed(first.get()));QVERIFY(QTest::qWaitForWindowExposed(second.get()));
            QCOMPARE(first->grab().toImage(),second->grab().toImage());
            const int side=qRound((first->width()-2*Theme::dp(12))*first->devicePixelRatioF());
            {
                const auto a=RasterIcons::sharedImage(path),b=RasterIcons::sharedImage(path);
                QCOMPARE(a.get(),b.get());source=a;
                const auto x=RasterIcons::sharedImage(path,QSize(side,side),first->devicePixelRatioF());
                const auto y=RasterIcons::sharedImage(path,QSize(side,side),first->devicePixelRatioF());
                QCOMPARE(x.get(),y.get());scaled=x;
                auto reference=QImage(path).scaled(QSize(side,side),Qt::KeepAspectRatio,Qt::SmoothTransformation);
                reference.setDevicePixelRatio(first->devicePixelRatioF());QCOMPARE(*x,reference);
            }
            first.reset();QVERIFY(!source.expired());QVERIFY(!scaled.expired());
            second.reset();QVERIFY(source.expired());QVERIFY(scaled.expired());
        }
        QCOMPARE(RasterIcons::sharedImageBytes(),baseline);
        QVERIFY(!RasterIcons::sharedImage("C:/not-a-resource.png"));
    }
    void scopedGlyphRastersRetireUnlessARegularConsumerClaimsTheKey(){
        auto owner=std::make_unique<QObject>();
        const auto first=RasterIcons::pixmap("apps",false,113,1.,owner.get()).cacheKey();QVERIFY(first);
        owner.reset();
        auto secondOwner=std::make_unique<QObject>();
        const auto second=RasterIcons::pixmap("apps",false,113,1.,secondOwner.get()).cacheKey();
        QVERIFY(second&&second!=first);
        const auto transientSymbol=RasterIcons::symbol("plus",false,117,Qt::black,secondOwner.get()).cacheKey();
        QVERIFY(transientSymbol);
        const auto persistent=RasterIcons::pixmap("apps",false,113,1.).cacheKey();QCOMPARE(persistent,second);
        secondOwner.reset();
        QCOMPARE(RasterIcons::pixmap("apps",false,113,1.).cacheKey(),persistent);
        QVERIFY(RasterIcons::symbol("plus",false,117,Qt::black).cacheKey()!=transientSymbol);
        const auto paintFile=[](QObject *owner){
            QImage canvas(173,167,QImage::Format_ARGB32_Premultiplied);canvas.fill(Qt::transparent);
            QPainter painter(&canvas);
            return RasterIcons::paintFileArtwork(painter,QRectF(17.25,19.5,73.5,71.25),2,false,
                [](QPainter &target,const QRectF &bounds){target.fillRect(bounds,QColor("#c38b26"));},owner);
        };
        const auto beforeFile=RasterIcons::memoryBytes();
        auto fileOwner=std::make_unique<QObject>();QVERIFY(paintFile(fileOwner.get()));
        QVERIFY(RasterIcons::memoryBytes()>beforeFile);fileOwner.reset();
        QCOMPARE(RasterIcons::memoryBytes(),beforeFile);
        auto sharedFileOwner=std::make_unique<QObject>();QVERIFY(paintFile(sharedFileOwner.get()));
        const auto sharedFileBytes=RasterIcons::memoryBytes();QVERIFY(paintFile(nullptr));
        sharedFileOwner.reset();QCOMPARE(RasterIcons::memoryBytes(),sharedFileBytes);
    }
    void confirmationCommandsExpandOnceAndCancelWithoutInvoking(){
        for(bool night:{false,true}){
            const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});Theme::setDark(night);
            QWidget host;host.resize(450,120);QHBoxLayout layout(&host);layout.addStretch();QAction action("Remove",&host),open("Open",&host);QSignalSpy invoked(&action,&QAction::triggered);
            ActionButton neighbor(&open,"restore",0,&host,ActionButton::Appearance::Plain,ActionButton::Density::Compact);layout.addWidget(&neighbor);
            ActionButton button(&action,"close-action",0,&host,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
            button.setConfirmationText("Confirm deletion");layout.addWidget(&button);InteractiveGeometryProbe geometry(&host);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            const int compact=button.width(),right=button.geometry().right();
            QTest::mouseClick(&button,Qt::LeftButton);QVERIFY(button.confirmationArmed());QCOMPARE(invoked.count(),0);
            QTRY_VERIFY(button.width()>compact);QCOMPARE(button.geometry().right(),right);
            QTest::keyClick(&button,Qt::Key_Escape);QVERIFY(!button.confirmationArmed());QTRY_COMPARE(button.width(),compact);QCOMPARE(invoked.count(),0);
            QTest::mouseClick(&button,Qt::LeftButton);QVERIFY(button.confirmationArmed());
            QEvent leave(QEvent::Leave);QApplication::sendEvent(&button,&leave);QVERIFY(!button.confirmationArmed());QTRY_COMPARE(button.width(),compact);
            QTest::mouseClick(&button,Qt::LeftButton);QVERIFY(button.confirmationArmed());button.cancelActivation();QVERIFY(!button.confirmationArmed());QCOMPARE(button.width(),compact);
            QTest::mouseClick(&button,Qt::LeftButton);QVERIFY(button.confirmationArmed());QTest::mouseClick(&button,Qt::LeftButton);QCOMPARE(invoked.count(),1);QVERIFY(!button.confirmationArmed());
            QTest::mouseClick(&button,Qt::LeftButton);QCOMPARE(invoked.count(),1);QVERIFY(button.confirmationArmed());
            host.hide();QVERIFY(!button.confirmationArmed());QCOMPARE(button.width(),compact);
            geometry.sample();QVERIFY2(geometry.failure.isEmpty(),qPrintable(geometry.failure));
        }
    }
    void customPointerControlsCancelThroughTheSharedInputOwner(){
        QWidget host;host.resize(700,450);ColorWheel wheel(&host);IconGallery gallery(&host);
        gallery.setGeometry(260,0,400,420);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QSignalSpy picked(&wheel,&ColorWheel::picked);
        const auto point=wheel.rect().center();
        const auto previous=QApplication::clipboard()->text();const auto restore=qScopeGuard([&]{QApplication::clipboard()->setText(previous);});
        for(auto type:{QEvent::UngrabMouse,QEvent::Hide,QEvent::WindowDeactivate,QEvent::EnabledChange}){
            QTest::mousePress(&wheel,Qt::LeftButton,Qt::NoModifier,point);const auto admitted=picked.count();QVERIFY(admitted>0);
            if(type==QEvent::EnabledChange)wheel.setEnabled(false);else {QEvent cancelled(type);QApplication::sendEvent(&wheel,&cancelled);}
            wheel.setEnabled(true);
            QMouseEvent move(QEvent::MouseMove,point+QPoint(20,0),wheel.mapToGlobal(point+QPoint(20,0)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&wheel,&move);
            QCOMPARE(picked.count(),admitted);QTest::mouseRelease(&wheel,Qt::LeftButton,Qt::NoModifier,point);
            const auto item=gallery.itemRect(0).center();QApplication::clipboard()->setText("cancel-sentinel");
            QTest::mousePress(&gallery,Qt::LeftButton,Qt::NoModifier,item);
            if(type==QEvent::EnabledChange)gallery.setEnabled(false);else {QEvent cancelled(type);QApplication::sendEvent(&gallery,&cancelled);}
            gallery.setEnabled(true);QTest::mouseRelease(&gallery,Qt::LeftButton,Qt::NoModifier,item);
            QCOMPARE(QApplication::clipboard()->text(),QString("cancel-sentinel"));
        }
        QTest::mouseClick(&gallery,Qt::LeftButton,Qt::NoModifier,gallery.itemRect(0).center());
        QVERIFY(QApplication::clipboard()->text()!=QString("cancel-sentinel"));
    }
    void componentCategoryReplacementPublishesOneSettlementBoundary(){
        ComponentLibraryPage page(nullptr,3);QSignalSpy replacements(&page,&ComponentLibraryPage::contentReplaced);
        page.resize(1200,900);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        QCOMPARE(replacements.count(),0);page.setCurrentCategory(4);QCOMPARE(replacements.count(),1);page.setCurrentCategory(4);QCOMPARE(replacements.count(),1);
    }
    void catalogueMenuPresentationsUseTheirRealOwnersAndRelease(){
        ComponentLibraryPage page(nullptr,3);page.resize(1200,900);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        QStringList order;for(auto *button:page.findChildren<QAbstractButton *>())if(button->property("catalogVariant").toString().startsWith("menu-"))order.append(button->property("catalogVariant").toString());
        QCOMPARE(order,QStringList({"menu-commands","menu-paired-commands","menu-reorderable-commands","menu-transient-selection","menu-retained-selection","menu-context-target","menu-check-list","menu-bookmark-tree","menu-history","menu-trailing-commands","menu-form"}));
        for(const QString variant:order){
            if(variant=="menu-bookmark-tree"||variant=="menu-history")continue;
            QAbstractButton *trigger=nullptr;for(auto *button:page.findChildren<QAbstractButton *>())if(button->property("catalogVariant")==variant)trigger=button;
            QVERIFY2(trigger,qPrintable(variant));trigger->click();
            QPointer<AppMenu> popup=dynamic_cast<AppMenu *>(QApplication::activePopupWidget());QVERIFY(popup);QVERIFY(QTest::qWaitForWindowExposed(popup));
            if(variant=="menu-check-list"){
                auto *view=popup->findChild<MenuList *>();QVERIFY(view);QCOMPARE(view->model()->rowCount(),4);
                const auto index=view->model()->index(0,0);const int before=index.data(Qt::CheckStateRole).toInt();
                QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(index).center());
                QCOMPARE(index.data(Qt::CheckStateRole).toInt(),before==Qt::Checked?int(Qt::Unchecked):int(Qt::Checked));QVERIFY(popup->isVisible());
            }else if(variant=="menu-form"){
                auto *field=popup->findChild<QLineEdit *>();QVERIFY(field);auto *layout=field->parentWidget()->layout();QVERIFY(layout);
                const int inset=AppMenu::formContentInset();QCOMPARE(layout->contentsMargins(),QMargins(inset,inset,inset,inset));
                QVERIFY(popup->grab().save(QCoreApplication::applicationDirPath()+"/catalogue-menu-form.png"));
            }else if(variant=="menu-paired-commands"){
                int commands=0;for(auto *button:popup->findChildren<QAbstractButton *>())if(dynamic_cast<ActionButton *>(button))++commands;QVERIFY(commands>=4);
            }else if(variant=="menu-trailing-commands"){
                auto *view=popup->findChild<MenuList *>();QVERIFY(view);QCOMPARE(view->model()->rowCount(),4);
                const auto commands=view->model()->index(0,0).data(MenuList::TrailingActionsRole).value<MenuRowActions>();
                QCOMPARE(commands.commands.size(),2);
            }
            popup->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(popup.isNull());
        }
    }
    void menuPendingAdmissionPreservesPaintFocusAndPointerFeedback(){
        QWidget host;host.resize(600,400);host.show();AppMenu menu(&host);
        auto *body=new QWidget;auto *layout=new QVBoxLayout(body);QAction action("Command",&menu);
        auto *button=new ActionButton(&action,"pin",0,body);
        auto *number=new NumberInput(body);number->setRange(1,100);number->setValue(42);
        layout->addWidget(button);layout->addWidget(number);menu.addContentWidget(body);menu.popup(host.mapToGlobal(QPoint(20,20)));
        QTRY_VERIFY(menu.isVisible());button->setFocus();QSignalSpy triggered(&action,&QAction::triggered);
        const auto pixels=button->grab().toImage();const auto geometry=menu.geometry();
        menu.setContentBusy(true);QVERIFY(button->isEnabled());QVERIFY(number->isEnabled());QVERIFY(button->hasFocus());
        QCOMPARE(button->grab().toImage(),pixels);QCOMPARE(menu.geometry(),geometry);
        QTest::mouseClick(button,Qt::LeftButton);QTest::keyClick(button,Qt::Key_Space);QCOMPARE(triggered.count(),0);
        QVERIFY(PopupSurface::pointerOver(button,button->mapToGlobal(button->rect().center())));
        QTest::keyClick(number,Qt::Key_Up);QCOMPARE(number->value(),42);
        QWheelEvent wheel(number->rect().center(),number->mapToGlobal(number->rect().center()),QPoint(),QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(number,&wheel);QCOMPARE(number->value(),42);
        menu.setContentBusy(false);QTest::mouseClick(button,Qt::LeftButton);QCOMPARE(triggered.count(),1);
        QTest::mousePress(button,Qt::LeftButton);QVERIFY(button->isDown());menu.setContentBusy(true);QVERIFY(!button->isDown());
        QTest::mouseRelease(button,Qt::LeftButton);QCOMPARE(triggered.count(),1);
        QTest::keyClick(&menu,Qt::Key_Escape);QVERIFY(!menu.isVisible());
    }
    void circularCheckVariantsAreDemonstratedAndInteractive(){
        ComponentLibraryPage page(nullptr,1);page.resize(1100,700);page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        for(const QString variant:{"circle-unchecked","circle-checked","circle-disabled"}){
            QCheckBox *match=nullptr;for(auto *box:page.findChildren<QCheckBox *>())
                if(box->property("catalogVariant").toString()==variant)match=box;
            QVERIFY2(match,qPrintable(variant));
            auto *shared=dynamic_cast<CheckBox *>(match);QVERIFY(shared);
            QCOMPARE(shared->shape(),CheckBox::Shape::Circle);
            const bool before=match->isChecked();QSignalSpy toggled(match,&QCheckBox::toggled);
            QTest::mouseClick(match,Qt::LeftButton,Qt::NoModifier,QPoint(Theme::dp(8),match->height()/2));
            QCOMPARE(match->isChecked(),match->isEnabled()?!before:before);
            QCOMPARE(toggled.count(),match->isEnabled()?1:0);
            if(match->isEnabled()){match->setFocus();QTest::keyClick(match,Qt::Key_Space);QCOMPARE(match->isChecked(),before);}
        }
    }
    void firstDragOutsideFollowsHorizontalPosition(){verifyFirstTextDragOutsideFollowsHorizontalPosition();}
    void textDragReachesDocumentBoundariesAcrossBlankSpace_data(){
        QTest::addColumn<QString>("kind");QTest::addColumn<bool>("multiline");QTest::addColumn<bool>("reverse");QTest::addColumn<bool>("bottomHorizontal");
        for(const QString kind:{"wrapped","wrapped-readonly","markdown","release-notes","label"})
          for(bool multiline:{false,true})for(bool reverse:{false,true})
            QTest::newRow(qPrintable(kind+(multiline?"-multi":"-single")+(reverse?"-above":"-below")))<<kind<<multiline<<reverse<<false;
        for(const QString kind:{"wrapped","wrapped-readonly","markdown","release-notes","label"})for(bool multiline:{false,true})
            QTest::newRow(qPrintable(kind+(multiline?"-multi":"-single")+"-bottom-horizontal"))<<kind<<multiline<<true<<true;
    }
    void textDragReachesDocumentBoundariesAcrossBlankSpace(){
        QFETCH(QString,kind);QFETCH(bool,multiline);QFETCH(bool,reverse);QFETCH(bool,bottomHorizontal);
        const QString text=multiline?"CRoundedFrame\nsecond line":"CRoundedFrame";
        std::unique_ptr<QWidget> owner;QWidget *target=nullptr;std::function<QString()> selected;QPoint start;
        if(kind.startsWith("wrapped")){
            auto *edit=new WrappedTextInput;owner.reset(edit);edit->setReadOnly(kind.endsWith("readonly"));edit->setPlainText(text);
            target=edit->viewport();selected=[edit]{return edit->textCursor().selectedText();};
        }else if(kind=="label"){
            auto *label=new SelectableLabel(text,nullptr);owner.reset(label);label->setWordWrap(true);label->setMargin(Theme::dp(8));
            label->setAlignment(Qt::AlignLeft|Qt::AlignTop);target=label;selected=[label]{return label->selectedText();};
        }else{
            MarkdownView *edit=kind=="markdown"?new MarkdownView:new ReleaseNotesView;
            owner.reset(edit);edit->setPlainText(text);target=edit->viewport();selected=[edit]{return edit->textCursor().selectedText();};
        }
        owner->resize(300,160);owner->show();QVERIFY(QTest::qWaitForWindowExposed(owner.get()));
        if(auto *edit=qobject_cast<QPlainTextEdit *>(owner.get())){
            QTextCursor cursor(edit->document());cursor.movePosition(reverse?QTextCursor::End:QTextCursor::Start);start=edit->cursorRect(cursor).center();
        }else if(auto *edit=qobject_cast<QTextEdit *>(owner.get())){
            QTextCursor cursor(edit->document());cursor.movePosition(reverse?QTextCursor::End:QTextCursor::Start);start=edit->cursorRect(cursor).center();
        }else{
            auto *label=qobject_cast<QLabel *>(owner.get());
            start=QPoint(label->margin(),label->margin()+label->fontMetrics().height()/2);
            if(reverse)start=QPoint(label->margin()+label->fontMetrics().horizontalAdvance(multiline?"second line":text),
                label->margin()+label->fontMetrics().height()*(multiline?3:1)/2);
        }
        QTest::mousePress(target,Qt::LeftButton,Qt::NoModifier,start);
        const QPoint end(bottomHorizontal?2:reverse?target->width()-2:2,bottomHorizontal?target->height()-2:reverse?1:target->height()-2);
        QMouseEvent move(QEvent::MouseMove,end,target->mapToGlobal(end),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(target,&move);QTest::mouseRelease(target,Qt::LeftButton,Qt::NoModifier,end);
        QCOMPARE(selected().replace(QChar::ParagraphSeparator,'\n'),bottomHorizontal&&multiline?QString("second line"):text);
        QVERIFY(owner->findChildren<QTextDocument *>("selectionHitDocument").isEmpty());
    }
    void grabbedMenuMovesReconcileEmbeddedButtonHover(){
        QWidget host;host.resize(500,300);host.show();AppMenu menu(&host);
        auto *body=new QWidget;auto *layout=new QVBoxLayout(body);
        QAction text("Command",&menu),icon("",&menu);
        auto *button=new ActionButton(&text,{},0,body);
        auto *glyph=new ActionButton(&icon,"pin",0,body,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
        layout->addWidget(button);layout->addWidget(glyph);menu.addContentWidget(body);menu.popup(host.mapToGlobal(QPoint(20,20)));
        QTRY_VERIFY(menu.isVisible());
        for(auto *target:{button,glyph}){
            target->setAttribute(Qt::WA_UnderMouse,false);
            const QPoint global=target->mapToGlobal(target->rect().center());
            QMouseEvent move(QEvent::MouseMove,menu.mapFromGlobal(global),global,Qt::NoButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(&menu,&move);
            QVERIFY(PopupSurface::pointerOver(target,global));
        }
        const QPoint outside=menu.mapToGlobal(QPoint(-4,-4));
        QMouseEvent leave(QEvent::MouseMove,QPoint(-4,-4),outside,Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&menu,&leave);
        QVERIFY(!button->underMouse());QVERIFY(!glyph->underMouse());
        QVERIFY(!PopupSurface::pointerOver(button,outside));QVERIFY(!PopupSurface::pointerOver(glyph,outside));
    }
    void modalBackdropIsStrongerOnlyAtNight(){
        for(bool night:{false,true}){
            Theme::setDark(night);QWidget host;host.resize(800,600);
            QPalette palette=host.palette();palette.setColor(QPalette::Window,Qt::white);host.setPalette(palette);host.setAutoFillBackground(true);host.show();
            auto *dialog=AppDialog::message(&host,"Title","Body");QVERIFY(dialog);
            const auto color=dialog->grab().toImage().pixelColor(1,1);
            if(night)QVERIFY(color.red()<=160);else QVERIFY(color.red()>=195);
            dialog->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
    }
    void starArtworkHasCenteredInkAndToolbarBreathingRoom(){
        for(bool dark:{false,true}){
            QImage image(QString(":/ui_runtime/resources/icons/ui/%1/star.png").arg(dark?"dark":"light"));
            QVERIFY(!image.isNull());QRect ink;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
                if(image.pixelColor(x,y).alpha()>32)ink=ink.united(QRect(x,y,1,1));
            QVERIFY(!ink.isEmpty());QVERIFY(ink.width()<=image.width()*.87);
            QVERIFY(ink.height()<=image.height()*.87);
            QVERIFY(qMax(ink.width(),ink.height())>=image.width()*.79);
            QVERIFY(QLineF(QRectF(ink).center(),QRectF(image.rect()).center()).length()<1.5);
        }
    }
    void fileArtworkIsIndependentOfArbitraryAccent(){
        const auto previous=Theme::accent;const bool previousDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previousDark);Theme::accent=previous;});
        for(bool dark:{false,true}){
            Theme::setDark(dark);QImage reference;
            for(const QColor accent:{QColor("#106ebe"),QColor("#d5e8f2"),QColor("#ffffff"),QColor("#91b7cc")}){
                Theme::accent=accent;QImage image(114,114,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
                {QPainter painter(&image);Icons::file(painter,image.rect(),false,"example.txt");}
                if(reference.isNull())reference=image;else QCOMPARE(image,reference);
            }
        }
    }
    void iconGalleryCopiesNamesAndKeepsRelatedVariantsAdjacent(){
        IconGallery gallery;gallery.resize(650,400);gallery.show();
        QVERIFY(QTest::qWaitForWindowExposed(&gallery));
        const auto names=Icons::names();
        QApplication::clipboard()->clear();
        QTest::mouseClick(&gallery,Qt::LeftButton,Qt::NoModifier,gallery.itemRect(0).center());
        QCOMPARE(QApplication::clipboard()->text(),names.first());
        QCOMPARE(gallery.findChildren<QWidget *>("sharedToastSurface").size(),1);
        QTest::keyClick(&gallery,Qt::Key_Return);
        QCOMPARE(gallery.findChildren<QWidget *>("sharedToastSurface").size(),1);
        QCOMPARE(gallery.findChild<QLabel *>("sharedToastRepeat")->text(),QString("x 2"));
        QCOMPARE(names.indexOf("eye-off"),names.indexOf("eye")+1);
        QCOMPARE(names.indexOf("folder-artwork"),names.indexOf("folder")+1);
        QCOMPARE(names.indexOf("chevron-right"),names.indexOf("chevron-left")+1);
        QVERIFY(dynamic_cast<WrapLayout *>(gallery.layout()));
        for(int width:{Theme::dp(Theme::galleryItemWidth),425,650,990}){
            gallery.resize(width,2000);gallery.layout()->activate();
            for(int i=0;i<gallery.count();++i){
                const QRect rect=gallery.itemRect(i);QVERIFY(rect.left()>=0);QVERIFY(rect.right()<gallery.width());
                if(i&&rect.top()!=gallery.itemRect(i-1).top()){
                    const QRect previous=gallery.itemRect(i-1);
                    QVERIFY(previous.right()+1+Theme::dp(Theme::gallerySpacing)+rect.width()>gallery.width());
                }
            }
        }
    }
    void iconInventoryUsesResourcesAndReleasesLayout(){
        const auto names=Icons::names();QVERIFY(names.size()>=40);
        for(const auto &file:QDir(":/ui_runtime/resources/icons/ui/light").entryList({"*.png"},QDir::Files))
            QVERIFY(names.contains(file.chopped(4)));
        auto *gallery=new IconGallery;QPointer<QLayout> layout=gallery->layout();
        QCOMPARE(gallery->count(),names.size());
        QCOMPARE(gallery->findChildren<QAbstractButton *>().size(),0);
        delete gallery;QVERIFY(layout.isNull());
    }
    void toastOriginsShareOneWindowQueue(){
        QWidget host;host.resize(700,450);auto *first=new QWidget(&host);auto *second=new QWidget(&host);
        first->setGeometry(10,10,600,350);second->setGeometry(20,20,600,350);host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppToast::show(first,"\u76f8\u540c\u56de\u6267",AppToast::Level::Success);
        AppToast::show(&host,"\u76f8\u540c\u56de\u6267",AppToast::Level::Success);
        QCOMPARE(host.findChildren<QWidget *>("sharedToastSurface").size(),1);
        QCOMPARE(host.findChild<QLabel *>("sharedToastRepeat")->text(),QString("x 2"));
        AppToast::show(second,"\u53e6\u4e00\u56de\u6267",AppToast::Level::Warning);
        const auto surfaces=host.findChildren<QWidget *>("sharedToastSurface");QCOMPARE(surfaces.size(),2);
        QVERIFY(!surfaces[0]->geometry().intersects(surfaces[1]->geometry()));
        QPointer<QWidget> retained=surfaces.first();delete first;delete second;QVERIFY(retained);
        host.hide();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(retained.isNull());
    }
    void keyedToastOperationsWithEqualTextAggregateAndRetainIndependentLifetimes(){
        QWidget host;host.resize(700,450);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto pending=QString::fromUtf16(u"\u5237\u65b0\u5b8c\u6210"),completed=QString::fromUtf16(u"\u5df2\u590d\u5236");
        AppToast::showOrReplace(&host,"directory:first",pending,AppToast::Level::Error);
        AppToast::showOrReplace(&host,"directory:second",pending,AppToast::Level::Error);
        QCOMPARE(host.findChildren<QWidget *>("sharedToastSurface").size(),1);
        QCOMPARE(host.findChild<QLabel *>("sharedToastRepeat")->text(),QString("x 2"));
        AppToast::dismiss(&host,"directory:first");QVERIFY(!host.findChild<QLabel *>("sharedToastRepeat"));
        QVERIFY(host.findChild<QWidget *>("sharedToastSurface"));
        QVERIFY(AppToast::replaceVisible(&host,"directory:second",completed,AppToast::Level::Success));
        QCOMPARE(host.findChild<QLabel *>("sharedToastText")->text(),completed);
    }
    void keyedToastReplacementPreservesSingleSurfaceAndSplitsMergedKeys(){
        QWidget host;host.resize(700,450);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto waiting=QString::fromUtf16(u"\u6b63\u5728\u8bfb\u53d6"),done=QString::fromUtf16(u"\u5237\u65b0\u6210\u529f"),next=QString::fromUtf16(u"\u5df2\u590d\u5236"),different=QString::fromUtf16(u"\u5df2\u79fb\u52a8");
        AppToast::showAfter(&host,"first",waiting,AppToast::Level::Error,100);
        AppToast::showOrReplace(&host,"first",done,AppToast::Level::Success);QTest::qWait(150);
        auto surfaces=host.findChildren<QWidget *>("sharedToastSurface");QCOMPARE(surfaces.size(),1);QPointer<QWidget> first=surfaces.first();
        AppToast::showOrReplace(&host,"first",next,AppToast::Level::Warning);QVERIFY(first);QVERIFY(first->isVisible());
        QCOMPARE(first->findChild<QLabel *>("sharedToastText")->text(),next);
        AppToast::showOrReplace(&host,"second",next,AppToast::Level::Warning);QCOMPARE(first->findChild<QLabel *>("sharedToastRepeat")->text(),QString("x 2"));
        AppToast::showOrReplace(&host,"first",different,AppToast::Level::Success);QVERIFY(first);QVERIFY(first->isVisible());QVERIFY(!first->findChild<QLabel *>("sharedToastRepeat"));
        surfaces=host.findChildren<QWidget *>("sharedToastSurface");int visible=0;bool oldFound=false,newFound=false;for(auto *surface:surfaces)if(surface->isVisible()){
            ++visible;const auto label=surface->findChild<QLabel *>("sharedToastText");QVERIFY(label);oldFound|=label->text()==next;newFound|=label->text()==different;}
        QCOMPARE(visible,2);QVERIFY(oldFound&&newFound);AppToast::dismiss(&host,"first");QVERIFY(first->isVisible());AppToast::dismiss(&host,"second");QVERIFY(!first->isVisible());
    }
    void popupReceiptsShareSuccessToneOutsideThePopupWithoutTakingItsGrab(){
        QWidget host;host.resize(850,650);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);menu.addAction("Keep this menu readable");menu.popup(host.mapToGlobal(QPoint(200,120)));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        AppToast::show(&menu,"\u5df2\u590d\u5236",AppToast::Level::Success);
        const auto surfaces=host.findChildren<QWidget *>("sharedToastSurface");QCOMPARE(surfaces.size(),1);auto *surface=surfaces.first();
        QTRY_VERIFY(surface->isVisible());QVERIFY(!surface->isWindow());
        QCOMPARE(surface->property("toastLevel").toInt(),int(AppToast::Level::Success));QVERIFY(menu.isVisible());QCOMPARE(QApplication::activePopupWidget(),&menu);
        const auto body=menu.bodyRect().translated(menu.mapToGlobal(QPoint()));QVERIFY(!body.intersects(QRect(surface->mapToGlobal(QPoint()),surface->size())));
        AppToast::show(&menu,"\u5df2\u590d\u5236",AppToast::Level::Success);QCOMPARE(host.findChildren<QWidget *>("sharedToastSurface").size(),1);
        QCOMPARE(host.findChild<QLabel *>("sharedToastRepeat")->text(),QString("x 2"));
        QPointer<QWidget> retired=surface;host.hide();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(retired.isNull());
    }
    void popupReceiptUsesNonactivatingDismissibleWindowWhenOwnerHasNoOutsideSpace(){
        QWidget host;host.resize(240,140);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);for(int i=0;i<7;++i)menu.addAction(QString::number(i));menu.popup(host.mapToGlobal(QPoint(10,10)));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        AppToast::show(&menu,"\u5df2\u590d\u5236",AppToast::Level::Success);auto *surface=host.findChild<QWidget *>("sharedToastSurface");QVERIFY(surface);QVERIFY(surface->isWindow());
        QVERIFY(surface->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));QVERIFY(!surface->windowFlags().testFlag(Qt::WindowTransparentForInput));QVERIFY(!surface->testAttribute(Qt::WA_TransparentForMouseEvents));
        const auto body=menu.bodyRect().translated(menu.mapToGlobal(QPoint()));QVERIFY(!body.intersects(surface->geometry()));QCOMPARE(QApplication::activePopupWidget(),&menu);
        const auto text=surface->findChild<QLabel *>("sharedToastText");QVERIFY(text);QVERIFY(surface->rect().contains(QRect(text->mapTo(surface,QPoint()),text->size())));
        auto *close=surface->findChild<QAbstractButton *>("sharedToastClose");QVERIFY(close);QPointer<QWidget> retired=surface;QTest::mouseClick(close,Qt::LeftButton);QTRY_VERIFY(!retired);
    }
    void paletteCopyUsesSuccessReceiptWithoutReapplyingTheTheme(){
        if(!qEnvironmentVariableIsSet("FRAME_CLIPBOARD_EXCLUSIVE"))QSKIP("Requires the owned native clipboard acceptance phase");
        QWidget host;auto *layout=new QVBoxLayout(&host);QAction action("Palette",&host);auto *anchor=new ActionButton(&action,{},90,&host);layout->addWidget(anchor);host.resize(800,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        ColorPalettePopup popup(nullptr,ColorPalettePopup::Persistence::PreviewOnly);popup.toggleNear(anchor);
        auto *menu=host.findChild<QMenu *>("colorPalettePopup");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        auto *copy=menu->findChild<QAbstractButton *>("copyPaletteColorButton");QVERIFY(copy);
        QCoreApplication::processEvents();QSignalSpy changes(ThemeAppearance::instance(),&ThemeAppearance::changed);
        QElapsedTimer elapsed;qint64 clipboardMs=-1;const auto connection=connect(QApplication::clipboard(),&QClipboard::dataChanged,&host,[&]{clipboardMs=elapsed.elapsed();});
        elapsed.start();QTest::mouseClick(copy,Qt::LeftButton);const auto milliseconds=elapsed.elapsed();QObject::disconnect(connection);QCoreApplication::processEvents();
        QCOMPARE(changes.size(),0);qInfo("palette-copy-native-ms=%lld clipboard_ms=%lld",static_cast<long long>(milliseconds),static_cast<long long>(clipboardMs));QVERIFY(milliseconds<150);
        auto *hex=menu->findChild<QLineEdit *>("paletteHexInput");QVERIFY(hex);QCOMPARE(QApplication::clipboard()->text().toUpper(),hex->text().toUpper());
        const auto surfaces=host.findChildren<QWidget *>("sharedToastSurface");QCOMPARE(surfaces.size(),1);QCOMPARE(surfaces.first()->property("toastLevel").toInt(),int(AppToast::Level::Success));
        const auto body=QRect(menu->mapToGlobal(QPoint()),menu->size());QVERIFY(!QRect(surfaces.first()->mapToGlobal(QPoint()),surfaces.first()->size()).intersects(body.adjusted(AppMenu::shadowInset(),AppMenu::shadowInset(),-AppMenu::shadowInset(),-AppMenu::shadowInset())));
        QVERIFY(menu->grab().save(QCoreApplication::applicationDirPath()+"/palette-copy-menu.png"));
        QVERIFY(surfaces.first()->grab().save(QCoreApplication::applicationDirPath()+"/palette-copy-toast.png"));
    }
    void midToneCyanAndMagentaUseReadableLightCommandText(){
        for(const auto *name:{"#1685AD","#2E90BE","#C33A97","#106EBE"}){
            const QColor fill(name);QCOMPARE(Theme::filledButtonTextColor(fill),QColor(Qt::white));QVERIFY(1.05/(Theme::relativeLuminance(fill)+.05)>=3.5);
        }
        for(const auto *name:{"#ffffff","#ffff00","#00ffff"})QCOMPARE(Theme::filledButtonTextColor(QColor(name)),QColor(Qt::black));
    }
    void toastUsesSingleLineWhenNaturalTextFits(){
        QWidget host;host.resize(900,500);host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        const QString message="\u65e0\u6cd5\u79fb\u5165\u56de\u6536\u7ad9\uff1aC:/project/Example";
        AppToast::show(&host,message,AppToast::Level::Error);
        auto *label=host.findChild<QLabel *>("sharedToastText");QVERIFY(label);
        QVERIFY2(label->width()>=QFontMetrics(label->font()).horizontalAdvance(message),"Toast wraps before reaching the shared maximum width");
    }
    void inlineClearStaysAdjacentToSettingsAndRetiresItsInset(){
        const int previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,125,150,200})for(auto direction:{Qt::LeftToRight,Qt::RightToLeft}){
            Theme::setScalePercent(scale);TextInput input;QAction settings("Settings",&input),clear("Clear",&input);
            input.setLayoutDirection(direction);auto *outer=input.setTrailingAction(&settings,"settings");
            auto *inner=input.setClearAction(&clear);input.resize(300,Theme::actionHeight());input.show();
            QVERIFY(QTest::qWaitForWindowExposed(&input));
            QVERIFY(!inner->geometry().intersects(outer->geometry()));
            QCOMPARE(direction==Qt::LeftToRight?inner->geometry().right()+1:outer->geometry().right()+1,
                     direction==Qt::LeftToRight?outer->x():inner->x());
            const auto before=input.textMargins();clear.setVisible(false);QVERIFY(inner->isHidden());
            const auto after=input.textMargins();
            QCOMPARE(direction==Qt::LeftToRight?before.right()-after.right():before.left()-after.left(),Theme::dp(28));
            clear.setVisible(true);QVERIFY(!inner->isHidden());QSignalSpy invoked(&clear,&QAction::triggered);
            QTest::mouseClick(inner,Qt::LeftButton);QCOMPARE(invoked.size(),1);
        }
    }
    void trailingActionInsetMatchesVerticalInset(){
        const int previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,125,150,200})for(auto direction:{Qt::LeftToRight,Qt::RightToLeft})for(int mode:{0,1,2}){
            Theme::setScalePercent(scale);TextInput input;QAction action("Browse",&input);
            input.setLayoutDirection(direction);
            ActionButton *outer=nullptr;
            if(mode!=1)outer=input.setTrailingAction(&action,"settings");
            if(mode!=0){input.setEchoMode(QLineEdit::Password);if(!outer)outer=dynamic_cast<ActionButton *>(input.findChild<QAbstractButton *>("passwordVisibilityButton"));}
            input.resize(300,Theme::actionHeight());input.show();
            QVERIFY(QTest::qWaitForWindowExposed(&input));
            if(mode!=1){
                QCOMPARE(outer->text(),QString());QCOMPARE(outer->accessibleName(),UiText::text(action.text()));
                action.setText("Choose another destination");QCOMPARE(outer->text(),QString());
                QCOMPARE(outer->accessibleName(),UiText::text(action.text()));
            }
            QVERIFY(input.rect().contains(outer->geometry()));
            const int edge=direction==Qt::LeftToRight?input.width()-outer->geometry().right()-1:outer->x();
            QCOMPARE(edge,outer->y());
            if(mode==2){
                auto *reveal=input.findChild<QAbstractButton *>("passwordVisibilityButton");QVERIFY(reveal);
                QVERIFY(!outer->geometry().intersects(reveal->geometry()));
                QCOMPARE(qAbs(outer->x()-reveal->x()),outer->width()+Theme::dp(4));
            }
        }
    }
    void existingInputsStayAlignedWhileScaleChanges(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        QWidget host;auto *layout=new QHBoxLayout(&host);
        auto *select=new OptionSelect(&host);select->addItem("SOCKS5");
        auto *text=new TextInput(&host);auto *number=new NumberInput(&host);number->setRange(1,65535);
        for(auto *control:QList<QWidget *>{select,text,number})layout->addWidget(control);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        for(int scale:{85,100,107,108,125,150,200,100}){
            Theme::setScalePercent(scale);layout->activate();
            QTRY_COMPARE(select->height(),Theme::actionHeight());
            QCOMPARE(text->height(),select->height());QCOMPARE(number->height(),select->height());
            auto *editor=number->findChild<QLineEdit *>();QVERIFY(editor);
            QCOMPARE(editor->geometry(),number->rect());
        }
    }
    void disabledFilledCommandsKeepReadableTextAcrossThemesAndAccents(){
        const auto previousSurface=Theme::surface;const bool previousDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previousDark);Theme::surface=previousSurface;});
        const auto luminance=[](const QColor &color){
            const auto linear=[](qreal value){return value<=.04045?value/12.92:std::pow((value+.055)/1.055,2.4);};
            return .2126*linear(color.redF())+.7152*linear(color.greenF())+.0722*linear(color.blueF());
        };
        for(bool night:{false,true}){
            Theme::setDark(night);
            for(const auto *surface:{"#101010","#505050","#f5f5f7","#ffffff"}){
                Theme::surface=QColor(surface);
                for(const auto *accent:{"#106ebe","#b42318","#ffff00","#ffffff","#000000","#ff00ff"}){
                    const auto fill=Theme::disabledButtonFillColor(QColor(accent));
                    const auto foreground=Theme::filledButtonTextColor(fill,false);
                    const auto a=luminance(fill),b=luminance(foreground);
                    QVERIFY((qMax(a,b)+.05)/(qMin(a,b)+.05)>=4.5);
                    const auto active=luminance(Theme::filledButtonTextColor(QColor(accent)));
                    const auto base=luminance(QColor(accent));
                     QVERIFY((qMax(base,active)+.05)/(qMin(base,active)+.05)>=(night?2.09:3.5));
                }
            }
        }
    }
    void sharedInputHeightsAndEmbeddedNumberSurfaceMatchAtEveryScale(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,107,125,150,200}){
            Theme::setScalePercent(scale);
            QWidget host;auto *layout=new QHBoxLayout(&host);
            auto *select=new OptionSelect(&host);select->addItem("SOCKS5");
            auto *text=new TextInput(&host);text->setText("127.0.0.1");
            auto *number=new NumberInput(&host);number->setRange(1,65535);number->setValue(1080);
            for(QWidget *control:QList<QWidget *>{select,text,number})layout->addWidget(control);
            host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            QCOMPARE(select->height(),Theme::actionHeight());QCOMPARE(text->height(),select->height());
            QCOMPARE(number->height(),select->height());
            auto *editor=number->findChild<QLineEdit *>();QVERIFY(editor);
            QCOMPARE(editor->geometry(),number->rect());
            QCOMPARE(text->font().pixelSize(),select->font().pixelSize());
            QCOMPARE(editor->font().pixelSize(),select->font().pixelSize());
        }
    }
    void proxyCardUsesSharedControlsAndFlushesLastUserEditOnHide(){
        auto settings=RuntimePaths::settings();const auto previous=settings.value("network/proxy"),previousRoutes=settings.value("network/proxyRoutes");
        settings.remove("network/proxy");settings.remove("network/proxyRoutes");settings.sync();
        const auto restore=qScopeGuard([&]{auto store=RuntimePaths::settings();
            if(previous.isValid())store.setValue("network/proxy",previous);else store.remove("network/proxy");
            if(previousRoutes.isValid())store.setValue("network/proxyRoutes",previousRoutes);else store.remove("network/proxyRoutes");store.sync();});
        ProxySettingsCard card;card.resize(700,150);card.show();QVERIFY(QTest::qWaitForWindowExposed(&card));
        auto *protocol=card.findChild<QComboBox *>("proxyProtocolSelect");
        auto *address=card.findChild<QLineEdit *>("proxyAddressInput");
        auto *port=card.findChild<QSpinBox *>("proxyPortInput");
        QVERIFY(protocol);QVERIFY(address);QVERIFY(port);QVERIFY(dynamic_cast<NumberInput *>(port));
        QCOMPARE(address->text(),QString("127.0.0.1"));QCOMPARE(port->value(),1080);
        QCOMPARE(protocol->mapTo(&card,protocol->rect().center()).y(),address->mapTo(&card,address->rect().center()).y());
        QVERIFY(port->width()<address->width());
        QCOMPARE(address->width(),Theme::dp(200.0*2/3));
        QVERIFY(!RuntimePaths::settings().contains("network/proxy"));
        address->setFocus();address->selectAll();QTest::keyClicks(address,"127.0.0.2");
        card.hide();auto stored=RuntimePaths::settings();
        QCOMPARE(ProxySettings::read(stored).address,QString("127.0.0.2"));
        QCOMPARE(ProxySettings::route().hostName(),QString("127.0.0.2"));
        QCOMPARE(ProxySettings::route().type(),QNetworkProxy::Socks5Proxy);
    }
    void dialogBroadShadowUsesExistingOverlayAndRetires(){
        verifyCatalogueDialogPartialPaint();
        QWidget host;host.resize(900,650);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QPointer<AppDialog> dialog=AppDialog::message(&host,"Title","Message");QVERIFY(dialog);
        auto *panel=dialog->findChild<QWidget *>("sharedDialogPanel");QVERIFY(panel);
        const auto image=dialog->grab().toImage();const qreal dpr=image.devicePixelRatio();
        const int y=qRound(panel->geometry().center().y()*dpr);
        const int nearX=qRound((panel->geometry().left()-Theme::dp(30))*dpr);
        const int farX=qRound((panel->geometry().left()-Theme::dp(100))*dpr);
        QVERIFY(farX>=0);QVERIFY(image.pixelColor(nearX,y).value()<image.pixelColor(farX,y).value());
        dialog->close();QTRY_VERIFY(dialog.isNull());
    }
    void proxyCardAddsAndRemovesEnabledRoutes(){
        auto store=RuntimePaths::settings();const auto old=store.value("network/proxyRoutes"),legacy=store.value("network/proxy");
        store.remove("network/proxyRoutes");store.remove("network/proxy");store.sync();
        const auto restore=qScopeGuard([&]{auto s=RuntimePaths::settings();if(old.isValid())s.setValue("network/proxyRoutes",old);else s.remove("network/proxyRoutes");
            if(legacy.isValid())s.setValue("network/proxy",legacy);else s.remove("network/proxy");s.sync();});
        ProxySettingsCard card;card.resize(700,400);card.show();QVERIFY(QTest::qWaitForWindowExposed(&card));
        auto *enabled=card.findChild<QCheckBox *>("proxyEnabled");QVERIFY(enabled);QVERIFY(enabled->isChecked());
        QVERIFY(enabled->toolTip().contains(QString::fromUtf16(u"\u81ea\u52a8\u5c1d\u8bd5\u4e0b\u4e00\u6761")));
        auto *title=card.findChild<QLabel *>("proxySettingsTitle");QVERIFY(title);
        QCOMPARE(title->y(),card.contentLayout()->contentsMargins().top());
        QCOMPARE(enabled->height(),title->height()+Theme::dp(2));
        QCOMPARE(dynamic_cast<CheckBox *>(enabled)->indicatorSize(),18);
        QVERIFY(enabled->geometry().center().y()>=title->geometry().center().y());
        auto *add=dynamic_cast<ActionButton *>(card.findChild<QAbstractButton *>("addProxyRoute"));QVERIFY(add);QVERIFY(add->text().isEmpty());
        auto *first=dynamic_cast<CheckBox *>(card.findChild<QCheckBox *>("proxyRouteEnabled"));QVERIFY(first);
        QCOMPARE(first->shape(),CheckBox::Shape::Circle);QCOMPARE(first->sizeHint().width(),Theme::dp(24));add->click();
        auto *firstLayout=dynamic_cast<WrapLayout *>(first->parentWidget()->layout());QVERIFY(firstLayout);QCOMPARE(firstLayout->itemSpacing(),Theme::dp(6));
        const auto routeSlots=card.findChildren<QWidget *>("proxyRouteSlot");QCOMPARE(routeSlots.size(),2);
        QCOMPARE(routeSlots.last()->layout()->contentsMargins().top(),Theme::dp(6));
        QCOMPARE(card.findChildren<QCheckBox *>("proxyRouteEnabled").size(),2);
        for(auto *route:card.findChildren<QCheckBox *>("proxyRouteEnabled"))QVERIFY(route->isChecked());
        QCOMPARE(ProxySettings::routes().size(),2);enabled->click();QCOMPARE(ProxySettings::routes().first().type(),QNetworkProxy::NoProxy);
        auto *routes=card.findChild<QWidget *>("proxyRoutesContainer");QVERIFY(routes&&!routes->isEnabled());QVERIFY(!enabled->isChecked());
        for(auto *route:card.findChildren<QCheckBox *>("proxyRouteEnabled"))QVERIFY(!route->isEnabled()&&route->isChecked());
        QVERIFY(!card.findChild<QComboBox *>("proxyProtocolSelect")->isEnabled());QVERIFY(!card.findChild<QLineEdit *>("proxyAddressInput")->isEnabled());QVERIFY(!card.findChild<QSpinBox *>("proxyPortInput")->isEnabled());QVERIFY(!add->isEnabled());
        bool closedToast=false;for(auto *label:card.findChildren<QLabel *>("sharedToastText"))closedToast|=label->text()==QString::fromUtf16(u"\u4fdd\u5b58\u6210\u529f\uff0c\u5df2\u5173\u95ed\u4ee3\u7406");QVERIFY(closedToast);
        enabled->click();QVERIFY(routes->isEnabled());auto *remove=dynamic_cast<ActionButton *>(card.findChild<QAbstractButton *>("removeProxyRoute"));QVERIFY(remove);
        remove->click();QVERIFY(remove->confirmationArmed());QCOMPARE(ProxySettings::routes().size(),2);remove->click();
        QCOMPARE(ProxySettings::routes().size(),1);QTRY_COMPARE(card.findChildren<QAbstractButton *>("removeProxyRoute").size(),0);
        card.findChild<QCheckBox *>("proxyRouteEnabled")->click();QVERIFY(ProxySettings::routes().isEmpty());
    }
    void settingsCardDefaultsAndExplicitInsetsStaySeparate(){
        Surface card(Surface::Kind::Settings),table(Surface::Kind::Table);table.ensureContentLayout();
        QCOMPARE(card.contentLayout()->contentsMargins(),QMargins(Theme::dp(16),Theme::dp(14),Theme::dp(16),Theme::dp(14)));
        QCOMPARE(table.contentLayout()->contentsMargins().left(),Theme::dp(Theme::controlSpacing));
        card.setContentInset(0);QCOMPARE(card.contentLayout()->contentsMargins(),QMargins());
    }
    void inputOutlineHoverTransitionsRetireAndRespectDisabled(){
        QWidget host;QHBoxLayout layout(&host);TextInput text;OptionSelect select;select.addItem("choice");layout.addWidget(&text);layout.addWidget(&select);
        host.resize(500,100);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto point=text.mapToGlobal(text.rect().center());PopupSurface::reconcileContentHover(&host,point);
        QTRY_VERIFY(text.property("sharedInputOutlineProgress").toReal()>.1);
        PopupSurface::reconcileContentHover(&host,host.mapToGlobal(QPoint(0,0)));
        QTRY_COMPARE(text.property("sharedInputOutlineProgress").toReal(),0.);
        QTRY_VERIFY(!text.findChild<QObject *>("sharedInputOutlineMotion"));
        PopupSurface::reconcileContentHover(&host,select.mapToGlobal(select.rect().center()));QTRY_VERIFY(select.property("sharedInputOutlineProgress").toReal()>.1);
        select.setEnabled(false);QTRY_COMPARE(select.property("sharedInputOutlineProgress").toReal(),0.);QTRY_VERIFY(!select.findChild<QObject *>("sharedInputOutlineMotion"));
    }
    void proxyRemovalAnimatesFollowingRowsAndRetiresSlots(){
        auto store=RuntimePaths::settings();const auto old=store.value("network/proxyRoutes"),legacy=store.value("network/proxy");
        store.remove("network/proxyRoutes");store.remove("network/proxy");store.sync();
        const auto restore=qScopeGuard([&]{auto s=RuntimePaths::settings();if(old.isValid())s.setValue("network/proxyRoutes",old);else s.remove("network/proxyRoutes");
            if(legacy.isValid())s.setValue("network/proxy",legacy);else s.remove("network/proxy");s.sync();});
        QWidget host;QVBoxLayout outer(&host);auto *card=new ProxySettingsCard(&host);outer.addWidget(card);outer.addStretch();
        host.resize(760,600);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *add=dynamic_cast<ActionButton *>(card->findChild<QAbstractButton *>("addProxyRoute"));QVERIFY(add);
        add->click();add->click();add->click();QTRY_COMPARE(card->findChildren<QAbstractButton *>("removeProxyRoute").size(),3);
        auto buttons=card->findChildren<QAbstractButton *>("removeProxyRoute");
        auto *following=buttons.at(2)->parentWidget()->parentWidget();QVERIFY(following);
        auto *remove=dynamic_cast<ActionButton *>(buttons.first());QVERIFY(remove);
        const int width=remove->parentWidget()->width();remove->click();QVERIFY(remove->confirmationArmed());
        QTest::qWait(200);QCOMPARE(remove->parentWidget()->width(),width);
        const int before=following->mapTo(card,QPoint()).y();
        remove->click();QCOMPARE(ProxySettings::routes().size(),3);
        QTRY_VERIFY(card->findChild<QVariantAnimation *>("proxyRouteRemovalMotion"));
        int previous=before;bool intermediate=false;QElapsedTimer clock;clock.start();
        while(clock.elapsed()<300){QTest::qWait(15);const int current=following->mapTo(card,QPoint()).y();
            QVERIFY(current<=previous);intermediate|=current<before&&current>before-Theme::dp(30);previous=current;}
        QVERIFY(intermediate);QVERIFY(previous<before);QTRY_VERIFY(!card->findChild<QVariantAnimation *>("proxyRouteRemovalMotion"));
        QCOMPARE(card->findChildren<QWidget *>("proxyRouteSlot").size(),3);
        QPointer<QWidget> lifetime=card;delete card;QVERIFY(lifetime.isNull());
    }
    void proxyRowsKeepFirstRowStableInSettingsScroll(){
        auto store=RuntimePaths::settings();const auto old=store.value("network/proxyRoutes"),legacy=store.value("network/proxy");
        store.remove("network/proxyRoutes");store.remove("network/proxy");store.sync();
        const auto restore=qScopeGuard([&]{auto s=RuntimePaths::settings();if(old.isValid())s.setValue("network/proxyRoutes",old);else s.remove("network/proxyRoutes");
            if(legacy.isValid())s.setValue("network/proxy",legacy);else s.remove("network/proxy");s.sync();});
        QScrollArea scroll;scroll.setWidgetResizable(true);auto *page=new LayoutSettingsPage;scroll.setWidget(page);
        scroll.resize(760,500);scroll.show();QVERIFY(QTest::qWaitForWindowExposed(&scroll));
        auto *card=page->findChild<QWidget *>("proxySettingsSurface");QVERIFY(card);
        auto *first=card->findChild<QWidget *>("proxyRouteEnabled");QVERIFY(first);
        auto *title=card->findChild<QLabel *>("proxySettingsTitle");QVERIFY(title);
        auto *add=card->findChild<QAbstractButton *>("addProxyRoute");QVERIFY(add);
        QTest::qWait(100);
        const QPoint titlePosition=title->mapTo(page,QPoint()),firstPosition=first->mapTo(page,QPoint());
        const auto checkPositions=[&]{QCOMPARE(title->mapTo(page,QPoint()),titlePosition);QCOMPARE(first->mapTo(page,QPoint()),firstPosition);};
        for(int i=0;i<6;++i){add->click();QTest::qWait(50);checkPositions();}
        for(int i=0;i<5;++i){
            auto buttons=card->findChildren<QAbstractButton *>("removeProxyRoute");QVERIFY(!buttons.isEmpty());
            auto *remove=buttons.first();remove->click();QTest::qWait(200);checkPositions();remove->click();
            for(int frame=0;frame<15;++frame){QTest::qWait(15);checkPositions();}
        }
    }
    void sharedSaveCommitIgnoresInitializationAndCoalescesUserTyping(){
        QWidget host;QLineEdit input(&host);host.resize(300,100);host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        QString saved;int writes=0;
        SettingsCommit commit(&host,[&]{if(saved==input.text())return SettingsCommit::Result::Unchanged;
            saved=input.text();++writes;return SettingsCommit::Result::Saved;});
        commit.bind(&input);input.setText("initial");QTest::qWait(400);QCOMPARE(writes,0);
        input.setFocus();input.selectAll();QTest::keyClicks(&input,"new setting");
        QCOMPARE(writes,0);QTRY_COMPARE(writes,1);QCOMPARE(saved,QString("new setting"));
        commit.commit();QCOMPARE(writes,1);
        input.selectAll();QTest::keyClicks(&input,"last edit");host.hide();QCOMPARE(writes,2);
        QCOMPARE(saved,QString("last edit"));
    }
    void adjustmentWheelRequiresClickedFocusAndPointerInside(){
        verifyAdjustmentWheelScrollsContainingView();
        if(QTest::currentTestFailed())return;
        verifyAdjustmentWheelRequiresClickedFocus();
    }
    void closedOptionShowsSelectedItemHint(){
        AppToolTip::install();OptionSelect choice;choice.addItems({"Normal","Low memory"});
        choice.setItemData(0,"Clean unused memory at 50 MB",Qt::ToolTipRole);
        choice.setItemData(1,"Clean unused memory at 30 MB",Qt::ToolTipRole);
        choice.show();QVERIFY(QTest::qWaitForWindowExposed(&choice));
        const auto tip=[]()->QWidget *{for(auto *widget:QApplication::topLevelWidgets())if(widget->objectName()=="sharedHoverTip")return widget;return nullptr;};
        for(int index:{0,1}){
            AppToolTip::hide();choice.setCurrentIndex(index);
            const QPoint point=choice.rect().center();QMouseEvent move(QEvent::MouseMove,point,choice.mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(&choice,&move);
            QEnterEvent enter(point,point,choice.mapToGlobal(point));QApplication::sendEvent(&choice,&enter);
            QTRY_VERIFY(tip()!=nullptr);
            QCOMPARE(tip()->accessibleName(),choice.itemData(index,Qt::ToolTipRole).toString());
        }
        AppToolTip::hide();
    }
    void optionHintsReachSharedMenuActions(){
        OptionSelect choice;choice.addItems({"Automatic","Normal"});
        choice.setItemData(0,"Automatic threshold selection",Qt::ToolTipRole);
        choice.setItemData(1,"Trim unused memory at 50 MB when idle",Qt::ToolTipRole);
        choice.show();choice.showPopup();auto *menu=menuOf(&choice);QVERIFY(menu);
        QVERIFY(menu->toolTipsVisible());QCOMPARE(menu->actions().size(),2);
        QCOMPARE(menu->actions()[0]->toolTip(),choice.itemData(0,Qt::ToolTipRole).toString());
        QCOMPARE(menu->actions()[1]->toolTip(),choice.itemData(1,Qt::ToolTipRole).toString());
        choice.hidePopup();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }
    void disabledCommandsKeepVisualAndActivationStatesConsistent() {
        const bool previous = Theme::dark;
        const auto restore = qScopeGuard([&] { Theme::setDark(previous); });
        for (bool dark : {false, true}) {
            Theme::setDark(dark);
            for (auto appearance : {ActionButton::Appearance::Plain, ActionButton::Appearance::Outline,
                                    ActionButton::Appearance::Primary, ActionButton::Appearance::Danger}) {
                QWidget host; host.setPalette(Theme::palette()); host.setAutoFillBackground(true);
                QAction action("Command"); ActionButton button(&action, {}, 80, &host, appearance);
                host.resize(200, 100); host.show(); button.show();
                QVERIFY(QTest::qWaitForWindowExposed(&host));
                const auto enabled = button.grab().toImage();
                QSignalSpy triggered(&action, &QAction::triggered), clicked(&button, &QAbstractButton::clicked);
                action.setEnabled(false); QVERIFY(!button.isEnabled());
                QCOMPARE(button.cursor().shape(), Qt::ArrowCursor);
                const auto disabled = button.grab().toImage();
                QVERIFY(enabled != disabled);
                button.setDown(true); button.setPopupActive(true);
                QCOMPARE(button.grab().toImage(), disabled);
                QTest::mouseClick(&button, Qt::LeftButton); button.click();
                QCOMPARE(triggered.count(), 0); QCOMPARE(clicked.count(), 0);
                action.setEnabled(true); button.setDown(false); button.setPopupActive(false);
                QVERIFY(button.isEnabled()); QCOMPARE(button.cursor().shape(), Qt::PointingHandCursor);
                button.click(); QCOMPARE(triggered.count(), 1);
            }
        }
    }
    void qtHoverCoordinatesRemainValidUntilLayoutRelocatesControl(){
        QWidget host;host.resize(400,220);host.show();
        OptionSelect choice(&host);choice.addItem("Automatic");choice.setGeometry(10,10,180,40);choice.show();
        const QPointF local(20,20);const QPointF global=choice.mapToGlobal(local.toPoint());
        QMouseEvent move(QEvent::MouseMove,local,global,Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(&choice,&move);
        QEnterEvent enter(local,choice.mapTo(&host,local.toPoint()),global);
        QApplication::sendEvent(&choice,&enter);
        QVERIFY(PopupSurface::pointerOver(&choice));
        choice.move(200,100);QVERIFY(!PopupSurface::pointerOver(&choice));
        const QPointF movedGlobal=choice.mapToGlobal(local.toPoint());
        QMouseEvent moved(QEvent::MouseMove,local,movedGlobal,Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(&choice,&moved);
        QEnterEvent next(local,choice.mapTo(&host,local.toPoint()),movedGlobal);
        QApplication::sendEvent(&choice,&next);QVERIFY(PopupSurface::pointerOver(&choice));
    }
    void staleHoverCannotSurviveLayoutRelocation(){
        QWidget host;host.resize(300,180);host.show();
        OptionSelect choice(&host);choice.addItem("Automatic");choice.setGeometry(500,500,180,40);choice.show();
        choice.setAttribute(Qt::WA_UnderMouse,true);
        QVERIFY(!PopupSurface::pointerOver(&choice));
        PopupSurface::reconcileAnchorHover(&choice);QVERIFY(!choice.underMouse());
    }
    void checkboxTrailingWhitespaceDoesNotToggle(){
        const int previous=Theme::scalePercent();
        for(int scale:{85,100,150,200}){
            Theme::setScalePercent(scale);CheckBox choice("Automatic cleanup");
            choice.resize(choice.sizeHint().width()+Theme::dp(120),choice.sizeHint().height());choice.show();
            QSignalSpy toggled(&choice,&QCheckBox::toggled);
            QTest::mouseClick(&choice,Qt::LeftButton,Qt::NoModifier,QPoint(choice.width()-Theme::dp(20),choice.height()/2));
            QCOMPARE(toggled.count(),0);QVERIFY(!choice.isChecked());
            QTest::mouseClick(&choice,Qt::LeftButton,Qt::NoModifier,QPoint(Theme::dp(8),choice.height()/2));
            QVERIFY(choice.isChecked());
            QTest::mouseClick(&choice,Qt::LeftButton,Qt::NoModifier,QPoint(Theme::dp(35),choice.height()/2));
            QVERIFY(!choice.isChecked());
            QTest::keyClick(&choice,Qt::Key_Space);QVERIFY(choice.isChecked());
        }
        Theme::setScalePercent(previous);
    }
    void initTestCase(){
        QVERIFY(m_root.isValid());QVERIFY(RuntimePaths::initialize(m_root.path(),false));
    }
    void cleanup(){QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);}
    void optionPopupIsAsynchronousAndDestroyedWithOwner(){
        QWidget host;host.resize(500,300);host.show();
        auto *choice=new OptionSelect(&host);choice->addItems({"First","Second"});choice->show();
        bool nested=false;
        QTimer::singleShot(0,choice,[&]{nested=true;if(auto *menu=menuOf(choice))menu->close();});
        choice->showPopup();
        QVERIFY2(!nested,"showPopup must not enter a nested event loop");
        QPointer<QMenu> menu=menuOf(choice);QVERIFY(menu);QVERIFY(menu->isVisible());
        choice->showPopup();QCOMPARE(menuOf(choice),menu.data());
        delete choice;QVERIFY(menu.isNull());
    }
    void optionCloseReopenAndSingleDispatch(){
        OptionSelect choice;choice.addItems({"First","Second"});choice.show();
        QSignalSpy activated(&choice,&QComboBox::activated);
        choice.showPopup();QPointer<QMenu> first=menuOf(&choice);QVERIFY(first);
        choice.hidePopup();QVERIFY(!first->isVisible());
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(first.isNull());
        choice.showPopup();QPointer<QMenu> menu=menuOf(&choice);QVERIFY(menu);
        auto *action=menu->actions().at(1);menu->close();action->trigger();
        QCOMPARE(choice.currentIndex(),1);QCOMPARE(activated.count(),1);
        choice.showPopup();choice.hide();
        QVERIFY(!QApplication::activePopupWidget());
    }
    void optionIndexObserverMayScheduleSelectorDestruction(){
        auto *choice=new OptionSelect;choice->addItems({"First","Second"});choice->show();
        QPointer<OptionSelect> alive=choice;
        QSignalSpy indexChanged(choice,&QComboBox::currentIndexChanged);
        QSignalSpy textChanged(choice,&QComboBox::currentTextChanged);
        QSignalSpy activated(choice,&QComboBox::activated);
        // QComboBox still emits currentTextChanged after currentIndexChanged.
        // Defer sender destruction until Qt's setter and signal dispatch return.
        connect(choice,&QComboBox::currentIndexChanged,choice,&QObject::deleteLater);
        choice->showPopup();auto *menu=menuOf(choice);QVERIFY(menu);
        QPointer<QMenu> popup=menu;
        menu->actions().at(1)->trigger();
        QVERIFY(alive);QCOMPARE(choice->currentIndex(),1);
        QCOMPARE(indexChanged.count(),1);QCOMPARE(indexChanged.first().first().toInt(),1);
        QCOMPARE(textChanged.count(),1);QCOMPARE(textChanged.first().first().toString(),QString("Second"));
        QCOMPARE(activated.count(),1);QCOMPARE(activated.first().first().toInt(),1);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QVERIFY(alive.isNull());QVERIFY(popup.isNull());
    }
    void optionActivationObserverMayDestroySelector(){
        auto *choice=new OptionSelect;choice->addItems({"First","Second"});choice->show();
        QPointer<OptionSelect> alive=choice;
        int calls=0,selected=-1;
        connect(choice,&QComboBox::activated,this,[choice,&calls,&selected](int index){
            ++calls;selected=index;delete choice;
        });
        choice->showPopup();auto *menu=menuOf(choice);QVERIFY(menu);
        QPointer<QMenu> popup=menu;
        menu->actions().at(1)->trigger();
        QCOMPARE(calls,1);QCOMPARE(selected,1);
        QVERIFY(alive.isNull());QVERIFY(popup.isNull());
    }
    void optionPreservesDisabledItems(){
        OptionSelect choice;choice.addItems({"First","Disabled"});
        auto *model=qobject_cast<QStandardItemModel *>(choice.model());QVERIFY(model);
        model->item(1)->setEnabled(false);choice.show();choice.showPopup();
        auto *menu=menuOf(&choice);QVERIFY(menu);QVERIFY(!menu->actions().at(1)->isEnabled());
        choice.hidePopup();
    }
    void toastPlacementExcludesInlineWindowShadow(){
        const int previousScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);});
        for(int scale:{85,100,150}){
            Theme::setScalePercent(scale);FramelessWindow host;host.setContent(new QWidget);host.resize(700,500);host.show();
            QVERIFY(QTest::qWaitForWindowExposed(&host));
            AppToast::show(&host,QString::fromUtf16(u"\u6b64\u6587\u6863\u8d85\u8fc7\u4e00\u4e07\u5b57\u672a\u663e\u793a\u5168"),AppToast::Level::Warning);
            auto *surface=host.findChild<QWidget *>("sharedToastSurface");QVERIFY(surface);
            const auto visible=[&]{const int inset=host.shadowInset();return host.rect().adjusted(inset,inset,-inset,-inset);};
            QVERIFY2(visible().contains(surface->geometry()),"Toast entered the window's inline shadow and would be clipped");
            host.resize(800,600);QCoreApplication::processEvents();QVERIFY(visible().contains(surface->geometry()));
        }
    }
    void toastRepeatGeometryKeepsShortMessageAndCounterVisible(){
        const int previousScale=Theme::scalePercent();const bool previousDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);Theme::setDark(previousDark);});
        const auto message=QString::fromUtf16(u"\u5237\u65b0\u6210\u529f");
        for(bool night:{false,true})for(int scale:{85,100,125,150,200}){
            Theme::setDark(night);Theme::setScalePercent(scale);
            QWidget host;host.resize(Theme::dp(500),Theme::dp(260));host.show();
            QVERIFY(QTest::qWaitForWindowExposed(&host));
            for(int count=1;count<=100;++count){
                AppToast::show(&host,message,AppToast::Level::Success);
                auto *surface=host.findChild<QWidget *>("sharedToastSurface");QVERIFY(surface);
                auto *label=host.findChild<QLabel *>("sharedToastText");QVERIFY(label);
                QCOMPARE(label->text(),message);
                const QFontMetrics metrics(label->font());
                QVERIFY2(label->contentsRect().width()>=metrics.horizontalAdvance(message),qPrintable(QString("Message clipped at repeat %1, scale %2: %3 < %4").arg(count).arg(scale).arg(label->contentsRect().width()).arg(metrics.horizontalAdvance(message))));
                QVERIFY(surface->rect().contains(label->geometry()));
                if(count>1){
                    auto *repeat=host.findChild<QLabel *>("sharedToastRepeat");QVERIFY(repeat);
                    QVERIFY(repeat->isVisible());
                    QCOMPARE(repeat->text(),QString("x %1").arg(count));
                    QVERIFY(repeat->contentsRect().width()>=QFontMetrics(repeat->font()).horizontalAdvance(repeat->text()));
                    QVERIFY(!label->geometry().intersects(repeat->geometry()));
                    QVERIFY(surface->rect().contains(repeat->geometry()));
                }
                QCoreApplication::processEvents();
                QVERIFY(label->contentsRect().width()>=metrics.horizontalAdvance(message));
                if(scale==100&&(count==1||count==2||count==3||count==10||count==100))
                    QVERIFY(surface->grab().save(QCoreApplication::applicationDirPath()+QString("/toast-repeat-%1-%2.png").arg(night?"night":"day").arg(count)));
            }
        }
    }
    void toastDuplicatesReuseSurfaceAndPreserveSelection(){
        QWidget host;host.resize(500,300);host.show();
        AppToast::show(&host,"\u5237\u65b0\u5b8c\u6210",AppToast::Level::Success);
        QPointer<QObject> owner=host.findChild<QObject *>("sharedCommandToast");QVERIFY(owner);
        QPointer<QWidget> surface=host.findChild<QWidget *>("sharedToastSurface");QVERIFY(surface);
        auto *label=host.findChild<QLabel *>("sharedToastText");QVERIFY(label);
        label->setSelection(0,2);
        for(int count=2;count<=12;++count){
            AppToast::show(&host,"\u5237\u65b0\u5b8c\u6210",AppToast::Level::Success);
            QCOMPARE(host.findChild<QObject *>("sharedCommandToast"),owner.data());
            QCOMPARE(host.findChild<QWidget *>("sharedToastSurface"),surface.data());
            QCOMPARE(label->text(),QString("\u5237\u65b0\u5b8c\u6210"));
            QCOMPARE(label->selectedText(),QString::fromUtf16(u"\u5237\u65b0"));
            auto *repeat=host.findChild<QLabel *>("sharedToastRepeat");QVERIFY(repeat);
            QCOMPARE(repeat->text(),QString("x %1").arg(count));
        }
        AppToast::show(&host,"\u5237\u65b0\u5b8c\u6210",AppToast::Level::Warning);
        QVERIFY(owner);QVERIFY(surface);
        QCOMPARE(host.findChildren<QObject *>("sharedCommandToast").size(),2);
        QCOMPARE(host.findChildren<QLabel *>("sharedToastRepeat").size(),1);
        QPointer<QObject> replacement=host.findChild<QObject *>("sharedCommandToast");
        host.hide();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QVERIFY(replacement.isNull());
    }
    void toastMenuReplacementAndHostDestruction(){
        const auto openContext=[](QWidget *widget){QContextMenuEvent event(QContextMenuEvent::Mouse,QPoint(2,2),widget->mapToGlobal(QPoint(2,2)));QApplication::sendEvent(widget,&event);};
        auto *host=new QWidget;host->resize(500,300);host->show();
        AppToast::show(host,"\u7b2c\u4e00\u6761\u901a\u77e5",AppToast::Level::Warning);
        auto *label=host->findChild<QLabel *>("sharedToastText");QVERIFY(label);
        bool nested=false;
        QTimer::singleShot(0,label,[&]{nested=true;if(auto *menu=menuOf(host))menu->close();});
        openContext(label);
        QVERIFY2(!nested,"Toast context menus must not enter a nested event loop");
        QPointer<QMenu> first=menuOf(host);QVERIFY(first);QVERIFY(first->isVisible());
        AppToast::show(host,"\u66ff\u6362\u63d0\u793a",AppToast::Level::Success);QVERIFY(first);QVERIFY(first->isVisible());
        QCOMPARE(host->findChildren<QObject *>("sharedCommandToast").size(),2);
        first->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(first.isNull());
        label=host->findChild<QLabel *>("sharedToastText");QVERIFY(label);
        openContext(label);
        QPointer<QMenu> second=menuOf(host);QVERIFY(second);
        auto *selectAll=second->actions().last();second->close();selectAll->trigger();
        QCOMPARE(label->selectedText(),label->text());
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(second.isNull());
        openContext(label);
        QPointer<QMenu> third=menuOf(host);QVERIFY(third);delete host;QVERIFY(third.isNull());
    }
    void differentToastsStackQueueAndReclaimWithoutOverlap(){
        for(bool night:{false,true})for(int scale:{85,100,125,150,200}){
            Theme::setDark(night);Theme::setScalePercent(scale);
            QWidget host;host.resize(Theme::dp(650),Theme::dp(450));host.show();
            for(int i=0;i<5;++i)AppToast::show(&host,QString("\u901a\u77e5 %1").arg(i),AppToast::Level::Success);
            auto *stack=host.findChild<QObject *>("sharedToastStack");QVERIFY(stack);
            QCOMPARE(stack->property("visibleCount").toInt(),3);QCOMPARE(stack->property("pendingCount").toInt(),2);
            for(auto size:{QSize(650,450),QSize(420,350),QSize(800,600)}){
                host.resize(Theme::dp(size.width()),Theme::dp(size.height()));QCoreApplication::processEvents();
                const auto surfaces=host.findChildren<QWidget *>("sharedToastSurface");QCOMPARE(surfaces.size(),3);
                for(auto *first:surfaces){QVERIFY(first->isVisible());QVERIFY(host.rect().contains(first->geometry()));
                    for(auto *second:surfaces)if(first!=second)QVERIFY(!first->geometry().intersects(second->geometry()));}
            }
            AppToast::show(&host,"\u901a\u77e5 4",AppToast::Level::Success);
            auto *oldest=host.findChild<QObject *>("sharedCommandToast");QVERIFY(oldest);delete oldest;
            QCOMPARE(stack->property("visibleCount").toInt(),3);QCOMPARE(stack->property("pendingCount").toInt(),1);
            for(auto *item:host.findChildren<QObject *>("sharedCommandToast"))delete item;
            const auto labels=host.findChildren<QLabel *>("sharedToastText");
            QVERIFY(std::any_of(labels.cbegin(),labels.cend(),[](auto *label){return label->text()=="\u901a\u77e5 4";}));
            auto *counter=host.findChild<QLabel *>("sharedToastRepeat");QVERIFY(counter);QCOMPARE(counter->text(),QString("x 2"));
            QPointer<QObject> last=host.findChild<QObject *>("sharedCommandToast");host.hide();
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(last.isNull());
        }
        Theme::setScalePercent(100);Theme::setDark(false);
    }
    void replacementDialogsRestoreOriginalFocus(){
        QWidget host;host.resize(650,450);QLineEdit origin(&host);origin.show();host.show();host.activateWindow();
        origin.setFocus();QTRY_COMPARE(QApplication::focusWidget(),&origin);
        QPointer<AppDialog> first=AppDialog::input(&host,"First","Name",[](QString){});
        QTRY_COMPARE(QApplication::focusWidget(),first->editor());
        QPointer<AppDialog> second=AppDialog::input(&host,"Second","Name",[](QString){});
        QPointer<AppDialog> third=AppDialog::message(&host,"Third","Message");
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QVERIFY(first.isNull());QVERIFY(second.isNull());
        third->close();QTRY_COMPARE(QApplication::focusWidget(),&origin);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(third.isNull());
    }
    void dialogsBoundOverflowAndKeepFooterReachable(){
        const int previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,150,200}){
            Theme::setScalePercent(scale);
            QWidget host;host.resize(650,450);host.show();
            QPointer<AppDialog> dialog=AppDialog::input(&host,"Wrapped title",QString("Long content ").repeated(800),[](QString){},"Draft");
            auto *panel=dialog->findChild<QWidget *>("sharedDialogPanel");
            auto *scroll=dialog->findChild<QScrollArea *>("dialogContentScroll");
            auto *accept=dialog->findChild<QWidget *>("dialogAcceptButton");
            QVERIFY(panel);QVERIFY(scroll);QVERIFY(accept);
            for(QSize size:{QSize(650,450),QSize(420,320),QSize(800,600)}){
                host.resize(size);QCoreApplication::processEvents();
                QVERIFY(dialog->rect().contains(panel->geometry()));
                const QRect button(accept->mapTo(dialog,QPoint()),accept->size());
                QVERIFY(dialog->rect().contains(button));
                QTRY_VERIFY(scroll->verticalScrollBar()->maximum()>0);
                QCOMPARE(dialog->editor()->text(),QString("Draft"));
                scroll->ensureWidgetVisible(dialog->editor());QCoreApplication::processEvents();
                QVERIFY(scroll->viewport()->rect().intersects(QRect(dialog->editor()->mapTo(scroll->viewport(),QPoint()),dialog->editor()->size())));
            }
            dialog->close();
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(dialog.isNull());
        }
    }
    void dialogKeepsEditingAndBlocksHostShortcuts(){
        QWidget host;host.resize(650,450);host.show();host.activateWindow();
        QShortcut shortcut(QKeySequence(Qt::Key_F11),&host);QSignalSpy activated(&shortcut,&QShortcut::activated);
        int calls=0;
        QPointer<AppDialog> dialog=AppDialog::input(&host,"Input","Name",[&](QString text){QCOMPARE(text,QString("Changed"));++calls;},"Draft");
        QTest::keyClick(dialog->editor(),Qt::Key_A,Qt::ControlModifier);
        QCOMPARE(dialog->editor()->selectedText(),QString("Draft"));
        QTest::keyClicks(dialog->editor(),"Changed");QTest::keyClick(dialog->editor(),Qt::Key_F11);
        QCOMPARE(activated.count(),0);
        QTest::keyClick(dialog->editor(),Qt::Key_Return);QCOMPARE(calls,1);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(dialog.isNull());
    }
    void shortDialogDoesNotScrollAndHostOwnsOverlay(){
        auto *host=new QWidget;host->resize(650,450);host->show();
        QPointer<AppDialog> dialog=AppDialog::message(host,"Message","Short content");
        QCoreApplication::processEvents();
        auto *scroll=dialog->findChild<QScrollArea *>("dialogContentScroll");QVERIFY(scroll);
        QCOMPARE(scroll->verticalScrollBar()->maximum(),0);
        auto *panel=dialog->findChild<QWidget *>("sharedDialogPanel");QVERIFY(panel);
        QVERIFY(panel->height()<host->height()-Theme::dp(56));
        delete host;QVERIFY(dialog.isNull());
    }
    void dialogCommandsDefaultToRightAlignedRows(){
        const int previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,150,200}){
            Theme::setScalePercent(scale);QWidget host;host.resize(650,450);host.show();
            QPointer<AppDialog> dialog=AppDialog::input(&host,"Input","Name",[](QString){},"Draft");
            auto *accept=dialog->findChild<QWidget *>("dialogAcceptButton");QVERIFY(accept);
            auto *footer=accept->parentWidget();
            for(QSize size:{QSize(650,450),QSize(420,320)}){
                host.resize(size);QCoreApplication::processEvents();
                const auto margins=footer->layout()->contentsMargins();
                QCOMPARE(accept->geometry().right(),footer->width()-margins.right()-1);
                QVERIFY(footer->rect().contains(accept->geometry()));
            }
            dialog->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(ControlLifetimeTest)
#include "control_lifetime_test.moc"
