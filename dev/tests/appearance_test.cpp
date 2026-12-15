#include <QtTest>
#include <type_traits>
#include "runtime/runtime_paths.h"
#include <QTemporaryDir>
#include <QSettings>
#include <QFutureWatcher>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QLineEdit>
#include <QCheckBox>
#include <QSlider>
#include <QWindow>
#include <QAction>
#include <QVariantAnimation>
#include <QDir>
#include <QtCore/qscopeguard.h>
#include "ui/theme/theme.h"
#include "ui/theme/icons.h"
#include "ui/theme/raster_icons.h"
#include "ui/theme/pixel_paint.h"
#include "ui/theme/theme_appearance.h"
#include "ui/theme/theme_spectrum.h"
#include "ui/controls/color_wheel.h"
#include "ui/controls/action_button.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/title_status.h"
#include "ui/controls/text_input.h"
#include "ui/controls/surface.h"
#include "ui/controls/scroll_style.h"
#include "ui/controls/wrap_layout.h"
#include "ui/controls/scale_slider.h"
#include "ui/controls/option_select.h"
#include "ui/controls/separator.h"
#include "windowing/title_bar.h"
#include <QStyleOptionSlider>
#include <QScrollArea>
#include <QScrollBar>
#include <QLabel>
#include <QSplitter>
#include <QSplitterHandle>
#include <QPainter>
#include <QHeaderView>
#include "ui/controls/file_table.h"
#include "ui/controls/release_notes_view.h"
#include "ui/windows/template_window.h"
#include "runtime/resource_monitor.h"
#include "runtime/process_stats_backend.h"

