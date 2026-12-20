#include "ui/controls/file_table.h"
#include "ui/controls/app_menu.h"
#include "ui/models/file_model.h"
#include "generated_application_info.h"
#include "ui/pages/files_page.h"
#include "ui/windows/template_window.h"
#include "ui/controls/action_button.h"
#include "ui/theme/theme.h"
#include "ui/theme/localized_text.h"
#include "ui/theme/theme_transition.h"
#include "ui/theme/theme_appearance.h"
#include "ui/theme/pixel_paint.h"
#include "ui/theme/raster_icons.h"
#include "ui/controls/scroll_style.h"
#include "ui/controls/scale_slider.h"
#include "ui/controls/side_navigation.h"
#include "ui/controls/wrap_layout.h"
#include "ui/delegates/file_delegate.h"
#include "windowing/title_bar.h"
#include <QStyleOptionSlider>
#include <QScrollArea>
#include <QAbstractItemModelTester>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QLabel>
#include <QWheelEvent>
#include <QPainter>
#include <QScrollBar>
#include <QAbstractAnimation>
#include <QHeaderView>
#include "ui/theme/icons.h"
#include "ui/theme/symbol_definitions.h"
#include "ui/controls/surface.h"
#include "ui/controls/separator.h"
#include <QScreen>
#include <QSettings>
#include <QtCore/qscopeguard.h>
#include <QSplitter>
#include <QtTest>
#include "ui/theme/theme_appearance.h"
#include <QTextBrowser>
#include "ui/controls/markdown_view.h"
#include "ui/controls/release_notes_view.h"
#include "ui/controls/changelog_formatter.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include "runtime/runtime_paths.h"
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QTextList>
#include <QTextTable>
#include <QAbstractTextDocumentLayout>
#include <QFontDatabase>
#include <QContextMenuEvent>
#include "ui/controls/app_tool_tip.h"
#include "ui/controls/popup_surface.h"
#include <QHelpEvent>
#include <QEnterEvent>
#include <QTimer>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