#include "helpers/surface_field_endpoints.h"
class AppearanceTest final : public QObject {
    Q_OBJECT
    QTemporaryDir m_settings;
private slots:
    void archiveZipperRetainsDarkHorizontalDetailAtSmallSizes(){
        QImage sheet(640,280,QImage::Format_ARGB32_Premultiplied);sheet.fill(Qt::transparent);QPainter canvas(&sheet);
        const bool original=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(original);});
        for(bool night:{false,true}){
            Theme::setDark(night);const int y=night?140:0;canvas.fillRect(0,y,640,140,night?QColor("#252936"):QColor("#edf3fa"));int x=20;
            for(int size:{20,32,64,96}){
                for(qreal dpr:{1.,1.25,2.}){
                    QImage icon(QSize(qCeil(size*dpr),qCeil(size*dpr)),QImage::Format_ARGB32_Premultiplied);icon.setDevicePixelRatio(dpr);icon.fill(Qt::transparent);
                    {QPainter p(&icon);Icons::file(p,QRectF(0,0,size,size),false,"sample.zip");}
                    int darkDetail=0;for(int row=0;row<icon.height();++row)for(int col=0;col<icon.width();++col){const auto c=icon.pixelColor(col,row);if(c.alpha()>128&&c.red()<190&&c.green()<125&&c.blue()<60)++darkDetail;}
                    QVERIFY2(darkDetail>size*dpr/4,"Archive zipper lost its dark detail at this size/DPR");
                    if(size>=32){
                        const auto at=[&](qreal x,qreal y){return icon.pixelColor(qRound((.5+(x-18)/38.)*size*dpr),qRound((.5+(y-15)/38.)*size*dpr));};
                        QVERIFY2(at(10,19).green()<145,"Pull must contain solid dark fill, not just an outline");
                        QVERIFY2(at(15.3,18.85).green()>145,"Pull opening must retain its golden cutout");
                    }
                    if(dpr==1.){Icons::file(canvas,QRectF(x,y+25,size,size),true);canvas.drawImage(QPointF(x+size+8,y+25),icon);}
                }
                x+=size*2+35;
            }
        }
        canvas.end();const auto directory=qEnvironmentVariable("WIDGETS_APPEARANCE_CAPTURE");if(!directory.isEmpty()){QDir().mkpath(directory);QVERIFY(sheet.save(directory+"/archive-dark-zipper.png"));}
    }
    void nightDefaultColorLeavesDayAndSavedOverridesUnchanged(){
        auto settings=RuntimePaths::settings();const auto oldDay=settings.value("theme/lightPrimaryColor"),oldNight=settings.value("theme/darkPrimaryColor");
        const auto restore=qScopeGuard([&]{if(oldDay.isValid())settings.setValue("theme/lightPrimaryColor",oldDay);else settings.remove("theme/lightPrimaryColor");if(oldNight.isValid())settings.setValue("theme/darkPrimaryColor",oldNight);else settings.remove("theme/darkPrimaryColor");settings.sync();ThemeAppearance::instance()->initialize();});
        settings.remove("theme/lightPrimaryColor");settings.remove("theme/darkPrimaryColor");settings.sync();
        auto *owner=ThemeAppearance::instance();owner->initialize();QCOMPARE(owner->primary(false),QColor("#106EBE"));QCOMPARE(owner->primary(true),QColor("#2488B2"));
        settings.setValue("theme/darkPrimaryColor","#C33A97");settings.sync();owner->initialize();QCOMPARE(owner->primary(true),QColor("#C33A97"));QCOMPARE(owner->primary(false),QColor("#106EBE"));
    }
    void settingsIconUsesSharedArtworkBounds(){
        for(const auto &variant:{"light","dark"}){
            QImage image(QString(":/ui_runtime/resources/icons/ui/%1/settings.png").arg(variant));QVERIFY(!image.isNull());
            QRect ink;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
                if(qAlpha(image.pixel(x,y))>16)ink|=QRect(x,y,1,1);
            QVERIFY(ink.width()>=image.width()*.82);QVERIFY(ink.width()<=image.width()*.89);
            QVERIFY(qAbs(ink.center().x()-image.rect().center().x())<=1);
            QVERIFY(qAbs(ink.center().y()-image.rect().center().y())<=1);
            QVERIFY(image.pixelColor(qRound(image.width()*.29),qRound(image.height()*.25)).alpha()>200);
        }
    }
    void monochromeGlyphsUseTheCallersForeground(){
        for(const auto *name:{"settings","apps","eye-off","star"}){
            QImage image(80,80,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            const QColor color(190,40,150);
            {QPainter painter(&image);Icons::paint(painter,image.rect(),name,color);}
            int ink=0;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
                const auto pixel=image.pixelColor(x,y);if(pixel.alpha()<200)continue;
                QVERIFY(qAbs(pixel.red()-color.red())<=2&&qAbs(pixel.green()-color.green())<=2&&qAbs(pixel.blue()-color.blue())<=2);++ink;
            }
            QVERIFY(ink>0);
        }
    }
    void nightInteractionFillsRemainDistinctInsideCards(){
        auto *owner=ThemeAppearance::instance();Theme::setDark(true);
        for(qreal brightness:{-1.,-.3,0.}){
            owner->preview(QColor("#106ebe"),brightness);owner->flushPreview();
            const auto distance=[](QColor a,QColor b){return qMax(qAbs(a.red()-b.red()),
                qMax(qAbs(a.green()-b.green()),qAbs(a.blue()-b.blue())));};
            QVERIFY2(distance(Theme::buttonHoverColor(),Theme::surface)>=24,"Card hover must remain visible");
            QVERIFY(distance(Theme::buttonPressedColor(),Theme::buttonHoverColor())>=12);
            QVERIFY(distance(Theme::selection,Theme::buttonHoverColor())>=16);
        }
    }
    void nightButtonDensitiesShareVisibleInteractionFills(){
        auto *owner=ThemeAppearance::instance();Theme::setDark(true);
        owner->preview(QColor("#106ebe"),-.3);owner->flushPreview();
        for(auto density:{ActionButton::Density::Standard,ActionButton::Density::Compact,ActionButton::Density::Breadcrumb}){
            QAction action("Item",this);ActionButton button(&action,"star",180,nullptr,ActionButton::Appearance::Plain,density);
            button.resize(button.sizeHint());button.setPopupActive(true);
            for(bool pressed:{false,true}){
                button.setDown(pressed);QImage image(button.size(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
                button.render(&image);const auto rect=button.visualRect();
                QCOMPARE(image.pixelColor(qRound(rect.left())+Theme::dp(6),qRound(rect.center().y())).rgb(),
                    (pressed?Theme::buttonPressedColor():Theme::buttonHoverColor()).rgb());
            }
        }
        for(bool selected:{false,true})for(auto spacing:{PixelPaint::RowSpacing::File,PixelPaint::RowSpacing::Record,PixelPaint::RowSpacing::Control,PixelPaint::RowSpacing::Menu}){
            QImage image(180,40,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            {QPainter painter(&image);PixelPaint::menuRow(painter,image.rect(),selected,true,spacing);}
            QCOMPARE(image.pixelColor(20,20).rgb(),(selected?Theme::selection:spacing==PixelPaint::RowSpacing::Menu?Theme::hover:Theme::rowHoverColor()).rgb());
        }
    }
    void nightInteractionsTrackAccentWithoutChangingDay(){
        auto *owner=ThemeAppearance::instance();Theme::setDark(true);QColor previous;
        for(qreal brightness:{-1.,-.3,1.})for(const QColor accent:{QColor("#106ebe"),QColor("#be1b9a"),QColor("#5ebe1b"),QColor(Qt::white)}){
            owner->preview(accent,brightness);owner->flushPreview();
            QVERIFY(Theme::buttonHoverColor()!=QColor("#363636"));
            QVERIFY(Theme::buttonHoverColor()!=previous);previous=Theme::buttonHoverColor();
            QVERIFY(Theme::buttonPressedColor()!=Theme::buttonHoverColor());
            QVERIFY(Theme::selection!=Theme::buttonHoverColor());
            for(const QColor fill:{Theme::buttonHoverColor(),Theme::buttonPressedColor(),Theme::selection})
                QVERIFY((Theme::relativeLuminance(Theme::text)+.05)/(Theme::relativeLuminance(fill)+.05)>=4.5);
        }
    }
    void subtleNightThemeTintRetainsFoundationAndCentralHalo(){
        auto *owner=ThemeAppearance::instance();Theme::setDark(true);
        owner->preview(QColor("#2488B2"),-.3);owner->flushPreview();
        const auto &field=owner->preciseBackground();QCOMPARE(field.size(),QSize(48,48));
        bool hasNightVariation=false;
        for(int y=0;y<48;++y)for(int x=0;x<48;++x)
            hasNightVariation|=field.pixelColor(x,y)!=field.pixelColor(47-x,47-y);
        QVERIFY(hasNightVariation);
        QVERIFY(field.pixelColor(23,23).lightnessF()<.15);
        Theme::setDark(false);owner->preview(QColor("#2488B2"),-.3);owner->flushPreview();
        const auto day=Theme::backgroundField.textureImage();bool hasVariation=false;
        for(int y=0;y<day.height();++y)for(int x=0;x<day.width();++x)
            hasVariation|=day.pixel(x,y)!=day.pixel(day.width()-1-x,day.height()-1-y);
        QVERIFY2(hasVariation,"Night decoration adjustments must preserve the day multicolor field");
    }
    void reducedBackgroundHueSpreadPreservesDefaultMaterials(){
        for(const auto &color:Theme::nightDecorativeSpectrum(QColor("#808080"),.60))QVERIFY(color.isValid()&&color.hsvSaturationF()==0);
        for(int hue:{0,15,120,240,350}){
            const auto accent=QColor::fromHsv(hue,210,210);
            const auto original=Theme::accentSpectrum(accent);
            const auto narrower=Theme::accentSpectrum(accent,.75);
            const std::array<qreal,4> offsets={0.,-.10,.085,.21};
            const auto delta=[&](QColor color){
                qreal value=color.hsvHueF()-accent.hsvHueF();
                if(value>.5)value-=1.;if(value<-.5)value+=1.;return value;
            };
            for(int i=0;i<4;++i){
                QVERIFY(qAbs(delta(original[i])-offsets[i])<.001);
                QVERIFY(qAbs(delta(narrower[i])-offsets[i]*.75)<.001);
                QCOMPARE(narrower[i].hsvSaturationF(),original[i].hsvSaturationF());
                QCOMPARE(narrower[i].valueF(),original[i].valueF());
            }
            QCOMPARE(narrower[0],original[0]);
            const auto before=Theme::accentSpectrum(Theme::nightMaterialAccent(accent),.60),after=Theme::nightDecorativeSpectrum(accent,.60);
            for(int i=1;i<4;++i){
                QCOMPARE(after[i].hsvSaturationF(),before[i].hsvSaturationF());QCOMPARE(after[i].valueF(),before[i].valueF());
            }
            for(int i=1;i<4;++i)QVERIFY(qAbs(delta(after[i])-offsets[i]*.60)<.001);
        }
    }
    void renderedNightDecorationsUseDistinctLocalHues(){
        Theme::setDark(true);
        auto *owner=ThemeAppearance::instance();
        owner->preview(QColor("#5ebe1b"),-.3);
        owner->flushPreview();
        const auto &field=owner->preciseBackground();
        const auto first=field.pixelColor(8,11),second=field.pixelColor(39,14),third=field.pixelColor(30,41);
        QVERIFY(first.hsvSaturationF()>.02&&second.hsvSaturationF()>.02&&third.hsvSaturationF()>.02);
        QVERIFY(qAbs(first.hsvHueF()-second.hsvHueF())>.025);
        QVERIFY(qAbs(second.hsvHueF()-third.hsvHueF())>.025);
        QVERIFY(field.pixelColor(24,24).lightnessF()<.15);
    }
    void mappedCardHaloUsesTheSharedStrongerTint(){
        auto *owner=ThemeAppearance::instance();Theme::setDark(true);
        for(const auto &accent:{QColor("#2488B2"),QColor("#106ebe"),QColor("#5ebe1b"),QColor("#be1b9a"),QColor("#00aaff"),QColor("#ff0000")}){
            owner->preview(accent,-.3);owner->flushPreview();
            const auto &card=owner->preciseBackground(true);
            const auto &background=owner->preciseBackground();
            int exposed=0,decorated=0;
            for(int y=0;y<48;++y)for(int x=0;x<48;++x){
                if(!ThemeAppearance::nightCardGradient)QCOMPARE(card.pixelColor(x,y),Theme::surface);
                const qreal u=(x+.5)/48.,v=(y+.5)/48.;
                const auto outside=[&](qreal cx,qreal cy){return qPow((u-cx)/.448,2)+qPow((v-cy)/.357,2)>=1.;};
                if(outside(.17,.24)&&outside(.82,.30)&&outside(.64,.87))++exposed;
                else ++decorated;
            }
            QCOMPARE(exposed,226);
            QVERIFY(decorated>0);
            QVERIFY(background.pixelColor(23,23).lightnessF()<.15);
        }
    }
    void nightHaloIsBroadAndDayRemainsUnchanged(){
        auto *owner=ThemeAppearance::instance();Theme::setDark(false);owner->preview(QColor("#106ebe"),-.85);owner->flushPreview();
        const auto day=Theme::backgroundField.textureImage().copy();
        const auto daySurface=Theme::surfaceField.textureImage().copy();
        Theme::setDark(true);owner->preview(QColor("#106ebe"),-.3);owner->flushPreview();
        const auto night=owner->preciseBackground();QCOMPARE(night.size(),QSize(48,48));
        const auto center=night.pixelColor(23,23),corner=night.pixelColor(0,0);
        QVERIFY(center.lightnessF()<.15&&corner.lightnessF()<.15);
        // This top texel sits outside the three existing decorative lobes.
        // The new ambient field alone lights it; the bottom-left stays neutral.
        const auto top=night.pixelColor(25,0);
        QVERIFY(top.blue()>Theme::background.blue()+2);
        if constexpr(ThemeAppearance::nightCardGradient)
            QCOMPARE(owner->preciseBackground(true).pixelColor(25,0),top);
        for(int y=1;y<48;++y)for(int x=1;x<48;++x){
            const auto a=night.pixelColor(x,y).rgba64(),b=night.pixelColor(x-1,y).rgba64(),c=night.pixelColor(x,y-1).rgba64();
            for(auto pair:{qMakePair(a.red(),b.red()),qMakePair(a.green(),b.green()),qMakePair(a.blue(),b.blue()),
                           qMakePair(a.red(),c.red()),qMakePair(a.green(),c.green()),qMakePair(a.blue(),c.blue())})
                QVERIFY(qAbs(int(pair.first)-int(pair.second))<1024);
        }
        Theme::setDark(false);owner->preview(QColor("#106ebe"),-.85);owner->flushPreview();QCOMPARE(Theme::backgroundField.textureImage(),day);QCOMPARE(Theme::surfaceField.textureImage(),daySurface);
    }
    void paletteEditsCommitOnlyOnClose_data(){
        QTest::addColumn<bool>("night");QTest::addColumn<QString>("exit");
        for(bool night:{false,true})for(const auto &exit:{"close","cancel","escape","unchanged"})
            QTest::newRow(qPrintable(QString("%1-%2").arg(night?"night":"day",exit)))<<night<<QString(exit);
    }
    void paletteEditsCommitOnlyOnClose(){
        QFETCH(bool,night);QFETCH(QString,exit);Theme::setDark(night);
        auto *owner=ThemeAppearance::instance();owner->cancel(QColor("#106ebe"),0);owner->commit();
        auto saved=RuntimePaths::settings();saved.sync();const auto original=saved.value(night?"theme/darkPrimaryColor":"theme/lightPrimaryColor");
        const auto brightness=saved.value(night?"theme/darkSurfaceBrightness":"theme/lightSurfaceBrightness");
        QFile preferences(saved.fileName());QVERIFY(preferences.open(QIODevice::ReadOnly));const auto bytes=preferences.readAll();preferences.close();
        QFile launcherTheme(QDir(RuntimePaths::updateDirectory()).filePath("launcher-theme"));
        QVERIFY(launcherTheme.open(QIODevice::ReadOnly));const auto launcherBytes=launcherTheme.readAll();launcherTheme.close();
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *button=window.findChild<QAbstractButton *>("PaletteWindowButton");QVERIFY(button);
        QTest::mouseClick(window.windowHandle(),Qt::LeftButton,{},button->mapTo(&window,button->rect().center()));
        QTRY_VERIFY(QApplication::activePopupWidget());auto *menu=QApplication::activePopupWidget();QPointer<QWidget> lifetime(menu);
        if(exit!="unchanged"){
            auto *wheel=menu->findChild<ColorWheel *>();auto *hex=menu->findChild<QLineEdit *>("paletteHexInput");
            auto *surface=menu->findChild<QSlider *>("paletteSurfaceSlider");auto *value=menu->findChild<QSlider *>("paletteValueSlider");
            QVERIFY(wheel&&hex&&surface&&value);
            const auto point=wheel->rect().center()+QPoint(40,20);
            QTest::mousePress(menu->windowHandle(),Qt::LeftButton,{},wheel->mapTo(menu,point));
            QTest::mouseMove(menu->windowHandle(),wheel->mapTo(menu,point+QPoint(-20,15)));
            QTest::mouseRelease(menu->windowHandle(),Qt::LeftButton,{},wheel->mapTo(menu,point+QPoint(-20,15)));
            QVERIFY(!menu->findChild<QObject *>("sharedCommandToast"));
            value->setFocus();QTest::keyClick(value,Qt::Key_Left);
            surface->setValue(surface->minimum()+650);surface->setFocus();QTest::keyClick(surface,Qt::Key_Right);
            hex->setFocus();hex->selectAll();QTest::keyClicks(hex,"#7E50B0");hex->clearFocus();
            QTRY_COMPARE(Theme::accent,QColor("#7e50b0"));
            QTest::qWait(400);
            QVERIFY(!menu->findChild<QObject *>("sharedCommandToast"));
            saved.sync();QCOMPARE(saved.value(night?"theme/darkPrimaryColor":"theme/lightPrimaryColor"),original);
            QCOMPARE(saved.value(night?"theme/darkSurfaceBrightness":"theme/lightSurfaceBrightness"),brightness);
            QVERIFY(preferences.open(QIODevice::ReadOnly));QCOMPARE(preferences.readAll(),bytes);preferences.close();
            QVERIFY(launcherTheme.open(QIODevice::ReadOnly));QCOMPARE(launcherTheme.readAll(),launcherBytes);launcherTheme.close();
        }
        const auto preview=owner->primary(night);const auto previewBrightness=owner->brightness(night);
        if(exit=="cancel")menu->findChild<QAction *>("cancelPalette")->trigger();
        else if(exit=="escape")QTest::keyClick(menu,Qt::Key_Escape);
        else menu->close();
        QTRY_VERIFY(!QApplication::activePopupWidget());QTRY_VERIFY(lifetime.isNull());saved.sync();
        QVERIFY(!window.findChild<QObject *>("sharedCommandToast"));
        if(exit=="cancel"||exit=="unchanged"){
            QCOMPARE(owner->primary(night),QColor("#106ebe"));QCOMPARE(owner->brightness(night),qreal(0));
            QVERIFY(preferences.open(QIODevice::ReadOnly));QCOMPARE(preferences.readAll(),bytes);
            QVERIFY(launcherTheme.open(QIODevice::ReadOnly));QCOMPARE(launcherTheme.readAll(),launcherBytes);
        }else{
            QCOMPARE(saved.value(night?"theme/darkPrimaryColor":"theme/lightPrimaryColor").toString(),preview.name().toUpper());
            QCOMPARE(saved.value(night?"theme/darkSurfaceBrightness":"theme/lightSurfaceBrightness").toDouble(),previewBrightness);
            QVERIFY(launcherTheme.open(QIODevice::ReadOnly));QVERIFY(launcherTheme.readAll()!=launcherBytes);
        }
    }
    void captionAndHeaderUseOneDividerColor(){
        const bool previous=Theme::dark;const int previousScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);Theme::setScalePercent(previousScale);});
        for(bool night:{false,true})for(int scale:{85,100,150,200}){
            Theme::setDark(night);Theme::setScalePercent(scale);TitleBar caption;caption.resize(700,Theme::chromeHeight());caption.show();
            QVERIFY(QTest::qWaitForWindowExposed(&caption));
            Separator *line=nullptr;for(auto *widget:caption.findChildren<QWidget *>())if(auto *candidate=dynamic_cast<Separator *>(widget))line=candidate;
            QVERIFY(line);QCOMPARE(line->height(),Theme::headerResizeGripHeight());
            QVERIFY2(qAbs(QRectF(line->geometry()).center().y()-QRectF(caption.rect()).center().y())<=.5,
                qPrintable(QString("scale=%1 captionHeight=%2 lineY=%3 lineHeight=%4").arg(scale).arg(caption.height()).arg(line->y()).arg(line->height())));
            const auto image=line->grab().toImage();const qreal dpr=image.devicePixelRatio();
            const int center=qFloor(line->width()/2.*dpr);bool found=false;
            for(int x=qMax(0,center-1);x<=qMin(image.width()-1,center+1);++x)
                found|=image.pixelColor(x,image.height()/2)==Theme::headerResizeGripColor();
            QVERIFY(found);QCOMPARE(Theme::dividerColor(),Theme::headerResizeGripColor());
            const auto frame=Theme::windowOutlineColor(),popup=Theme::outerOutlineColor();
            if(night){QCOMPARE(frame.rgb(),popup.rgb());QCOMPARE(frame.alpha(),qRound(popup.alpha()*.72));}
            else {QCOMPARE(frame.rgb(),Theme::surfaceOutlineColor().rgb());QCOMPARE(frame.alpha(),128);}
            QCOMPARE(Theme::menuOutlineColor(),night?popup:frame);
        }
    }
    void scrollThumbsFollowThemeWithoutNeutralExtremes(){
        const bool previous=Theme::dark;auto *owner=ThemeAppearance::instance();
        const QColor day=owner->primary(false),night=owner->primary(true);
        const qreal dayValue=owner->brightness(false),nightValue=owner->brightness(true);
        const auto restore=qScopeGuard([&]{Theme::setDark(false);owner->cancel(day,dayValue);
            Theme::setDark(true);owner->cancel(night,nightValue);Theme::setDark(previous);});
        ScrollStyle style;
        for(bool dark:{false,true})for(qreal brightness:{-1.,0.,1.})for(int hue:{0,80,160,240}){
            Theme::setDark(dark);owner->preview(QColor::fromHsv(hue,210,210),brightness);owner->flushPreview();
            for(auto orientation:{Qt::Vertical,Qt::Horizontal}){
                QScrollBar bar(orientation);bar.resize(orientation==Qt::Vertical?QSize(20,240):QSize(240,20));
                bar.setProperty("scrollExpansion",1.);
                bar.setProperty("scrollVisibility",1.);
                QStyleOptionSlider option;option.rect=bar.rect();option.orientation=orientation;
                option.minimum=0;option.maximum=100;option.pageStep=30;option.sliderPosition=35;
                option.activeSubControls=QStyle::SC_ScrollBarSlider;
                QList<QColor> colors;
                for(int state=0;state<4;++state){
                    option.state=state==3?QStyle::State_None:QStyle::State_Enabled;
                    if(state==1)option.state|=QStyle::State_MouseOver;
                    if(state==2)option.state|=QStyle::State_Sunken;
                    QImage image(bar.size(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
                    {QPainter painter(&image);style.drawComplexControl(QStyle::CC_ScrollBar,&option,&painter,&bar);}
                    const auto center=style.subControlRect(QStyle::CC_ScrollBar,&option,QStyle::SC_ScrollBarSlider,&bar).center();
                    colors.append(image.pixelColor(center));QVERIFY(colors.last().alpha()>0);
                }
                const auto normal=colors[0];
                QVERIFY(qMax(normal.red(),qMax(normal.green(),normal.blue()))-qMin(normal.red(),qMin(normal.green(),normal.blue()))>8);
                if(dark)QVERIFY(qGray(normal.rgb())<qGray(Theme::text.rgb())-50);
                else QVERIFY(qGray(normal.rgb())>qGray(Theme::text.rgb())+50);
                const auto contrast=[&](QColor color){return qAbs(qGray(color.rgb())-qGray(Theme::surface.rgb()));};
                QVERIFY(contrast(colors[3])<contrast(normal));QVERIFY(contrast(normal)<contrast(colors[1]));
                QVERIFY(contrast(colors[1])<contrast(colors[2]));
            }
        }
    }
    void optionPopupPaintsUnclippedSharedCircle(){
        const bool previousDark=Theme::dark;const int previousScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);Theme::setDark(previousDark);});
        for(bool night:{false,true})for(int scale:{85,100,150,200}){
            Theme::setDark(night);Theme::setScalePercent(scale);
            OptionSelect choice;choice.addItems({"Automatic","Normal (50 MB)","Low memory (30 MB)"});
            choice.resize(choice.sizeHint());choice.show();choice.showPopup();
            QMenu *menu=nullptr;for(auto *item:choice.findChildren<QMenu *>())if(dynamic_cast<AppMenu *>(item))menu=item;
            QVERIFY(menu);QVERIFY(QTest::qWaitForWindowExposed(menu));
            QVERIFY(menu->actions().first()->isChecked());
            const auto image=menu->grab().toImage();
            const qreal ratio=image.devicePixelRatio();
            const QRect row=QTransform::fromScale(ratio,ratio).mapRect(menu->actionGeometry(menu->actions().first()));
            int blue=0;QRect blueBounds;
            for(int y=row.top();y<=row.bottom();++y)for(int x=row.left();x<=row.right();++x)
                if(image.pixelColor(x,y)==QColor("#0078d4")){++blue;blueBounds=blueBounds.united(QRect(x,y,1,1));}
            qInfo()<<"menu-indicator"<<night<<scale<<ratio<<blueBounds;
            const auto directory=qEnvironmentVariable("FRAME_MENU_CAPTURE_DIR");
            if(!directory.isEmpty()){
                QVERIFY(QDir().mkpath(directory));
                QVERIFY(image.save(directory+QString("/menu-%1-%2.png").arg(night?"night":"day").arg(scale)));
            }
            QVERIFY2(blue>=Theme::dp(12)*Theme::dp(12)*ratio*ratio/2,"Menu must paint the full shared circle, not a clipped native tick");
            QVERIFY(blueBounds.width()>=(Theme::menuCheckDiameter()-2)*ratio);
            QVERIFY(qAbs(blueBounds.width()-blueBounds.height())<=1);
            QRect inkBounds;
            for(int y=row.top();y<=row.bottom();++y)for(int x=blueBounds.right()+2;x<=row.right();++x){
                const auto color=image.pixelColor(x,y);
                if(night?qGray(color.rgb())>180:qGray(color.rgb())<100)inkBounds=inkBounds.united(QRect(x,y,1,1));
            }
            QVERIFY(!inkBounds.isEmpty());
            QVERIFY(qAbs(QRectF(inkBounds).center().y()-QRectF(blueBounds).center().y())<=ratio*1.5);
            const int gap=inkBounds.left()-blueBounds.right()-1;
            QVERIFY(gap>=Theme::dp(4)*ratio);QVERIFY(gap<=Theme::dp(12)*ratio);
            menu->close();
        }
    }
    void menuChecksReserveFullCircularIndicator(){
        ScrollStyle style;AppMenu menu;
        for(int scale:{85,100,150,200}){
            Theme::setScalePercent(scale);
            QCOMPARE(style.pixelMetric(QStyle::PM_IndicatorWidth,nullptr,&menu),Theme::dp(24));
            QCOMPARE(style.pixelMetric(QStyle::PM_IndicatorHeight,nullptr,&menu),Theme::dp(24));
            QImage image(Theme::dp(28),Theme::dp(28),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            QStyleOption option;option.rect=QRect(Theme::dp(2),Theme::dp(2),Theme::dp(24),Theme::dp(24));
            option.state=QStyle::State_Enabled|QStyle::State_On;
            QPainter painter(&image);style.drawPrimitive(QStyle::PE_IndicatorMenuCheckMark,&option,&painter,&menu);painter.end();
            QCOMPARE(image.pixelColor(Theme::dp(14),Theme::dp(8)),QColor("#0078d4"));
            QCOMPARE(image.pixelColor(Theme::dp(2),Theme::dp(2)).alpha(),0);
            for(int y=option.rect.top();y<=option.rect.bottom();++y){
                QCOMPARE(image.pixelColor(option.rect.left(),y).alpha(),0);
                QCOMPARE(image.pixelColor(option.rect.right(),y).alpha(),0);
            }
        }
        Theme::setScalePercent(100);
    }
    void optionBorderUsesSharedCommandOutline(){
        for(bool night:{false,true}){
            Theme::setDark(night);OptionSelect choice;choice.addItem("Automatic");
            choice.setFocusPolicy(Qt::NoFocus);choice.resize(choice.sizeHint());
            const auto image=choice.grab().toImage();
            const QColor edge=image.pixelColor(0,image.height()/2);
            const auto expected=Theme::inputOutlineColor();
            QVERIFY(qAbs(edge.red()-expected.red())<=2);
            QVERIFY(qAbs(edge.green()-expected.green())<=2);
            QVERIFY(qAbs(edge.blue()-expected.blue())<=2);
        }
    }
    void inputBorderUsesSharedCommandOutline(){
        for(bool night:{false,true}){
            Theme::setDark(night);TextInput input;input.setFocusPolicy(Qt::NoFocus);input.resize(240,40);
            const auto image=input.grab().toImage();const auto edge=image.pixelColor(0,image.height()/2);
            const auto expected=Theme::inputOutlineColor();
            QVERIFY(qAbs(edge.red()-expected.red())<=2);
            QVERIFY(qAbs(edge.green()-expected.green())<=2);
            QVERIFY(qAbs(edge.blue()-expected.blue())<=2);
        }
    }
    void outlinedCommandsHaveSharedAdaptiveContrast(){
        const bool dark=Theme::dark;
        auto *owner=ThemeAppearance::instance();
        const QColor day=owner->primary(false),nightColor=owner->primary(true);
        const qreal dayBrightness=owner->brightness(false),nightBrightness=owner->brightness(true);
        const auto restore=qScopeGuard([&]{
            Theme::setDark(false);owner->cancel(day,dayBrightness);
            Theme::setDark(true);owner->cancel(nightColor,nightBrightness);Theme::setDark(dark);
        });
        for(bool night:{false,true})for(qreal brightness:{-1.,0.,1.}){
            Theme::setDark(night);owner->preview(QColor("#106ebe"),brightness);owner->flushPreview();
            const QColor edge=Theme::buttonOutlineColor();
            QCOMPARE(edge.alpha(),255);
            QVERIFY(qAbs(qGray(edge.rgb())-qGray(Theme::surface.rgb()))>=25);
            if(!night)QCOMPARE(Theme::surfaceOutlineColor(),QColor(Qt::white));
        }
    }
    void placeholderPaletteUsesOpaqueNeutralMutedRole(){
        auto *owner=ThemeAppearance::instance();TextInput input;
        for(bool night:{false,true})for(qreal brightness:{-1.,-.2,0.,1.})for(int hue:{0,60,120,180,240,300}){
            Theme::setDark(night);owner->preview(QColor::fromHsv(hue,220,210),brightness);owner->flushPreview();
            const int muted=(qGray(Theme::text.rgb())*3+qGray(Theme::surface.rgb())*2+2)/5;
            const QColor expected(muted,muted,muted);
            const auto shared=Theme::palette();
            for(auto group:{QPalette::Active,QPalette::Inactive,QPalette::Disabled}){
                QCOMPARE(shared.color(group,QPalette::PlaceholderText),expected);
                QCOMPARE(input.palette().color(group,QPalette::PlaceholderText),expected);
                QCOMPARE(expected.alpha(),255);
            }
            QVERIFY(muted>qMin(qGray(Theme::text.rgb()),qGray(Theme::surface.rgb())));
            QVERIFY(muted<qMax(qGray(Theme::text.rgb()),qGray(Theme::surface.rgb())));
            QCOMPARE(input.palette().color(QPalette::Base).alpha(),0);
        }
    }
    void placeholderPaintUsesSharedRoleAcrossModesAndScales(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(bool night:{false,true})for(int scale:{85,100,150,200}){
            Theme::setDark(night);Theme::setScalePercent(scale);
            auto *owner=ThemeAppearance::instance();owner->preview(QColor("#106ebe"),-.2);owner->flushPreview();
            QWidget host;host.resize(Theme::dp(300),Theme::dp(70));
            TextInput input(&host);input.setGeometry(Theme::dp(10),Theme::dp(10),Theme::dp(260),Theme::dp(40));
            input.setFocusPolicy(Qt::NoFocus);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            const auto empty=input.grab().toImage();
            input.setPlaceholderText("Placeholder");const auto painted=input.grab().toImage();
            QCOMPARE(painted.size(),empty.size());
            const int muted=(qGray(Theme::text.rgb())*3+qGray(Theme::surface.rgb())*2+2)/5;
            QCOMPARE(input.palette().color(QPalette::PlaceholderText),QColor(muted,muted,muted));
            int ink=0;
            const int inset=qRound(Theme::dp(6)*painted.devicePixelRatio());
            for(int y=inset;y<painted.height()-inset;++y)for(int x=inset;x<painted.width()-inset;++x){
                const auto before=empty.pixelColor(x,y),after=painted.pixelColor(x,y);
                if(qGray(before.rgb())==qGray(after.rgb()))continue;
                ++ink;
                if(night)QVERIFY(qGray(after.rgb())>qGray(before.rgb()));
                else QVERIFY(qGray(after.rgb())<qGray(before.rgb()));
            }
            QVERIFY(ink>20);
        }
    }
    void nightCardFoundationsRetainOnlyAFaintAccentAcrossBrightness(){
        Theme::setDark(true);auto *owner=ThemeAppearance::instance();
        for(qreal brightness:{-1.,-.2,0.,1.})for(int hue:{0,60,120,180,240,300}){
            owner->preview(QColor::fromHsv(hue,220,210),brightness);owner->flushPreview();
            const qreal end=(brightness<0?13.:80.)/255.;
            const qreal level=48./255.*(1-qAbs(brightness))+end*qAbs(brightness);
            const int gray=QColor::fromRgbF(level,level,level).red()+Theme::nightSurfaceLift+qRound(18*owner->cardBrightness());
            const auto color=Theme::surface;
            QVERIFY(qAbs(color.lightness()-gray)<=1);
            QVERIFY(qMax(color.red(),qMax(color.green(),color.blue()))-qMin(color.red(),qMin(color.green(),color.blue()))<=5);
            const auto field=Theme::surfaceField.textureImage();
            if(ThemeAppearance::nightCardGradient){QVERIFY(field.pixelColor(0,0).alpha()>field.pixelColor(47,47).alpha());QCOMPARE(field.pixelColor(0,0).alpha(),255);QCOMPARE(field.pixelColor(47,47).alpha(),102);}
            else {QCOMPARE(field.pixelColor(0,0),field.pixelColor(47,47));QCOMPARE(field.pixelColor(0,0).alpha(),102);}
            QVERIFY(field.pixelColor(0,0).hslSaturationF()<.10);
            const int edge=qRound(78*(owner->nightInputBase().lightness()+18*owner->cardBrightness())/(owner->nightInputBase().lightness()+1.8));
            QCOMPARE(Theme::surfaceOutlineColor(),QColor(edge,edge,edge));
            QCOMPARE(Theme::surfaceShadowOpacity(),.40);QCOMPARE(Theme::windowShadowOpacity(),1.);
            QCOMPARE(Theme::popupShadowOpacity(),.65);
            const auto key=Theme::backgroundField.textureImage().cacheKey();owner->applyColors();
            QCOMPARE(Theme::backgroundField.textureImage().cacheKey(),key);
        }
    }
    void freshPreferencesDefaultToDayAndRespectOverrides(){
        const bool hadEnvironment=qEnvironmentVariableIsSet("WIDGETS_THEME");
        const auto environment=qgetenv("WIDGETS_THEME");
        const auto restore=qScopeGuard([&]{if(hadEnvironment)qputenv("WIDGETS_THEME",environment);else qunsetenv("WIDGETS_THEME");});
        qunsetenv("WIDGETS_THEME");auto settings=RuntimePaths::settings();settings.remove("theme/mode");
        auto *owner=ThemeAppearance::instance();Theme::setDark(true);owner->initialize();
        QVERIFY(!Theme::dark);QVERIFY(!settings.contains("theme/mode"));
        for(const auto &mode:{QString("dark"),QString("light")}){
            settings.setValue("theme/mode",mode);owner->initialize();QCOMPARE(Theme::dark,mode=="dark");
            for(const auto &overrideMode:{QByteArray("dark"),QByteArray("light")}){
                qputenv("WIDGETS_THEME",overrideMode);owner->initialize();QCOMPARE(Theme::dark,overrideMode=="dark");
                QCOMPARE(settings.value("theme/mode").toString(),mode);
            }
            qunsetenv("WIDGETS_THEME");
        }
    }
    void surfaceDirectionHasNoAspectThresholdJump(){
        for(bool night:{false,true}){
            Theme::setDark(night);auto *owner=ThemeAppearance::instance();
            owner->preview(QColor("#106ebe"),ThemeAppearance::defaultBrightness(night));owner->flushPreview();
            const auto render=[](int width){
                QImage image(width,200,QImage::Format_RGB32);
                image.fill(Theme::background);
                QPainter p(&image);p.setRenderHint(QPainter::SmoothPixmapTransform);
                p.fillRect(image.rect(),Theme::surfaceBrush(image.rect()));return image;
            };
            auto before=render(398),after=render(402);
            for(int y=10;y<190;y+=10)for(int x=1;x<20;++x){
                const auto a=before.pixelColor(qRound(x*(before.width()-1)/20.),y);
                const auto b=after.pixelColor(qRound(x*(after.width()-1)/20.),y);
                const int delta=qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());
                QVERIFY2(delta<=6,qPrintable(QString("night=%1 x=%2 y=%3 delta=%4").arg(night).arg(x).arg(y).arg(delta)));
            }
            for(qreal ratio:{1.999,1.9999,1.99999,2.}){
                QImage edge(400,200,QImage::Format_RGB32);edge.fill(Theme::background);
                {QPainter p(&edge);p.setRenderHint(QPainter::SmoothPixmapTransform);
                    const QRectF bounds(0,0,ratio*200,200);p.fillRect(bounds,Theme::surfaceBrush(bounds));}
                for(int y=10;y<190;y+=20)for(int x=10;x<390;x+=20){
                    const auto a=edge.pixelColor(x,y),b=after.pixelColor(qRound(x*401./399),y);
                    const int delta=qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());
                    QVERIFY2(delta<=6,qPrintable(QString("near-horizontal ratio=%1 delta=%2").arg(ratio).arg(delta)));
                }
            }
        }
    }
    void surfaceDirectionIsContinuousThroughoutResize(){
        for(bool night:{false,true})for(qreal dpr:{1.,1.5,2.}){
            Theme::setDark(night);auto *owner=ThemeAppearance::instance();
            owner->preview(QColor("#106ebe"),ThemeAppearance::defaultBrightness(night));owner->flushPreview();
            const auto fieldKey=Theme::surfaceField.textureImage().cacheKey();
            const auto stripKey=Theme::surfaceHorizontalField.textureImage().cacheKey();
            QImage previous;
            for(int width=292;width<=408;width+=2){
                QImage image(qRound(width*dpr),qRound(200*dpr),QImage::Format_RGB32);image.setDevicePixelRatio(dpr);
                image.fill(Theme::background);
                {QPainter p(&image);p.setRenderHint(QPainter::SmoothPixmapTransform);
                    p.fillRect(QRectF(0,0,width,200),Theme::surfaceBrush(QRectF(0,0,width,200)));}
                if(!previous.isNull())for(int y=10;y<190;y+=10)for(int x=1;x<20;++x){
                    const auto a=previous.pixelColor(qRound(x*(previous.width()-1)/20.),qRound(y*dpr));
                    const auto b=image.pixelColor(qRound(x*(image.width()-1)/20.),qRound(y*dpr));
                    const int delta=qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());
                    QVERIFY2(delta<=6,qPrintable(QString("night=%1 dpr=%2 width=%3 delta=%4").arg(night).arg(dpr).arg(width).arg(delta)));
                }
                previous=image;
                QCOMPARE(Theme::surfaceField.textureImage().cacheKey(),fieldKey);
                QCOMPARE(Theme::surfaceHorizontalField.textureImage().cacheKey(),stripKey);
            }
        }
    }
    void headerGripsRemainVisibleAcrossThemesAndBrightness(){
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        for(bool night:{false,true})for(qreal brightness:{-1.,0.,1.}){
            Theme::setDark(night);auto *owner=ThemeAppearance::instance();
            owner->preview(QColor("#106ebe"),brightness);owner->flushPreview();
            auto *table=window.findChild<FileTable *>();QVERIFY(table);
            auto *header=table->horizontalHeader();const auto image=header->viewport()->grab().toImage();
            const qreal dpr=image.devicePixelRatio();
            const int x=qFloor((header->sectionViewportPosition(0)+header->sectionSize(0)-1)*dpr);
            const int y=qFloor(header->height()/2.*dpr);
            const auto background=image.pixelColor(x-qCeil(3*dpr),y);
            int contrast=0;
            for(int offset=-1;offset<=1;++offset){
                const auto line=image.pixelColor(x+offset,y);
                contrast=qMax(contrast,qAbs(line.red()-background.red())+qAbs(line.green()-background.green())+qAbs(line.blue()-background.blue()));
            }
            QVERIFY2(contrast>=90,qPrintable(QString("night=%1 brightness=%2 contrast=%3").arg(night).arg(brightness).arg(contrast)));
        }
    }
    void fieldStorageKeepsFourBytePixelsWithTransparentNightTail(){
        Theme::setDark(true);auto *owner=ThemeAppearance::instance();
        owner->preview(QColor("#106ebe"),-.2);owner->flushPreview();
        for(auto brush:{Theme::backgroundField,Theme::surfaceField,Theme::surfaceHorizontalField}){
            const auto image=brush.textureImage();
            QCOMPARE(image.sizeInBytes(),qsizetype(image.width()*image.height()*4));
        }
        QCOMPARE(Theme::backgroundField.textureImage().format(),QImage::Format_RGB32);
        QCOMPARE(Theme::surfaceField.textureImage().format(),QImage::Format_ARGB32_Premultiplied);
        QCOMPARE(Theme::surfaceField.textureImage().pixelColor(47,47).alpha(),ThemeAppearance::nightCardGradient?255:102);
    }
    void asymmetricFieldsHaveSmoothMixedHueTransitions(){
        for(bool night:{false,true}){
            Theme::setDark(night);auto *owner=ThemeAppearance::instance();
            owner->preview(QColor("#106ebe"),ThemeAppearance::defaultBrightness(night));owner->flushPreview();
            const auto field=night?owner->preciseBackground():Theme::backgroundField.textureImage();
            QSet<QRgb> shades;
            for(int y=0;y<48;++y)for(int x=0;x<48;++x){
                const auto pixel=field.pixelColor(x,y).rgba64();shades.insert(field.pixel(x,y));
                for(const auto next:{QPoint(x+1,y),QPoint(x,y+1)})if(field.rect().contains(next)){
                    const auto adjacent=field.pixelColor(next).rgba64();
                    const int limit=night?514:257;
                    QVERIFY(qAbs(int(pixel.red())-adjacent.red())<=limit);
                    QVERIFY(qAbs(int(pixel.green())-adjacent.green())<=limit);
                    QVERIFY(qAbs(int(pixel.blue())-adjacent.blue())<=limit);
                }
            }
            QVERIFY(shades.size()>12);
            const auto directory=qEnvironmentVariable("WIDGETS_APPEARANCE_CAPTURE");
            if(!directory.isEmpty()){
                QDir().mkpath(directory);QImage image(1600,900,QImage::Format_RGB32);
                QBrush brush(field);QTransform transform;transform.scale(1600./47,900./47);transform.translate(-.5,-.5);brush.setTransform(transform);
                {QPainter p(&image);p.setRenderHint(QPainter::SmoothPixmapTransform);p.fillRect(image.rect(),brush);}
                QVERIFY(image.save(directory+(night?"/background-night.png":"/background-day.png")));
            }
        }
    }
    void adjacentSelectionsHaveNoRectangularOutline(){
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();window.resize(1100,720);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        const int previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,125,150})for(bool night:{false,true}){
            Theme::setScalePercent(scale);
            Theme::setDark(night);window.showPage(0);QCoreApplication::processEvents();
            auto *table=window.findChild<FileTable *>();QVERIFY(table);
            table->selectAll();table->setFocus();QCoreApplication::processEvents();
            auto *viewport=table->viewport();const auto actual=viewport->grab().toImage();
            QImage expected(actual.size(),QImage::Format_ARGB32_Premultiplied);
            expected.setDevicePixelRatio(actual.devicePixelRatio());expected.fill(Qt::transparent);
            {QPainter p(&expected);p.setRenderHint(QPainter::SmoothPixmapTransform);
                p.fillRect(viewport->rect(),Surface::backgroundBrush(viewport));
                p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);p.setBrush(Theme::selection);
                for(int row=0;row<table->model()->rowCount();++row){
                    const auto rect=table->visualRect(table->model()->index(row,0));
                    p.save();p.setClipRect(QRect(0,rect.y(),viewport->width(),Theme::rowHeight()));
                    p.setRenderHint(QPainter::Antialiasing,false);
                    Surface::paintBackground(p,QRect(0,rect.y(),viewport->width(),Theme::rowHeight()),viewport);
                    p.setRenderHint(QPainter::Antialiasing);
                    PixelPaint::menuRow(p,QRectF(0,rect.y(),viewport->width(),rect.height()),true,false);
                    p.restore();
                }
            }
            const auto directory=qEnvironmentVariable("WIDGETS_APPEARANCE_CAPTURE");
            if(!directory.isEmpty()){QDir().mkpath(directory);actual.save(directory+(night?"/selected-night.png":"/selected-day.png"));}
            const qreal ratio=actual.devicePixelRatio();
            for(int row=0;row<table->model()->rowCount();++row){
                const auto rect=table->visualRect(table->model()->index(row,0));
                for(int dy=0;dy<Theme::rowHeight();++dy)for(int dx=0;dx<Theme::dp(12);++dx){
                    // At large zoom the sharing label can reach the viewport
                    // edge. Probe the rounded ends/gap, not clipped glyphs.
                    if(dy>=Theme::dp(12)&&dy<Theme::dp(48))continue;
                    const QPoint pixel(qFloor((viewport->width()-1-dx)*ratio),qFloor((rect.y()+dy)*ratio));
                    if(!actual.rect().contains(pixel))continue;
                    const auto a=actual.pixelColor(pixel),b=expected.pixelColor(pixel);
                    QVERIFY2(qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue())<=3,
                        qPrintable(QString("row=%1 point=%2,%3 actual=%4 expected=%5").arg(row).arg(pixel.x()).arg(pixel.y()).arg(a.name()).arg(b.name())));
                }
            }
        }
    }
    void paletteHexRefreshesDuringRealWheelAndSliderGestures(){
        for(bool night:{false,true}){
            Theme::setDark(night);TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *button=window.findChild<QAbstractButton *>("PaletteWindowButton");QVERIFY(button);
            QTest::mouseClick(window.windowHandle(),Qt::LeftButton,{},button->mapTo(&window,button->rect().center()));
            QTRY_VERIFY(QApplication::activePopupWidget());auto *menu=QApplication::activePopupWidget();
            auto *wheel=menu->findChild<ColorWheel *>();auto *hex=menu->findChild<QLineEdit *>("paletteHexInput");
            auto *value=menu->findChild<QSlider *>("paletteValueSlider");auto *surface=menu->findChild<QSlider *>("paletteSurfaceSlider");
            QVERIFY(wheel&&hex&&value&&surface);QSignalSpy picked(wheel,&ColorWheel::picked);
            hex->setFocus();hex->selectAll();QTest::keyClicks(hex,"#12");
            const auto point=wheel->rect().center()+QPoint(40,0);
            QTest::mousePress(menu->windowHandle(),Qt::LeftButton,{},wheel->mapTo(menu,point));
            QImage lastPixels;
            for(int i=0;i<12;++i){
                QTest::mouseMove(menu->windowHandle(),wheel->mapTo(menu,point+QPoint(-i*3,i*3)));
                QVERIFY(!picked.isEmpty());const auto args=picked.last();
                const auto expected=QColor::fromHsvF(args[0].toDouble(),args[1].toDouble(),value->value()/1000.).name().toUpper();
                QCOMPARE(hex->text(),expected);QVERIFY(hex->displayText()==expected);
                QTRY_COMPARE(Theme::accent.name().toUpper(),expected);
                const auto input=hex->grab().toImage();
                const qreal dpr=input.devicePixelRatio();
                QCOMPARE(input.pixelColor(qRound((hex->width()-10)*dpr),qRound(hex->height()*.5*dpr)).rgba(),Theme::inputFillColor().rgba());
                QCOMPARE(input.pixelColor(0,0).alpha(),0);
                const auto composed=menu->grab().toImage();
                const auto corner=hex->mapTo(menu,QPoint());
                QCOMPARE(composed.pixelColor(qRound(corner.x()*composed.devicePixelRatio()),qRound(corner.y()*composed.devicePixelRatio())),Theme::surface);
                if(i==11)QVERIFY(composed.save(QCoreApplication::applicationDirPath()+QString("/palette-live-background-%1.png").arg(night?"night":"day")));
                const auto pixels=hex->grab().toImage();if(!lastPixels.isNull())QVERIFY(pixels!=lastPixels);lastPixels=pixels;
            }
            QTest::mouseRelease(menu->windowHandle(),Qt::LeftButton,{},wheel->mapTo(menu,point+QPoint(-33,33)));
            const auto saved=RuntimePaths::settings().value(night?"theme/darkPrimaryColor":"theme/lightPrimaryColor");
            QStyleOptionSlider option;option.initFrom(value);option.orientation=Qt::Horizontal;
            option.minimum=value->minimum();option.maximum=value->maximum();option.sliderPosition=value->value();
            const auto handle=value->style()->subControlRect(QStyle::CC_Slider,&option,QStyle::SC_SliderHandle,value);
            QTest::mousePress(menu->windowHandle(),Qt::LeftButton,{},value->mapTo(menu,handle.center()));
            QString previous;
            for(int i=0;i<10;++i){
                QTest::mouseMove(menu->windowHandle(),value->mapTo(menu,QPoint(20+i*20,handle.center().y())));
                QCoreApplication::processEvents();
                QCOMPARE(hex->text(),Theme::accent.name().toUpper());
                QVERIFY(hex->text()!=previous);previous=hex->text();
                QCOMPARE(RuntimePaths::settings().value(night?"theme/darkPrimaryColor":"theme/lightPrimaryColor"),saved);
            }
            QTest::mouseRelease(menu->windowHandle(),Qt::LeftButton,{},value->mapTo(menu,QPoint(200,handle.center().y())));
            const auto primary=hex->text();surface->setValue(surface->minimum()+300);QCoreApplication::processEvents();
            QCOMPARE(hex->text(),primary);
            menu->findChild<QAction *>("cancelPalette")->trigger();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
    }
    void markdownUsesTheSameRoundedBodyAsOtherCards(){
        for(bool night:{false,true}){
            Theme::setDark(night);MarkdownView document;document.resize(240,140);
            const auto actual=document.viewport()->grab().toImage();
            QImage expected(actual.size(),QImage::Format_ARGB32_Premultiplied);expected.setDevicePixelRatio(actual.devicePixelRatio());
            expected.fill(actual.pixelColor(0,0));
            {QPainter painter(&expected);Surface::paintBody(painter,QRectF(document.viewport()->rect()),document.viewport());}
            const int extent=qRound(Theme::dp(16)*actual.devicePixelRatio());
            for(int y=0;y<extent;++y)for(int x=0;x<extent;++x)QCOMPARE(actual.pixelColor(x,y),expected.pixelColor(x,y));
        }
    }
    void nightBackgroundFoundationIsFaintInTheActualDecoratedField(){
        Theme::setDark(true);auto *owner=ThemeAppearance::instance();
        for(qreal brightness:{-1.,-.3,0.,1.}){
            QSet<QRgb> centers,cardCenters;
            for(int hue:{0,60,120,180,240,300}){
                owner->preview(QColor::fromHsv(hue,220,210),brightness);owner->flushPreview();
                const auto base=Theme::background;
                const auto chroma=[](QColor c){return qMax(c.red(),qMax(c.green(),c.blue()))-qMin(c.red(),qMin(c.green(),c.blue()));};
                QVERIFY(chroma(base)<=4);QVERIFY(chroma(owner->preciseBackground().pixelColor(0,0))<=24);
                QVERIFY(chroma(Theme::surface)<=6);
                // Bottom-left is outside the elliptical decorations and the
                // new top ambient glow. The card samples the same foundation.
                const auto underlay=owner->preciseBackground(true).pixelColor(0,47);
                if constexpr(ThemeAppearance::nightCardGradient){
                    QCOMPARE(underlay,owner->preciseBackground().pixelColor(0,47));
                    QCOMPARE(underlay,base);
                }else QCOMPARE(underlay,Theme::surface);
                const int gray=3+qRound(32*(1-qAbs(brightness))+(brightness<0?0:59)*qAbs(brightness));
                QVERIFY(qAbs(base.lightness()-gray)<=3);
                centers.insert(owner->preciseBackground().pixelColor(24,24).rgb());
                cardCenters.insert(owner->preciseBackground(true).pixelColor(24,24).rgb());
            }
            QVERIFY(centers.size()>=4);QVERIFY(cardCenters.size()>=4);
        }
    }
    void surfaceOutlinesKeepDayWhiteAndLiftNightWithoutChangingGenericBorders(){
        const int previousScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);});
        for(bool night:{false,true})for(int scale:{85,100,150,200}){
            Theme::setDark(night);Theme::setScalePercent(scale);
            const QColor expected=night?QColor("#474747"):QColor(Qt::white);
            const QColor genericBorder=Theme::border;
            for(auto kind:{Surface::Kind::Toolbar,Surface::Kind::Table,Surface::Kind::Settings}){
                Surface surface(kind);surface.resize(Theme::dp(240),Theme::dp(120));
                const auto image=surface.grab().toImage();
                QCOMPARE(image.pixelColor(image.width()/2,0),expected);
            }
            MarkdownView document;document.resize(Theme::dp(240),Theme::dp(120));
            const auto image=document.viewport()->grab().toImage();
            QCOMPARE(image.pixelColor(image.width()/2,0),expected);
            QCOMPARE(Theme::border,genericBorder);
        }
    }
    void wideSurfaceFieldsTransitionHorizontally(){
        for(bool night:{false,true}){
            Theme::setDark(night);auto *owner=ThemeAppearance::instance();
            owner->preview(QColor("#106ebe"),ThemeAppearance::defaultBrightness(night));owner->flushPreview();
            QImage image(900,160,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            {QPainter painter(&image);painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.fillRect(image.rect(),Theme::surfaceBrush(image.rect()));}
            for(int x:{20,250,450,700,880})QCOMPARE(image.pixelColor(x,20),image.pixelColor(x,140));
            verifyHorizontalFieldEndpoints(image,Theme::surfaceField.textureImage(),night);
        }
    }
    void surfaceElevationIsSharedAcrossModesNonNativeAndReleased(){
        QCOMPARE(Theme::surfaceShadowInset(),Theme::dp(15));
        Theme::setDark(false);QWidget host;host.resize(500,350);
        auto palette=host.palette();palette.setColor(QPalette::Window,Qt::white);host.setPalette(palette);host.setAutoFillBackground(true);
        Surface surface(Surface::Kind::Settings,&host);surface.setGeometry(30,30,400,240);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *shadow=host.findChild<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly);QVERIFY(shadow);
        QVERIFY(!shadow->isWindow());QVERIFY(!shadow->testAttribute(Qt::WA_NativeWindow));
        QVERIFY(shadow->testAttribute(Qt::WA_TransparentForMouseEvents));
        const auto pixels=host.grab().toImage();const qreal dpr=pixels.devicePixelRatio();
        const auto below=pixels.pixelColor(qRound(230*dpr),qRound(273*dpr));
        QVERIFY(below.red()<255);QVERIFY(below.red()>230);
        QPointer<QWidget> old(shadow);surface.move(40,40);QCoreApplication::processEvents();
        QVERIFY(old);QVERIFY(shadow->geometry().contains(surface.geometry().bottomRight()));
        surface.hide();QVERIFY(old.isNull());
        surface.show();QVERIFY(host.findChild<QWidget *>("sharedSurfaceShadow"));
        shadow=host.findChild<QWidget *>("sharedSurfaceShadow");QVERIFY(shadow);
        Theme::setDark(true);QCOMPARE(host.findChild<QWidget *>("sharedSurfaceShadow"),shadow);
        Theme::setDark(false);QVERIFY(host.findChild<QWidget *>("sharedSurfaceShadow"));
        const int objects=host.findChildren<QObject *>().size();
        for(int i=0;i<20;++i){Theme::setDark(true);Theme::setDark(false);QCOMPARE(host.findChildren<QObject *>().size(),objects);}
    }
    void surfaceFieldDoesNotTileAtTheEdges(){
        for(bool night:{false,true}){
            Theme::setDark(night);auto *owner=ThemeAppearance::instance();
            owner->preview(QColor("#106ebe"),ThemeAppearance::defaultBrightness(night));owner->flushPreview();
            QImage image(960,640,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            {QPainter painter(&image);painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.fillRect(image.rect(),Theme::surfaceBrush(image.rect()));}
            const auto field=Theme::surfaceField.textureImage();
            for(auto ends:{qMakePair(QPoint(0,0),QPoint(0,0)),qMakePair(QPoint(959,639),QPoint(47,47))}){
                const auto actual=image.pixelColor(ends.first),expected=field.pixelColor(ends.second);
                QCOMPARE(actual.alpha(),expected.alpha());
                QVERIFY(qAbs(actual.red()-expected.red())<=1);
                QVERIFY(qAbs(actual.green()-expected.green())<=1);
                QVERIFY(qAbs(actual.blue()-expected.blue())<=1);
            }
        }
    }
    void surfaceFieldIsSharedAndResizeDoesNotRegenerateIt(){
        auto *owner=ThemeAppearance::instance();owner->preview(QColor("#106ebe"),0);owner->flushPreview();
        QCOMPARE(Theme::surfaceField.textureImage().size(),QSize(48,48));
        QCOMPARE(Theme::surfaceField.textureImage().sizeInBytes(),qsizetype(9216));
        QCOMPARE(Theme::surfaceHorizontalField.textureImage().size(),QSize(48,1));
        QCOMPARE(Theme::surfaceHorizontalField.textureImage().sizeInBytes(),qsizetype(192));
        const auto horizontalKey=Theme::surfaceHorizontalField.textureImage().cacheKey();
        const auto key=Theme::surfaceField.textureImage().cacheKey();
        for(int width:{160,480,1200}){
            Surface surface(Surface::Kind::Table);surface.resize(width,240);QVERIFY(!surface.grab().isNull());
            QCOMPARE(Theme::surfaceField.textureImage().cacheKey(),key);
            QCOMPARE(Theme::surfaceHorizontalField.textureImage().cacheKey(),horizontalKey);
        }
    }
    void tableAndDocumentsPreserveTheSurfaceField(){
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        for(bool night:{false,true}){
            Theme::setDark(night);window.showPage(0);QCoreApplication::processEvents();
            auto *table=window.findChild<FileTable *>();QVERIFY(table);
            QVERIFY(!table->viewport()->autoFillBackground());QVERIFY(!table->horizontalHeader()->viewport()->autoFillBackground());
            auto *host=table->parentWidget();while(host&&!dynamic_cast<Surface *>(host))host=host->parentWidget();QVERIFY(host);
            auto *surface=static_cast<Surface *>(host);
            const auto actual=table->viewport()->grab().toImage();const qreal ratio=actual.devicePixelRatio();
            QImage expected(qCeil(host->width()*ratio),qCeil(host->height()*ratio),QImage::Format_ARGB32_Premultiplied);
            expected.setDevicePixelRatio(ratio);expected.fill(Qt::transparent);
            {QPainter painter(&expected);painter.setRenderHint(QPainter::SmoothPixmapTransform);Surface::paintBackground(painter,surface->bodyRect(),surface);}
            const int last=table->model()->columnCount()-1;
            const int right=table->horizontalHeader()->sectionViewportPosition(last)+table->horizontalHeader()->sectionSize(last)-3;
            const QPoint local(qMin(table->viewport()->width()-3,right),Theme::rowHeight()/2),mapped=table->viewport()->mapTo(host,local);
            const auto a=actual.pixelColor(qRound(local.x()*ratio),qRound(local.y()*ratio));
            const auto b=expected.pixelColor(qRound(mapped.x()*ratio),qRound(mapped.y()*ratio));
            // Independent widget grabs have different subpixel phases at fractional DPR.
            // The field-raster suite separately locks exact dirty-partition equivalence.
            const int tolerance=night&&!qFuzzyCompare(ratio,qreal(qRound(ratio)))?1:0;
            QVERIFY(qAbs(a.red()-b.red())<=tolerance&&qAbs(a.green()-b.green())<=tolerance&&qAbs(a.blue()-b.blue())<=tolerance&&a.alpha()==b.alpha());
            window.showPage(2);QCoreApplication::processEvents();
            ReleaseNotesView *notes=nullptr;
            for(auto *view:window.findChildren<QTextBrowser *>())if(auto *candidate=dynamic_cast<ReleaseNotesView *>(view))notes=candidate;
            QVERIFY(notes);
            const auto pixels=notes->viewport()->grab().toImage();
            QImage expectedNotes(pixels.size(),QImage::Format_ARGB32_Premultiplied);expectedNotes.setDevicePixelRatio(pixels.devicePixelRatio());
            {QPainter painter(&expectedNotes);painter.setRenderHint(QPainter::SmoothPixmapTransform);
                Surface::paintBody(painter,notes->viewport()->rect(),notes->viewport());}
            for(QPoint point:{QPoint(pixels.width()-20,pixels.height()-20),QPoint(4,pixels.height()/2)})
                QCOMPARE(pixels.pixelColor(point),expectedNotes.pixelColor(point));
        }
    }
    void surfacesKeepTheirHeadAndBlendIntoTheBackground(){
        const auto distance=[](QColor a,QColor b){return qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());};
        for(bool night:{false,true}){
            Theme::setDark(night);auto *owner=ThemeAppearance::instance();
            owner->preview(QColor("#106ebe"),ThemeAppearance::defaultBrightness(night));owner->flushPreview();
            Surface surface(Surface::Kind::Table);surface.resize(480,320);
            const auto image=surface.grab().toImage();const qreal dpr=image.devicePixelRatio();
            const auto head=image.pixelColor(qRound(20*dpr),qRound(20*dpr));
            const auto tail=image.pixelColor(qRound(460*dpr),qRound(300*dpr));
            if(!night)QCOMPARE(head,Theme::surface);
            auto background=Theme::backgroundField.textureImage().pixelColor(46,45);
            if(night){
                const int neutral=(qMax(background.red(),qMax(background.green(),background.blue()))+
                    qMin(background.red(),qMin(background.green(),background.blue())))/2;
                background=QColor((background.red()*7+neutral+4)/8,
                    (background.green()*7+neutral+4)/8,(background.blue()*7+neutral+4)/8);
            }
            if(!night)QVERIFY(distance(tail,background)<distance(head,background)/2);
        }
    }
    void nightSurfaceBalanceUsesOneContinuousCurve(){
        QCOMPARE(Theme::nightSurfaceLift,6);
        Theme::setDark(true);auto *owner=ThemeAppearance::instance();
        for(qreal brightness:{-1.,-.2,0.,1.}){
            owner->preview(QColor("#106ebe"),brightness);owner->flushPreview();
            const auto field=Theme::surfaceField.textureImage();
            for(int i=0;i<48;++i){
                QCOMPARE(field.pixelColor(i,i).alpha(),ThemeAppearance::nightCardGradient?255:102);
                if(i){
                    const auto a=field.pixel(i-1,i-1),b=field.pixel(i,i);
                    QVERIFY(qAlpha(a)>=qAlpha(b));QVERIFY(qAlpha(a)-qAlpha(b)<=7);
                    QVERIFY(qAbs(qRed(a)-qRed(b))<=5);QVERIFY(qAbs(qGreen(a)-qGreen(b))<=5);QVERIFY(qAbs(qBlue(a)-qBlue(b))<=5);
                }
            }
            QCOMPARE(field.pixelColor(24,24).alpha(),ThemeAppearance::nightCardGradient?255:102);
            QImage rendered(1750,400,QImage::Format_RGB32);rendered.fill(Theme::background);
            {QPainter painter(&rendered);painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.fillRect(rendered.rect(),Theme::surfaceBrush(rendered.rect()));}
            for(int x=1;x<rendered.width();++x){
                const auto a=rendered.pixel(x-1,200),b=rendered.pixel(x,200);
                QVERIFY(qAbs(qRed(a)-qRed(b))<=2);QVERIFY(qAbs(qGreen(a)-qGreen(b))<=2);QVERIFY(qAbs(qBlue(a)-qBlue(b))<=2);
            }
        }
    }
    void nightForegroundKeepsOneUniformNeutralColor(){
        Theme::setDark(true);auto *owner=ThemeAppearance::instance();
        for(qreal brightness:{-1.,-.3,0.,1.}){
            owner->preview(QColor("#106ebe"),brightness);owner->flushPreview();
            const auto field=owner->preciseSurface();const auto first=field.pixelColor(0,0);
            if(ThemeAppearance::nightCardGradient){QCOMPARE(first.alpha(),255);const auto last=field.pixelColor(47,47);QVERIFY(first.lightness()>last.lightness());QVERIFY(first.lightness()-last.lightness()<=3);QCOMPARE(last,Theme::surface);}else{
                QCOMPARE(first.alpha(),102);
                for(int y=0;y<field.height();++y)for(int x=0;x<field.width();++x)QCOMPARE(field.pixelColor(x,y),first);
                QVERIFY(qAbs(first.red()-Theme::surface.red())<=1);QVERIFY(qAbs(first.green()-Theme::surface.green())<=1);QVERIFY(qAbs(first.blue()-Theme::surface.blue())<=1);
            }
        }
    }
    void nightCardsRevealHaloAndTailDoesNotAddItsOwnLift(){
        Theme::setDark(true);auto *owner=ThemeAppearance::instance();
        for(qreal brightness:{-1.,-.3,0.,1.})for(int hue:{0,60,120,180,240,300}){
            owner->preview(QColor::fromHsv(hue,220,210),brightness);owner->flushPreview();
            const auto field=Theme::surfaceField.textureImage();
            if(ThemeAppearance::nightCardGradient){QVERIFY(field.pixelColor(0,0).lightness()>field.pixelColor(47,47).lightness());QCOMPARE(field.pixelColor(24,24).alpha(),255);}
            else {QCOMPARE(field.pixelColor(0,0),field.pixelColor(47,47));QCOMPARE(field.pixelColor(24,24).alpha(),102);}
        }
    }
    void surfacesKeepDayExactAndNightWithinQuantizationTolerance(){
        auto *owner=ThemeAppearance::instance();QWidget canvas;canvas.resize(320,120);
        for(bool night:{false,true})for(qreal brightness:{-1.,-.3,1.})for(qreal ratio:{1.,1.25,1.5,2.}){
            Theme::setDark(night);owner->preview(QColor("#106ebe"),brightness);owner->flushPreview();
            QImage expected(qRound(320*ratio),qRound(120*ratio),QImage::Format_RGB32);expected.setDevicePixelRatio(ratio);expected.fill(Theme::surface);
            QImage actual(expected.size(),expected.format());actual.setDevicePixelRatio(ratio);
            {QPainter painter(&actual);Surface::paintBackground(painter,canvas.rect(),&canvas);}
            QCOMPARE(actual,expected);
            actual.fill(Qt::transparent);
            if(night){
                expected=QImage(actual.size(),QImage::Format_RGBX64);
                expected.setDevicePixelRatio(ratio);
            }
            expected.fill(Qt::transparent);
            {QPainter painter(&actual);Surface::paintBody(painter,canvas.rect(),&canvas);}
            {QPainter painter(&expected);
                if(night&&!ThemeAppearance::nightCardGradient){
                    // Independent 16-bit reference avoids intermediate 8-bit rounding.
                    QBrush background(owner->preciseBackground(true));background.setTransform(Theme::backgroundBrush(&canvas).transform());
                    PixelPaint::roundedSurfaceBrush(painter,canvas.rect(),Theme::surfaceRadius(),background,Qt::transparent);
                    PixelPaint::roundedSurfaceBrush(painter,canvas.rect(),Theme::surfaceRadius(),QBrush(Qt::NoBrush),Theme::surfaceOutlineColor());
                }else if(night){PixelPaint::roundedSurfaceBrush(painter,canvas.rect(),Theme::surfaceRadius(),Theme::backgroundBrush(&canvas),Qt::transparent);PixelPaint::roundedSurfaceBrush(painter,canvas.rect(),Theme::surfaceRadius(),Theme::surfaceBrush(canvas.rect()),Theme::surfaceOutlineColor());}
                else PixelPaint::roundedSurfaceBrush(painter,canvas.rect(),Theme::surfaceRadius(),Theme::surfaceBrush(canvas.rect()),Theme::surfaceOutlineColor());
            }
            if(!night)QCOMPARE(actual,expected);
            else for(int y=0;y<actual.height();++y)for(int x=0;x<actual.width();++x){
                const auto a=actual.pixelColor(x,y),b=expected.pixelColor(x,y);
                if(qAbs(a.red()-b.red())>2||qAbs(a.green()-b.green())>2||qAbs(a.blue()-b.blue())>2)
                    QFAIL(qPrintable(QString("brightness=%1 dpr=%2 x=%3 y=%4 actual=%5 expected=%6").arg(brightness).arg(ratio).arg(x).arg(y).arg(a.name()).arg(b.name())));
            }
        }
    }
    void nightEndpointsStayColoredNeutralAtHeadAndCloseAtTail(){
        Theme::setDark(true);auto *owner=ThemeAppearance::instance();
        const auto chroma=[](QColor color){return qMax(color.red(),qMax(color.green(),color.blue()))-
            qMin(color.red(),qMin(color.green(),color.blue()));};
        for(int hue:{0,60,120,180,200,240,300})for(qreal value:{-1.,-.75,-.3,0.,1.}){
            owner->preview(QColor::fromHsv(hue,220,210),value);owner->flushPreview();
            const auto field=Theme::surfaceField.textureImage(),background=Theme::backgroundField.textureImage();
            const auto head=field.pixelColor(0,0),tail=field.pixelColor(47,47),back=background.pixelColor(47,47);
            if(ThemeAppearance::nightCardGradient){QVERIFY(head.lightness()>=tail.lightness());QVERIFY(head.lightness()-tail.lightness()<=3);}
            else QCOMPARE(head,tail);
            QCOMPARE(tail.alpha(),ThemeAppearance::nightCardGradient?255:102);
            if(value==-1.){
                int maximumChroma=0;QSet<QRgb> colors;
                for(int y=0;y<48;++y)for(int x=0;x<48;++x){
                    maximumChroma=qMax(maximumChroma,chroma(background.pixelColor(x,y)));
                    colors.insert(background.pixel(x,y));
                }
                QVERIFY(maximumChroma>=6);QVERIFY(colors.size()>=12);
            }
            const auto directory=qEnvironmentVariable("WIDGETS_NIGHT_SURFACE_CAPTURE");
            if(hue==200&&!directory.isEmpty()){
                QVERIFY(QDir().mkpath(directory));TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();window.resize(1100,650);window.showPage(2);
                QVERIFY(QTest::qWaitForWindowExposed(&window));
                QVERIFY(window.grab().save(directory+QString("/night-%1.png").arg(qRound(value*100))));
            }
        }
    }
    void nightSurfaceTailUsesItsActualRootPosition(){
        Theme::setDark(true);auto *owner=ThemeAppearance::instance();
        QWidget root;root.resize(900,700);root.show();QVERIFY(QTest::qWaitForWindowExposed(&root));
        Surface card(Surface::Kind::Settings,&root);card.show();
        for(qreal value:{-1.,-.3,0.,1.})for(QSize size:{QSize(640,100),QSize(240,200)})
            for(QPoint position:{QPoint(25,35),QPoint(210,370)}){
                owner->preview(QColor("#106ebe"),value);owner->flushPreview();card.setGeometry(QRect(position,size));
                const auto actual=card.grab().toImage();const qreal ratio=actual.devicePixelRatio();
                QImage expected(qRound(root.width()*ratio),qRound(root.height()*ratio),QImage::Format_RGB32);
                expected.setDevicePixelRatio(ratio);
                {QPainter painter(&expected);painter.setRenderHint(QPainter::SmoothPixmapTransform);
                    QBrush background(owner->preciseBackground(true));background.setTransform(Theme::backgroundBrush(&root).transform());
                    painter.fillRect(root.rect(),background);}
                const QPoint local(size.width()-4,size.height()-Theme::surfaceRadius()-2),mapped=card.mapTo(&root,local);
                const auto a=actual.pixelColor(qRound(local.x()*ratio),qRound(local.y()*ratio));
                const auto b=expected.pixelColor(qRound(mapped.x()*ratio),qRound(mapped.y()*ratio));
                // The opaque card field already contains its authored base.
                QVERIFY(qAbs(a.red()-b.red())<=2);
                QVERIFY(qAbs(a.green()-b.green())<=2);
                QVERIFY(qAbs(a.blue()-b.blue())<=2);
            }
    }
    void navigationResizeTargetPaintsDividerWithoutShrinkingItsGrabArea(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true}){
            Theme::setDark(night);TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1000,700);window.showSavedState();
            QVERIFY(QTest::qWaitForWindowExposed(&window));auto *splitter=window.findChild<QSplitter *>("navigationSplitter");QVERIFY(splitter);auto *handle=splitter->handle(1);QVERIFY(handle);
            QVERIFY(handle->width()>=2*Theme::dp(Theme::controlSpacing/2));QCOMPARE(splitter->handleWidth(),0);
            const QPoint boundary=handle->mapFrom(splitter,QPoint(splitter->widget(0)->geometry().right(),splitter->widget(0)->height()/2));
            QVERIFY(handle->rect().contains(boundary));QCOMPARE(window.childAt(handle->mapTo(&window,boundary)),handle);
        }
    }
    void plusArtworkUsesSharedOpticalPaddingWithoutChangingButtonSlots(){
        for(bool night:{false,true})for(bool tinted:{false,true}){
            const auto image=(tinted?RasterIcons::symbol("plus",night,100,Qt::white):RasterIcons::pixmap("plus",night,100,1.)).toImage();
            QCOMPARE(image.size(),QSize(100,100));QRect ink;
            for(int y=0;y<100;++y)for(int x=0;x<100;++x)if(image.pixelColor(x,y).alpha()>32)ink|=QRect(x,y,1,1);
            QVERIFY(ink.width()>=88&&ink.width()<=92);QVERIFY(ink.height()>=88&&ink.height()<=92);
            QVERIFY(qAbs(ink.center().x()-49.5)<=1);QVERIFY(qAbs(ink.center().y()-49.5)<=1);
        }
        QAction one,two;ActionButton plus(&one,"plus",0),star(&two,"star",0);QCOMPARE(plus.sizeHint(),star.sizeHint());
    }
    void commandRowDesignSpacingTracksScaleWithoutChangingDefaultRows(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        QWidget customHost,defaultHost;auto *custom=new WrapLayout(&customHost,WrapLayout::Purpose::Commands);auto *normal=new WrapLayout(&defaultHost,WrapLayout::Purpose::Commands);
        custom->setDesignItemSpacing(6);auto *first=new QLabel("First",&customHost),*second=new QLabel("Second",&customHost);first->setFixedSize(80,30);second->setFixedSize(80,30);custom->addWidget(first);custom->addWidget(second);
        customHost.resize(400,100);customHost.show();QVERIFY(QTest::qWaitForWindowExposed(&customHost));
        for(int spacing:{4,6})for(int scale:{85,100,150,200}){custom->setDesignItemSpacing(spacing);Theme::setScalePercent(scale);custom->setGeometry(customHost.rect());QCOMPARE(custom->itemSpacing(),Theme::dp(spacing));QCOMPARE(normal->itemSpacing(),Theme::dp(8));QCOMPARE(second->x()-first->geometry().right()-1,Theme::dp(spacing));}
    }
    void hoverLabelRevealIsOptionalAnimatedAndStopsWhenHidden(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,150,200}){
            Theme::setScalePercent(scale);QWidget host;auto *layout=new WrapLayout(&host,WrapLayout::Purpose::Commands);
            QAction command("Bookmark current folder",&host),other("Unchanged button",&host);
            auto *button=new ActionButton(&command,"star",0,&host);auto *ordinary=new ActionButton(&other,"plus",0,&host);
            layout->addWidget(button);layout->addWidget(ordinary);const int full=button->width(),ordinaryWidth=ordinary->width();
            const bool tracking=button->hasMouseTracking();button->setLabelRevealOnHover(true);QVERIFY(button->hasMouseTracking());QVERIFY(button->findChildren<QVariantAnimation *>().isEmpty());host.resize(full+ordinaryWidth+Theme::dp(120),Theme::dp(100));host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            QCOMPARE(button->width(),button->height());QCOMPARE(ordinary->width(),ordinaryWidth);
            const auto point=button->rect().center();QMouseEvent hover(QEvent::MouseMove,point,button->mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(button,&hover);
            QPointer<QVariantAnimation> motion=button->findChild<QVariantAnimation *>("hoverLabelReveal");QVERIFY(motion);QCOMPARE(motion->state(),QAbstractAnimation::Running);motion->setCurrentTime(80);
            QVERIFY2(button->geometry().right()<ordinary->geometry().left(),"Each animation step must commit its parent layout before any frame can be painted");
            if(scale==100)QVERIFY(host.grab().save(QCoreApplication::applicationDirPath()+"/hover-label-middle.png"));
            QVERIFY(button->width()>button->height());QVERIFY(button->width()<full);QTRY_COMPARE(button->width(),full);
            if(scale==100)QVERIFY(host.grab().save(QCoreApplication::applicationDirPath()+"/hover-label-expanded.png"));
            QCOMPARE(button->accessibleName(),command.text());QCOMPARE(ordinary->width(),ordinaryWidth);
            QEvent leave(QEvent::Leave);QApplication::sendEvent(button,&leave);QTRY_COMPARE(button->width(),button->height());
            QApplication::sendEvent(button,&hover);QTRY_COMPARE(button->width(),full);host.hide();
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(motion.isNull());QVERIFY(button->findChildren<QVariantAnimation *>().isEmpty());QCOMPARE(button->width(),button->height());
            button->setLabelRevealOnHover(false);QTRY_VERIFY((QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete),button->findChildren<QVariantAnimation *>().isEmpty()));QCOMPARE(button->width(),full);QCOMPARE(button->hasMouseTracking(),tracking);
            for(int i=0;i<20;++i){button->setLabelRevealOnHover(true);button->setLabelRevealOnHover(false);}QVERIFY(button->findChildren<QVariantAnimation *>().isEmpty());
        }
    }
    void hoverLabelMouseExitDoesNotInheritTheWindowsKeyboardFocusMode(){
        QWidget host;auto *layout=new WrapLayout(&host,WrapLayout::Purpose::Commands);
        QAction command("Bookmark current folder",&host);
        auto *button=new ActionButton(&command,"star",0,&host);button->setLabelRevealOnHover(true);layout->addWidget(button);
        host.resize(500,100);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        for(int i=0;i<8;++i){
            host.setAttribute(Qt::WA_KeyboardFocusChange,true);
            QFocusEvent focus(QEvent::FocusIn,Qt::MouseFocusReason);QApplication::sendEvent(button,&focus);
            const auto point=button->rect().center();
            QMouseEvent move(QEvent::MouseMove,point,button->mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(button,&move);
            QTRY_COMPARE(button->width(),button->expandedPresentationSize().width());
            QTest::mousePress(button,Qt::LeftButton,Qt::NoModifier,point);
            QEvent leave(QEvent::Leave);QApplication::sendEvent(button,&leave);
            const QPoint outside(-20,button->height()+20);
            QMouseEvent release(QEvent::MouseButtonRelease,outside,button->mapToGlobal(outside),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(button,&release);
            QTRY_COMPARE(button->width(),button->height());
            QTRY_VERIFY((QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete),button->findChildren<QVariantAnimation *>().isEmpty()));
        }
    }
    void hoverRevealRetainsItsLabelUntilTheAssociatedPopupCloses(){
        QWidget host;QAction action("Menu",&host);ActionButton button(&action,"plus",0,&host);
        button.setLabelRevealOnHover(true);host.resize(400,100);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto full=button.expandedPresentationSize().width();button.setPopupActive(true);
        QEvent leave(QEvent::Leave);QApplication::sendEvent(&button,&leave);
        QEvent deactivate(QEvent::WindowDeactivate);QApplication::sendEvent(&button,&deactivate);
        QTRY_COMPARE(button.width(),full);button.setPopupActive(false);
        QTRY_COMPARE(button.width(),button.height());
    }
    void commandRowsCollapseLabelsBeforeWrappingAndRestoreThemWithoutOscillation(){
        QWidget host;auto *layout=new WrapLayout(&host,WrapLayout::Purpose::Commands);auto *before=new QLabel("Path",&host);before->setFixedSize(230,Theme::actionHeight());layout->addWidget(before);
        QAction sorting("Sort",&host),commands("Context menu",&host);
        auto *sort=new ActionButton(&sorting,"sort",0,&host),*menu=new ActionButton(&commands,"plus",0,&host,ActionButton::Appearance::Primary);
        layout->addWidget(sort);layout->addWidget(menu);
        const int full=before->width()+sort->presentationSize(false).width()+menu->presentationSize(false).width()+2*layout->itemSpacing();
        host.resize(full,100);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));QCoreApplication::processEvents();QVERIFY(!menu->text().isEmpty());QVERIFY(!sort->text().isEmpty());
        host.resize(full-4,100);QCoreApplication::processEvents();QVERIFY(menu->text().isEmpty());QVERIFY(!sort->text().isEmpty());QCOMPARE(menu->accessibleName(),commands.text());
        const int narrow=before->width()+sort->presentationSize(true).width()+menu->presentationSize(true).width()+2*layout->itemSpacing();
        host.resize(narrow,100);QTRY_COMPARE(host.width(),narrow);QTRY_VERIFY(menu->text().isEmpty());QTRY_VERIFY(sort->text().isEmpty());QCOMPARE(menu->y(),before->y());QCOMPARE(sort->y(),before->y());
        for(int i=0;i<4;++i){layout->invalidate();layout->activate();QCOMPARE(menu->width(),menu->height());QCOMPARE(layout->heightForWidth(narrow),Theme::actionHeight());}
        host.resize(full,100);QTRY_COMPARE(host.width(),full);QTRY_COMPARE(menu->text(),commands.text());QTRY_COMPARE(sort->text(),sorting.text());
    }
    void mixedHeightRowsCenterEveryItem(){
        QWidget host;auto *row=new WrapLayout(&host,WrapLayout::Purpose::Commands);
        auto *a=new QLabel("Status",&host);auto *b=new QLabel("Option",&host);
        a->setFixedSize(80,20);b->setFixedSize(80,36);row->addWidget(a);row->addWidget(b);
        host.resize(300,60);host.show();QCoreApplication::processEvents();
        QCOMPARE(a->geometry().center().y(),b->geometry().center().y());
    }
    void wrappingGalleryKeepsTopsStableWhenContentExpands(){
        static_assert(!std::is_constructible_v<WrapLayout,QWidget *>,"Every wrapping caller must declare its layout purpose");
        QWidget host;auto *row=new WrapLayout(&host,WrapLayout::Purpose::Gallery);
        auto *a=new QLabel("Short",&host);auto *b=new QLabel("Expandable",&host);auto *c=new QLabel("Peer",&host);
        a->setFixedSize(80,20);b->setFixedSize(80,40);c->setFixedSize(80,30);
        row->addWidget(a);row->addWidget(b);row->addWidget(c);host.resize(400,200);host.show();
        QCoreApplication::processEvents();const int top=a->y();
        QCOMPARE(b->y(),top);QCOMPARE(c->y(),top);
        b->setFixedHeight(120);row->invalidate();row->activate();
        QCOMPARE(a->y(),top);QCOMPARE(b->y(),top);QCOMPARE(c->y(),top);
        row->activate();
        QCOMPARE(b->x()-a->geometry().right()-1,Theme::dp(12));
    }
    void sliderLabelsRespectRangeAndNeverOverlap(){
        const int before=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(before);});
        for(int scale:{85,100,150,200})for(int width:{80,200,400})for(auto direction:{Qt::LeftToRight,Qt::RightToLeft})
          for(const auto range:{qMakePair(0,100),qMakePair(85,200),qMakePair(-100,100),qMakePair(999,999)}){
            Theme::setScalePercent(scale);ScaleSlider slider;slider.setRange(range.first,range.second);
            slider.setLayoutDirection(direction);slider.resize(Theme::dp(width),slider.sizeHint().height());
            const auto labels=slider.tickLabels();QVERIFY(!labels.isEmpty());
            for(int i=0;i<labels.size();++i){
                QVERIFY(labels[i].value>=slider.minimum());QVERIFY(labels[i].value<=slider.maximum());
                QVERIFY(slider.rect().contains(labels[i].bounds));
                for(int j=i+1;j<labels.size();++j)QVERIFY(!labels[i].bounds.intersects(labels[j].bounds));
            }
        }
    }
    void scaleTrackReservesLabelsBelowNotAbove(){
        ScaleSlider slider;slider.resize(slider.sizeHint());
        QStyleOptionSlider option;option.initFrom(&slider);option.rect=slider.rect();
        option.orientation=Qt::Horizontal;option.minimum=85;option.maximum=200;
        const auto handle=slider.style()->subControlRect(QStyle::CC_Slider,&option,QStyle::SC_SliderHandle,&slider);
        QVERIFY(handle.center().y()<=Theme::dp(17));
    }
    void nightHaloStaysBoundedAndReadableAcrossThemes(){
        Theme::setDark(true);
        for(qreal brightness:{-1.,-.2,0.,1.})for(int hue:{0,60,120,180,240,300}){
            auto *owner=ThemeAppearance::instance();owner->preview(QColor::fromHsv(hue,220,210),brightness);owner->flushPreview();
            const auto field=Theme::backgroundField.textureImage();QVERIFY(!field.isNull());
            for(int y=0;y<field.height();++y)for(int x=0;x<field.width();++x)
                {
                    const auto pixel=field.pixelColor(x,y);
                    QVERIFY(pixel.lightnessF()<=Theme::surface.lightnessF()+20./255.+1./255.);
                    const qreal a=Theme::relativeLuminance(Theme::text),b=Theme::relativeLuminance(pixel);
                    QVERIFY((qMax(a,b)+.05)/(qMin(a,b)+.05)>=4.5);
                }
        }
    }
    void initTestCase(){
        QCoreApplication::setOrganizationName("FrameTests");
        QCoreApplication::setApplicationName("AppearanceTests");
        QVERIFY(ScrollStyle::install());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,m_settings.path());
        QVERIFY(!ResourceMonitor::instance()->enabled(ResourceMonitor::MemoryPercent));
        Theme::setScalePercent(100);Theme::setDark(false);ThemeAppearance::instance()->initialize();
    }
    void cleanup(){
        if(auto *popup=QApplication::activePopupWidget())popup->close();
        auto *owner=ThemeAppearance::instance();
        for(bool night:{false,true}){Theme::setDark(night);owner->cancel(QColor("#106ebe"),0);owner->commit();}
        Theme::setDark(false);owner->setColorButtonVisible(true);
        auto *monitor=ResourceMonitor::instance();
        for(int i=0;i<ResourceMonitor::OptionCount;++i)monitor->setEnabled(ResourceMonitor::Option(i),false);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }
    void previewCoalescesWithoutPersisting(){
        auto *owner=ThemeAppearance::instance();owner->commit();
        const auto before=RuntimePaths::settings().value("theme/lightPrimaryColor");
        QSignalSpy changed(owner,&ThemeAppearance::changed);
        for(int i=0;i<1000;++i)owner->preview(QColor::fromHsv(i%360,180,220),-.25);
        QCOMPARE(changed.size(),0);
        QTRY_COMPARE(changed.size(),1);
        QCOMPARE(owner->primary(false),QColor::fromRgb(QColor::fromHsv(999%360,180,220).rgb()));
        QCOMPARE(RuntimePaths::settings().value("theme/lightPrimaryColor"),before);
        owner->commit();QCOMPARE(RuntimePaths::settings().value("theme/lightPrimaryColor").toString(),owner->primary(false).name().toUpper());
    }
    void displayEquivalentPreviewDoesNotRepaint(){
        auto *owner=ThemeAppearance::instance();
        owner->preview(QColor::fromRgbF(.2,.4,.6),.125);owner->flushPreview();
        QSignalSpy changed(owner,&ThemeAppearance::changed);
        for(int i=0;i<100;++i){
            owner->preview(QColor::fromRgbF(.2+i*.000001,.4,.6),.125);
            owner->flushPreview();
        }
        QCOMPARE(changed.size(),0);
    }
    void nightDefaultPreservesExplicitPreferences(){
        auto settings=RuntimePaths::settings();auto *owner=ThemeAppearance::instance();
        settings.remove("theme/darkSurfaceBrightness");owner->initialize();
        QCOMPARE(owner->brightness(true),-.4);
        settings.setValue("theme/darkSurfaceBrightness",.37);owner->initialize();
        QCOMPARE(owner->brightness(true),.37);
        settings.setValue("theme/darkSurfaceBrightness",0);owner->initialize();
        QCOMPARE(owner->brightness(true),0.);
    }
    void dayDefaultPreservesExplicitPreferences(){
        auto settings=RuntimePaths::settings();auto *owner=ThemeAppearance::instance();
        settings.remove("theme/lightSurfaceBrightness");owner->initialize();
        QCOMPARE(owner->brightness(false),-1.2);
        for(qreal saved:{-.35,0.,.37}){
            settings.setValue("theme/lightSurfaceBrightness",saved);owner->initialize();
            QCOMPARE(owner->brightness(false),qMin(saved,0.));
        }
    }
    void allPageHostsPreserveBackgroundField(){
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);auto *area=window.findChild<QScrollArea *>("pageViewport");QVERIFY(area);
        for(int page:{0,1,2}){
            window.showPage(page);QVERIFY(area->widget());
            QVERIFY(!area->widget()->autoFillBackground());
        }
    }
    void surfacesFollowHueAtEveryBrightness(){
        auto *owner=ThemeAppearance::instance();
        for(bool night:{false,true})for(qreal value:night?std::array<qreal,4>{-1.,-.2,0.,1.}:std::array<qreal,4>{-2.,-1.,-.2,0.}){
            Theme::setDark(night);owner->preview(QColor("#106ebe"),value);owner->flushPreview();
            const auto blue=Theme::surface;
            Surface toolbar(Surface::Kind::Toolbar);toolbar.resize(240,60);
            const auto image=toolbar.grab().toImage();
            const auto sampled=image.pixelColor(qRound(20*image.devicePixelRatio()),qRound(8*image.devicePixelRatio()));
            if(night){
                // The current gradient overlays the card face on the window-relative glow.
                QImage reference(image.size(),QImage::Format_RGBX64);reference.setDevicePixelRatio(image.devicePixelRatio());
                {QPainter painter(&reference);painter.setRenderHint(QPainter::SmoothPixmapTransform);
                    QBrush background(owner->preciseBackground(true));background.setTransform(Theme::backgroundBrush(&toolbar).transform());
                    painter.fillRect(toolbar.rect(),background);
                    if constexpr(ThemeAppearance::nightCardGradient){
                        const auto mapping=Theme::surfaceBrush(toolbar.bodyRect());
                        QBrush face(owner->preciseSurface(mapping.textureImage().height()==1));
                        face.setTransform(mapping.transform());
                        painter.fillRect(toolbar.bodyRect(),face);
                    }
                }
                const auto expected=reference.pixelColor(qRound(20*image.devicePixelRatio()),qRound(8*image.devicePixelRatio()));
                QCOMPARE(sampled.alpha(),255);
                QVERIFY(qAbs(sampled.red()-expected.red())<=2);
                QVERIFY(qAbs(sampled.green()-expected.green())<=2);
                QVERIFY(qAbs(sampled.blue()-expected.blue())<=2);
            }else QCOMPARE(sampled,blue);
            owner->preview(QColor("#be4610"),value);owner->flushPreview();
            QVERIFY(Theme::surface!=blue);QCOMPARE(Theme::surface.alpha(),255);
            QVERIFY(qAbs(Theme::surface.lightness()-blue.lightness())<=1);
            if(night&&value==-1){
                const int expected=13+Theme::nightSurfaceLift+qRound(ThemeAppearance::nightCardMaximumLift*owner->cardBrightness());
                QVERIFY(qAbs(Theme::surface.lightness()-expected)<=1);
            }
        }
        for(bool night:{false,true}){
            Theme::setDark(night);int previous=-1;
            for(qreal value:night?std::array<qreal,5>{-1.,-.2,0.,.5,1.}:std::array<qreal,5>{-2.,-1.5,-1.,-.5,0.}){
                owner->preview(QColor("#106ebe"),value);owner->flushPreview();
                QVERIFY(Theme::surface.lightness()>previous);previous=Theme::surface.lightness();
            }
        }
    }
    void dayMinimumAndNightSnapshotsAreIndependent(){
        auto *owner=ThemeAppearance::instance();
        owner->preview(QColor("#7549ac"),-1);owner->flushPreview();
        QVERIFY(Theme::background!=QColor("#efeff1"));QVERIFY(Theme::surface.lightness()>=244);
        Theme::setDark(true);owner->preview(QColor("#d57a31"),.5);owner->flushPreview();
        QCOMPARE(Theme::accent,QColor("#d57a31"));
        Theme::setDark(false);QCOMPARE(Theme::accent,QColor("#7549ac"));
        QCOMPARE(owner->brightness(false),-1.);QCOMPARE(owner->brightness(true),.5);
        QCOMPARE(Theme::background.alpha(),255);QCOMPARE(Theme::surface.alpha(),255);
    }
    void modePreferencesPersistAndReloadIndependently(){
        auto *owner=ThemeAppearance::instance();
        Theme::setDark(false);owner->preview(QColor("#7549ac"),-.35);owner->commit();
        Theme::setDark(true);owner->preview(QColor("#d57a31"),-.2);owner->commit();
        auto settings=RuntimePaths::settings();
        QCOMPARE(settings.value("theme/lightPrimaryColor").toString(),QString("#7549AC"));
        QCOMPARE(settings.value("theme/darkPrimaryColor").toString(),QString("#D57A31"));
        QCOMPARE(settings.value("theme/lightSurfaceBrightness").toDouble(),-.35);
        QCOMPARE(settings.value("theme/darkSurfaceBrightness").toDouble(),-.2);
        owner->initialize();Theme::setDark(false);
        QCOMPARE(Theme::accent,QColor("#7549ac"));QCOMPARE(owner->brightness(false),-.35);
        Theme::setDark(true);QCOMPARE(Theme::accent,QColor("#d57a31"));QCOMPARE(owner->brightness(true),-.2);
    }
    void nightSurfaceFoundationKeepsOnlyASlightPrimaryTint(){
        Theme::setDark(true);auto *owner=ThemeAppearance::instance();
        owner->preview(QColor("#106ebe"),-.2);owner->flushPreview();
        QVERIFY(Theme::surface.hslSaturationF()>0.);QVERIFY(Theme::surface.hslSaturationF()<.06);
    }
    void defaultDayBackgroundTracksAccentWithoutBrighteningPanels(){
        auto *owner=ThemeAppearance::instance();
        owner->preview(QColor("#106ebe"),0);owner->flushPreview();
        const QColor blue=Theme::background;
        QVERIFY(blue.blue()>blue.red()+10);
        QVERIFY(Theme::surface.lightness()>=248);QVERIFY(Theme::surface.lightness()<=255);
        const auto field=Theme::backgroundField.textureImage();
        QCOMPARE(field.size(),QSize(48,48));
        QVERIFY(field.pixelColor(4,4)!=field.pixelColor(43,4));
        QVERIFY(field.pixelColor(4,4)!=field.pixelColor(4,43));
        for(int y=0;y<48;++y)for(int x=0;x<48;++x)QCOMPARE(field.pixelColor(x,y).alpha(),255);
        owner->preview(QColor("#106ebe"),-.5);owner->flushPreview();
        QVERIFY(Theme::surface.red()<255);QVERIFY(Theme::surface.red()>240);
        owner->preview(QColor("#be4610"),0);owner->flushPreview();
        QVERIFY(Theme::background.red()>Theme::background.blue()+10);
        QVERIFY(Theme::surface.lightness()>=248);QVERIFY(Theme::surface.lightness()<=255);
        Theme::setDark(true);
        owner->preview(QColor("#106ebe"),0);owner->flushPreview();
        const auto selected=Theme::navigationFill(true,false,false);
        QCOMPARE(selected,Theme::accent.darker(120));
        QVERIFY(selected.hsvSaturationF()>.75);
        QCOMPARE(Theme::navigationTextColor(true),QColor(Qt::white));
        QVERIFY(!Theme::backgroundField.textureImage().isNull());
    }
    void sharedAppearanceBoundariesAndExtremeFields(){
        for(bool night:{false,true})for(qreal brightness:{-1.,0.,1.}){
            Theme::setDark(night);auto *owner=ThemeAppearance::instance();
            owner->preview(QColor("#106ebe"),brightness);owner->flushPreview();
            const auto field=Theme::backgroundField.textureImage();
            QCOMPARE(field.size(),QSize(48,48));
            QVERIFY(field.pixelColor(4,4)!=field.pixelColor(43,43));
            QVERIFY(Theme::sliderTrackColor()!=Theme::border);
            QWidget parent;parent.setAutoFillBackground(true);auto palette=parent.palette();
            palette.setColor(QPalette::Window,QColor("#dd22aa"));parent.setPalette(palette);parent.resize(240,80);
            TextInput input(&parent);input.setGeometry(10,10,200,40);input.setText("#106EBE");
            parent.show();QVERIFY(QTest::qWaitForWindowExposed(&parent));
            QCOMPARE(input.palette().color(QPalette::Base).alpha(),0);
            const auto pixels=parent.grab().toImage();
            const auto point=input.mapTo(&parent,QPoint(0,0))*pixels.devicePixelRatio();
            QCOMPARE(pixels.pixelColor(point),QColor("#dd22aa"));
        }
    }
    void settingsShareCommandTypographyAndFramedGroups(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,150,200}){
        Theme::setScalePercent(scale);
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.findChild<QAction *>("showPreferences")->trigger();
        auto *label=window.findChild<QLabel *>("fontScaleLabel");QVERIFY(label);
        QVERIFY(!label->wordWrap());
        QCOMPARE(label->font().pixelSize(),Theme::font(Theme::actionFontPixels()).pixelSize());
        for(auto *box:window.findChildren<QCheckBox *>())QCOMPARE(box->font().pixelSize(),label->font().pixelSize());
        QVERIFY(dynamic_cast<Surface *>(window.findChild<QWidget *>("basicSettingsSurface")));
        QVERIFY(dynamic_cast<Surface *>(window.findChild<QWidget *>("titleStatusSettingsSurface")));
        }
    }
    void dimDayRowsRetainDistinctInteractionColors(){
        Theme::setDark(false);auto *owner=ThemeAppearance::instance();
        owner->preview(QColor("#106ebe"),-1.);owner->flushPreview();
        QVERIFY(Theme::hover!=Theme::surface);
        QVERIFY(Theme::selection.lightness()<Theme::hover.lightness());
        QVERIFY(Theme::surface.lightness()-Theme::selection.lightness()>20);
    }
    void wheelPreviewsBeforeReleaseAndCommitsFinalValue(){
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *button=window.findChild<QAbstractButton *>("PaletteWindowButton");QVERIFY(button);
        QTest::mouseClick(window.windowHandle(),Qt::LeftButton,{},button->mapTo(&window,button->rect().center()));
        QTRY_VERIFY(QApplication::activePopupWidget());
        auto *menu=QApplication::activePopupWidget();auto *wheel=menu->findChild<ColorWheel *>();QVERIFY(wheel);
        auto *hex=menu->findChild<QLineEdit *>("paletteHexInput");QVERIFY(hex);
        hex->setText("#101010");hex->textEdited(hex->text());QTRY_COMPARE(Theme::accent,QColor("#101010"));
        hex->setText("#12");hex->textEdited(hex->text());
        const auto key=Theme::dark?"theme/darkPrimaryColor":"theme/lightPrimaryColor";
        const auto original=RuntimePaths::settings().value(key);
        const auto point=wheel->mapTo(menu,wheel->rect().center()+QPoint(40,0));
        QTest::mousePress(menu->windowHandle(),Qt::LeftButton,{},point);
        QTRY_VERIFY(Theme::accent.valueF()>=.349);
        QCOMPARE(hex->text(),Theme::accent.name().toUpper());
        QCOMPARE(RuntimePaths::settings().value(key),original);
        QSignalSpy changed(ThemeAppearance::instance(),&ThemeAppearance::changed);
        for(int i=0;i<20;++i){
            QTest::mouseMove(menu->windowHandle(),point+QPoint(-i,i));
            QCoreApplication::processEvents();
        }
        QVERIFY(changed.size()>3);
        QTest::mouseRelease(menu->windowHandle(),Qt::LeftButton,{},point+QPoint(-19,19));
        QCOMPARE(RuntimePaths::settings().value(key),original);
        const auto finalColor=Theme::accent.name().toUpper();
        menu->close();
        QCOMPARE(RuntimePaths::settings().value(key).toString(),finalColor);
    }
    void captureRealWidgetAppearance(){
        const auto directory=qEnvironmentVariable("WIDGETS_APPEARANCE_CAPTURE");
        if(directory.isEmpty())return;
        QDir().mkpath(directory);
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.resize(1100,720);
        for(bool night:{false,true}){
            Theme::setDark(night);
            auto *owner=ThemeAppearance::instance();
            owner->preview(QColor("#106ebe"),ThemeAppearance::defaultBrightness(night));owner->flushPreview();QTest::qWait(60);
            QVERIFY(window.grab().save(directory+(night?"/appearance-night.png":"/appearance-day.png")));
            window.findChild<QAction *>("showPreferences")->trigger();QTest::qWait(60);
            QVERIFY(window.grab().save(directory+(night?"/settings-night.png":"/settings-day.png")));
            window.showPage(2);QTest::qWait(60);
            QVERIFY(window.grab().save(directory+(night?"/about-night.png":"/about-day.png")));
            window.showPage(0);QTest::qWait(60);
            auto *button=window.findChild<QAbstractButton *>("PaletteWindowButton");QVERIFY(button);
            QTest::mouseClick(window.windowHandle(),Qt::LeftButton,{},button->mapTo(&window,button->rect().center()));
            QTRY_VERIFY(QApplication::activePopupWidget());QTest::qWait(60);
            QVERIFY(QApplication::activePopupWidget()->grab().save(directory+(night?"/palette-night.png":"/palette-day.png")));
            QApplication::activePopupWidget()->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            for(qreal brightness:{-1.,1.}){
                owner->preview(QColor("#106ebe"),brightness);owner->flushPreview();QTest::qWait(60);
                const auto name=QString("/appearance-%1-%2.png").arg(night?"night":"day",brightness<0?"minimum":"maximum");
                QVERIFY(window.grab().save(directory+name));
            }
        }
    }
    void paletteUsesSharedWidgetsAndCancelsPendingPreview(){
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *button=window.findChild<QAbstractButton *>("PaletteWindowButton");QVERIFY(button);
        QTest::mouseClick(window.windowHandle(),Qt::LeftButton,{},button->mapTo(&window,button->rect().center()));
        QTRY_VERIFY(QApplication::activePopupWidget());
        auto *menu=dynamic_cast<AppMenu *>(QApplication::activePopupWidget());QVERIFY(menu);
        QPointer<AppMenu> lifetime(menu);
        auto *wheel=menu->findChild<ColorWheel *>();QVERIFY(wheel);
        for(auto *area:menu->findChildren<QScrollArea *>())QVERIFY(!area->viewport()->autoFillBackground());
        QVERIFY(!menu->findChild<QWidget *>("colorPalettePanel")->autoFillBackground());
        QTest::mouseMove(menu->windowHandle(),wheel->mapTo(menu,QPoint(1,1)));
        QCOMPARE(wheel->cursor().shape(),Qt::ArrowCursor);
        QTest::mouseMove(menu->windowHandle(),wheel->mapTo(menu,wheel->rect().center()));
        QCOMPARE(wheel->cursor().shape(),Qt::CrossCursor);
        auto *hex=menu->findChild<QLineEdit *>("paletteHexInput");QVERIFY(hex);
        auto *surface=menu->findChild<QSlider *>("paletteSurfaceSlider");QVERIFY(surface);
        hex->setText("#abc123");hex->textEdited(hex->text());
        QTRY_COMPARE(Theme::accent,QColor("#abc123"));QCOMPARE(hex->text(),QString("#ABC123"));
        hex->setText("#12");hex->textEdited(hex->text());
        surface->setValue(surface->minimum()+500);QCoreApplication::processEvents();QCOMPARE(hex->text(),QString("#12"));
        auto *cancel=menu->findChild<QAction *>("cancelPalette");QVERIFY(cancel);cancel->trigger();
        QTRY_VERIFY(!QApplication::activePopupWidget());QTRY_VERIFY(lifetime.isNull());
        QCoreApplication::processEvents();QCOMPARE(Theme::accent,QColor("#106ebe"));
        QCOMPARE(ThemeAppearance::instance()->brightness(false),0.);
    }
    void settingsAndMonitorShareOneOwnerAndReleaseWork(){
        auto *monitor=ResourceMonitor::instance();
        {TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
            window.findChild<QAction *>("showPreferences")->trigger();
            QVERIFY(!window.findChild<QCheckBox *>("showTitleBarProcessMemoryDetails"));
            auto *cpu=window.findChild<QCheckBox *>("showTitleBarCpu");QVERIFY(cpu);cpu->setChecked(true);
            auto *memory=window.findChild<QCheckBox *>("showTitleBarMemory");QVERIFY(memory);memory->setChecked(true);
            auto *gpu=window.findChild<QCheckBox *>("showTitleBarGpu");QVERIFY(gpu);gpu->setChecked(true);
            QTRY_VERIFY(monitor->samplingActive());QTRY_VERIFY(monitor->sample().contains("memory"));
            auto *status=window.findChild<TitleStatus *>();QVERIFY(status);
            QTRY_VERIFY(status->text().contains("CPU ")&&status->text().contains("RAM ")&&status->text().contains("GPU --"));
            QVERIFY(status->text().contains(" MB"));
            monitor->setEnabled(ResourceMonitor::Cpu,false);monitor->setEnabled(ResourceMonitor::Gpu,false);
            monitor->setEnabled(ResourceMonitor::MemoryPercent,true);
            QTRY_VERIFY(status->text().contains('%'));QVERIFY(!status->text().contains(" MB"));
            monitor->setEnabled(ResourceMonitor::MemoryPercent,false);
            QTRY_VERIFY(status->text().contains(" MB"));
            const auto lastVisibleSample=status->text();QVERIFY(!lastVisibleSample.contains("-- MB"));
            window.hide();QTRY_VERIFY(!monitor->samplingActive());QCOMPARE(status->text(),lastVisibleSample);
            window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QTRY_VERIFY(monitor->samplingActive());QVERIFY(!status->text().contains("-- MB"));
            window.hide();QTRY_VERIFY(!monitor->samplingActive());
        }
        QTRY_VERIFY(monitor->findChildren<QFutureWatcherBase *>().isEmpty());
        QVERIFY(!monitor->samplingActive());
    }
    void colorButtonHideAndRestoreUsesSettings(){
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.findChild<QAction *>("showPreferences")->trigger();
        auto *control=window.findChild<QCheckBox *>("showColorButton");QVERIFY(control);
        auto *button=window.findChild<QAbstractButton *>("PaletteWindowButton");QVERIFY(button);
        control->setChecked(false);QVERIFY(button->isHidden());
        control->setChecked(true);QVERIFY(!button->isHidden());
        QCOMPARE(RuntimePaths::settings().value("ui/showColorButton").toBool(),true);
    }
    void realHostPreviewWorkIsBounded(){
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        // Keep this color workload independent of the prior test's hover target.
        QTest::mouseMove(window.windowHandle(),QPoint(window.width()/2,window.height()-Theme::dp(8)));
        QCoreApplication::processEvents();
        QVERIFY(!window.findChild<QWidget *>("sharedHoverTip"));
        auto *owner=ThemeAppearance::instance();
        const auto objects=window.findChildren<QObject *>().size();
        const auto initialChildren=window.findChildren<QObject *>();
        const QSet<QObject *> initial(initialChildren.cbegin(),initialChildren.cend());
        QSignalSpy applied(owner,&ThemeAppearance::changed);
        QElapsedTimer timer;timer.start();
        for(int frame=0;frame<120;++frame){
            for(int input=0;input<16;++input)owner->preview(QColor::fromHsv((frame*16+input)%360,180,220),0);
            QCoreApplication::processEvents();
        }
        const qint64 elapsed=timer.nsecsElapsed();
        for(auto *object:window.findChildren<QObject *>())if(!initial.contains(object))
            qInfo()<<"preview-new-object"<<object->metaObject()->className()<<object->objectName()
                   <<(object->parent()?object->parent()->objectName():QString());
        QCOMPARE(applied.size(),120);QCOMPARE(window.findChildren<QObject *>().size(),objects);
        ProcessStatsBackend counters;const auto memory=counters.sample(false,true,false);
        qInfo().noquote()<<"palette-preview-work"<<QJsonDocument(QJsonObject{{"requests",1920},{"applies",applied.size()},
            {"totalNs",elapsed},{"meanInputAndUpdateNs",elapsed/120},{"privateResidentMb",memory.value("memoryOwn").toDouble()},
            {"scope","real-widget-host-input-and-update-not-presented-frame-time"}}).toJson(QJsonDocument::Compact);
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(AppearanceTest)
#include "appearance_test.moc"