class WidgetsContract final : public QObject {
  Q_OBJECT
private:
  static QRect textInk(const QImage &image,int left,int right,const QColor &color){
    const qreal dpr=image.devicePixelRatio();QRect ink;
    for(int y=0;y<image.height();++y)for(int x=qMax(0,qRound(left*dpr));x<qMin(image.width(),qRound(right*dpr));++x){
      const auto pixel=image.pixelColor(x,y);
      if(qAbs(pixel.red()-color.red())<20&&qAbs(pixel.green()-color.green())<20&&qAbs(pixel.blue()-color.blue())<20)
        ink=ink.united(QRect(x,y,1,1));
    }
    return ink;
  }
  static void moveContractPointer(QWidget *widget,QPoint local){
    // Qt event-dispatch contract only, never native desktop input acceptance.
    // QWidget's legacy overload warps the OS cursor instead of dispatching
    // a move when no button is down, which is unavailable on some compositors.
    PopupSurface::trackHover(widget);
    auto *window=widget->window();
    QTest::mouseMove(window->windowHandle(),widget->mapTo(window,local));
  }
private slots:
    void surfaceVariantsShareThemeRadius(){
      const int previous=Theme::scalePercent();
      const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
      Surface toolbar(Surface::Kind::Toolbar),table(Surface::Kind::Table);
      for(int scale:{85,100,125,150,200}){
        Theme::setScalePercent(scale);
        QCOMPARE(toolbar.cornerRadius(),Theme::surfaceRadius());
        QCOMPARE(table.cornerRadius(),toolbar.cornerRadius());
      }
    }
  void symbolsUseSharedThemeAssetsAtEveryDpi(){
    for(bool dark:{false,true})for(const auto &symbol:Icons::symbols)
      for(int size:{22,28,33,44})for(const QColor color:{QColor("#123456"),QColor("#ffffff")}){
        const auto image=RasterIcons::symbol(symbol.id,dark,size,color);
        QVERIFY2(!image.isNull(),symbol.id);QCOMPARE(image.size(),QSize(size,size));
        QCOMPARE(image.cacheKey(),RasterIcons::symbol(symbol.id,dark,size,color).cacheKey());
        const auto pixels=image.toImage();int ink=0;
        for(int y=0;y<size;++y)for(int x=0;x<size;++x){
          const QColor pixel=pixels.pixelColor(x,y);
          if(pixel.alpha()>128){++ink;QVERIFY(qAbs(pixel.red()-color.red())<3);}
        }
        QVERIFY(ink>0);QCOMPARE(pixels.pixelColor(0,0).alpha(),0);
      }
  }
  void standaloneCheckUsesCommandIconProportions(){
    for(int size:{20,30,40,60}){
      QImage image(size,size,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
      {QPainter painter(&image);Icons::paint(painter,image.rect(),"check",Qt::white);}
      QRect ink;for(int y=0;y<size;++y)for(int x=0;x<size;++x)if(image.pixelColor(x,y).alpha()>96)ink=ink.united(QRect(x,y,1,1));
      QVERIFY2(ink.width()>=qRound(size*.68),"A standalone command check must not retain checkbox-interior proportions");
      QVERIFY(ink.left()>=size*.08);QVERIFY(ink.right()<size*.92);QVERIFY(qAbs(ink.center().x()-(size-1)/2.)<=1);
    }
  }
  void appsGridUsesBrightNightPngWithUnchangedDotGeometry(){
    const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
    QList<QImage> variants;
    for(bool night:{true,false}){
      Theme::setDark(night);QImage image(40,40,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
      {QPainter painter(&image);Icons::paint(painter,QRectF(image.rect()),"apps",Theme::text);}
      const QColor expected=Theme::text;
      for(int y:{6,20,34})for(int x:{6,20,34})QCOMPARE(image.pixelColor(x,y),expected);
      for(int gap:{13,27})for(int i=0;i<40;++i){QCOMPARE(image.pixelColor(gap,i).alpha(),0);QCOMPARE(image.pixelColor(i,gap).alpha(),0);}
      for(qreal dpr:{1.,1.25,1.5,2.}){
        const auto asset=RasterIcons::pixmap("apps",night,20,dpr);QVERIFY(!asset.isNull());
        QCOMPARE(asset.size(),QSize(qRound(20*dpr),qRound(20*dpr)));
        QCOMPARE(asset.cacheKey(),RasterIcons::pixmap("apps",night,20,dpr).cacheKey());
      }
      variants.append(image);
      const QString captures=qEnvironmentVariable("FRAME_APPS_CAPTURE_DIR");
      if(!captures.isEmpty()){
        QVERIFY(QDir().mkpath(captures));TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();window.showPage(0);
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.grab().save(QDir(captures).filePath(night?"apps-night.png":"apps-day.png")));
      }
    }
    for(int y=0;y<40;++y)for(int x=0;x<40;++x)QCOMPARE(variants[0].pixelColor(x,y).alpha(),variants[1].pixelColor(x,y).alpha());
  }
  void toolbarOmitsMoveWithoutDeletingItsDefinition(){
    FilesPage page;
    QVERIFY(!page.findChild<QAbstractButton *>("moveActionButton"));
    const auto *action=page.findChild<QAction *>("moveAction");QVERIFY(action);
    QCOMPARE(action->property("glyph").toString(),QString("folder"));
    for(const auto &name:{"downloadActionButton","duplicateActionButton","copyActionButton"})
      QVERIFY(page.findChild<QAbstractButton *>(name));
  }
  void enabledMenuTextUsesStrongVariantOnly(){
    const bool previous=Theme::dark;
    for(bool night:{false,true}){
      Theme::setDark(night);AppMenu menu;menu.addAction("Enabled text");auto *disabled=menu.addAction("Disabled text");disabled->setEnabled(false);
      QCOMPARE(menu.palette().color(QPalette::Active,QPalette::WindowText),Theme::menuEnabledTextColor());
      QCOMPARE(menu.palette().color(QPalette::Inactive,QPalette::WindowText),Theme::menuEnabledTextColor());
      QCOMPARE(Theme::palette().color(QPalette::WindowText),Theme::text);
      Theme::setDark(!night);
      QCOMPARE(menu.palette().color(QPalette::Active,QPalette::WindowText),Theme::menuEnabledTextColor());
      QCOMPARE(Theme::palette(&menu).color(QPalette::Disabled,QPalette::WindowText),Theme::palette().color(QPalette::Disabled,QPalette::WindowText));
      QVERIFY(!disabled->isEnabled());
    }
    Theme::setDark(previous);
  }
  void tooltipHoverStartsAtEntryWithoutNativeHelp(){
    AppToolTip::hide();QWidget source;source.setToolTip("hover intent");
    source.show();QTRY_VERIFY(source.isActiveWindow());
    moveContractPointer(&source,source.rect().center());
    const QPointF point=source.rect().center();
    QCOMPARE(PopupSurface::pointerPosition(),source.mapToGlobal(point.toPoint()));
    QEnterEvent enter(point,point,source.mapToGlobal(point.toPoint()));QApplication::sendEvent(&source,&enter);
    auto *controller=qApp->findChild<QObject *>("sharedToolTipController");QVERIFY(controller);
    auto *timer=controller->findChild<QTimer *>();QVERIFY(timer);QVERIFY(timer->isActive());QCOMPARE(timer->interval(),650);
    for(auto *widget:QApplication::topLevelWidgets())QVERIFY(widget->objectName()!="sharedHoverTip");
    const auto visible=[](){for(auto *widget:QApplication::topLevelWidgets())if(widget->objectName()=="sharedHoverTip")return true;return false;};
    QTRY_VERIFY_WITH_TIMEOUT(visible(),1200);
    AppToolTip::hide();
  }
  void tooltipShadowIsCompactSymmetricAndContinuous(){
    const bool previous=Theme::dark;const int previousScale=Theme::scalePercent();Theme::setScalePercent(100);
    for(qreal dpr:{1.,1.25,1.5,2.}){
      int dayPeak=0;
      for(bool night:{false,true}){
        Theme::setDark(night);const QRectF body(Theme::dp(40),Theme::dp(40),Theme::dp(160),Theme::dp(40));
        QVERIFY(night?Theme::tipShadowStrength()>.78:Theme::tipShadowStrength()<.52);
        QImage image(qCeil(Theme::dp(240)*dpr),qCeil(Theme::dp(120)*dpr),QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
        {QPainter painter(&image);PopupSurface::paintShadow(painter,body,Theme::dp(6),Theme::tipShadowStrength());}
        const int x=qRound(body.center().x()*dpr);int last=255;
        for(int distance=0;distance<qCeil(Theme::tipShadowSpread()*dpr)+3;++distance){
          const int top=image.pixelColor(x,qFloor(body.top()*dpr)-1-distance).alpha();
          const int bottom=image.pixelColor(x,qCeil(body.bottom()*dpr)+distance).alpha();
          QVERIFY(qAbs(top-bottom)<=3);QVERIFY(top<=last+1);
          if(distance)QVERIFY(last-top<=12);
          else {QVERIFY(top>0);if(night)QVERIFY(top>dayPeak);else dayPeak=top;}
          if(distance>=qCeil(Theme::tipShadowSpread()*dpr))QCOMPARE(top,0);
          last=top;
        }
      }
    }
    Theme::setDark(previous);Theme::setScalePercent(previousScale);
  }
  void tooltipTargetChangeRestartsDelayAndLeaveCancels(){
    AppToolTip::hide();QWidget host;host.resize(400,200);QWidget a(&host),b(&host);
    a.setGeometry(0,0,100,100);b.setGeometry(110,0,100,100);a.setToolTip("first target");b.setToolTip("second target");
    host.show();QTRY_VERIFY(host.isActiveWindow());
    const auto enter=[&](QWidget &widget){moveContractPointer(&widget,widget.rect().center());QCoreApplication::processEvents();};
    const auto leave=[&](QWidget &){moveContractPointer(&host,QPoint(20,150));QCoreApplication::processEvents();};
    const auto tip=[]()->QWidget *{for(auto *widget:QApplication::topLevelWidgets())if(widget->objectName()=="sharedHoverTip")return widget;return nullptr;};
    AppToolTip::show(&a,"first target");QPointer<QWidget> old=tip();QVERIFY(old);
    leave(a);enter(b);QVERIFY(old.isNull());QVERIFY(!tip());
    auto *controller=qApp->findChild<QObject *>("sharedToolTipController");QVERIFY(controller);
    auto *timer=controller->findChild<QTimer *>();QVERIFY(timer);QVERIFY(timer->isActive());QCOMPARE(timer->interval(),650);
    QTRY_VERIFY_WITH_TIMEOUT(tip(),1000);QCOMPARE(tip()->accessibleName(),QString("second target"));
    QPointer<QWidget> shown=tip();leave(b);QVERIFY(shown.isNull());
    enter(a);QVERIFY(timer->isActive());leave(a);QVERIFY(!timer->isActive());
    QHelpEvent stale(QEvent::ToolTip,a.rect().center(),a.mapToGlobal(a.rect().center()));QApplication::sendEvent(&a,&stale);
    QVERIFY(!timer->isActive());QVERIFY(!tip());
  }
  void popupOutlineUsesSharedWindowThemeRole(){
    const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
    for(bool night:{false,true}){
      Theme::setDark(night);AppMenu menu;menu.addAction("Shared outline");menu.popup(QPoint(200,200));
      QCoreApplication::processEvents();const auto image=menu.grab().toImage();
      auto windowEdge=Theme::outerOutlineColor();windowEdge.setAlpha(qRound(windowEdge.alpha()*(night?.75:.5)));
      QCOMPARE(Theme::windowOutlineColor(),windowEdge);
      const auto pixel=image.pixelColor(image.width()/2,menu.bodyRect().top());
      QVERIFY(qAbs(pixel.lightness()-Theme::surface.lightness())>20);
      QVERIFY(image.save(QStringLiteral(FRAME_TEST_ROOT "/dev/artifacts/acceptance/menu-outline-%1-%2.png").arg(QGuiApplication::platformName()).arg(night)));
      menu.hide();
    }
  }
  void autoFitUsesPaintedFontAndInlineActionBounds(){
    const int previous=Theme::scalePercent();
    for(int scale:{85,100,125,150,200}){
      Theme::setScalePercent(scale);FileModel model;FileTable table(&model);
      table.resize(1800,400);table.show();QCoreApplication::processEvents();
      auto *header=table.horizontalHeader();
      const QRect cell(0,0,1000,Theme::rowHeight());
      const int right=cell.width()-FileDelegate::inlineActionRect(cell,0).left()+Theme::dp(Theme::iconTextSpacing);
      int maximum=0;
      for(int row=0;row<table.model()->rowCount();++row){
        const auto index=table.model()->index(row,FileModel::Name);
        const int textWidth=QFontMetrics(FileDelegate::rowFont()).horizontalAdvance(index.data().toString());
        const int expected=Theme::tableNameTextInset()+textWidth+right;
        QStyleOptionViewItem option;
        QCOMPARE(table.itemDelegate()->sizeHint(option,index).width(),expected);
        maximum=qMax(maximum,expected);
      }
      const QPoint edge(header->sectionViewportPosition(FileModel::Name)+header->sectionSize(FileModel::Name)-1,header->height()/2);
      QTest::mouseDClick(header->viewport(),Qt::LeftButton,Qt::NoModifier,edge);
      QCoreApplication::processEvents();
      QVERIFY(qAbs(table.columnWidth(FileModel::Name)-maximum)<=2);
      table.selectSourceRow(0);
      QVERIFY(FileDelegate::inlineActionRect(table.visualRect(table.model()->index(0,FileModel::Name)),0).left()>
              table.visualRect(table.model()->index(0,FileModel::Name)).left()+Theme::tableNameTextInset());
    }
    Theme::setScalePercent(previous);
  }
  void adaptiveColumnsPreserveManualDistribution(){
    FileModel model;FileTable table(&model);table.resize(1200,400);table.show();
    QCoreApplication::processEvents();
    const int initial=table.columnWidth(FileModel::Name);
    QVERIFY(initial<table.viewport()->width()*.5);
    table.horizontalHeader()->resizeSection(FileModel::Name,initial-60);
    const qreal ratio=qreal(table.columnWidth(FileModel::Name))/(table.viewport()->width()-Theme::tableSelectionWidth()-60);
    table.resize(1400,400);QCoreApplication::processEvents();
    QVERIFY(qAbs(qreal(table.columnWidth(FileModel::Name))/(table.viewport()->width()-Theme::tableSelectionWidth())-ratio)<.02);
    table.resize(650,400);QCoreApplication::processEvents();
    for(int column=1;column<model.columnCount();++column)QVERIFY(table.columnWidth(column)>Theme::dp(80));
  }
  void allQtTipsShareAppearance(){
    QWidget source;source.show();QTRY_VERIFY(source.isActiveWindow());
    source.setToolTip("shared tip");
    moveContractPointer(&source,source.rect().center());
    QHelpEvent help(QEvent::ToolTip,QPoint(20,20),source.mapToGlobal(QPoint(20,20)));
    QApplication::sendEvent(&source,&help);
    QWidget *tip=nullptr;
    QTRY_VERIFY(([&]{for(auto *widget:QApplication::allWidgets())if(widget->objectName()=="sharedHoverTip")tip=widget;return tip!=nullptr;})());
    QVERIFY(tip);QVERIFY(tip->isVisible());QVERIFY(tip->property("sharedToolTip").toBool());
    QVERIFY(tip->windowFlags().testFlag(Qt::FramelessWindowHint));
    QCOMPARE(tip->font().pixelSize(),Theme::font(Theme::bodyFontPixels()).pixelSize());
    QVERIFY(tip->testAttribute(Qt::WA_TransparentForMouseEvents));
    QCOMPARE(tip->style()->styleHint(QStyle::SH_ToolTip_WakeUpDelay),650);
    const auto image=tip->grab().toImage();
    QVERIFY(!image.isNull());
    QVERIFY(image.save(QStringLiteral(FRAME_TEST_ROOT "/dev/artifacts/acceptance/tooltip-")+QGuiApplication::platformName()+".png"));
    AppToolTip::hide();
  }
  void tooltipDirectionAlphaAndLifetimeMatrix(){
    using P=AppToolTip::Placement;
    const int previous=Theme::scalePercent();const bool dark=Theme::dark;
    for(bool night:{false,true})for(int scale:{85,100,125,150,200}){
      Theme::setDark(night);Theme::setScalePercent(scale);
      QWidget source;source.resize(80,40);source.setToolTip("Shared callout");source.show();QTRY_VERIFY(source.isActiveWindow());
      for(auto placement:{P::Above,P::Below,P::Left,P::Right}){
        AppToolTip::show(&source,"Shared callout",{},placement);
        QCoreApplication::processEvents();QPointer<QWidget> tip;
        for(auto *widget:QApplication::topLevelWidgets())if(widget->objectName()=="sharedHoverTip")tip=widget;
        QVERIFY(tip);QVERIFY(tip->isVisible());
        QVERIFY(tip->windowFlags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(tip->testAttribute(Qt::WA_TranslucentBackground));
#ifdef Q_OS_WIN
        if(QGuiApplication::platformName()=="windows")
        {
          const auto flags=GetWindowLongPtrW(reinterpret_cast<HWND>(tip->winId()),GWL_EXSTYLE);
          QVERIFY(flags&WS_EX_LAYERED);QVERIFY(flags&WS_EX_TRANSPARENT);QVERIFY(flags&WS_EX_NOACTIVATE);
        }
#endif
        const auto image=tip->grab().toImage();QVERIFY(image.hasAlphaChannel());
        for(auto point:{QPoint(0,0),QPoint(image.width()-1,0),QPoint(0,image.height()-1),QPoint(image.width()-1,image.height()-1)})
          QCOMPARE(image.pixelColor(point).alpha(),0);
        QVERIFY(image.pixelColor(image.width()/2,image.height()/2).alpha()>240);
        const auto resolved=P(tip->property("toolTipResolvedPlacement").toInt());
        const bool horizontal=resolved==P::Left||resolved==P::Right;
        const int inward=qMax(1,qRound(Theme::dp(4)*image.devicePixelRatio()));
        const QPoint arrow=tip->property("toolTipArrow").toPoint()*image.devicePixelRatio();
        const int axis=horizontal?(resolved==P::Right?arrow.x()+inward:arrow.x()-inward):
          (resolved==P::Below?arrow.y()+inward:arrow.y()-inward);
        int arrowPixels=0;
        for(int i=0;i<(horizontal?image.height():image.width());++i)
          arrowPixels+=image.pixelColor(horizontal?QPoint(axis,i):QPoint(i,axis)).alpha()>200;
        QVERIFY(arrowPixels>0);QVERIFY(arrowPixels<(horizontal?image.height():image.width())/2);
        const QRect body=tip->property("toolTipBody").toRect();
        const QPoint seam=horizontal?QPoint(resolved==P::Right?body.left():body.right()+1,tip->property("toolTipArrow").toPoint().y()):
          QPoint(tip->property("toolTipArrow").toPoint().x(),resolved==P::Below?body.top():body.bottom()+1);
        QCOMPARE(image.pixelColor(qRound(seam.x()*image.devicePixelRatio()),qRound(seam.y()*image.devicePixelRatio())),Theme::surface);
        const QPoint shadow=horizontal?QPoint(resolved==P::Right?body.right()+Theme::dp(2):body.left()-Theme::dp(2),body.center().y()):
          QPoint(body.center().x(),resolved==P::Above?body.top()-Theme::dp(2):body.bottom()+Theme::dp(2));
        const int alpha=image.pixelColor(qRound(shadow.x()*image.devicePixelRatio()),qRound(shadow.y()*image.devicePixelRatio())).alpha();
        QVERIFY(alpha>0);QVERIFY(alpha<200);
        if(scale==100)QVERIFY(image.save(QStringLiteral(FRAME_TEST_ROOT "/dev/artifacts/acceptance/callout-%1-%2-%3.png").arg(QGuiApplication::platformName()).arg(night).arg(int(placement))));
        AppToolTip::hide();QVERIFY(tip.isNull());
      }
      const QRect screen(0,0,1000,800);const QSize body(140,70);
      QCOMPARE(AppToolTip::layout(QRect(450,0,60,30),body,screen,P::Above).placement,P::Below);
      QCOMPARE(AppToolTip::layout(QRect(450,770,60,30),body,screen,P::Below).placement,P::Above);
      QCOMPARE(AppToolTip::layout(QRect(0,350,30,30),body,screen,P::Left).placement,P::Right);
      QCOMPARE(AppToolTip::layout(QRect(970,350,30,30),body,screen,P::Right).placement,P::Left);
      for(auto anchor:{QRect(0,0,20,20),QRect(980,780,20,20)})
        for(auto placement:{P::Above,P::Below,P::Left,P::Right})
          QVERIFY(screen.adjusted(Theme::dp(8),Theme::dp(8),-Theme::dp(8),-Theme::dp(8)).contains(AppToolTip::layout(anchor,body,screen,placement).geometry));
    }
    Theme::setScalePercent(previous);Theme::setDark(dark);
  }
  void tooltipReusesLiveSourceAndReleasesDestroyedChild(){
    QWidget host;host.show();QTRY_VERIFY(host.isActiveWindow());
    auto *source=new QWidget(&host);source->resize(40,30);source->show();
    AppToolTip::show(source,"first");QPointer<QWidget> first;
    for(auto *widget:QApplication::topLevelWidgets())if(widget->objectName()=="sharedHoverTip")first=widget;
    QVERIFY(first);
    AppToolTip::show(source,"updated content");
    QVERIFY(first);QCOMPARE(first->accessibleName(),QString("updated content"));
    delete source;QVERIFY(first.isNull());QVERIFY(host.isVisible());
  }
  void releaseDateSharesVersionInkCenter(){
    const int previous=Theme::scalePercent();const bool wasDark=Theme::dark;
    for(bool dark:{false,true})for(int scale:{85,100,125,150}){
      Theme::setDark(dark);Theme::setScalePercent(scale);ReleaseNotesView notes;
      notes.resize(80,40);notes.setMarkdownText("## v0.2 (2026-10-19)\n- body");
      notes.resize(700,180);notes.show();
      QCoreApplication::processEvents();const auto image=notes.viewport()->grab().toImage();
      const auto capture=[&](const QString &text){
        auto cursor=notes.document()->find(text);const int end=cursor.selectionEnd();cursor.setPosition(cursor.selectionStart());
        const int left=notes.cursorRect(cursor).left();cursor.setPosition(end);
        return textInk(image,left,notes.cursorRect(cursor).right(),Theme::text);
      };
      const auto version=capture("v0.2"),date=capture("(2026-10-19)");
      QVERIFY(!version.isEmpty());QVERIFY(!date.isEmpty());
      QVERIFY2(qAbs(date.center().y()-version.center().y()-Theme::dp(1)*image.devicePixelRatio())<=qCeil(2.5*image.devicePixelRatio()),
        qPrintable(QString("scale=%1 version=%2 date=%3").arg(scale).arg(version.center().y()).arg(date.center().y())));
    }
    Theme::setScalePercent(previous);Theme::setDark(wasDark);
  }
  void lightTextSelectionIsStrongerWithoutChangingRows(){
    const bool previous=Theme::dark;Theme::setDark(true);Theme::setDark(false);
    auto *appearance=ThemeAppearance::instance();const auto brightness=appearance->brightness(false);
    const auto restore=qScopeGuard([&]{Theme::setDark(false);appearance->preview(appearance->primary(false),brightness);
      appearance->flushPreview();Theme::setDark(previous);});
    appearance->preview(appearance->primary(false),0.);appearance->flushPreview();
    MarkdownView notes;notes.setMarkdownText("selectable text");notes.show();
    QLineEdit editor("editable text");editor.show();
    QPlainTextEdit plain("plain text");plain.show();QLabel label("label text");
    label.setTextInteractionFlags(Qt::TextSelectableByMouse);label.show();QCoreApplication::processEvents();
    for(auto *widget:QList<QWidget *>{&notes,&editor,&plain,&label}){
      const auto selected=widget->palette().color(QPalette::Highlight);
      QVERIFY(selected!=Theme::selection);QVERIFY(selected.lightness()<Theme::selection.lightness());
    }
    notes.setFocus();notes.selectAll();const auto image=notes.viewport()->grab().toImage();int selectedPixels=0;
    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
      selectedPixels+=image.pixelColor(x,y)==QColor("#b9d7f5");
    QVERIFY(selectedPixels>10);
    QCOMPARE(Theme::selection,QColor("#eaf3fd"));
    Theme::setDark(true);QCOMPARE(notes.palette().color(QPalette::Highlight),Theme::selection);
    Theme::setDark(previous);
  }
  void bodyTextUsesModeSpecificBrightnessWithoutChangingOtherRoles(){
    const bool previous=Theme::dark;Theme::setDark(true);Theme::setDark(false);
    QCOMPARE(Theme::text,QColor("#010101"));QCOMPARE(Theme::strongText,QColor("#000000"));
    QCOMPARE(Theme::titleTextColor("brand"),QColor("#191918"));
    QCOMPARE(Theme::titleTextColor("heading"),QColor("#121212"));
    QCOMPARE(Theme::disabledTextColor(),QColor("#51504f"));
    QCOMPARE(Theme::linkTextColor(),QColor("#08375f"));QCOMPARE(Theme::text.alpha(),255);
    QCOMPARE(Theme::accent,QColor("#106ebe"));
    Theme::setDark(true);QCOMPARE(Theme::text,QColor("#e8e8e8"));
    const auto palette=Theme::palette();
    for(auto role:{QPalette::WindowText,QPalette::Text,QPalette::ButtonText,QPalette::ToolTipText})
      QCOMPARE(palette.color(role),Theme::text);
    QCOMPARE(Theme::titleTextColor("caption"),Theme::text);
    QCOMPARE(Theme::strongText,QColor("#ffffff"));QCOMPARE(Theme::disabledTextColor(),QColor("#a19f9d"));
    Theme::setDark(previous);
  }
  void toolbarCommandsUseContentWidthAtEveryScale(){
    const int previous=Theme::scalePercent();
    for(int scale:{85,100,125,150}){
      Theme::setScalePercent(scale);FilesPage page;
      for(const char *name:{"shareActionButton","linkActionButton","deleteActionButton",
                           "downloadActionButton","duplicateActionButton","copyActionButton",
                           "detailsActionButton"}){
        auto *button=page.findChild<QAbstractButton *>(name);QVERIFY(button);
        const int expected=QFontMetrics(button->font()).horizontalAdvance(button->text())
          +Theme::actionIconSize()+Theme::dp(Theme::iconTextSpacing)
          +Theme::dp(2*Theme::buttonPadding);
        QCOMPARE(button->width(),expected);
      }
    }
    Theme::setScalePercent(previous);
  }
  void freshMainWindowFitsAvailableScreenWithoutOverridingSavedGeometry(){
    TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);const QSize available=window.screen()->availableGeometry().size();
    QCOMPARE(window.width(),qMin(989,qMax(window.minimumWidth(),available.width()*7/10)));
    QVERIFY(window.height()<=qMax(window.minimumHeight(),available.height()*4/5));
    QTemporaryDir directory;QVERIFY(directory.isValid());
    const auto previous=qgetenv("WIDGETS_DRIVE_STATE_DIR");
    qputenv("WIDGETS_DRIVE_STATE_DIR",directory.path().toUtf8());
    const auto restore=qScopeGuard([&]{
      if(previous.isNull())qunsetenv("WIDGETS_DRIVE_STATE_DIR");
      else qputenv("WIDGETS_DRIVE_STATE_DIR",previous);
    });
    const QRect saved(70,70,1000,600);
    {QSettings settings(directory.filePath("settings.ini"),QSettings::IniFormat);
      settings.setValue("initial-size-test/normalGeometry",saved);}
    window.setStateKey("initial-size-test");QCOMPARE(window.geometry(),saved);
  }
  void commandAndHeaderTypographyUsesOneUncompressedFont(){
    const int previous=Theme::scalePercent();
    for(int scale:{85,100,125,150}){
      Theme::setScalePercent(scale);FileModel model;FileTable table(&model);
      QCOMPARE(table.horizontalHeader()->font().weight(),QFont::Normal);
      QCOMPARE(table.horizontalHeader()->font().pixelSize(),Theme::dp(Theme::bodyFontPixels()));
      QAction action(UiText::text("Download"));ActionButton button(&action,"download",147);
      QCOMPARE(button.font().weight(),QFont::Normal);
      QCOMPARE(button.font().pixelSize(),Theme::dp(Theme::actionFontPixels()));
      const int needed=QFontMetrics(button.font()).horizontalAdvance(button.text())
        +Theme::actionIconSize()+Theme::dp(Theme::iconTextSpacing+2*Theme::buttonPadding);
      QVERIFY(button.width()>=needed);
    }
    Theme::setScalePercent(previous);
  }
  void initTestCase(){
    UiText::initialize(*qApp);
    QVERIFY(ScrollStyle::install());
#ifdef Q_OS_WIN
    // The offscreen QPA plugin does not enumerate Windows system fonts.
    if(QGuiApplication::platformName()=="offscreen")
      QVERIFY(QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR")+"/Fonts/segoeui.ttf")>=0);
#endif
  }
  void releaseProseAndTablesShareListTextIndent(){
    ReleaseNotesView notes;notes.resize(600,700);
    notes.setMarkdownText("## v1\n- item\n\nparagraph\n\n### Heading\n\n| A | B |\n| --- | --- |\n| x | y |");
    notes.toggleSection(0);notes.show();QCoreApplication::processEvents();
    for(const QString &text:{QString("item"),QString("paragraph"),QString("Heading")})
      QCOMPARE(notes.document()->find(text).blockFormat().leftMargin(),qreal(28));
    auto cursor=notes.document()->find("x");auto *table=cursor.currentTable();QVERIFY(table);
    QCOMPARE(table->format().leftMargin(),qreal(28));
    const auto bounds=notes.document()->documentLayout()->frameBoundingRect(table);
    QVERIFY(bounds.right()<=notes.document()->size().width()+1);
  }
  void disclosureInkAlignsWithVersionTextAtEveryScale(){
    const int previous=Theme::scalePercent();const bool dark=Theme::dark;
    Theme::setDark(false);
    for(int scale:{85,100,125,150}){
      Theme::setScalePercent(scale);ReleaseNotesView view;view.resize(700,300);view.show();
      view.setMarkdownText("## v1.0\n- body");QCoreApplication::processEvents();
      auto *button=view.findChild<QAbstractButton *>("releaseSection0Button");QVERIFY(button);
      for(int state=0;state<2;++state){
        const QImage image=view.viewport()->grab().toImage();const qreal dpr=image.devicePixelRatio();
        const auto ink=[&](QRect logical){
          QRect result;const QRect pixels(qRound(logical.x()*dpr),qRound(logical.y()*dpr),qRound(logical.width()*dpr),qRound(logical.height()*dpr));
          for(int y=pixels.top();y<=pixels.bottom();++y)for(int x=pixels.left();x<=pixels.right();++x){
            if(!image.rect().contains(x,y))continue;const auto color=image.pixelColor(x,y);
            if(qAbs(color.red()-Theme::text.red())<20&&qAbs(color.green()-Theme::text.green())<20&&qAbs(color.blue()-Theme::text.blue())<20)
              result=result.united(QRect(x,y,1,1));
          }
          return result;
        };
        const QRect icon=ink(button->geometry());
        auto cursor=view.document()->find("v1.0");const int end=cursor.selectionEnd();cursor.setPosition(cursor.selectionStart());
        const QRect start=view.cursorRect(cursor);cursor.setPosition(end);const QRect finish=view.cursorRect(cursor);
        const QRect label=ink(start.united(finish));
        QVERIFY(!icon.isEmpty());QVERIFY(!label.isEmpty());
        image.save(QStringLiteral(FRAME_TEST_ROOT "/dev/artifacts/acceptance/header-align-%1-%2.png").arg(scale).arg(state));
        QVERIFY2(qAbs(icon.center().y()-label.center().y())<=qCeil(1.5*dpr),qPrintable(QString("scale=%1 state=%2 icon=%3 label=%4 buttonY=%5 startY=%6").arg(scale).arg(state).arg(icon.center().y()).arg(label.center().y()).arg(button->y()).arg(start.y())));
        view.toggleSection(0);QCoreApplication::processEvents();
      }
    }
    Theme::setScalePercent(previous);Theme::setDark(dark);
  }
  void releaseHeadersUseSharedButtonsAndNavigationKeepsDivider(){
    ReleaseNotesView notes;notes.resize(700,400);notes.show();
    notes.setMarkdownText("## v1\n- body\n## v0\n- previous");
    QCoreApplication::processEvents();
    auto *button=notes.findChild<QAbstractButton *>("releaseSection0Button");
    QVERIFY(button);QVERIFY(dynamic_cast<ActionButton *>(button));
    QCOMPARE(button->width(),button->height());
    auto *next=notes.findChild<QAbstractButton *>("releaseSection1Button");QVERIFY(next);
    QVERIFY(next->y()-(button->y()+button->height())>=Theme::dp(Theme::controlSpacing));
    QVERIFY(notes.grab().save(QCoreApplication::applicationDirPath()+"/release-header-spacing.png"));
    QTest::mouseClick(button,Qt::LeftButton);QVERIFY(notes.sectionExpanded(0));
    QTest::mouseClick(button,Qt::LeftButton);QVERIFY(!notes.sectionExpanded(0));
    button->setFocus();QTest::keyClick(button,Qt::Key_Space);QVERIFY(notes.sectionExpanded(0));
    QVERIFY(!notes.textCursor().hasSelection());
    QString many;
    for(int i=0;i<500;++i)many+=QString("## v%1\n- body\n").arg(i);
    notes.setMarkdownText(many);QCoreApplication::processEvents();
    QVERIFY(notes.findChildren<QAbstractButton *>().size()<20);
    notes.verticalScrollBar()->setValue(notes.verticalScrollBar()->maximum());
    QCoreApplication::processEvents();
    QVERIFY(!notes.findChild<QAbstractButton *>("releaseSection0Button"));
    QVERIFY(notes.findChild<QAbstractButton *>("releaseSection499Button"));
    QVERIFY(notes.findChildren<QAbstractButton *>().size()<20);
    TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1200,800);window.showSavedState();
    QCoreApplication::processEvents();
    auto *splitter=window.findChild<QSplitter *>("navigationSplitter");QVERIFY(splitter);
    const auto image=splitter->grab().toImage();
    const int boundary=splitter->widget(0)->geometry().right();
    QVERIFY(image.pixelColor(qRound(boundary*image.devicePixelRatio()),qRound(200*image.devicePixelRatio()))!=Theme::divider);
  }
  void pageGuttersRemainSymmetricAcrossNavigationAndScale(){
    const int previous=Theme::scalePercent();
    const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
    for(int scale:{85,100,125,150}){
      Theme::setScalePercent(scale);
      TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1600,900);window.showSavedState();
      auto *navigation=window.findChild<SideNavigation *>();QVERIFY(navigation);
      auto *splitter=window.findChild<QSplitter *>("navigationSplitter");QVERIFY(splitter);
      for(bool collapsed:{true,false}){
        navigation->setCollapsed(collapsed);
        for(int page:{0,1,2}){
          window.showPage(page);QCoreApplication::processEvents();
          const auto verify=[&](QWidget *edge){
            const int left=edge->mapTo(splitter,QPoint()).x()-navigation->geometry().right()-1;
            const int right=splitter->width()-edge->mapTo(splitter,QPoint(edge->width(),0)).x();
            QCOMPARE(left,0);
            QCOMPARE(right,Theme::dp(Theme::pageGutter));
          };
          if(page==0){
            int count=0;
            for(auto *widget:window.findChildren<QWidget *>())
              if(auto *surface=dynamic_cast<Surface *>(widget)){verify(surface);++count;}
            QCOMPARE(count,2);
          }else if(page==2){
            auto *notes=window.findChild<QTextBrowser *>("aboutChangelog");QVERIFY(notes);verify(notes);
          }else{
            auto *settings=window.findChild<QWidget *>("layoutSettingsPage");QVERIFY(settings);
            auto *layout=settings->layout();QVERIFY(layout);
            QTRY_COMPARE(layout->geometry().width(),settings->width());
            const auto content=layout->contentsRect();
            const int left=settings->mapTo(splitter,content.topLeft()).x()-navigation->geometry().right()-1;
            const int right=splitter->width()-settings->mapTo(splitter,QPoint(content.right()+1,0)).x();
            QCOMPARE(left,0);QCOMPARE(right,Theme::dp(Theme::pageGutter));
          }
          QVERIFY(splitter->handle(1)->width()>=4);
        }
      }
      auto *toggle=window.findChild<QAction *>("toggleSideNavigation");QVERIFY(toggle);toggle->trigger();
      QTRY_VERIFY(navigation->isHidden());
      for(int page:{0,1,2}){
        window.showPage(page);QCoreApplication::processEvents();
        auto *viewport=window.findChild<QScrollArea *>("pageViewport");QVERIFY(viewport&&viewport->widget());
        for(auto *layout:viewport->widget()->findChildren<QLayout *>())if(layout->property("pageEdgeGutter").isValid()){
          QCOMPARE(layout->contentsMargins().left(),Theme::dp(Theme::pageGutter));
          QCOMPARE(layout->contentsMargins().right(),Theme::dp(Theme::pageGutter));
        }
      }
    }
  }
  void nativeChangelogMatchesReferenceGoldens(){
    QFile file(QStringLiteral(FRAME_TEST_ROOT "/dev/tests/reference/changelog_goldens.json"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto document=QJsonDocument::fromJson(file.readAll());QVERIFY(document.isArray());
    QCOMPARE(document.array().size(),32);
    ChangelogFormatter formatter;
    for(const auto &entry:document.array()){
      const auto item=entry.toObject();const auto source=item["source"].toString();
      QCOMPARE(formatter.html(source,item["scale"].toDouble()),item["html"].toString());
      QCOMPARE(formatter.sections(source),item["sections"].toArray().toVariantList());
    }
  }
  void sharedPageInsetsAndSettingsHeaderRow(){
    TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1200,800);window.showSavedState();QCoreApplication::processEvents();
    QVERIFY(!window.findChild<QAbstractButton *>("navigationToggle"));
    window.showPage(1);QCoreApplication::processEvents();
    auto *settings=window.findChild<QWidget *>("layoutSettingsPage");QVERIFY(settings);
    QCOMPARE(settings->layout()->contentsMargins(),Theme::pageMargins());
    auto *value=window.findChild<QLabel *>("fontScaleValue");
    auto *label=window.findChild<QLabel *>("fontScaleLabel");
    auto *reset=window.findChild<QAbstractButton *>("resetFontScaleButton");QVERIFY(value);QVERIFY(label);QVERIFY(reset);
    QVERIFY(qAbs(value->geometry().center().y()-reset->geometry().center().y())<=1);
    QVERIFY(qAbs(label->geometry().center().y()-reset->geometry().center().y())<=1);
    window.showPage(2);QCoreApplication::processEvents();
    auto *about=window.findChild<QWidget *>("aboutPage");QVERIFY(about);
    QCOMPARE(about->layout()->contentsMargins(),Theme::pageMargins());
  }
  void markdownContextMenuUsesSharedOwner(){
    MarkdownView view;view.resize(400,200);view.setMarkdownText("**Selectable text**");view.show();
    QCoreApplication::processEvents();view.selectAll();bool shared=false,textOnly=false;
    QTimer::singleShot(0,&view,[&]{
      auto *menu=dynamic_cast<AppMenu *>(QApplication::activePopupWidget());shared=menu!=nullptr;
      if(menu){
        textOnly=menu->actions().size()==2;
        for(auto *action:menu->actions())textOnly&=action->icon().isNull();
        auto *copy=menu->findChild<QAction *>("textCopy");
        auto *all=menu->findChild<QAction *>("textSelectAll");
        textOnly&=copy&&all&&copy->text()==UiText::text("Copy")&&all->text()==UiText::text("Select All");
        if(copy)copy->trigger();menu->close();
      }
    });
    const QPoint position(40,40);
    QContextMenuEvent event(QContextMenuEvent::Mouse,position,view.viewport()->mapToGlobal(position));
    QApplication::sendEvent(view.viewport(),&event);QVERIFY(shared);QVERIFY(textOnly);
    QCOMPARE(QApplication::clipboard()->text(),QString("Selectable text"));
  }
  void releaseNotesMatchVersionSectionsAndLazyBodies(){
    ReleaseNotesView view;view.resize(700,400);view.show();
    view.setMarkdownText("# Notes\n\n## v1.0 (2026-10-19)\n\n**Latest body**\n\n- Nested item\n\n## v0.9\n\nOld body\n");
    QCOMPARE(view.sectionCount(),2);QVERIFY(!view.sectionExpanded(0));
    QVERIFY(!view.toPlainText().contains("Latest body"));
    QVERIFY(QMetaObject::invokeMethod(&view,"anchorClicked",Q_ARG(QUrl,QUrl("release-note:0"))));
    QVERIFY(view.sectionExpanded(0));QVERIFY(view.toPlainText().contains("Latest body"));
    QVERIFY(!view.toPlainText().contains("Old body"));
    QCOMPARE(view.document()->find("(2026-10-19)").charFormat().font().pixelSize(),Theme::dp(Theme::auxiliaryFontPixels()));
    const auto cursor=view.document()->find("v1.0");const QPoint point=view.cursorRect(cursor).center();
    QTest::mouseClick(view.viewport(),Qt::LeftButton,Qt::NoModifier,point);
    QVERIFY(!view.sectionExpanded(0));QVERIFY(!view.toPlainText().contains("Latest body"));
    view.setMarkdownText("# Plain heading\n\nNo version headings");
    QCOMPARE(view.sectionCount(),0);QVERIFY(view.toPlainText().contains("No version headings"));
  }
  void aboutNavigationPrecedesSettingsAtEveryScale(){
    const int previous=Theme::scalePercent();
    for(int scale:{85,100,125,150}){
      Theme::setScalePercent(scale);SideNavigation navigation;navigation.resize(220,700);navigation.show();
      for(bool collapsed:{false,true}){
        navigation.setCollapsed(collapsed);QCoreApplication::processEvents();
        auto *files=navigation.findChild<QAbstractButton *>("navigationPage0");
        auto *about=navigation.findChild<QAbstractButton *>("navigationPage2");
        auto *settings=navigation.findChild<QAbstractButton *>("navigationPage1");
        auto *library=navigation.findChild<QAbstractButton *>("navigationPage3");
        auto *items=navigation.findChild<QAbstractButton *>("navigationPage4");
        QVERIFY(files);QVERIFY(about);QVERIFY(settings);QVERIFY(library);QVERIFY(items);
        QCOMPARE(items->y()-files->geometry().bottom()-1,Theme::dp(4));
        QCOMPARE(about->y()-items->geometry().bottom()-1,Theme::dp(4));
        QCOMPARE(library->y()-about->geometry().bottom()-1,Theme::dp(4));
        QCOMPARE(settings->y()-library->geometry().bottom()-1,Theme::dp(4));
        QCOMPARE(about->size(),settings->size());
      }
    }
    Theme::setScalePercent(previous);
    for(bool dark:{false,true})for(qreal dpr:{1.,1.25,1.5,2.}){
      const auto icon=RasterIcons::pixmap("about",dark,20,dpr);QVERIFY(!icon.isNull());
      QCOMPARE(icon.size(),QSize(qRound(20*dpr),qRound(20*dpr)));
      QCOMPARE(icon.toImage().pixelColor(0,0).alpha(),0);
      QCOMPARE(icon.cacheKey(),RasterIcons::pixmap("about",dark,20,dpr).cacheKey());
    }
  }
  void markdownUsesNativeFormattingAndBoundsResources(){
    MarkdownView view;
    view.setMarkdownText("# Heading\n\n**bold** and `code`\n\n- parent\n  - child\n\n"
      "| A | B |\n|---|---|\n| one | two |\n\n```cpp\nint value = 1;\n```\n");
    auto *document=view.document();
    QCOMPARE(document->begin().blockFormat().headingLevel(),1);
    QVERIFY(document->find("bold").charFormat().fontWeight()>QFont::Normal);
    auto parent=document->find("parent").block();auto child=document->find("child").block();
    QVERIFY(parent.textList());QVERIFY(child.textList());
    QVERIFY(child.textList()->format().indent()>parent.textList()->format().indent());
    QVERIFY(document->toPlainText().contains("int value = 1;"));
    bool table=false;for(auto *frame:document->rootFrame()->childFrames())table|=qobject_cast<QTextTable *>(frame)!=nullptr;
    QVERIFY(table);QVERIFY(!view.openExternalLinks());QVERIFY(!view.openLinks());
    QVERIFY(!document->resource(QTextDocument::ImageResource,QUrl("file:///not-a-resource.png")).isValid());
    const int previous=Theme::scalePercent();Theme::setScalePercent(125);
    QCOMPARE(document->defaultFont().pixelSize(),Theme::font(Theme::bodyFontPixels()).pixelSize());
    Theme::setScalePercent(previous);
  }
  void runtimeMarkdownPathsAndUtf8Files(){
    QTemporaryDir packaged,source;QVERIFY(packaged.isValid());QVERIFY(source.isValid());
    for(const auto &root:{packaged.path(),source.path()}){
      QVERIFY(QDir(root).mkpath("ui_runtime/config"));
      QFile file(root+"/ui_runtime/config/release.md");QVERIFY(file.open(QIODevice::WriteOnly));
      file.write("\xEF\xBB\xBF# Heading\n\n");
      file.write(QString::fromUtf16(u"\u66f4\u65b0\u5185\u5bb9").toUtf8());
    }
    const auto name=RuntimePaths::locateConfigFile({packaged.path(),source.path()},"release.md");
    QCOMPARE(name,packaged.path()+"/ui_runtime/config/release.md");
    QVERIFY(RuntimePaths::locateConfigFile({packaged.path()},"../release.md").isEmpty());
    MarkdownView view;QVERIFY(view.loadMarkdownFile(name));
    QCOMPARE(view.document()->begin().blockFormat().headingLevel(),1);
    QVERIFY(view.toPlainText().contains(QString::fromUtf16(u"\u66f4\u65b0\u5185\u5bb9")));
    QFile file(name);QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));file.write("\xFF\xFE");file.close();
    QVERIFY(!view.loadMarkdownFile(name));QVERIFY(view.toPlainText().isEmpty());
    QVERIFY(!view.loadMarkdownFile(source.path()+"/absent.md"));
  }
  void aboutNavigationUsesExistingPageLifecycle(){
    TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QCoreApplication::processEvents();
    QVERIFY(window.findChild<QAbstractButton *>("navigationPage2"));
    QPointer<FileTable> table=window.findChild<FileTable *>();QVERIFY(table);
    window.showPage(2);QCOMPARE(window.currentPage(),2);QVERIFY(table.isNull());
    QPointer<QTextBrowser> markdown=window.findChild<QTextBrowser *>("aboutChangelog");QVERIFY(markdown);
    window.showPage(1);QVERIFY(markdown.isNull());
    window.showPage(0);QCOMPARE(window.findChildren<FileTable *>().size(),1);
  }
  void headerCommandsShareOneResponsiveRow(){
    FilesPage page;page.resize(1800,800);page.show();QCoreApplication::processEvents();
    auto *folder=page.findChild<QAbstractButton *>("folderActionButton");
    auto *create=page.findChild<QAbstractButton *>("createActionButton");
    auto *account=page.findChild<QAbstractButton *>("accountActionButton");
    QVERIFY(folder);QVERIFY(create);QVERIFY(account);
    const auto center=[&page](QWidget *widget){return widget->mapTo(&page,widget->rect().center());};
    QVERIFY(qAbs(center(folder).y()-center(account).y())<=1);
    QVERIFY(qAbs(center(create).y()-center(account).y())<=1);
    for(auto *label:page.findChildren<QLabel *>())QVERIFY(label->text()!="Components");
    auto *divider=page.findChild<QWidget *>("headerCommandsDivider");QVERIFY(divider);
    QVERIFY(center(divider).x()>center(create).x());
  }
  void wheelScrollIsContinuousAccumulatedAndCancellable(){
    ScrollStyle style;QScrollArea area;area.setStyle(&style);
    auto *content=new QWidget;content->setFixedSize(400,3000);area.setWidget(content);
    area.resize(420,300);area.show();QCoreApplication::processEvents();
    auto *bar=area.verticalScrollBar();QVERIFY(bar->maximum()>1000);
    const auto wheel=[&](int delta,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
      const QPointF point(100,100);
      QWheelEvent event(point,area.viewport()->mapToGlobal(point.toPoint()),QPoint(),QPoint(0,delta),
                        Qt::NoButton,modifiers,Qt::NoScrollPhase,false);
      QApplication::sendEvent(area.viewport(),&event);
    };
    QSignalSpy changes(bar,&QScrollBar::valueChanged);
    wheel(-120);QCOMPARE(bar->value(),0);
    QTRY_COMPARE(bar->value(),Theme::dp(72));
    bool intermediate=false;
    for(const auto &change:changes)
      intermediate|=change.first().toInt()>0&&change.first().toInt()<Theme::dp(72);
    QVERIFY(intermediate);
    bar->setValue(0);wheel(-120);wheel(-120);QTRY_COMPARE(bar->value(),Theme::dp(144));
    wheel(120);QTRY_COMPARE(bar->value(),Theme::dp(72));
    wheel(-120);bar->setValue(350);QTest::qWait(130);QCOMPARE(bar->value(),350);
    wheel(-120);area.hide();const int hidden=bar->value();QTest::qWait(130);QCOMPARE(bar->value(),hidden);
  }
  void wheelAxesModifiersAndOwnerLifetime(){
    const int originalScale=Theme::scalePercent();
    ScrollStyle style;auto *area=new QScrollArea;area->setStyle(&style);
    auto *content=new QWidget;content->setFixedSize(1000,3000);area->setWidget(content);
    area->resize(420,300);area->show();QCoreApplication::processEvents();
    QPointer<QObject> owner=area->findChild<QObject *>("sharedWheelScroll",Qt::FindDirectChildrenOnly);
    QVERIFY(owner);QCOMPARE(area->findChildren<QObject *>("sharedWheelScroll",Qt::FindDirectChildrenOnly).size(),1);
    auto *vertical=area->verticalScrollBar();auto *horizontal=area->horizontalScrollBar();
    const auto wheel=[&](Qt::KeyboardModifiers modifiers){
      const QPointF point(100,100);
      QWheelEvent event(point,area->viewport()->mapToGlobal(point.toPoint()),QPoint(),QPoint(0,-120),
                        Qt::NoButton,modifiers,Qt::NoScrollPhase,false);
      QApplication::sendEvent(area->viewport(),&event);
    };
    wheel(Qt::ShiftModifier);QTRY_COMPARE(horizontal->value(),Theme::dp(72));QCOMPARE(vertical->value(),0);
    wheel(Qt::NoModifier);QTRY_COMPARE(vertical->value(),Theme::dp(72));
    const int beforeZoom=vertical->value();
    wheel(Qt::ControlModifier);QTest::qWait(100);QCOMPARE(vertical->value(),beforeZoom);
    Theme::setScalePercent(originalScale);
    wheel(Qt::NoModifier);QTest::keyClick(vertical,Qt::Key_End);
    QTest::qWait(130);QCOMPARE(vertical->value(),vertical->maximum());
    wheel(Qt::ShiftModifier);delete area;QVERIFY(owner.isNull());
  }
  void sharedSpacingMatchesAtEveryScale(){
    const int original=Theme::scalePercent();
    for(int scale:{85,100,125,150}){
      Theme::setScalePercent(scale);FilesPage page;page.resize(1800,800);page.show();
      QCoreApplication::processEvents();
      const auto gap=[&page](QWidget *a,QWidget *b){
        return b->mapTo(&page,QPoint()).x()-a->mapTo(&page,QPoint(a->width(),0)).x();
      };
      for(auto pair:{qMakePair("devicesActionButton","helpActionButton"),
                     qMakePair("helpActionButton","signinActionButton"),
                     qMakePair("signinActionButton","accountActionButton"),
                     qMakePair("headerBrand","folderActionButton"),
                     qMakePair("folderActionButton","membersActionButton")}){
        auto *a=page.findChild<QWidget *>(pair.first);auto *b=page.findChild<QWidget *>(pair.second);
        QVERIFY(a);QVERIFY(b);QCOMPARE(gap(a,b),Theme::dp(Theme::controlSpacing));
      }
    }
    Theme::setScalePercent(original);
  }
  void navigationSplitterRemembersExpandedWidth(){
    TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1200,750);window.show();QCoreApplication::processEvents();
    auto *navigation=window.findChild<SideNavigation *>();
    auto *splitter=window.findChild<QSplitter *>("navigationSplitter");QVERIFY(navigation);QVERIFY(splitter);
    navigation->setCollapsed(false);QCoreApplication::processEvents();
    const int before=navigation->width();auto *handle=splitter->handle(1);
    const QPoint center=handle->rect().center();
    QTest::mousePress(handle,Qt::LeftButton,Qt::NoModifier,center);
    QTest::mouseMove(handle,center+QPoint(50,0));
    QTest::mouseRelease(handle,Qt::LeftButton,Qt::NoModifier,center+QPoint(50,0));
    QVERIFY(navigation->width()>before);const int resized=navigation->width();
    navigation->setCollapsed(true);QCoreApplication::processEvents();
    QCOMPARE(navigation->width(),Theme::dp(44));
    navigation->setCollapsed(false);QCoreApplication::processEvents();
    QCOMPARE(navigation->width(),resized);
  }
  void repeatedHeaderClicksToggleBothDirections(){
    FileModel model;FileTable table(&model);table.resize(1200,400);table.show();table.selectSourceRow(2);
    QCoreApplication::processEvents();auto *header=table.horizontalHeader();
    auto *proxy=static_cast<QSortFilterProxyModel *>(table.model());
    Qt::SortOrder previous=Qt::AscendingOrder;
    for(int click=0;click<4;++click){
      QTest::mouseClick(header->viewport(),Qt::LeftButton,Qt::NoModifier,
        QPoint(header->sectionViewportPosition(FileModel::Name)+Theme::dp(90),header->height()/2));
      QCOMPARE(proxy->sortColumn(),int(FileModel::Name));
      if(click)QVERIFY(proxy->sortOrder()!=previous);
      previous=proxy->sortOrder();QCOMPARE(table.selectedSourceRows(),QList<int>({2}));
    }
  }
  void inlineActionsUseRealSharedButtons(){
    FileModel model;FileTable table(&model);table.resize(1200,400);table.show();table.selectSourceRow(2);
    QVERIFY(QTest::qWaitForWindowExposed(&table));
    auto *share=table.findChild<QAbstractButton *>("inlineShareActionButton");QVERIFY(share);
    auto *more=table.findChild<QAbstractButton *>("inlineMoreActionButton");QVERIFY(more);
    QVERIFY(share->isVisible());QCOMPARE(share->width(),share->height());
    QSignalSpy shared(&table,&FileTable::shareRequested),opened(&table,&FileTable::moreRequested);
    QTest::mousePress(share,Qt::LeftButton);QTest::mouseMove(share,share->rect().center()+QPoint(2,1));
    QTest::mouseRelease(share,Qt::LeftButton,Qt::NoModifier,share->rect().center()+QPoint(2,1));
    QCOMPARE(shared.count(),1);QVERIFY(!table.viewport()->findChild<QWidget *>("sharedSelectionBand"));
    QTest::mouseClick(more,Qt::LeftButton);QCOMPARE(opened.count(),1);
    QCOMPARE(table.selectedSourceRows(),QList<int>({2}));
    moveContractPointer(table.viewport(),table.visualRect(table.currentIndex().siblingAtColumn(FileModel::Name)).topLeft()+QPoint(4,4));
    const QImage idle=share->grab().toImage();moveContractPointer(share,share->rect().center());
    QTRY_VERIFY(share->underMouse());
    QTRY_VERIFY(idle!=share->grab().toImage());
  }
  void toolbarButtonsAreCenteredInPaintedSurface(){
    FilesPage page;page.resize(1600,800);page.show();QCoreApplication::processEvents();
    auto *button=page.findChild<QAbstractButton *>("copyActionButton");QVERIFY(button);
    auto *surface=dynamic_cast<Surface *>(button->parentWidget());QVERIFY(surface);
    const int paintedBottom=surface->height()-Theme::dp(4);
    QVERIFY(qAbs(button->y()-(paintedBottom-button->geometry().bottom()-1))<=1);
  }
  void nameHeaderUsesCompactLabelInset(){
    FileModel model;FileTable table(&model);table.resize(1200,400);table.show();
    QCoreApplication::processEvents();
    auto *header=table.horizontalHeader();const QImage image=header->viewport()->grab().toImage();
    const int start=header->sectionViewportPosition(FileModel::Name);
    QImage expected(image.size(),QImage::Format_ARGB32_Premultiplied);expected.setDevicePixelRatio(image.devicePixelRatio());expected.fill(Theme::surface);
    QPainter painter(&expected);painter.setFont(header->font());painter.setPen(Theme::text);
    painter.drawText(QRect(start+Theme::dp(10),0,header->sectionSize(FileModel::Name)-Theme::dp(10)-20,header->height()),
                     Qt::AlignVCenter|Qt::AlignLeft,UiText::text("Name"));painter.end();
    for(int y=header->height()/2-Theme::dp(10);y<header->height()/2+Theme::dp(10);++y)
      for(int x=start+Theme::dp(8);x<start+Theme::dp(36);++x)
        QCOMPARE(image.pixelColor(x,y),expected.pixelColor(x,y));
  }
  void filesPageSurfacesAlignAndKeepOuterGutters(){
    const int previous=Theme::scalePercent();
    for(int scale:{85,100,125,150}){
      Theme::setScalePercent(scale);FilesPage page;page.resize(1300,800);page.show();
      QCoreApplication::processEvents();
      auto *table=page.findChild<FileTable *>();QVERIFY(table);
      QWidget *tableSurface=table->parentWidget();
      while(tableSurface&&!dynamic_cast<Surface *>(tableSurface))tableSurface=tableSurface->parentWidget();
      QVERIFY(tableSurface);
      auto *browser=table->parentWidget();
      const int inset=Theme::dp(Theme::controlSpacing);
      QCOMPARE(browser->geometry(),tableSurface->rect().adjusted(inset,inset,-inset,-inset));
      const QRect tableBounds(tableSurface->mapTo(&page,QPoint()),tableSurface->size());
      QCOMPARE(tableBounds.left(),Theme::dp(Theme::pageGutter));
      QCOMPARE(page.width()-tableBounds.right()-1,Theme::dp(Theme::pageGutter));
      QVERIFY(page.height()-tableBounds.bottom()-1>=Theme::dp(8));
      QVERIFY(table->columnWidth(FileModel::Selection)<=Theme::dp(44));
      for(int column=0;column<FileModel::ColumnCount;++column){
        QCOMPARE(table->horizontalHeader()->sectionViewportPosition(column),
                 table->visualRect(table->model()->index(0,column)).left());
      }
    }
    Theme::setScalePercent(previous);
  }
  void clippedHairlinesSurviveFractionalPixelPhases(){
    for(qreal dpr:{1.,1.25,1.5,1.75,2.})for(qreal zoom:{1.,1.1,1.25})for(int phase=0;phase<4;++phase){
      QImage image(100,180,QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
      QPainter painter(&image);painter.translate(4+phase*.25,4+phase*.25);painter.scale(zoom,zoom);
      const auto transform=painter.deviceTransform();painter.setClipRect(QRectF(0,0,1,30));
      PixelPaint::separator(painter,QPointF(.5,0),QPointF(.5,30),Qt::white);painter.end();
      const int y=qRound(transform.map(QPointF(.5,15)).y());int visible=0;
      for(int x=0;x<image.width();++x)visible+=image.pixelColor(x,y).alpha()>0;
      QCOMPARE(visible,1);
    }
  }
  void offscreenHairlinesDoNotSnapToViewportEdges(){
    for(qreal dpr:{1.,1.25,1.5,1.75,2.})for(bool vertical:{false,true}){
      QImage image(240,200,QImage::Format_ARGB32_Premultiplied);
      image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
      QPainter painter(&image);painter.setClipRect(QRectF(10,10,50,30));
      for(int axis:{-20,80})
        PixelPaint::separator(painter,vertical?QPointF(axis,10):QPointF(10,axis),
            vertical?QPointF(axis,40):QPointF(60,axis),Qt::white);
      painter.end();
      for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
        QCOMPARE(image.pixelColor(x,y).alpha(),0);
    }
  }
  void partiallyVisibleRowDoesNotMoveItsDividerToTheBottom(){
    FileModel model;FileDelegate delegate;
    QImage image(40,35,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
    QPainter painter(&image);QStyleOptionViewItem option;
    option.rect=QRect(0,0,40,Theme::rowHeight());option.state=QStyle::State_Enabled;
    delegate.paint(&painter,option,model.index(0,FileModel::Selection));painter.end();
    QCOMPARE(image.pixelColor(5,34),Theme::surface);
  }
  void nestedPopupTriggerClosesTheWholeChain(){
    QAction action("");ActionButton button(&action,"more",50);button.move(10,10);button.show();
    AppMenu root;root.setToggleAnchor(&button);auto *child=root.addSubMenu("Nested");child->addAction("Command");
    root.popup(QPoint(200,200));child->popup(QPoint(430,200));QCoreApplication::processEvents();
    QVERIFY(root.isVisible());QVERIFY(child->isVisible());
    const QPoint global=button.mapToGlobal(button.rect().center());
    QMouseEvent event(QEvent::MouseButtonPress,QPointF(child->mapFromGlobal(global)),QPointF(global),
        Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(child,&event);QVERIFY(!root.isVisible());QVERIFY(!child->isVisible());
  }
  void resizableHeaderEdgesHaveShortVisibleGrips(){
    const int previous=Theme::scalePercent();
    for(int scale:{85,100,125,150,200}){
      Theme::setScalePercent(scale);FileModel model;FileTable table(&model);
      table.resize(2200,400);table.show();QCoreApplication::processEvents();
      auto *header=table.horizontalHeader();const auto image=header->viewport()->grab().toImage();
      const int boundary=header->sectionViewportPosition(0)+header->sectionSize(0)-1;
      const qreal ratio=image.devicePixelRatio();
      QCOMPARE(image.pixelColor(qRound(boundary*ratio),qRound(header->height()/2.*ratio)),Theme::headerResizeGripColor());
      QCOMPARE(image.pixelColor(qRound(boundary*ratio),qRound(5*ratio)),Theme::surface);
      const int before=header->sectionSize(1);header->resizeSection(1,before+50);
      QCOMPARE(header->sectionSize(1),before+50);
    }
    Theme::setScalePercent(previous);
  }
  void narrowSeparatorsRetainOnePhysicalPixel(){
    for(auto orientation:{Qt::Horizontal,Qt::Vertical})for(qreal dpr:{1.,1.25,1.5,1.75,2.}){
      Separator line(orientation);line.resize(orientation==Qt::Vertical?QSize(1,25):QSize(25,1));
      QImage image(qCeil(line.width()*dpr),qCeil(line.height()*dpr),QImage::Format_ARGB32_Premultiplied);
      image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
      QPainter painter(&image);line.render(&painter,QPoint(),QRegion(),QWidget::DrawChildren);painter.end();
      bool visible=false;
      for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)visible|=image.pixelColor(x,y).alpha()>0;
      QVERIFY(visible);
    }
  }
  void sharedIconButtonsAreSquareAndPopupPressIsNotReplayed(){
    const int previous=Theme::scalePercent();
    for(int scale:{85,100,125,150,200}){
      Theme::setScalePercent(scale);QAction action("");ActionButton button(&action,"more",70);
      QCOMPARE(button.width(),button.height());
      AppMenu menu;menu.addAction("Command");menu.setToggleAnchor(&button);
      button.move(10,10);button.show();menu.popup(QPoint(200,200));
      const QPoint global=button.mapToGlobal(button.rect().center());
      const QPoint local=menu.mapFromGlobal(global);
      bool blockedAtHide=false;
      connect(&menu,&QMenu::aboutToHide,&menu,[&]{blockedAtHide=menu.testAttribute(Qt::WA_NoMouseReplay);});
      QMouseEvent press(QEvent::MouseButtonPress,QPointF(local),QPointF(global),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
      QApplication::sendEvent(&menu,&press);
      QVERIFY(blockedAtHide);QVERIFY(!menu.isVisible());
    }
    Theme::setScalePercent(previous);
  }
  void checkmarkMatchesOriginalReference() {
    const QImage reference(QStringLiteral(FRAME_TEST_ROOT "/dev/tests/fixtures/original-controls.png"));
    QVERIFY(!reference.isNull());
    const QImage original=reference.copy(56,433,22,22);
    QImage actual(22,22,QImage::Format_ARGB32_Premultiplied);actual.fill(QColor("#0078d4"));
    QPainter painter(&actual);PixelPaint::checkGlyph(painter,QRectF(1,1,20,20),Qt::white);painter.end();
    qint64 error=0;int samples=0;
    for(int y=3;y<19;++y)for(int x=3;x<19;++x){
      if(QPointF(x+.5-11,y+.5-11).manhattanLength()>11)continue;
      const auto a=actual.pixelColor(x,y),b=original.pixelColor(x,y);
      error+=qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());++samples;
    }
    QVERIFY2(double(error)/samples<12,qPrintable(QString::number(double(error)/samples)));
  }
  void rowDividersIncludeTheSelectionColumn() {
    Theme::setScalePercent(100);
    FileModel model;FileDelegate delegate;
    const int selectionWidth=Theme::tableSelectionWidth(),rowHeight=Theme::rowHeight();
    QImage image(selectionWidth+100,rowHeight,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
    QPainter painter(&image);QStyleOptionViewItem option;option.state=QStyle::State_Enabled;
    option.rect=QRect(0,0,selectionWidth,rowHeight);
    delegate.paint(&painter,option,model.index(0,FileModel::Selection));
    option.rect=QRect(selectionWidth,0,100,rowHeight);
    delegate.paint(&painter,option,model.index(0,FileModel::Name));painter.end();
    for(int x=0;x<image.width();++x)QCOMPARE(image.pixelColor(x,Theme::dp(60)),Theme::divider);
    FileTable table(&model);table.resize(800,300);table.show();QCoreApplication::processEvents();
    const auto header=table.horizontalHeader()->viewport()->grab().toImage();
    for(int x:{5,selectionWidth-1,selectionWidth,selectionWidth+5})
      QVERIFY(header.pixelColor(x,header.height()-1)!=Theme::border);
    Surface shell(Surface::Kind::Table);shell.resize(200,180);
    const auto shellImage=shell.grab().toImage();
    QImage expectedShell(shellImage.size(),QImage::Format_ARGB32_Premultiplied);expectedShell.setDevicePixelRatio(shellImage.devicePixelRatio());
    {QPainter painter(&expectedShell);painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.fillRect(shell.bodyRect(),Theme::surfaceBrush(shell.bodyRect()));}
    QCOMPARE(shellImage.pixelColor(100,61),expectedShell.pixelColor(100,61));
  }
  void overflowingMenuKeepsNativeNavigation() {
    ScrollStyle style;
    QCOMPARE(style.styleHint(QStyle::SH_Menu_Scrollable),1);
    QCOMPARE(style.pixelMetric(QStyle::PM_MenuScrollerHeight),Theme::dp(19));
    AppMenu menu;menu.setStyle(&style);
    for(int i=0;i<80;++i)menu.addAction(QStringLiteral("Command %1").arg(i));
    menu.popup(QPoint(50,50));QCoreApplication::processEvents();
    QVERIFY(menu.height()<=QGuiApplication::primaryScreen()->availableGeometry().height());
    QTest::keyClick(&menu,Qt::Key_End);
    QCOMPARE(menu.activeAction(),menu.actions().last());
    QVERIFY(menu.rect().intersects(menu.actionGeometry(menu.actions().last())));
    QTest::keyClick(&menu,Qt::Key_Home);QCOMPARE(menu.activeAction(),menu.actions().first());
    QSignalSpy triggered(menu.actions().first(),&QAction::triggered);
    QTest::keyClick(&menu,Qt::Key_Return);QCOMPARE(triggered.count(),1);
    QVERIFY(!menu.isVisible());
  }
  void compactButtonsFitLongLabelsAndCheckmarkIsNotFilled() {
    const int original=Theme::scalePercent();
    for(int scale:{85,100,125,150,200}){
      Theme::setScalePercent(scale);
      QAction action("Create or upload a new sample");
      ActionButton button(&action,"plus",40,nullptr,ActionButton::Appearance::Primary);
      const int needed=QFontMetrics(Theme::font(Theme::actionFontPixels(),Theme::commandTextWeight)).horizontalAdvance(action.text())
          +Theme::actionIconSize()+Theme::dp(6)+Theme::dp(16);
      QVERIFY(button.width()>=needed);QCOMPARE(button.height(),Theme::actionHeight());
      action.setText("A significantly longer action label after an update");
      QVERIFY(button.width()>=QFontMetrics(Theme::font(Theme::actionFontPixels(),Theme::commandTextWeight)).horizontalAdvance(action.text())
          +Theme::actionIconSize()+Theme::dp(6)+Theme::dp(16));
    }
    Theme::setScalePercent(100);
    FileModel model;FileDelegate delegate;
    QStyleOptionViewItem option;option.rect=QRect(0,0,Theme::tableSelectionWidth(),Theme::rowHeight());
    option.state=QStyle::State_Selected;
    QImage image(option.rect.size(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
    QPainter painter(&image);delegate.paint(&painter,option,model.index(0,FileModel::Selection));painter.end();
    const QPoint interior(qRound(option.rect.width()/2.),
                          qRound(option.rect.height()/2.-Theme::dp(6)));
    QCOMPARE(image.pixelColor(interior),Theme::accent);
    QCOMPARE(Theme::actionRadius(),Theme::dp(6));
    Theme::setScalePercent(original);
  }
  void wrappingToolbarKeepsEveryCommandReachable() {
    QWidget host;auto *layout=new WrapLayout(&host,WrapLayout::Purpose::Commands);
    QList<QAction *> actions;
    for(int i=0;i<12;++i){
      auto *action=new QAction(QStringLiteral("Command %1").arg(i),&host);actions.append(action);
      layout->addWidget(new ActionButton(action,"more",120,&host));
    }
    host.resize(580,400);host.show();QCoreApplication::processEvents();
    const int narrow=layout->heightForWidth(580),wide=layout->heightForWidth(1200);
    QVERIFY(narrow>=wide);QVERIFY(layout->heightForWidth(Theme::dp(120))>wide);
    auto *last=qobject_cast<QAbstractButton *>(layout->itemAt(layout->count()-1)->widget());QVERIFY(last);QVERIFY(last->text().isEmpty());
    for(int i=0;i<layout->count();++i){
      const QRect r=layout->itemAt(i)->geometry();QVERIFY(host.rect().contains(r));
      QSignalSpy spy(actions[i],&QAction::triggered);
      QTest::mouseClick(layout->itemAt(i)->widget(),Qt::LeftButton);QCOMPARE(spy.count(),1);
    }
    QCOMPARE(Theme::chromeIconSize(),19);
    QCOMPARE(Theme::actionIconSize(),20);
  }
  void realTemplateNativeMaximizeFillsClient() {
#ifndef Q_OS_WIN
    QSKIP("Win32 native maximize entry");
#else
    if(QGuiApplication::platformName()!="windows")QSKIP("Requires the Windows desktop platform");
    TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.showPage(1);Theme::setScalePercent(107);
    QCoreApplication::processEvents();
    const auto hwnd=reinterpret_cast<HWND>(window.winId());
    PostMessageW(hwnd,WM_SYSCOMMAND,SC_MAXIMIZE,0);
    QTRY_VERIFY(window.isMaximized());
    RECT client={};GetClientRect(hwnd,&client);
    QTRY_COMPARE(qRound(window.width()*window.devicePixelRatioF()),client.right);
    QTRY_COMPARE(qRound(window.height()*window.devicePixelRatioF()),client.bottom);
    auto *body=window.findChild<QWidget *>("sharedWindowBody");QVERIFY(body);
    QTRY_COMPARE(body->geometry(),window.layout()->contentsRect());
    Theme::setScalePercent(100);
#endif
  }
  void scalingAndNavigationShareStateWithoutRetainingInactivePages() {
    Theme::setScalePercent(100);
    TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QCoreApplication::processEvents();
    auto *nav=window.findChild<SideNavigation *>();QVERIFY(nav);QVERIFY(nav->isCollapsed());
    QPointer<FileTable> previous=window.findChild<FileTable *>();QVERIFY(previous);
    auto *initialProxy=static_cast<QSortFilterProxyModel *>(previous->model());
    initialProxy->sort(FileModel::Name,Qt::DescendingOrder);
    auto *source=static_cast<QSortFilterProxyModel *>(previous->model())->sourceModel();
    const int rows=source->rowCount();
    window.showPage(1);QVERIFY(previous.isNull());
    auto *slider=window.findChild<ScaleSlider *>();QVERIFY(slider);
    Theme::setScalePercent(110);QCOMPARE(slider->value(),110);
    QCOMPARE(window.titleBar()->height(),44);
    QCOMPARE(window.titleBar()->pinButton->width(),35);
    QWheelEvent wheel(QPointF(30,30),QPointF(window.mapToGlobal(QPoint(30,30))),QPoint(),QPoint(0,120),
                      Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);
    QApplication::sendEvent(&window,&wheel);
    QCOMPARE(Theme::scalePercent(),117);QCOMPARE(slider->value(),117);
    slider->setValue(130);QCOMPARE(Theme::scalePercent(),130);
    QCOMPARE(window.findChild<ScaleSlider *>(),slider);
    QPointer<QWidget> settings=window.findChild<QWidget *>("layoutSettingsPage");
    window.showPage(0);QVERIFY(settings.isNull());
    auto *table=window.findChild<FileTable *>();QVERIFY(table);
    QCOMPARE(static_cast<QSortFilterProxyModel *>(table->model())->sourceModel(),source);
    QCOMPARE(static_cast<QSortFilterProxyModel *>(table->model())->sortColumn(),int(FileModel::Name));
    QCOMPARE(static_cast<QSortFilterProxyModel *>(table->model())->sortOrder(),Qt::DescendingOrder);
    QCOMPARE(source->rowCount(),rows);QCOMPARE(table->selectedSourceRows(),QList<int>({2}));
    for(int i=0;i<3;++i){window.showPage(1);window.showPage(0);}
    QCOMPARE(window.findChildren<FileTable *>().size(),1);
    QCOMPARE(window.findChildren<ScaleSlider *>().size(),1);
    Theme::setScalePercent(100);QCOMPARE(window.titleBar()->height(),40);
  }
  void sharedSliderGrooveUsesAbsoluteLeftClick() {
    ScaleSlider slider(nullptr,ScaleSlider::Purpose::Palette);
    slider.setRange(0,1000);slider.setValue(0);slider.resize(400,40);
    QTest::mousePress(&slider,Qt::LeftButton,Qt::NoModifier,QPoint(300,20));
    QVERIFY(slider.value()>700);QVERIFY(slider.isSliderDown());
    QTest::mouseRelease(&slider,Qt::LeftButton,Qt::NoModifier,QPoint(300,20));
    QVERIFY(!slider.isSliderDown());
  }
  void sliderToolTipTracksSignalBlockedValues() {
    ScaleSlider ticks;ticks.setToolTip("legacy override");
    QVERIFY(ticks.toolTip().isEmpty());
    {QSignalBlocker blocker(&ticks);ticks.setValue(125);}
    QVERIFY(ticks.toolTip().isEmpty());
    ticks.setSliderDown(true);ticks.setValue(150);ticks.setSliderDown(false);
    QVERIFY(ticks.toolTip().isEmpty());
    QVERIFY(!ticks.tickLabels().isEmpty());
    ScaleSlider slider(nullptr,ScaleSlider::Purpose::Palette);slider.setRange(350,1000);
    {QSignalBlocker blocker(&slider);slider.setValue(886);}
    QCOMPARE(slider.toolTip(),QString("88.6%"));
    slider.setRange(-1000,1000);
    {QSignalBlocker blocker(&slider);slider.setValue(-200);}
    QCOMPARE(slider.toolTip(),QString("-20.0%"));
  }
  void tableViewportLeaveClearsHoverAndLastSectionFills() {
    FileModel model;FileTable table(&model);table.resize(1000,500);table.show();
    QCoreApplication::processEvents();
    table.setProperty("hoverRow",0);table.viewport()->setProperty("hoverRow",0);
    QEvent leave(QEvent::Leave);QApplication::sendEvent(table.viewport(),&leave);
    QCOMPARE(table.property("hoverRow").toInt(),-1);
    table.setColumnWidth(FileModel::Name,100);QCoreApplication::processEvents();
    auto *header=table.horizontalHeader();
    QVERIFY(header->sectionViewportPosition(FileModel::Sharing)+header->sectionSize(FileModel::Sharing)>=table.viewport()->width());
  }
  void liveScaleDragKeepsItsOriginalScreenRange() {
    Theme::setScalePercent(100);TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showPage(1);
    window.resize(1000,700);window.showSavedState();QCoreApplication::processEvents();
    auto *slider=window.findChild<ScaleSlider *>();QVERIFY(slider);
    QStyleOptionSlider option;option.initFrom(slider);option.orientation=Qt::Horizontal;
    option.minimum=slider->minimum();option.maximum=slider->maximum();option.sliderPosition=slider->value();
    const QRect handle=slider->style()->subControlRect(QStyle::CC_Slider,&option,QStyle::SC_SliderHandle,slider);
    QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,handle.center());QVERIFY(slider->isSliderDown());
    const QPoint target=slider->mapToGlobal(handle.center())+QPoint(80,0);
    const auto move=[&]{
      QMouseEvent event(QEvent::MouseMove,QPointF(slider->mapFromGlobal(target)),QPointF(target),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
      QApplication::sendEvent(slider,&event);
    };
    move();const int value=slider->value();QVERIFY(value>100);QCOMPARE(Theme::scalePercent(),value);
    QCoreApplication::processEvents();move();QCOMPARE(slider->value(),value);
    QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,slider->mapFromGlobal(target));
    QVERIFY(!slider->isSliderDown());Theme::setScalePercent(100);
  }
  void sharedPaintHandlesFillOutlineDividerAndFractionalTransforms() {
    const QColor border(20,100,220),fill(230,240,250);
    for(qreal dpr:{1.,1.25,1.5,1.75,2.})for(qreal scale:{1.,1.1,1.25})for(int phase=0;phase<4;++phase){
      QImage image(280,220,QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
      QPainter painter(&image);painter.translate(3+phase*.25,4+phase*.25);painter.scale(scale,scale);
      const auto transform=painter.deviceTransform();
      PixelPaint::roundedSurface(painter,QRectF(0,0,80,60),6,fill,border);
      PixelPaint::separator(painter,QPointF(0,70),QPointF(80,70),border);
      painter.end();
      const auto bounds=transform.mapRect(QRectF(0,0,80,60));
      const int left=qCeil(bounds.left()-1e-6),top=qCeil(bounds.top()-1e-6);
      const int right=qFloor(bounds.right()+1e-6)-1,bottom=qFloor(bounds.bottom()+1e-6)-1;
      const int x=(left+right)/2,y=(top+bottom)/2;
      for(const QPoint point:{QPoint(x,top),QPoint(x,bottom),QPoint(left,y),QPoint(right,y)})
          QCOMPARE(image.pixelColor(point),border);
      for(const QPoint point:{QPoint(x,top+1),QPoint(x,bottom-1),QPoint(left+1,y),QPoint(right-1,y)})
          QCOMPARE(image.pixelColor(point),fill);
      const int lineY=qRound(transform.map(QPointF(0,70)).y());
      QCOMPARE(image.pixelColor(x,lineY),border);
      QCOMPARE(image.pixelColor(x,lineY-1).alpha(),0);
      QCOMPARE(image.pixelColor(x,lineY+1).alpha(),0);
    }
  }
  void selectionBandHasOnePhysicalPixelOnEveryStraightEdge() {
    FileModel model;FileTable table(&model);table.resize(1100,420);table.show();
    QCoreApplication::processEvents();auto *viewport=table.viewport();
    QTest::mousePress(viewport,Qt::LeftButton,Qt::NoModifier,QPoint(100,300));
    QMouseEvent move(QEvent::MouseMove,QPointF(450,90),QPointF(viewport->mapToGlobal(QPoint(450,90))),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(viewport,&move);
    auto *band=viewport->findChild<QWidget *>("sharedSelectionBand");QVERIFY(band);
    for(qreal dpr:{1.,1.25,1.5,1.75,2.})for(int phase=0;phase<4;++phase){
      QImage image(qCeil((band->width()+24)*dpr),qCeil((band->height()+24)*dpr),QImage::Format_ARGB32_Premultiplied);
      image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
      const QPoint offset(4+phase,6+phase);
      {QPainter painter(&image);painter.translate(offset);band->render(&painter);}
      const QRectF bounds=QRectF(100,90,351,211).translated(offset);
      const int cx=qRound(bounds.center().x()*dpr),cy=qRound(bounds.center().y()*dpr);
      auto profile=[&](bool vertical,int center,int begin,int end){
        int strong=0;
        for(int i=begin;i<end;++i){
          const int alpha=qAlpha(image.pixel(vertical?center:i,vertical?i:center));
          if(alpha>200){++strong;QCOMPARE(alpha,255);}
        }
        QCOMPARE(strong,1);
      };
      profile(true,cx,qMax(0,qFloor(bounds.top()*dpr)-1),qCeil(bounds.top()*dpr)+5);
      profile(true,cx,qFloor(bounds.bottom()*dpr)-5,qCeil(bounds.bottom()*dpr)+1);
      profile(false,cy,qMax(0,qFloor(bounds.left()*dpr)-1),qCeil(bounds.left()*dpr)+5);
      profile(false,cy,qFloor(bounds.right()*dpr)-5,qCeil(bounds.right()*dpr)+1);
    }
    QTest::mouseRelease(viewport,Qt::LeftButton,Qt::NoModifier,QPoint(450,90));
  }
  void themeOwnsPlatformIndependentShadowStrength() {
    const bool previous=Theme::dark;
    Theme::setDark(false);QCOMPARE(Theme::windowShadowOpacity(),0.5);QCOMPARE(Theme::popupShadowOpacity(),0.25);
    Theme::setDark(true);QCOMPARE(Theme::windowShadowOpacity(),1.0);QCOMPARE(Theme::popupShadowOpacity(),0.65);
    Theme::setDark(previous);
  }
  void selectionBandTracksDragAndReleasesResources() {
    FileModel model;
    FileTable table(&model);table.resize(1100,420);table.show();
    QCoreApplication::processEvents();
    auto *view=table.viewport();
    const QPoint start(100,300),end(450,90);
    QTest::mousePress(view,Qt::LeftButton,Qt::NoModifier,start);
    QMouseEvent move(QEvent::MouseMove,end,view->mapToGlobal(end),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(view,&move);
    auto *band=view->findChild<QWidget *>("sharedSelectionBand");
    QVERIFY(band);QVERIFY(band->isVisible());
    QVERIFY(band->testAttribute(Qt::WA_TransparentForMouseEvents));
    QVERIFY2(band->geometry().contains(end),qPrintable(QString("band=%1,%2 %3x%4 end=%5,%6")
        .arg(band->x()).arg(band->y()).arg(band->width()).arg(band->height()).arg(end.x()).arg(end.y())));
    QTest::mouseRelease(view,Qt::LeftButton,Qt::NoModifier,end);
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    QVERIFY(!view->findChild<QWidget *>("sharedSelectionBand"));
    QCOMPARE(table.selectedSourceRows(),QList<int>({1,2}));
    QTest::mousePress(view,Qt::LeftButton,Qt::ControlModifier,start);
    QApplication::sendEvent(view,&move);
    QTest::mouseRelease(view,Qt::LeftButton,Qt::ControlModifier,end);
    QVERIFY(table.selectedSourceRows().isEmpty());
    table.selectionModel()->select(table.model()->index(0,0),QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    QCOMPARE(table.selectedSourceRows(),QList<int>({0}));
    QTest::mousePress(view,Qt::LeftButton,Qt::ShiftModifier,start);
    QApplication::sendEvent(view,&move);
    QTest::mouseRelease(view,Qt::LeftButton,Qt::ShiftModifier,end);
    QCOMPARE(table.selectedSourceRows(),QList<int>({0,1,2}));
    QTest::mousePress(view,Qt::LeftButton,Qt::NoModifier,start);
    QApplication::sendEvent(view,&move);
    QVERIFY(view->findChild<QWidget *>("sharedSelectionBand"));
    QTest::keyClick(&table,Qt::Key_Escape);
    QVERIFY(!view->findChild<QWidget *>("sharedSelectionBand"));
  }
  void sharedScrollStyleKeepsNativeInteractionAndLifetime() {
    ScrollStyle style;
    for(auto orientation:{Qt::Vertical,Qt::Horizontal}){
      QScrollBar bar(orientation);bar.setStyle(&style);bar.setRange(0,100);bar.setPageStep(20);
      bar.resize(orientation==Qt::Vertical?QSize(10,240):QSize(240,10));bar.show();
      QCoreApplication::processEvents();
      QCOMPARE(bar.findChildren<QObject *>("sharedScrollMotion").size(),1);
      QCOMPARE(bar.contextMenuPolicy(),Qt::PreventContextMenu);
      QCOMPARE(style.pixelMetric(QStyle::PM_ScrollBarExtent),Theme::scrollTriggerWidth());
      QCOMPARE(style.pixelMetric(QStyle::PM_ScrollView_ScrollBarOverlap),Theme::scrollTriggerWidth());
      QCOMPARE(style.styleHint(QStyle::SH_ScrollBar_Transient),1);
      QStyleOptionSlider option;option.initFrom(&bar);option.rect=bar.rect();
      option.orientation=orientation;option.minimum=0;option.maximum=100;option.pageStep=20;
      option.sliderPosition=0;option.upsideDown=false;
      QImage idle(bar.size(),QImage::Format_ARGB32_Premultiplied);idle.fill(Qt::transparent);
      {QPainter painter(&idle);style.drawComplexControl(QStyle::CC_ScrollBar,&option,&painter,&bar);}
      for(int y=0;y<idle.height();++y)for(int x=0;x<idle.width();++x)QCOMPARE(qAlpha(idle.pixel(x,y)),0);
      QEvent initialLeave(QEvent::Leave);QApplication::sendEvent(&bar,&initialLeave);
      QTRY_VERIFY(bar.property("scrollExpansion").toReal()<.1);
      bar.triggerAction(QAbstractSlider::SliderSingleStepAdd);
      QTRY_VERIFY(bar.property("scrollVisibility").toReal()>.9);
      QCOMPARE(bar.property("scrollExpansion").toReal(),0.0);
      auto *idleDelay=qobject_cast<QAbstractAnimation *>(bar.findChild<QObject *>("sharedScrollIdle"));
      QVERIFY(idleDelay);QCOMPARE(idleDelay->duration(),2000);
      idleDelay->setCurrentTime(idleDelay->duration());
      QTRY_VERIFY(bar.property("scrollVisibility").toReal()<.1);
      bar.setValue(0);const auto thumb=style.subControlRect(QStyle::CC_ScrollBar,&option,QStyle::SC_ScrollBarSlider,&bar);
      QVERIFY(!thumb.isEmpty());
      QVERIFY(style.subControlRect(QStyle::CC_ScrollBar,&option,QStyle::SC_ScrollBarAddLine,&bar).isEmpty());
      QCOMPARE(style.hitTestComplexControl(QStyle::CC_ScrollBar,&option,thumb.center(),&bar),QStyle::SC_ScrollBarSlider);
      QTest::mousePress(&bar,Qt::LeftButton,Qt::NoModifier,thumb.center());
      QVERIFY(bar.isSliderDown());
      QTest::mouseMove(&bar,orientation==Qt::Vertical?QPoint(5,170):QPoint(170,5));
      QTest::mouseRelease(&bar,Qt::LeftButton,Qt::NoModifier,orientation==Qt::Vertical?QPoint(5,170):QPoint(170,5));
      QVERIFY(bar.value()>0);
      QTest::keyClick(&bar,Qt::Key_End);QCOMPARE(bar.value(),100);
      QTest::keyClick(&bar,Qt::Key_Home);QCOMPARE(bar.value(),0);
      QEnterEvent enter(QPointF(5,5),QPointF(5,5),QPointF(5,5));QApplication::sendEvent(&bar,&enter);
      QTRY_VERIFY(bar.property("scrollExpansion").toReal()>.9);
      QTRY_VERIFY(bar.property("scrollVisibility").toReal()>.9);
      QEvent leave(QEvent::Leave);QApplication::sendEvent(&bar,&leave);
      QTRY_VERIFY(bar.property("scrollExpansion").toReal()<.1);
      bar.hide();QCOMPARE(bar.property("scrollExpansion").toReal(),0.0);QCOMPARE(bar.property("scrollVisibility").toReal(),0.0);
    }
  }
  void themeFadeReentryAndCleanup() {
    TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();
    QCoreApplication::processEvents();
    auto *appearance=ThemeAppearance::instance();QSignalSpy progress(appearance,&ThemeAppearance::transitionProgress);
    const bool initial=Theme::dark;
    Theme::toggleWithFade(&window);
    QVERIFY(appearance->transitionActive());
    QCOMPARE(Theme::dark,!initial);
    const auto *table=window.findChild<FileTable *>();
    QVERIFY(table);
    QCOMPARE(table->viewport()->palette().color(QPalette::Base),Theme::surface);
    QPointer<QWidget> previous=window.findChild<QWidget *>("themeFadeOverlay");
    QVERIFY(previous);
    QVERIFY(previous->testAttribute(Qt::WA_TransparentForMouseEvents));
    Theme::toggleWithFade(&window);
    QVERIFY(previous.isNull());
    QCOMPARE(Theme::dark,initial);
    QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<QWidget *>("themeFadeOverlay"),1000);
    QVERIFY(!appearance->transitionActive());QVERIFY(!progress.isEmpty());
    Theme::toggleWithFade(&window);
    window.resize(900,500);
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    QVERIFY(!window.findChild<QWidget *>("themeFadeOverlay"));
    QVERIFY(!appearance->transitionActive());
    Theme::setDark(initial);
  }
  void smallWindowKeepsContentReachable() {
    TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);
    QCOMPARE(window.minimumWidth(),640+window.shadowInset()*2);
    QCOMPARE(window.minimumHeight(),278+window.shadowInset()*2);
    window.resize(window.minimumSize());window.showSavedState();
    QCoreApplication::processEvents();
    auto *scroll=window.findChild<QScrollArea *>();
    QVERIFY(scroll);
    QCOMPARE(scroll->horizontalScrollBar()->maximum(),0);
    auto *table=window.findChild<FileTable *>();QVERIFY(table);
    QCOMPARE(table->horizontalScrollBarPolicy(),Qt::ScrollBarAsNeeded);
    QVERIFY(scroll->verticalScrollBar()->maximum()>0);
    auto *bar=scroll->verticalScrollBar();
    QVERIFY(bar->isVisible());
    QEnterEvent enter(QPointF(5,50),QPointF(5,50),QPointF(5,50));QApplication::sendEvent(bar,&enter);
    QTRY_VERIFY(bar->property("scrollExpansion").toReal()>.9);
  }
  void iconOnlyButtonCentersItsPaintedContent() {
    for(const QString &glyph:{QString("chevron"),QString("chevron-down"),QString("chevron-right")}){
    QAction action;
    ActionButton button(&action,glyph,60);
    QImage image(button.size(),QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);button.render(&image);
    QRect ink;
    for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
      const QColor pixel=image.pixelColor(x,y);
      if(pixel.red()<150&&pixel.green()<150&&pixel.blue()<150)
        ink=ink.united(QRect(x,y,1,1));
    }
    QVERIFY(!ink.isEmpty());
    QVERIFY(qAbs(ink.center().x()-button.rect().center().x())<=1);
    QVERIFY(qAbs(ink.center().y()-button.rect().center().y())<=2);
    }
  }
  void menuKeepsStandardActionAndKeyboardBehavior() {
    AppMenu menu;
    QAction action("Copy link");
    action.setShortcut(QKeySequence::Copy);
    menu.addAction(&action);
    auto *submenu = menu.addSubMenu("More");
    submenu->addAction("Details");
    QVERIFY(dynamic_cast<AppMenu *>(submenu) != nullptr);
    QSignalSpy triggered(&action, &QAction::triggered);
    menu.popup(QPoint(100, 100));
    QCoreApplication::processEvents();
    menu.setActiveAction(&action);
    QTest::keyClick(&menu, Qt::Key_Return);
    QCOMPARE(triggered.count(), 1);
    QVERIFY(!menu.isVisible());
    QVERIFY(menu.testAttribute(Qt::WA_TranslucentBackground));
    QVERIFY(menu.windowFlags().testFlag(Qt::NoDropShadowWindowHint));
  }
  void modelNotificationsAndValidation() {
    FileModel model;
    QAbstractItemModelTester tester(
        &model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    QCOMPARE(model.rowCount(), 3);
    QVERIFY(!model.removeRows(-1, 1));
    QVERIFY(!model.setData(model.index(0, FileModel::Name), " ", Qt::EditRole));
    QVERIFY(model.setData(model.index(0, FileModel::Name), "Renamed.zip",
                          Qt::EditRole));
    QCOMPARE(model.entry(0).name, QString("Renamed.zip"));
    model.duplicate(0);
    QCOMPARE(model.rowCount(), 4);
    QCOMPARE(model.entry(3).name, UiText::text("Copy of ")+"Renamed.zip");
    model.toggleShared(0);
    QVERIFY(!model.entry(0).shared);
    QVERIFY(model.removeRows(0, 2));
    QCOMPARE(model.rowCount(), 2);
  }
  void sortingPreservesSelectionIdentity() {
    FileModel model;
    FileTable view(&model);
    view.resize(1263, 350);
    view.show();
    view.selectSourceRow(2);
    auto *proxy = static_cast<QSortFilterProxyModel *>(view.model());
    proxy->sort(FileModel::Name, Qt::DescendingOrder);
    QCOMPARE(view.selectedSourceRows(), QList<int>({2}));
    QCOMPARE(proxy->index(0, FileModel::Name).data().toString(),
             model.entry(2).name);
  }
  void largeModelDoesNotCreatePerCellWidgets() {
    class PaintCounter final : public QStyledItemDelegate {
    public:
      using QStyledItemDelegate::QStyledItemDelegate;
      mutable int calls=0;
      void paint(QPainter *p,const QStyleOptionViewItem &option,const QModelIndex &index) const override {
        ++calls;FileDelegate delegate;delegate.paint(p,option,index);
      }
    };
    FileModel model;
    FileTable view(&model);
    view.resize(1263, 350);
    view.show();
    QCoreApplication::processEvents();
    int widgets = view.findChildren<QWidget *>().size();
    for (int i = 0; i < 2000; ++i)
      model.append({QString("File %1.zip").arg(i), "Just now", {}, i, false});
    QCoreApplication::processEvents();
    view.scrollToBottom();
    QCoreApplication::processEvents();
    QCOMPARE(view.findChildren<QWidget *>().size(), widgets);
    QVERIFY(view.verticalScrollBar()->value() > 0);
    QCOMPARE(model.rowCount(), 2003);
    auto *counter=new PaintCounter(&view);view.setItemDelegate(counter);
    for(int position:{0,view.verticalScrollBar()->maximum()/2,view.verticalScrollBar()->maximum()}){
      view.verticalScrollBar()->setValue(position);QCoreApplication::processEvents();counter->calls=0;
      QVERIFY(!view.viewport()->grab().isNull());
      QVERIFY(counter->calls>0);
      QVERIFY(counter->calls<=(view.viewport()->height()/Theme::rowHeight()+2)*model.columnCount());
    }
  }
  void inlineEditorUsesModel() {
    FileModel model;
    FileTable view(&model);
    view.resize(1263, 350);
    view.show();
    auto index = view.model()->index(0, FileModel::Name);
    view.setCurrentIndex(index);
    view.edit(index);
    QCoreApplication::processEvents();
    auto *editor = view.findChild<QLineEdit *>();
    QVERIFY(editor);
    editor->setText("Edited.zip");
    QTest::keyClick(editor, Qt::Key_Return);
    QTRY_COMPARE(model.entry(0).name, QString("Edited.zip"));
  }
  void defaultFilesUseApplicationIdentity() {
    FileModel model;
    const QString prefix = QString::fromLatin1(ApplicationInfo::product) + "-" +
                           QString::fromLatin1(ApplicationInfo::version);
    const QStringList suffixes{"-portable-win64.zip", "-portable-linux64.zip", "-source.zip"};
    QCOMPARE(model.rowCount(), suffixes.size());
    for (int row = 0; row < model.rowCount(); ++row) {
      const QString expected = prefix + suffixes[row];
      QCOMPARE(model.entry(row).name, expected);
      for (int role : {Qt::DisplayRole, Qt::EditRole, Qt::ToolTipRole, Qt::AccessibleTextRole})
        QCOMPARE(model.data(model.index(row, FileModel::Name), role).toString(), expected);
    }
  }
  void sharedActionsFollowSelection() {
    FilesPage page;
    page.resize(1350, 604);
    page.show();
    auto *view = page.findChild<FileTable *>();
    QVERIFY(view);
    auto *proxy = static_cast<QSortFilterProxyModel *>(view->model());
    auto *model = static_cast<FileModel *>(proxy->sourceModel());
    auto *copy = page.findChild<QAction *>("linkAction");
    QVERIFY(copy);
    copy->trigger();
    QVERIFY(QApplication::clipboard()->text().contains(model->entry(2).name));
    page.findChild<QAction *>("shareAction")->trigger();
    QVERIFY(!model->entry(2).shared);
    page.findChild<QAction *>("deleteAction")->trigger();
    QCOMPARE(model->rowCount(), 2);
    QVERIFY(!copy->isEnabled());
    view->selectSourceRow(0);
    QVERIFY(copy->isEnabled());
  }
  void repeatedPageDestructionReleasesModelAndView() {
    for (int i = 0; i < 10; ++i) {
      auto *page = new FilesPage;
      QPointer<FileTable> view = page->findChild<FileTable *>();
      QPointer<QAbstractItemModel> model =
          static_cast<QSortFilterProxyModel *>(view->model())->sourceModel();
      delete page;
      QVERIFY(view.isNull());
      QVERIFY(model.isNull());
    }
  }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(WidgetsContract)
#include "widgets_test.moc"
